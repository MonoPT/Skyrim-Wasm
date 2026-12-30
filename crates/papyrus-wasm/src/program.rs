mod calls;
mod resume;
use crate::imports::{Host, Imports};
use papyrus_ir::{Operand, Program, SlotType, Step};
pub use resume::{CallTarget, compile_resumable, compile_resumable_with};
use wasm_encoder::{BlockType, Function, Instruction as Op, ValType};

fn load(f: &mut Function, value: Operand) {
    let op = match value {
        Operand::MemberArray(index, _) => Op::I32Const(-(index as i32)),
        Operand::Receiver(_) | Operand::Discard | Operand::Method(_) | Operand::PropertyHash(_) => {
            unreachable!("host metadata is not a scalar")
        }
        Operand::Local(index) => Op::LocalGet(index),
        Operand::FloatBits(bits) => Op::F32Const(f32::from_bits(bits).into()),
        Operand::Text(handle) => Op::I32Const(handle as i32),
        Operand::Int(value) => Op::I32Const(value),
        Operand::Bool(value) => Op::I32Const(i32::from(value)),
    };

    f.instruction(&op);
}

const FLOAT_MINIMUM: f32 = 0.0001;

fn wasm_type(kind: SlotType) -> ValType {
    match kind {
        SlotType::Float => ValType::F32,
        SlotType::Object
        | SlotType::Int
        | SlotType::Bool
        | SlotType::String
        | SlotType::Array(_) => ValType::I32,
    }
}

fn store_float(f: &mut Function, opcode: u8, dst: u32, lhs: Operand, rhs: Operand) {
    if opcode == 8 {
        // Skip the store for tiny divisors and NaN, as the C++ translator does.
        load(f, rhs);
        f.instruction(&Op::F32Abs);
        f.instruction(&Op::F32Const(FLOAT_MINIMUM.into()));
        f.instruction(&Op::F32Ge);
        f.instruction(&Op::If(BlockType::Empty));
    }

    load(f, lhs);
    load(f, rhs);
    let operation = match opcode {
        2 => Op::F32Add,
        4 => Op::F32Sub,
        6 => Op::F32Mul,
        8 => Op::F32Div,
        15..=19 => {
            // Papyrus compares the signed difference with a tolerance.
            f.instruction(&Op::F32Sub);
            if opcode == 15 {
                f.instruction(&Op::F32Abs);
            }

            let threshold = if matches!(opcode, 16 | 19) {
                -FLOAT_MINIMUM
            } else {
                FLOAT_MINIMUM
            };
            f.instruction(&Op::F32Const(threshold.into()));

            match opcode {
                16 => Op::F32Lt,
                18 => Op::F32Gt,
                19 => Op::F32Ge,
                _ => Op::F32Le,
            }
        }
        _ => unreachable!("validated floating-point opcode"),
    };

    f.instruction(&operation);
    f.instruction(&Op::LocalSet(dst));
    if opcode == 8 {
        f.instruction(&Op::End);
    }
}

fn cast(f: &mut Function, source: SlotType, destination: SlotType) {
    use SlotType::{Bool, Float, Int};
    match (source, destination) {
        (Int | Bool, Float) => {
            f.instruction(&Op::F32ConvertI32S);
        }
        (Float, Int) => {
            f.instruction(&Op::I32TruncSatF32S);
        }
        (Float, Bool) => {
            f.instruction(&Op::F32Const(0.0.into()));
            f.instruction(&Op::F32Ne);
        }
        (Int, Bool) => {
            f.instruction(&Op::I32Const(0));
            f.instruction(&Op::I32Ne);
        }
        _ => {} // Same type or a canonical Bool promoted to Int.
    }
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

fn host_tag(kind: SlotType) -> i32 {
    match kind {
        SlotType::Int => 0,
        SlotType::Float => 1,
        SlotType::Bool => 2,
        SlotType::String => 4,
        SlotType::Object => 5,
        SlotType::Array(_) => 6,
    }
}

fn string_span(f: &mut Function, value: Operand) {
    // Only locals and literals reach this path. Reloading has no side effects.
    load(f, value);
    f.instruction(&Op::I32Const(16));
    f.instruction(&Op::I32ShrU);
    load(f, value);
    f.instruction(&Op::I32Const(0xffff));
    f.instruction(&Op::I32And);
}

fn array_value(f: &mut Function, value: Operand, kind: SlotType) {
    if kind == SlotType::String {
        string_span(f, value);
        return;
    }

    f.instruction(&Op::I32Const(host_tag(kind)));
    load(f, value);
    if kind == SlotType::Float {
        f.instruction(&Op::I32ReinterpretF32);
    } else if kind == SlotType::Bool {
        f.instruction(&Op::I32Const(0));
        f.instruction(&Op::I32Ne);
    }
}

fn write_property(
    f: &mut Function,
    imports: &mut Imports,
    name: u32,
    receiver: Operand,
    value: Operand,
    kind: SlotType,
) {
    // Writes use -1 for self and the original property name, unlike reads.
    match receiver {
        Operand::Receiver(0) => {
            f.instruction(&Op::I32Const(-1));
        }
        Operand::Receiver(index) => {
            f.instruction(&Op::I32Const(index as i32));
            f.instruction(&Op::Call(imports.require(Host::MemberObject)));
        }
        local => load(f, local),
    }
    f.instruction(&Op::I32Const((name >> 16) as i32));
    f.instruction(&Op::I32Const((name & 0xffff) as i32));
    f.instruction(&Op::I32Const(host_tag(kind)));
    if kind == SlotType::String {
        string_span(f, value);
    } else {
        load(f, value);
        if kind == SlotType::Float {
            f.instruction(&Op::I32ReinterpretF32);
        }
        f.instruction(&Op::I32Const(0));
    }
    f.instruction(&Op::Call(imports.require(Host::PropertySet)));
}

fn emit(
    f: &mut Function,
    imports: &mut Imports,
    step: &Step,
    depth: u32,
    pc: u32,
    kind: impl Fn(&Operand) -> SlotType,
) {
    use Operand::{Int, Local};
    match (step.opcode, step.args.as_slice()) {
        (0, []) => {}
        (23 | 28, [Operand::Text(_), ..]) | (24 | 25, _) => {
            calls::emit_call(f, imports, step, kind, None)
        }
        (30, [dest @ Local(dst), length]) => {
            let SlotType::Array(element) = kind(dest) else {
                unreachable!("validated array destination");
            };
            f.instruction(&Op::I32Const(element as i32));
            load(f, *length);
            f.instruction(&Op::Call(imports.require(Host::ArrayCreate)));
            f.instruction(&Op::LocalSet(*dst));
        }
        (31, [Local(dst), array]) => {
            load(f, *array);
            f.instruction(&Op::Call(imports.require(Host::ArrayLength)));
            f.instruction(&Op::LocalSet(*dst));
        }
        (32, [dest @ Local(dst), array, index]) => {
            load(f, *array);
            load(f, *index);
            let element = kind(dest);
            if element == SlotType::String {
                f.instruction(&Op::Call(imports.require(Host::ArrayGetString)));
            } else {
                f.instruction(&Op::I32Const(host_tag(element)));
                f.instruction(&Op::Call(imports.require(Host::ArrayGet)));
                if element == SlotType::Float {
                    f.instruction(&Op::F32ReinterpretI32);
                }
            }
            f.instruction(&Op::LocalSet(*dst));
        }
        (33, [array, index, value]) => {
            load(f, *array);
            load(f, *index);
            array_value(f, *value, kind(value));
            let host = if kind(value) == SlotType::String {
                Host::ArraySetString
            } else {
                Host::ArraySet
            };
            f.instruction(&Op::Call(imports.require(host)));
            f.instruction(&Op::Drop);
        }
        (34 | 35, [array, Local(dst), value, start]) => {
            load(f, *array);
            array_value(f, *value, kind(value));
            load(f, *start);
            f.instruction(&Op::I32Const(i32::from(step.opcode == 35)));
            let host = if kind(value) == SlotType::String {
                Host::ArrayFindString
            } else {
                Host::ArrayFind
            };
            f.instruction(&Op::Call(imports.require(host)));
            f.instruction(&Op::LocalSet(*dst));
        }
        (23, [Operand::Method(method), Local(dst), args @ ..]) => {
            f.instruction(&Op::Call(imports.require(Host::SelfForm)));
            for arg in args {
                load(f, *arg);
            }

            f.instruction(&Op::Call(imports.require(Host::Method(*method))));
            f.instruction(&Op::LocalSet(*dst));
        }
        (28, [Operand::PropertyHash(hash), dest @ Local(dst)]) => {
            let host = match kind(dest) {
                SlotType::Array(_) => unreachable!("array properties are unsupported"),
                SlotType::String => Host::PropertyString,
                SlotType::Object => Host::PropertyObject,
                SlotType::Float => Host::PropertyFloat,
                SlotType::Int | SlotType::Bool => Host::PropertyInt,
            };

            // The property ABI uses form ID zero to select the active instance.
            f.instruction(&Op::I32Const(0));
            f.instruction(&Op::I32Const(*hash as i32));
            f.instruction(&Op::Call(imports.require(host)));
            f.instruction(&Op::LocalSet(*dst));
        }
        (29, [Operand::Text(name), value]) => {
            write_property(f, imports, *name, Operand::Receiver(0), *value, kind(value));
        }
        (29, [Operand::Text(name), receiver, value]) => {
            write_property(f, imports, *name, *receiver, *value, kind(value));
        }
        (opcode, [Local(dst), lhs, rhs]) if kind(lhs) == SlotType::String => {
            let host = if opcode == 27 {
                Host::Concat
            } else {
                Host::StringEqual
            };
            load(f, *lhs);
            load(f, *rhs);
            f.instruction(&Op::Call(imports.require(host)));
            f.instruction(&Op::LocalSet(*dst));
        }
        (opcode, [Local(dst), lhs, rhs]) => {
            if kind(lhs) == SlotType::Float {
                store_float(f, opcode, *dst, *lhs, *rhs);
            } else {
                store_binary(f, opcode, *dst, *lhs, *rhs);
            }
        }
        (10, [Local(dst), value]) => {
            load(f, *value);
            if kind(value) == SlotType::Float {
                f.instruction(&Op::F32Const(0.0.into()));
                f.instruction(&Op::F32Eq);
            } else {
                f.instruction(&Op::I32Eqz);
            }
            f.instruction(&Op::LocalSet(*dst));
        }
        (12, [Local(dst), value]) => {
            load(f, *value);
            f.instruction(&Op::F32Neg);
            f.instruction(&Op::LocalSet(*dst));
        }
        (14, [dest @ Local(dst), value]) => {
            load(f, *value);
            cast(f, kind(value), kind(dest));
            f.instruction(&Op::LocalSet(*dst));
        }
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
            cast(f, kind(condition), SlotType::Bool);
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
    let mut imports = Imports::default();
    let steps = program.steps();
    let dispatch = steps.iter().any(|s| matches!(s.opcode, 20..=22));
    let pc = program.slot_count();
    let params: Vec<_> = program
        .parameters()
        .iter()
        .copied()
        .map(wasm_type)
        .collect();
    let locals = program
        .locals()
        .iter()
        .copied()
        .map(wasm_type)
        .chain(dispatch.then_some(ValType::I32));
    let mut f = Function::new_with_locals_types(locals);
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

        emit(
            &mut f,
            &mut imports,
            step,
            count - ip as u32 - 1,
            pc,
            |value| program.kind(value).expect("validated slot"),
        );
    }

    if dispatch {
        f.instruction(&Op::End);
        f.instruction(&Op::Unreachable);
    }

    super::finish(
        f,
        &params,
        wasm_type(program.result()),
        imports,
        program
            .guest_data()
            .map(|bytes| (papyrus_ir::TEXT_BASE, bytes)),
    )
}
