use super::{FRAME, Failure, PAGE};
use wasmparser::{Parser, Payload};
use wasmtime::{
    Caller, Linker, Memory, Module, Store, StoreLimits, StoreLimitsBuilder, Trap, TypedFunc,
};

// Checkpoints only contain linear memory. Reject hidden mutable state and
// initialization code that could replay a host effect on instantiation.
pub(super) fn check_layout(bytes: &[u8]) -> Result<(), Failure> {
    if bytes.len() > 32768 {
        return Err(Failure::InvalidModule);
    }
    for payload in Parser::new(0).parse_all(bytes) {
        match payload.map_err(|_| Failure::InvalidModule)? {
            Payload::Version { .. }
            | Payload::TypeSection(_)
            | Payload::ImportSection(_)
            | Payload::FunctionSection(_)
            | Payload::MemorySection(_)
            | Payload::ExportSection(_)
            | Payload::CodeSectionStart { .. }
            | Payload::CodeSectionEntry(_)
            | Payload::DataSection(_)
            | Payload::CustomSection(_)
            | Payload::End(_) => {}
            _ => return Err(Failure::InvalidModule),
        }
    }
    Ok(())
}

pub(super) enum Step {
    Wait(f32),
    Done(i32),
}

struct State {
    limits: StoreLimits,
    pending: Option<f32>,
}

pub(super) struct Guest {
    store: Store<State>,
    memory: Memory,
    run: TypedFunc<i32, i32>,
}

fn span(bytes: &[u8], start: i32, size: i32) -> Option<&[u8]> {
    let start = usize::try_from(start).ok()?;
    bytes.get(start..start.checked_add(usize::try_from(size).ok()?)?)
}

fn wait_seconds(bytes: &[u8], args: [i32; 11]) -> Option<f32> {
    let [
        1,
        1,
        0,
        class,
        class_len,
        method,
        method_len,
        base,
        1,
        3,
        -1,
    ] = args
    else {
        return None;
    };
    if !span(bytes, class, class_len)?.eq_ignore_ascii_case(b"Utility")
        || !span(bytes, method, method_len)?.eq_ignore_ascii_case(b"Wait")
    {
        return None;
    }
    let record = span(bytes, base, 16)?;
    if record[..4] != 1_i32.to_le_bytes() {
        return None;
    }
    let seconds = f32::from_le_bytes(record[4..8].try_into().ok()?);
    (seconds.is_finite() && seconds >= 0.0).then_some(seconds)
}

impl Guest {
    pub fn new(module: &Module, fuel: u64) -> Result<Self, Failure> {
        let limits = StoreLimitsBuilder::new()
            .memory_size(PAGE)
            .memories(1)
            .tables(0)
            .instances(1)
            .build();
        let mut store = Store::new(
            module.engine(),
            State {
                limits,
                pending: None,
            },
        );
        store.limiter(|state| &mut state.limits);

        // Wasmtime can charge for initializing memory on each instantiation.
        // Layout validation excludes start functions. Bound setup separately so
        // rebuilding a store cannot spend the saved execution budget.
        store.set_fuel(PAGE as u64).map_err(|_| Failure::Internal)?;

        let mut linker = Linker::new(module.engine());
        linker
            .func_wrap(
                "env",
                "host_suspend_call",
                |mut caller: Caller<'_, State>,
                 static_call: i32,
                 receiver: i32,
                 object: i32,
                 class: i32,
                 class_len: i32,
                 method: i32,
                 method_len: i32,
                 base: i32,
                 count: i32,
                 result: i32,
                 dst: i32|
                 -> wasmtime::Result<()> {
                    let Some(memory) = caller
                        .get_export("memory")
                        .and_then(|item| item.into_memory())
                    else {
                        wasmtime::bail!("missing guest memory");
                    };
                    let args = [
                        static_call,
                        receiver,
                        object,
                        class,
                        class_len,
                        method,
                        method_len,
                        base,
                        count,
                        result,
                        dst,
                    ];
                    let Some(seconds) = wait_seconds(memory.data(&caller), args) else {
                        wasmtime::bail!("unsupported wait request");
                    };
                    if caller.data().pending.is_some() {
                        wasmtime::bail!("duplicate wait request");
                    }
                    caller.data_mut().pending = Some(seconds);
                    Ok(())
                },
            )
            .map_err(|_| Failure::Internal)?;
        let instance = linker
            .instantiate(&mut store, module)
            .map_err(|_| Failure::InvalidModule)?;

        let memory = instance
            .get_memory(&mut store, "memory")
            .ok_or(Failure::InvalidModule)?;
        if memory.data_size(&store) != PAGE {
            return Err(Failure::InvalidModule);
        }
        let run = instance
            .get_typed_func::<i32, i32>(&mut store, "run")
            .map_err(|_| Failure::InvalidModule)?;

        store.set_fuel(fuel).map_err(|_| Failure::Internal)?;

        Ok(Self { store, memory, run })
    }

    pub fn bytes_mut(&mut self) -> &mut [u8] {
        self.memory.data_mut(&mut self.store)
    }

    pub fn bytes(&self) -> &[u8] {
        self.memory.data(&self.store)
    }

    pub fn fuel(&self) -> Result<u64, Failure> {
        self.store.get_fuel().map_err(|_| Failure::Internal)
    }

    pub fn run(&mut self) -> Result<Step, Failure> {
        let status = self
            .run
            .call(&mut self.store, FRAME as i32)
            .map_err(|err| match err.downcast_ref::<Trap>() {
                Some(Trap::OutOfFuel) => Failure::Budget,
                _ => Failure::Trap,
            })?;
        match (status, self.store.data_mut().pending.take()) {
            (1, Some(seconds)) => Ok(Step::Wait(seconds)),
            (0, None) => {
                let word = self.bytes()[FRAME + 4..FRAME + 8].try_into().unwrap();
                Ok(Step::Done(i32::from_le_bytes(word)))
            }
            _ => Err(Failure::InvalidRequest),
        }
    }
}
