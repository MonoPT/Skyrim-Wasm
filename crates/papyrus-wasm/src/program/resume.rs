use super::calls::{emit_call, word};
use super::{
    BlockType, Function, Imports, Op, Operand, Program, SlotType, Step, ValType, emit, load,
    wasm_type,
};

// Leave space for the frame at 1028, including all 256 saved slots.
const DATA_BASE: u32 = 2560;
const TEXT_SHIFT: u32 = (DATA_BASE - papyrus_ir::TEXT_BASE) << 16;

fn relocate(value: &Operand) -> Operand {
    match value {
        Operand::Local(index) => Operand::Local(index + 1),
        Operand::Text(handle) => Operand::Text(handle + TEXT_SHIFT),
        _ => *value,
    }
}

fn slots(program: &Program) -> impl Iterator<Item = SlotType> + '_ {
    program.parameters().iter().chain(program.locals()).copied()
}

/// Emit run(frame) -> status. Static and parent calls suspend. The host
/// restores guest memory and fills the destination before the next step.
pub fn compile_resumable(program: &Program) -> Vec<u8> {
    let mut imports = Imports::default();
    let pc = program.slot_count() + 1;
    let locals = slots(program).map(wasm_type).chain([ValType::I32]);
    let mut f = Function::new_with_locals_types(locals);
    let count = program.steps().len() as u32;
    f.instruction(&Op::LocalGet(0));
    f.instruction(&Op::I32Load(word(0)));
    f.instruction(&Op::LocalSet(pc));
    for (i, kind) in slots(program).enumerate() {
        let address = word(12 + i as u32 * 4);
        f.instruction(&Op::LocalGet(0));
        if kind == SlotType::Float {
            f.instruction(&Op::F32Load(address));
        } else {
            f.instruction(&Op::I32Load(address));
        }
        f.instruction(&Op::LocalSet(i as u32 + 1));
    }

    // One shared save path outside the dispatch loop bounds code size.
    f.instruction(&Op::Block(BlockType::Empty));
    f.instruction(&Op::Loop(BlockType::Empty));
    f.instruction(&Op::LocalGet(pc));
    f.instruction(&Op::I32Const(count as i32));
    f.instruction(&Op::I32GeU);
    f.instruction(&Op::If(BlockType::Empty));
    f.instruction(&Op::Unreachable);
    f.instruction(&Op::End);
    for _ in 0..count {
        f.instruction(&Op::Block(BlockType::Empty));
    }
    f.instruction(&Op::LocalGet(pc));
    f.instruction(&Op::BrTable((0..count).collect::<Vec<_>>().into(), 0));

    let kind = |value: &Operand| match value {
        Operand::Local(index) => program
            .kind(&Operand::Local(index - 1))
            .expect("validated slot"),
        Operand::Text(_) => SlotType::String,
        _ => program.kind(value).expect("validated argument"),
    };
    for (ip, original) in program.steps().iter().enumerate() {
        f.instruction(&Op::End);
        let step = Step {
            opcode: original.opcode,
            args: original.args.iter().map(relocate).collect(),
        };
        let next = ip as u32 + 1;
        let depth = count - next;
        match step.opcode {
            24 | 25 => {
                emit_call(&mut f, &mut imports, &step, kind, Some(next));
                f.instruction(&Op::Br(depth + 1));
            }
            26 => {
                f.instruction(&Op::LocalGet(0));
                load(&mut f, step.args[0]);
                if program.result() == SlotType::Float {
                    f.instruction(&Op::F32Store(word(4)));
                } else {
                    f.instruction(&Op::I32Store(word(4)));
                }
                f.instruction(&Op::I32Const(0));
                f.instruction(&Op::Return);
            }
            _ => emit(&mut f, &mut imports, &step, depth, pc, kind),
        }
    }
    f.instruction(&Op::End);
    f.instruction(&Op::Unreachable);
    f.instruction(&Op::End);

    for (i, kind) in slots(program).enumerate() {
        let address = word(12 + i as u32 * 4);
        f.instruction(&Op::LocalGet(0));
        f.instruction(&Op::LocalGet(i as u32 + 1));
        if kind == SlotType::Float {
            f.instruction(&Op::F32Store(address));
        } else {
            f.instruction(&Op::I32Store(address));
        }
    }
    f.instruction(&Op::I32Const(1));
    crate::finish(
        f,
        &[ValType::I32],
        ValType::I32,
        imports,
        Some((DATA_BASE, program.guest_data().unwrap_or_default())),
    )
}
