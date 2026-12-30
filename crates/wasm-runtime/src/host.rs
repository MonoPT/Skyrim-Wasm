//! Host-callback Wasmtime execution replacing the legacy C++ Wasmtime C-API wrapper.
//!
//! Each `PreparedHost` compiles a module once against a shared fuel-enabled `Engine`
//! and is `Send + Sync`. Every call creates an isolated `Store` with bounded linear
//! memory (4 MiB), table elements (1024), and execution fuel (5,000,000).
//!
//! Guest linear memory conventions:
//! - Offset 0..: 16-byte native/suspend call argument records
//! - Offset 1024: u32 bump-allocator cursor for guest strings (heap starts at 32768)
//! - Offset `state_ptr` (1028): resumable frame (`pc`, `return_bits`, `resume_dst`, locals...)
//! - Packed string handles: `(offset << 16) | len`, with `0` representing `""`

mod callbacks;

pub use callbacks::{RawHostCallbacks, RawNativeArg, ScalarKind};

use std::sync::OnceLock;
use std::time::Instant;
use wasmtime::{
    Config, Engine, Func, Instance, InstanceAllocationStrategy, InstancePre, Linker, Memory,
    Module, PoolingAllocationConfig, Store, StoreLimits, StoreLimitsBuilder, Val,
};

pub(crate) const FUEL_BUDGET: u64 = 5_000_000;
const MEMORY_LIMIT_BYTES: usize = 4 * 1024 * 1024;
const TABLE_ELEMENT_LIMIT: usize = 1024;
pub(crate) const STRING_HEAP_CURSOR: usize = 1024;
pub(crate) const STRING_HEAP_BASE: usize = 32768;

/// Scalar value passed into the Rust host runtime across the C FFI boundary.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct HostScalar {
    pub kind: ScalarKind,
    pub raw_bits: u32,
    pub str_value: Vec<u8>,
}

/// Output of `PreparedHost::invoke_scalar_timed`.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ScalarTimedOutput {
    pub value: HostScalar,
    pub store_ns: u64,
    pub exec_ns: u64,
}

pub(crate) struct HostState {
    limits: StoreLimits,
    callbacks: RawHostCallbacks,
}

impl HostState {
    fn new(callbacks: RawHostCallbacks) -> Self {
        let limits = StoreLimitsBuilder::new()
            .memory_size(MEMORY_LIMIT_BYTES)
            .table_elements(TABLE_ELEMENT_LIMIT)
            .instances(1)
            .tables(1)
            .memories(1)
            .build();
        Self { limits, callbacks }
    }

    pub(crate) fn callbacks(&self) -> &RawHostCallbacks {
        &self.callbacks
    }
}

const POOL_MAX_CONCURRENT_INSTANCES: u32 = 64;

fn shared_engine() -> Result<&'static Engine, String> {
    static ENGINE: OnceLock<Result<Engine, String>> = OnceLock::new();
    match ENGINE.get_or_init(|| {
        let mut pooled_config = Config::new();
        pooled_config.consume_fuel(true);
        pooled_config.memory_init_cow(false);
        pooled_config.memory_reservation(MEMORY_LIMIT_BYTES as u64);
        pooled_config.memory_guard_size(64 * 1024);

        let mut pooling = PoolingAllocationConfig::new();
        pooling
            .total_core_instances(POOL_MAX_CONCURRENT_INSTANCES)
            .total_memories(POOL_MAX_CONCURRENT_INSTANCES)
            .total_tables(POOL_MAX_CONCURRENT_INSTANCES)
            .max_memories_per_module(1)
            .max_tables_per_module(1)
            .max_memory_size(MEMORY_LIMIT_BYTES)
            .linear_memory_keep_resident(64 * 1024)
            .table_elements(TABLE_ELEMENT_LIMIT);
        pooled_config.allocation_strategy(InstanceAllocationStrategy::Pooling(pooling));

        if let Ok(engine) = Engine::new(&pooled_config) {
            return Ok(engine);
        }

        // Fall back to on-demand allocation if virtual-address reservation is constrained.
        let mut fallback = Config::new();
        fallback.consume_fuel(true);
        Engine::new(&fallback).map_err(|err| err.to_string())
    }) {
        Ok(engine) => Ok(engine),
        Err(message) => Err(message.clone()),
    }
}

fn shared_linker(engine: &'static Engine) -> Result<&'static Linker<HostState>, String> {
    static LINKER: OnceLock<Result<Linker<HostState>, String>> = OnceLock::new();
    match LINKER.get_or_init(|| {
        let mut linker = Linker::new(engine);
        callbacks::define_all_host_callbacks(&mut linker)?;
        Ok(linker)
    }) {
        Ok(linker) => Ok(linker),
        Err(message) => Err(message.clone()),
    }
}

pub(crate) fn unpack_packed_string(mem: &[u8], handle: i32) -> Result<&[u8], &'static str> {
    let bits = handle as u32;
    let ptr = ((bits >> 16) & 0xFFFF) as usize;
    let len = (bits & 0xFFFF) as usize;
    if len == 0 {
        return Ok(&[]);
    }
    let end = ptr
        .checked_add(len)
        .ok_or("invalid string handle overflow")?;
    mem.get(ptr..end).ok_or("invalid string handle bounds")
}

pub(crate) fn alloc_guest_string_in_slice(
    mem: &mut [u8],
    text: &[u8],
) -> Result<i32, &'static str> {
    if text.is_empty() {
        return Ok(0);
    }
    if text.len() > 0xFFFF {
        return Err("guest string too long");
    }
    if STRING_HEAP_CURSOR + 4 > mem.len() {
        return Err("guest memory too small for string heap");
    }

    let cursor_bytes: [u8; 4] = mem[STRING_HEAP_CURSOR..STRING_HEAP_CURSOR + 4]
        .try_into()
        .map_err(|_| "guest memory too small for string heap")?;
    let mut cursor = u32::from_le_bytes(cursor_bytes) as usize;
    if cursor < STRING_HEAP_BASE {
        cursor = STRING_HEAP_BASE;
    }

    let end = cursor
        .checked_add(text.len())
        .ok_or("guest string heap exhausted")?;
    if end > mem.len() || cursor > 0xFFFF {
        return Err("guest string heap exhausted");
    }

    mem[cursor..end].copy_from_slice(text);
    let next_cursor = end as u32;
    mem[STRING_HEAP_CURSOR..STRING_HEAP_CURSOR + 4].copy_from_slice(&next_cursor.to_le_bytes());

    let handle = ((cursor as u32) << 16) | (text.len() as u32);
    Ok(handle as i32)
}

fn new_store(engine: &Engine, callbacks: RawHostCallbacks) -> Result<Store<HostState>, String> {
    let mut store = Store::new(engine, HostState::new(callbacks));
    store.limiter(|state| &mut state.limits);
    store.set_fuel(FUEL_BUDGET).map_err(|err| err.to_string())?;
    Ok(store)
}

/// Persistent single-instance guest exporting `run(i32) -> i32`.
pub struct HostGuest {
    store: Store<HostState>,
    run: Func,
}

impl HostGuest {
    pub fn new(wasm: &[u8]) -> Result<Self, String> {
        let engine = shared_engine()?;
        let module = Module::new(engine, wasm).map_err(|err| format!("{err:#}"))?;
        let mut store = new_store(engine, RawHostCallbacks::default())?;
        let instance = Instance::new(&mut store, &module, &[]).map_err(|err| format!("{err:#}"))?;
        let run = instance
            .get_func(&mut store, "run")
            .ok_or_else(|| "Missing export run".to_owned())?;
        Ok(Self { store, run })
    }

    pub fn invoke(&mut self, input: i32) -> Result<i32, String> {
        self.store
            .set_fuel(FUEL_BUDGET)
            .map_err(|err| format!("{err:#}"))?;
        let ty = self.run.ty(&self.store);
        let mut results: Vec<Val> = ty.results().map(|_| Val::I32(0)).collect();
        self.run
            .call(&mut self.store, &[Val::I32(input)], &mut results)
            .map_err(|err| format!("{err:#}"))?;
        match results.as_slice() {
            [Val::I32(value)] => Ok(*value),
            _ => Err("Expected an i32 result".to_owned()),
        }
    }
}

/// Pre-compiled, pre-linked module that instantiates a fresh isolated store per call.
pub struct PreparedHost {
    engine: &'static Engine,
    instance_pre: InstancePre<HostState>,
    required_callbacks: u64,
}

impl PreparedHost {
    pub fn new(wasm: &[u8]) -> Result<Self, String> {
        let engine = shared_engine()?;
        let module = Module::new(engine, wasm).map_err(|err| err.to_string())?;
        let mut required_callbacks = 0u64;
        for import in module.imports() {
            if import.module() == "env"
                && let Some(bit) = callbacks::required_callback_bit(import.name())
            {
                required_callbacks |= bit;
            }
        }
        let linker = shared_linker(engine)?;
        let instance_pre = linker
            .instantiate_pre(&module)
            .map_err(|err| err.to_string())?;
        Ok(Self {
            engine,
            instance_pre,
            required_callbacks,
        })
    }

    fn instantiate(
        &self,
        store: &mut Store<HostState>,
        callbacks: &RawHostCallbacks,
    ) -> Result<Instance, String> {
        if (callbacks.present_mask() & self.required_callbacks) != self.required_callbacks {
            return Err("Missing required host callback".to_owned());
        }
        self.instance_pre
            .instantiate(store)
            .map_err(|err| err.to_string())
    }

    pub fn invoke(&self, input: i32) -> Result<i32, String> {
        let (value, _, _) = self.invoke_timed(input)?;
        Ok(value)
    }

    pub fn invoke_timed(&self, input: i32) -> Result<(i32, u64, u64), String> {
        let arg = HostScalar {
            kind: ScalarKind::Int,
            raw_bits: input as u32,
            str_value: Vec::new(),
        };
        let out = self.invoke_scalar_timed(&[arg], ScalarKind::Int, None)?;
        Ok((out.value.raw_bits as i32, out.store_ns, out.exec_ns))
    }

    pub fn invoke_with_host(
        &self,
        input: i32,
        callbacks: &RawHostCallbacks,
    ) -> Result<i32, String> {
        let mut store = new_store(self.engine, *callbacks)?;
        let instance = self.instantiate(&mut store, callbacks)?;
        let run = instance
            .get_typed_func::<i32, i32>(&mut store, "run")
            .map_err(|err| format!("{err:#}"))?;
        run.call(&mut store, input)
            .map_err(|err| format!("{err:#}"))
    }

    pub fn invoke_scalar_timed(
        &self,
        args: &[HostScalar],
        expected_return: ScalarKind,
        callbacks: Option<&RawHostCallbacks>,
    ) -> Result<ScalarTimedOutput, String> {
        let t0 = Instant::now();

        let effective = callbacks.copied().unwrap_or_default();
        let mut store = new_store(self.engine, effective)?;
        let instance = self.instantiate(&mut store, &effective)?;
        let run = instance
            .get_func(&mut store, "run")
            .ok_or_else(|| "Missing export run".to_owned())?;

        let needs_memory = expected_return == ScalarKind::String
            || args
                .iter()
                .any(|arg| arg.kind == ScalarKind::String && !arg.str_value.is_empty());
        let memory: Option<Memory> = if needs_memory {
            instance.get_memory(&mut store, "memory")
        } else {
            None
        };

        let mut stack_args = [Val::I32(0); 16];
        let mut heap_args: Vec<Val> = Vec::new();
        let wasm_args: &mut [Val] = if args.len() <= stack_args.len() {
            &mut stack_args[..args.len()]
        } else {
            heap_args.resize(args.len(), Val::I32(0));
            &mut heap_args
        };
        for (slot, arg) in wasm_args.iter_mut().zip(args.iter()) {
            *slot = match arg.kind {
                ScalarKind::Float => Val::F32(arg.raw_bits),
                ScalarKind::String => {
                    let handle = if arg.str_value.is_empty() {
                        0
                    } else {
                        let mem = memory
                            .ok_or_else(|| "Missing guest memory for string argument".to_owned())?;
                        alloc_guest_string_in_slice(mem.data_mut(&mut store), &arg.str_value)
                            .map_err(str::to_owned)?
                    };
                    Val::I32(handle)
                }
                _ => Val::I32(arg.raw_bits as i32),
            };
        }

        let t1 = Instant::now();

        let mut single_result = [Val::I32(0)];
        let results: &mut [Val] = if expected_return == ScalarKind::None {
            &mut []
        } else {
            &mut single_result
        };
        run.call(&mut store, wasm_args, results)
            .map_err(|err| format!("{err:#}"))?;
        let t2 = Instant::now();

        let mut value = HostScalar {
            kind: expected_return,
            raw_bits: 0,
            str_value: Vec::new(),
        };

        match expected_return {
            ScalarKind::None => {}
            ScalarKind::Float => {
                let Val::F32(bits) = single_result[0] else {
                    return Err("Expected an f32 result".to_owned());
                };
                value.raw_bits = bits;
            }
            _ => {
                let Val::I32(raw) = single_result[0] else {
                    return Err("Expected an i32 result".to_owned());
                };
                value.raw_bits = raw as u32;
                if expected_return == ScalarKind::String && raw != 0 {
                    let mem = memory
                        .ok_or_else(|| "Missing guest memory for string return".to_owned())?;
                    let bytes = unpack_packed_string(mem.data(&store), raw)
                        .map_err(|_| "Invalid string handle returned from guest".to_owned())?;
                    value.str_value.extend_from_slice(bytes);
                }
            }
        }

        let store_ns = t1.duration_since(t0).as_nanos() as u64;
        let exec_ns = t2.duration_since(t1).as_nanos() as u64;
        Ok(ScalarTimedOutput {
            value,
            store_ns,
            exec_ns,
        })
    }

    #[allow(clippy::too_many_arguments)]
    pub fn invoke_resumable_step(
        &self,
        snapshot: &mut Vec<u8>,
        state_ptr: u32,
        initial_args: &[HostScalar],
        resume_dst_local: i32,
        resume_value: Option<&HostScalar>,
        expected_return: ScalarKind,
        callbacks: Option<&RawHostCallbacks>,
    ) -> Result<(i32, HostScalar), String> {
        let effective = callbacks.copied().unwrap_or_default();
        let mut store = new_store(self.engine, effective)?;
        let instance = self.instantiate(&mut store, &effective)?;
        let run = instance
            .get_typed_func::<i32, i32>(&mut store, "run")
            .map_err(|err| err.to_string())?;
        let memory = instance
            .get_memory(&mut store, "memory")
            .ok_or_else(|| "Missing guest memory for resumable execution".to_owned())?;

        let write_slot = |mem: &mut [u8], offset: u32, scalar: &HostScalar| -> Result<(), String> {
            let start = offset as usize;
            let end = start
                .checked_add(4)
                .ok_or_else(|| "Resumable state offset out of bounds".to_owned())?;
            if end > mem.len() {
                return Err("Resumable state offset out of bounds".to_owned());
            }
            let bits = if scalar.kind == ScalarKind::String {
                if scalar.str_value.is_empty() {
                    0u32
                } else {
                    alloc_guest_string_in_slice(mem, &scalar.str_value).map_err(str::to_owned)?
                        as u32
                }
            } else {
                scalar.raw_bits
            };
            mem[start..end].copy_from_slice(&bits.to_le_bytes());
            Ok(())
        };

        {
            let mem = memory.data_mut(&mut store);
            if snapshot.is_empty() {
                let header_end = (state_ptr as usize)
                    .checked_add(12)
                    .and_then(|v| v.checked_add(initial_args.len().checked_mul(4)?))
                    .ok_or_else(|| "Resumable initial state out of bounds".to_owned())?;
                if header_end > mem.len() {
                    return Err("Resumable initial state out of bounds".to_owned());
                }
                let start = state_ptr as usize;
                mem[start..start + 4].copy_from_slice(&0u32.to_le_bytes());
                for (index, arg) in initial_args.iter().enumerate() {
                    let offset = state_ptr + 12 + (index as u32) * 4;
                    write_slot(mem, offset, arg)?;
                }
            } else {
                let copy_len = snapshot.len().min(mem.len());
                mem[..copy_len].copy_from_slice(&snapshot[..copy_len]);
                if let (Some(value), Ok(dst)) = (resume_value, u32::try_from(resume_dst_local)) {
                    let offset = state_ptr
                        .checked_add(12)
                        .and_then(|v| v.checked_add(dst.checked_mul(4)?))
                        .ok_or_else(|| "Resumable state offset out of bounds".to_owned())?;
                    write_slot(mem, offset, value)?;
                }
            }
        }

        let status = run
            .call(&mut store, state_ptr as i32)
            .map_err(|err| format!("{err:#}"))?;

        let mem = memory.data(&store);
        snapshot.clear();
        snapshot.extend_from_slice(mem);

        let mut out_return = HostScalar {
            kind: expected_return,
            raw_bits: 0,
            str_value: Vec::new(),
        };

        if status == 0 && expected_return != ScalarKind::None {
            let ret_start = (state_ptr as usize) + 4;
            let ret_end = ret_start + 4;
            if ret_end <= mem.len() {
                let bits = u32::from_le_bytes(mem[ret_start..ret_end].try_into().unwrap());
                out_return.raw_bits = bits;
                if expected_return == ScalarKind::String && bits != 0 {
                    let bytes = unpack_packed_string(mem, bits as i32)
                        .map_err(|_| "Invalid string handle in resumable return".to_owned())?;
                    out_return.str_value.extend_from_slice(bytes);
                }
            }
        }

        Ok((status, out_return))
    }
}
