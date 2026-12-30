use papyrus_ir::{
    Element, Literals, MAX_INSTRUCTIONS, MAX_SLOTS, Operand, Program, SelfMethod, SlotType, Step,
    TEXT_LIMIT,
};

#[repr(C)]
struct RawOperand {
    kind: u32,
    value: i32,
}

#[repr(C)]
struct RawStep<const N: usize> {
    opcode: u32,
    count: u32,
    args: [RawOperand; N],
}

#[repr(C)]
pub struct RawProgram<const N: usize = 3> {
    slot_count: u32,
    step_count: u32,
    types: [u8; MAX_SLOTS],
    steps: [RawStep<N>; MAX_INSTRUCTIONS],
}

#[repr(C)]
pub struct Output {
    bytes: [u8; 32768],
}

const _: () = assert!(size_of::<RawStep<3>>() == 32);
const _: () = assert!(size_of::<RawProgram>() == 8456);

const CALL_WIDTH: usize = 35;
const _: () = assert!(size_of::<RawStep<CALL_WIDTH>>() == 288);
const _: () = assert!(size_of::<RawProgram<CALL_WIDTH>>() == 73992);
const _: () = assert!(size_of::<RawStep<4>>() == 40);
const _: () = assert!(size_of::<RawProgram<4>>() == 10504);

#[repr(C)]
pub struct RawText {
    length: u32,
    bytes: [u8; TEXT_LIMIT],
}
const _: () = assert!(size_of::<RawText>() == 16388);

fn slot_type(kind: u8, strings: bool, arrays: bool) -> Option<SlotType> {
    match kind {
        2 if strings => Some(SlotType::String),
        3 => Some(SlotType::Int),
        4 => Some(SlotType::Float),
        5 => Some(SlotType::Bool),
        12 if arrays => Some(SlotType::Array(Element::String)),
        13 if arrays => Some(SlotType::Array(Element::Int)),
        14 if arrays => Some(SlotType::Array(Element::Float)),
        15 if arrays => Some(SlotType::Array(Element::Bool)),
        _ => None,
    }
}

fn decode<const N: usize>(
    input: &RawProgram<N>,
    signature: Option<(u32, u8)>,
    text: Option<&RawText>,
) -> Option<Program> {
    let mut literals = Literals::default();
    let bytes = match text {
        Some(pool) => pool.bytes.get(..pool.length as usize)?,
        None => &[],
    };
    let mut slots = Vec::new();
    for &kind in input.types.get(..input.slot_count as usize)? {
        if signature.is_none() && kind == 4 {
            return None;
        }

        slots.push(slot_type(kind, text.is_some(), N >= 4)?);
    }

    let mut steps = Vec::new();
    for raw in input.steps.get(..input.step_count as usize)? {
        let opcode = u8::try_from(raw.opcode).ok()?;
        if matches!(opcode, 24 | 25) && N != CALL_WIDTH {
            return None;
        }
        let mut args = Vec::new();
        for arg in raw.args.get(..raw.count as usize)? {
            args.push(match (arg.kind, arg.value) {
                (0, 0) if N == CALL_WIDTH => Operand::Discard,
                (2, offset) => {
                    let start = usize::try_from(offset).ok()?;
                    if start != 0 && *bytes.get(start - 1)? != 0 {
                        return None;
                    }
                    let tail = bytes.get(start..)?;
                    let length = tail.iter().position(|&byte| byte == 0)?;
                    literals.append(&tail[..length])?
                }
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
        Some((count, result)) => Program::with_literals(
            slots,
            count as usize,
            slot_type(result, text.is_some(), N >= 4)?,
            steps,
            literals,
        ),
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
    unsafe { compile_into(input, output, None, None, false) }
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
    unsafe {
        compile_into(
            input,
            output,
            Some((parameter_count, result_type)),
            None,
            false,
        )
    }
}

/// # Safety
/// V3 buffer rules also apply to the additional read-only literal buffer.
/// All offsets are relative to its byte array. No pointer survives the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_compile_program_v4(
    version: u32,
    input: *const RawProgram,
    output: *mut Output,
    parameter_count: u32,
    result_type: u8,
    text: *const RawText,
) -> i32 {
    if version != 4 || text.is_null() {
        return -2;
    }
    // SAFETY: the caller provides initialized, disjoint buffers for this call.
    unsafe {
        compile_into(
            input,
            output,
            Some((parameter_count, result_type)),
            Some(&*text),
            false,
        )
    }
}

/// # Safety
/// V4 ownership rules apply. Input must use the four-operand V5 layout.
/// All offsets are relative to its byte array. No pointer survives the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_compile_program_v5(
    version: u32,
    input: *const RawProgram<4>,
    output: *mut Output,
    parameter_count: u32,
    result_type: u8,
    text: *const RawText,
) -> i32 {
    if version != 5 || text.is_null() {
        return -2;
    }
    // SAFETY: the caller provides initialized, disjoint buffers for this call.
    unsafe {
        compile_into(
            input,
            output,
            Some((parameter_count, result_type)),
            Some(&*text),
            false,
        )
    }
}

/// # Safety
/// Caller provides a V6 program and disjoint V4 text and V2 output
/// buffers, aligned and initialized for this call. No pointer is retained.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_compile_program_v6(
    version: u32,
    input: *const RawProgram<CALL_WIDTH>,
    output: *mut Output,
    parameter_count: u32,
    result_type: u8,
    text: *const RawText,
    mode: u8,
) -> i32 {
    if version != 6 || text.is_null() || mode > 1 {
        return -2;
    }
    // SAFETY: the caller provides the buffers described above.
    unsafe {
        compile_into(
            input,
            output,
            Some((parameter_count, result_type)),
            Some(&*text),
            mode == 1,
        )
    }
}

unsafe fn compile_into<const N: usize>(
    input: *const RawProgram<N>,
    output: *mut Output,
    signature: Option<(u32, u8)>,
    text: Option<&RawText>,
    resumable: bool,
) -> i32 {
    if input.is_null() || output.is_null() {
        return -2;
    }

    // SAFETY: the C++ owner supplies a fully initialized input for this call.
    let input = unsafe { &*input };
    let compiled = std::panic::catch_unwind(|| {
        decode(input, signature, text).map(|program| {
            if resumable {
                papyrus_wasm::compile_resumable(&program)
            } else {
                papyrus_wasm::compile_program(&program)
            }
        })
    });

    let module = match compiled {
        Ok(Some(bytes)) => bytes,
        Ok(None) => return -1,
        Err(_) => return -3,
    };

    // SAFETY: the caller holds exclusive access and the slice bounds the copy.
    let output = unsafe { &mut *output };
    let Some(destination) = output.bytes.get_mut(..module.len()) else {
        return if N == CALL_WIDTH { -1 } else { -3 };
    };

    destination.copy_from_slice(&module);
    module.len() as i32
}
