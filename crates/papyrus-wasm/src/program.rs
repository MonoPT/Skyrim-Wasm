use papyrus_ir::{Operand, Program, Step};
use wasm_encoder::{BlockType, Function, Instruction as Op, ValType};

fn load(f: &mut Function, value: Operand) {
    let op = match value {
        Operand::Local(index) => Op::LocalGet(index),
        Operand::Int(value) => Op::I32Const(value),
        Operand::Bool(value) => Op::I32Const(i32::from(value)),
    };

    f.instruction(&op);
}

fn store_binary(f: &mut Function, opcode: u8, dst: u32, lhs: Operand, rhs: Operand) {
    if matches!(opcode, 7 | 9) {
        // A zero divisor leaves the previous destination untouched. Widening
        // before division also avoids trapping on INT_MIN divided by -1.
        load(f, rhs);
        f.instruction(&Op::If(BlockType::Empty));
        load(f, lhs);
        f.instruction(&Op::I64ExtendI32S);
        load(f, rhs);
        f.instruction(&Op::I64ExtendI32S);
        let operation = if opcode == 7 {
            Op::I64DivS
        } else {
            Op::I64RemS
        };
        f.instruction(&operation);
        f.instruction(&Op::I32WrapI64);
        f.instruction(&Op::LocalSet(dst));
        f.instruction(&Op::End);
        return;
    }

    let operation = match opcode {
        1 => Op::I32Add,
        3 => Op::I32Sub,
        5 => Op::I32Mul,
        15 => Op::I32Eq,
        16 => Op::I32LtS,
        17 => Op::I32LeS,
        18 => Op::I32GtS,
        19 => Op::I32GeS,
        _ => unreachable!("checked by Program::new"),
    };

    load(f, lhs);
    load(f, rhs);
    f.instruction(&operation);
    f.instruction(&Op::LocalSet(dst));
}

fn emit(f: &mut Function, step: &Step, pc: u32, depth: u32) {
    use Operand::{Int, Local};
    match (step.opcode, step.args.as_slice()) {
        (0, []) => {}
        (opcode, [Local(dst), lhs, rhs]) => store_binary(f, opcode, *dst, *lhs, *rhs),
        (11, [Local(dst), value]) => {
            f.instruction(&Op::I32Const(0));
            load(f, *value);
            f.instruction(&Op::I32Sub);
            f.instruction(&Op::LocalSet(*dst));
        }
        (13, [Local(dst), value]) => {
            load(f, *value);
            f.instruction(&Op::LocalSet(*dst));
        }
        (20, [Int(target)]) => {
            f.instruction(&Op::I32Const(*target));
            f.instruction(&Op::LocalSet(pc));
            f.instruction(&Op::Br(depth));
        }
        (21 | 22, [condition, Int(target)]) => {
            f.instruction(&Op::I32Const(*target));
            f.instruction(&Op::LocalSet(pc));
            load(f, *condition);
            if step.opcode == 22 {
                f.instruction(&Op::I32Eqz);
            }

            f.instruction(&Op::BrIf(depth));
        }
        (26, [value]) => {
            load(f, *value);
            f.instruction(&Op::Return);
        }
        _ => unreachable!("checked by Program::new"),
    }
}

/// A branch selects an instruction through the loop's table. Consecutive
/// instructions fall through without dispatching. Straight-line bodies omit it.
pub fn compile_program(program: &Program) -> Vec<u8> {
    let steps = program.steps();
    let dispatch = steps.iter().any(|s| matches!(s.opcode, 20..=22));
    let pc = program.slot_count();
    let locals = pc - 1 + u32::from(dispatch);
    let mut f = Function::new([(locals, ValType::I32)]);
    let count = steps.len() as u32;

    if dispatch {
        f.instruction(&Op::Loop(BlockType::Empty));
        for _ in steps {
            f.instruction(&Op::Block(BlockType::Empty));
        }

        f.instruction(&Op::LocalGet(pc));
        let labels: Vec<_> = (0..count).collect();
        f.instruction(&Op::BrTable(labels.into(), 0));
    }

    for (ip, step) in steps.iter().enumerate() {
        if dispatch {
            f.instruction(&Op::End);
        }

        emit(&mut f, step, pc, count - ip as u32 - 1);
    }

    if dispatch {
        f.instruction(&Op::End);
        f.instruction(&Op::Unreachable);
    }

    super::finish(f)
}
