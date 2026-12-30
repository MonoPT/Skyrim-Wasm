use papyrus_ir::{MAX_INSTRUCTIONS, MAX_SLOTS, Operand, Program, SelfMethod, SlotType, Step};

#[repr(C)]
struct RawOperand {
    kind: u32,
    value: i32,
}

#[repr(C)]
struct RawStep {
    opcode: u32,
    count: u32,
    args: [RawOperand; 3],
}

#[repr(C)]
pub struct RawProgram {
    slot_count: u32,
    step_count: u32,
    types: [u8; MAX_SLOTS],
    steps: [RawStep; MAX_INSTRUCTIONS],
}

#[repr(C)]
pub struct Output {
    bytes: [u8; 32768],
}

const _: () = assert!(size_of::<RawStep>() == 32);
const _: () = assert!(size_of::<RawProgram>() == 8456);

fn slot_type(kind: u8) -> Option<SlotType> {
    match kind {
        3 => Some(SlotType::Int),
        4 => Some(SlotType::Float),
        5 => Some(SlotType::Bool),
        _ => None,
    }
}

fn decode(input: &RawProgram, signature: Option<(u32, u8)>) -> Option<Program> {
    let mut slots = Vec::new();
    for &kind in input.types.get(..input.slot_count as usize)? {
        if signature.is_none() && kind == 4 {
            return None;
        }

        slots.push(slot_type(kind)?);
    }

    let mut steps = Vec::new();
    for raw in input.steps.get(..input.step_count as usize)? {
        let opcode = u8::try_from(raw.opcode).ok()?;
        let mut args = Vec::new();
        for arg in raw.args.get(..raw.count as usize)? {
            args.push(match (arg.kind, arg.value) {
                (3, value) => Operand::Int(value),
                (4, bits) if signature.is_some() => Operand::FloatBits(bits as u32),
                (5, value @ 0..=1) => Operand::Bool(value != 0),
                (6, index) => Operand::Local(u32::try_from(index).ok()?),
                // Numeric host metadata from rust_bridge.h. V2 has no host calls.
                (16, method) if signature.is_some() => Operand::Method(match method {
                    1 => SelfMethod::QuestStage,
                    2 => SelfMethod::StageDone,
                    3 => SelfMethod::QuestCompleted,
                    4 => SelfMethod::GlobalValue,
                    5 => SelfMethod::PositionZ,
                    _ => return None,
                }),
                (17, hash) if signature.is_some() => Operand::PropertyHash(hash as u32),
                _ => return None,
            });
        }

        steps.push(Step { opcode, args });
    }

    match signature {
        Some((count, result)) => Program::typed(slots, count as usize, slot_type(result)?, steps),
        None => Program::new(slots, steps),
    }
}

/// # Safety
/// Non-null pointers must reference aligned, initialized, disjoint V2 buffers
/// for the call. The caller retains ownership and grants exclusive output access.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_compile_program_v2(
    version: u32,
    input: *const RawProgram,
    output: *mut Output,
) -> i32 {
    if version != 2 {
        return -2;
    }

    // SAFETY: the caller provides the buffers described above.
    unsafe { compile_into(input, output, None) }
}

/// # Safety
/// Same ownership and layout as V2. Slot types start with the parameters.
/// Float operands carry raw IEEE 754 bits in the signed value field.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_compile_program_v3(
    version: u32,
    input: *const RawProgram,
    output: *mut Output,
    parameter_count: u32,
    result_type: u8,
) -> i32 {
    if version != 3 {
        return -2;
    }

    // SAFETY: the caller provides the buffers described above.
    unsafe { compile_into(input, output, Some((parameter_count, result_type))) }
}

unsafe fn compile_into(
    input: *const RawProgram,
    output: *mut Output,
    signature: Option<(u32, u8)>,
) -> i32 {
    if input.is_null() || output.is_null() {
        return -2;
    }

    // SAFETY: the C++ owner supplies a fully initialized input for this call.
    let input = unsafe { &*input };
    let compiled = std::panic::catch_unwind(|| {
        decode(input, signature).map(|program| papyrus_wasm::compile_program(&program))
    });

    let module = match compiled {
        Ok(Some(bytes)) => bytes,
        Ok(None) => return -1,
        Err(_) => return -3,
    };

    // SAFETY: the caller holds exclusive access and the slice bounds the copy.
    let output = unsafe { &mut *output };
    let Some(destination) = output.bytes.get_mut(..module.len()) else {
        return -3;
    };

    destination.copy_from_slice(&module);
    module.len() as i32
}
