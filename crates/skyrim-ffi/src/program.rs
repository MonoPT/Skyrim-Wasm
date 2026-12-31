use papyrus_ir::{
    Element, Literals, MAX_INSTRUCTIONS, MAX_SLOTS, Operand, Program, SelfMethod, SlotType, Step,
    TEXT_LIMIT,
};
use std::panic::{AssertUnwindSafe, catch_unwind};

const MAX_CALL_ARGS: usize = 35;
const MAX_TOTAL_ARGS: usize = MAX_INSTRUCTIONS * MAX_CALL_ARGS;
const MAX_OUTPUT_BYTES: usize = 1024 * 1024;

#[repr(C)]
pub struct RawOperand {
    kind: u32,
    value: i32,
}

#[repr(C)]
pub struct RawStep {
    opcode: u32,
    arg_offset: u32,
    arg_count: u32,
}

#[repr(C)]
pub struct RawProgramV8 {
    slot_types: *const u8,
    steps: *const RawStep,
    args: *const RawOperand,
    text: *const u8,
    sync_flags: *const u8,
    slot_count: u32,
    parameter_count: u32,
    step_count: u32,
    arg_count: u32,
    text_len: u32,
    result_type: u8,
    mode: u8,
    reserved: u16,
}

/// Rust-owned compiled Wasm buffer returned by `skyrim_compile_program_v8`.
/// Release exactly once via `skyrim_compile_buffer_free_v8`.
#[repr(C)]
pub struct CompileBuffer {
    ptr: *mut u8,
    len: usize,
    cap: usize,
}

impl CompileBuffer {
    fn from_vec(mut bytes: Vec<u8>) -> Self {
        let ptr = bytes.as_mut_ptr();
        let len = bytes.len();
        let cap = bytes.capacity();
        std::mem::forget(bytes);
        Self { ptr, len, cap }
    }
}

const _: () = assert!(size_of::<RawOperand>() == 8);
const _: () = assert!(size_of::<RawStep>() == 12);
const _: () = assert!(size_of::<RawProgramV8>() == 64);
const _: () = assert!(size_of::<CompileBuffer>() == 24);

fn slot_type(kind: u8) -> Option<SlotType> {
    match kind {
        0 => Some(SlotType::None),
        1 => Some(SlotType::Object),
        2 => Some(SlotType::String),
        3 => Some(SlotType::Int),
        4 => Some(SlotType::Float),
        5 => Some(SlotType::Bool),
        11 => Some(SlotType::Array(Element::Object)),
        12 => Some(SlotType::Array(Element::String)),
        13 => Some(SlotType::Array(Element::Int)),
        14 => Some(SlotType::Array(Element::Float)),
        15 => Some(SlotType::Array(Element::Bool)),
        _ => None,
    }
}

fn decode(
    slot_types: &[u8],
    parameter_count: u32,
    result_type: u8,
    raw_steps: &[RawStep],
    raw_args: &[RawOperand],
    text_bytes: &[u8],
) -> Option<Program> {
    let mut literals = Literals::default();
    let mut slots = Vec::with_capacity(slot_types.len());
    for &kind in slot_types {
        slots.push(slot_type(kind)?);
    }

    let mut steps = Vec::with_capacity(raw_steps.len());
    for raw in raw_steps {
        let opcode = u8::try_from(raw.opcode).ok()?;
        let start = raw.arg_offset as usize;
        let count = raw.arg_count as usize;
        if count > MAX_CALL_ARGS {
            return None;
        }
        let end = start.checked_add(count)?;
        let slice = raw_args.get(start..end)?;
        let mut args = Vec::with_capacity(count);
        for arg in slice {
            args.push(match (arg.kind, arg.value) {
                (0, 0) => Operand::Discard,
                (19, 0) => Operand::Null,
                (18, value) => Operand::Receiver(u32::try_from(value).ok()?),
                (kind @ 21..=25, value) => {
                    let SlotType::Array(element) = slot_type(kind as u8 - 10)? else {
                        return None;
                    };
                    Operand::MemberArray(u32::try_from(value).ok()?, element)
                }
                (kind @ 31..=35, value) => {
                    let element = match kind - 30 {
                        1 => Element::Object,
                        2 => Element::String,
                        3 => Element::Int,
                        4 => Element::Float,
                        5 => Element::Bool,
                        _ => return None,
                    };
                    Operand::Member(u32::try_from(value).ok()?, element)
                }
                (2, offset) => {
                    let start = usize::try_from(offset).ok()?;
                    if start != 0 && *text_bytes.get(start - 1)? != 0 {
                        return None;
                    }
                    let tail = text_bytes.get(start..)?;
                    let length = tail.iter().position(|&byte| byte == 0)?;
                    literals.append(&tail[..length])?
                }
                (3, value) => Operand::Int(value),
                (4, bits) => Operand::FloatBits(bits as u32),
                (5, value @ 0..=1) => Operand::Bool(value != 0),
                (6, index) => Operand::Local(u32::try_from(index).ok()?),
                // Numeric host metadata from rust_bridge.h.
                (16, method) => Operand::Method(match method {
                    1 => SelfMethod::QuestStage,
                    2 => SelfMethod::StageDone,
                    3 => SelfMethod::QuestCompleted,
                    4 => SelfMethod::GlobalValue,
                    5 => SelfMethod::PositionZ,
                    _ => return None,
                }),
                (17, hash) => Operand::PropertyHash(hash as u32),
                _ => return None,
            });
        }

        steps.push(Step { opcode, args });
    }

    Program::with_literals(
        slots,
        parameter_count as usize,
        slot_type(result_type)?,
        steps,
        literals,
    )
}

unsafe fn slice_from_raw<'a, T>(ptr: *const T, len: usize) -> Option<&'a [T]> {
    if len == 0 {
        return Some(&[]);
    }
    if ptr.is_null() {
        return None;
    }
    // SAFETY: caller guarantees `ptr` is aligned and readable for `len` elements during this call.
    Some(unsafe { std::slice::from_raw_parts(ptr, len) })
}

/// # Safety
/// `input` and `out_wasm` must be valid, aligned, non-overlapping pointers for this call.
/// Non-empty slices referenced by `input` must remain readable until the call returns.
/// On return `0`, `*out_wasm` owns a Rust allocation that must be freed via
/// `skyrim_compile_buffer_free_v8`. On negative return, `*out_wasm` is untouched.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_compile_program_v8(
    version: u32,
    input: *const RawProgramV8,
    out_wasm: *mut CompileBuffer,
) -> i32 {
    if version != 8 || input.is_null() || out_wasm.is_null() {
        return -2;
    }

    // SAFETY: caller provides a valid initialized `RawProgramV8` for this call.
    let raw = unsafe { &*input };
    if raw.reserved != 0 || raw.mode > 1 || (raw.mode == 0 && !raw.sync_flags.is_null()) {
        return -2;
    }

    let slot_count = raw.slot_count as usize;
    let step_count = raw.step_count as usize;
    let arg_count = raw.arg_count as usize;
    let text_len = raw.text_len as usize;

    // Validate null pointers before safety-limit rejections so ABI errors return -2.
    if (slot_count > 0 && raw.slot_types.is_null())
        || (step_count > 0 && raw.steps.is_null())
        || (arg_count > 0 && raw.args.is_null())
        || (text_len > 0 && raw.text.is_null())
    {
        return -2;
    }

    if slot_count > MAX_SLOTS
        || step_count > MAX_INSTRUCTIONS
        || arg_count > MAX_TOTAL_ARGS
        || text_len > TEXT_LIMIT
    {
        return -1;
    }

    // SAFETY: counts are bounded above and non-empty pointers were verified non-null.
    let Some(slot_types) = (unsafe { slice_from_raw(raw.slot_types, slot_count) }) else {
        return -2;
    };
    let Some(raw_steps) = (unsafe { slice_from_raw(raw.steps, step_count) }) else {
        return -2;
    };
    let Some(raw_args) = (unsafe { slice_from_raw(raw.args, arg_count) }) else {
        return -2;
    };
    let Some(text_bytes) = (unsafe { slice_from_raw(raw.text, text_len) }) else {
        return -2;
    };
    let sync_flags = if raw.mode == 1 && !raw.sync_flags.is_null() {
        let Some(flags) = (unsafe { slice_from_raw(raw.sync_flags, step_count) }) else {
            return -2;
        };
        Some(flags)
    } else {
        None
    };

    let compiled = catch_unwind(AssertUnwindSafe(|| {
        let program = decode(
            slot_types,
            raw.parameter_count,
            raw.result_type,
            raw_steps,
            raw_args,
            text_bytes,
        )?;
        if raw.mode == 0 {
            return Some(papyrus_wasm::compile_program(&program));
        }
        if let Some(flags) = sync_flags {
            for (ip, &flag) in flags.iter().enumerate() {
                if flag == 0 {
                    continue;
                }
                let step = program.steps().get(ip)?;
                if flag != 1
                    || !matches!(step.opcode, 23..=25)
                    || !matches!(step.args.first(), Some(Operand::Text(_)))
                {
                    return None;
                }
            }
            return Some(papyrus_wasm::compile_resumable_with(&program, |ip, _| {
                flags[ip] == 1
            }));
        }
        Some(papyrus_wasm::compile_resumable(&program))
    }));

    let module = match compiled {
        Ok(Some(bytes)) => bytes,
        Ok(None) => return -1,
        Err(_) => return -3,
    };

    if module.len() > MAX_OUTPUT_BYTES {
        return -1;
    }

    // SAFETY: caller grants exclusive write access to `out_wasm`.
    unsafe {
        *out_wasm = CompileBuffer::from_vec(module);
    }
    0
}

/// # Safety
/// `buffer` must be zero-initialized or returned by `skyrim_compile_program_v8`
/// and freed at most once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_compile_buffer_free_v8(buffer: CompileBuffer) {
    if !buffer.ptr.is_null() && buffer.cap > 0 {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: pointer, len and cap originated from `CompileBuffer::from_vec`.
            let _ = unsafe { Vec::from_raw_parts(buffer.ptr, buffer.len, buffer.cap) };
        }));
    }
}
