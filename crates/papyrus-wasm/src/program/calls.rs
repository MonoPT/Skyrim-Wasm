use super::{Function, Host, Imports, Op, Operand, SlotType, Step, host_tag, load};
use wasm_encoder::MemArg;

pub(super) fn word(offset: u32) -> MemArg {
    MemArg {
        offset: u64::from(offset),
        align: 2,
        memory_index: 0,
    }
}

fn span(f: &mut Function, name: Operand) {
    let Operand::Text(handle) = name else {
        unreachable!("validated call name");
    };
    f.instruction(&Op::I32Const((handle >> 16) as i32));
    f.instruction(&Op::I32Const((handle & 0xffff) as i32));
}

// The host decodes 16-byte records at guest address zero. Strings use
// separate offset and length words. All other values use raw bits.
fn argument(f: &mut Function, imports: &mut Imports, index: u32, value: Operand, kind: SlotType) {
    let slot = index * 16;
    f.instruction(&Op::I32Const(0));
    f.instruction(&Op::I32Const(host_tag(kind)));
    f.instruction(&Op::I32Store(word(slot)));

    f.instruction(&Op::I32Const(0));
    load(f, imports, value);
    if kind == SlotType::Float {
        f.instruction(&Op::I32ReinterpretF32);
    } else if kind == SlotType::String {
        f.instruction(&Op::I32Const(16));
        f.instruction(&Op::I32ShrU);
    }
    f.instruction(&Op::I32Store(word(slot + 4)));

    f.instruction(&Op::I32Const(0));
    if kind == SlotType::String {
        load(f, imports, value);
        f.instruction(&Op::I32Const(0xffff));
        f.instruction(&Op::I32And);
    } else {
        f.instruction(&Op::I32Const(0));
    }
    f.instruction(&Op::I32Store(word(slot + 8)));
}

pub(super) fn emit_call(
    f: &mut Function,
    imports: &mut Imports,
    step: &Step,
    kind: impl Fn(&Operand) -> SlotType,
    resume_at: Option<u32>,
) {
    let (class, receiver, name, dst, args) = match (step.opcode, step.args.as_slice()) {
        (23 | 28, [name, receiver, dst, args @ ..]) => (None, Some(*receiver), name, dst, args),
        (24, [name, dst, args @ ..]) => (None, None, name, dst, args),
        (25, [class, name, dst, args @ ..]) => (Some(class), None, name, dst, args),
        _ => unreachable!("validated call"),
    };
    for (index, arg) in args.iter().enumerate() {
        argument(f, imports, index as u32, *arg, kind(arg));
    }

    let result = if *dst == Operand::Discard || kind(dst) == SlotType::None {
        None
    } else {
        Some(kind(dst))
    };
    if resume_at.is_some() {
        f.instruction(&Op::I32Const(i32::from(class.is_some())));
    }
    if class.is_none() || resume_at.is_some() {
        let property = step.opcode == 28;
        let (tag, handle) = match receiver {
            None if class.is_some() => (1, Operand::Int(0)),
            None => (2, Operand::Int(0)),
            Some(Operand::Receiver(0)) => (if property { 4 } else { 0 }, Operand::Int(0)),
            Some(Operand::Receiver(index)) => {
                (if property { 5 } else { 1 }, Operand::Int(index as i32))
            }
            Some(local) => (if property { 6 } else { 3 }, local),
        };
        f.instruction(&Op::I32Const(tag));
        load(f, imports, handle);
    }
    if let Some(class) = class {
        span(f, *class);
    } else if resume_at.is_some() {
        f.instruction(&Op::I32Const(0));
        f.instruction(&Op::I32Const(0));
    }
    let host = if resume_at.is_some() {
        Host::Suspend
    } else if class.is_some() {
        Host::NativeStatic
    } else {
        Host::NativeMethod
    };
    span(f, *name);
    f.instruction(&Op::I32Const(0));
    f.instruction(&Op::I32Const(args.len() as i32));
    f.instruction(&Op::I32Const(result.map_or(3, host_tag)));
    if let Some(next) = resume_at {
        // Wasm local zero is the frame pointer. The host sees Papyrus indices.
        let destination = match (dst, result) {
            (Operand::Local(index), Some(_)) => *index as i32 - 1,
            _ => -1,
        };
        f.instruction(&Op::I32Const(destination));
        f.instruction(&Op::Call(imports.require(host)));
        f.instruction(&Op::LocalGet(0));
        f.instruction(&Op::I32Const(next as i32));
        f.instruction(&Op::I32Store(word(0)));
        f.instruction(&Op::LocalGet(0));
        f.instruction(&Op::I32Const(destination));
        f.instruction(&Op::I32Store(word(8)));
        return;
    }
    f.instruction(&Op::Call(imports.require(host)));
    if let (Operand::Local(index), Some(ret_kind)) = (dst, result) {
        if ret_kind == SlotType::Float {
            f.instruction(&Op::F32ReinterpretI32);
        }
        f.instruction(&Op::LocalSet(*index));
    } else {
        f.instruction(&Op::Drop);
    }
}
