mod calls;
mod resume;
use crate::imports::{Host, Imports};
use papyrus_ir::{Element, Operand, Program, SlotType, Step};
pub use resume::{CallTarget, compile_resumable, compile_resumable_with};
use wasm_encoder::{BlockType, Function, Instruction as Op, ValType};

fn load(f: &mut Function, imports: &mut Imports, value: Operand) {
    match value {
        Operand::Member(index, element) => {
            let host = match element {
                Element::Object => Host::MemberObject,
                Element::String => Host::MemberReadString,
                Element::Int | Element::Bool => Host::MemberReadInt,
                Element::Float => Host::MemberReadFloat,
            };
            f.instruction(&Op::I32Const(index as i32));
            f.instruction(&Op::Call(imports.require(host)));
        }
        Operand::MemberArray(index, _) => {
            f.instruction(&Op::I32Const(-(index as i32)));
        }
        Operand::Null => {
            f.instruction(&Op::I32Const(0));
        }
        Operand::Receiver(_) | Operand::Discard | Operand::Method(_) | Operand::PropertyHash(_) => {
            unreachable!("host metadata is not a scalar")
        }
        Operand::Local(index) => {
            f.instruction(&Op::LocalGet(index));
        }
        Operand::FloatBits(bits) => {
            f.instruction(&Op::F32Const(f32::from_bits(bits).into()));
        }
        Operand::Text(handle) => {
            f.instruction(&Op::I32Const(handle as i32));
        }
        Operand::Int(value) => {
            f.instruction(&Op::I32Const(value));
        }
        Operand::Bool(value) => {
            f.instruction(&Op::I32Const(i32::from(value)));
        }
    }
}

fn store_to(
    f: &mut Function,
    imports: &mut Imports,
    dst: Operand,
    emit_value: impl FnOnce(&mut Function, &mut Imports),
) {
    match dst {
        Operand::Local(index) => {
            emit_value(f, imports);
            f.instruction(&Op::LocalSet(index));
        }
        Operand::Member(index, Element::Int | Element::Bool) => {
            emit_value(f, imports);
            f.instruction(&Op::I32Const(index as i32));
            f.instruction(&Op::Call(imports.require(Host::MemberWriteInt)));
        }
        Operand::Member(index, Element::Float) => {
            emit_value(f, imports);
            f.instruction(&Op::I32Const(index as i32));
            f.instruction(&Op::Call(imports.require(Host::MemberWriteFloat)));
        }
        Operand::Member(index, Element::String) => {
            f.instruction(&Op::I32Const(index as i32));
            emit_value(f, imports);
            f.instruction(&Op::Call(imports.require(Host::MemberWriteString)));
        }
        Operand::Member(index, Element::Object) => {
            f.instruction(&Op::I32Const(index as i32));
            emit_value(f, imports);
            f.instruction(&Op::Call(imports.require(Host::MemberWriteObject)));
        }
        Operand::MemberArray(index, _) => {
            f.instruction(&Op::I32Const(index as i32));
            emit_value(f, imports);
            f.instruction(&Op::Call(imports.require(Host::MemberWriteArray)));
        }
        _ => unreachable!("validated assignment target"),
    }
}

const FLOAT_MINIMUM: f32 = 0.0001;

fn wasm_type(kind: SlotType) -> ValType {
    match kind {
        SlotType::Float => ValType::F32,
        SlotType::None
        | SlotType::Object
        | SlotType::Int
        | SlotType::Bool
        | SlotType::String
        | SlotType::Array(_) => ValType::I32,
    }
}

fn store_float(
    f: &mut Function,
    imports: &mut Imports,
    opcode: u8,
    dst: Operand,
    lhs: Operand,
    rhs: Operand,
) {
    if opcode == 8 {
        // Skip the store for tiny divisors and NaN, as the C++ translator does.
        load(f, imports, rhs);
        f.instruction(&Op::F32Abs);
        f.instruction(&Op::F32Const(FLOAT_MINIMUM.into()));
        f.instruction(&Op::F32Ge);
        f.instruction(&Op::If(BlockType::Empty));
    }

    store_to(f, imports, dst, |f, imports| {
        load(f, imports, lhs);
        load(f, imports, rhs);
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
    });
    if opcode == 8 {
        f.instruction(&Op::End);
    }
}

/// Emit Papyrus `Variable::IsTruthyValue()` (`CommonLibSSE-OpenPapyrus/src/RE/V/Variable.cpp:213`).
fn emit_truthy(f: &mut Function, imports: &mut Imports, value: Operand, source: SlotType) {
    match source {
        SlotType::None => {
            f.instruction(&Op::I32Const(0));
        }
        SlotType::Int | SlotType::Bool | SlotType::Object => {
            load(f, imports, value);
            f.instruction(&Op::I32Const(0));
            f.instruction(&Op::I32Ne);
        }
        SlotType::Float => {
            load(f, imports, value);
            f.instruction(&Op::F32Abs);
            f.instruction(&Op::F32Const(FLOAT_MINIMUM.into()));
            f.instruction(&Op::F32Ge);
        }
        SlotType::String => {
            load(f, imports, value);
            f.instruction(&Op::I32Const(0xffff));
            f.instruction(&Op::I32And);
            f.instruction(&Op::I32Const(0));
            f.instruction(&Op::I32Ne);
        }
        SlotType::Array(_) => {
            load(f, imports, value);
            f.instruction(&Op::Call(imports.require(Host::ArrayLength)));
            f.instruction(&Op::I32Const(0));
            f.instruction(&Op::I32GtS);
        }
    }
}

fn emit_cast(
    f: &mut Function,
    imports: &mut Imports,
    value: Operand,
    source: SlotType,
    destination: SlotType,
) {
    use SlotType::{Bool, Float, Int, None, Object, String};
    if destination == Bool {
        emit_truthy(f, imports, value, source);
        return;
    }

    match (source, destination) {
        (None, Object) => {
            f.instruction(&Op::I32Const(0));
        }
        (None, String) => {
            f.instruction(&Op::Call(imports.require(Host::NoneToString)));
        }
        (Int, String) => {
            load(f, imports, value);
            f.instruction(&Op::Call(imports.require(Host::IntToString)));
        }
        (Float, String) => {
            load(f, imports, value);
            f.instruction(&Op::Call(imports.require(Host::FloatToString)));
        }
        (Bool, String) => {
            load(f, imports, value);
            f.instruction(&Op::Call(imports.require(Host::BoolToString)));
        }
        (Object, String) => {
            load(f, imports, value);
            f.instruction(&Op::Call(imports.require(Host::ObjectToString)));
        }
        (String, Int) => {
            load(f, imports, value);
            f.instruction(&Op::Call(imports.require(Host::StringToInt)));
        }
        (String, Float) => {
            load(f, imports, value);
            f.instruction(&Op::Call(imports.require(Host::StringToFloat)));
        }
        (Int, Float) => {
            load(f, imports, value);
            f.instruction(&Op::F32ConvertI32S);
        }
        (Bool, Float) => {
            load(f, imports, value);
            f.instruction(&Op::I32Const(0));
            f.instruction(&Op::I32Ne);
            f.instruction(&Op::F32ConvertI32S);
        }
        (Float, Int) => {
            load(f, imports, value);
            f.instruction(&Op::I32TruncSatF32S);
        }
        (Bool, Int) => {
            load(f, imports, value);
            f.instruction(&Op::I32Const(0));
            f.instruction(&Op::I32Ne);
        }
        _ => {
            // Same-type cast (Int->Int, Float->Float, String->String).
            load(f, imports, value);
        }
    }
}

fn store_binary(
    f: &mut Function,
    imports: &mut Imports,
    opcode: u8,
    dst: Operand,
    lhs: Operand,
    rhs: Operand,
) {
    if matches!(opcode, 7 | 9) {
        // A zero divisor leaves the previous destination untouched. Widening
        // before division also avoids trapping on INT_MIN divided by -1.
        load(f, imports, rhs);
        f.instruction(&Op::If(BlockType::Empty));
        store_to(f, imports, dst, |f, imports| {
            load(f, imports, lhs);
            f.instruction(&Op::I64ExtendI32S);
            load(f, imports, rhs);
            f.instruction(&Op::I64ExtendI32S);
            let operation = if opcode == 7 {
                Op::I64DivS
            } else {
                Op::I64RemS
            };
            f.instruction(&operation);
            f.instruction(&Op::I32WrapI64);
        });
        f.instruction(&Op::End);
        return;
    }

    if matches!(opcode, 16..=19) {
        // Papyrus and OpenPapyrus compare signed 32-bit integers via wrapping difference vs 0.
        let operation = match opcode {
            16 => Op::I32LtS,
            17 => Op::I32LeS,
            18 => Op::I32GtS,
            19 => Op::I32GeS,
            _ => unreachable!("checked by Program::new"),
        };
        store_to(f, imports, dst, |f, imports| {
            load(f, imports, lhs);
            load(f, imports, rhs);
            f.instruction(&Op::I32Sub);
            f.instruction(&Op::I32Const(0));
            f.instruction(&operation);
        });
        return;
    }

    let operation = match opcode {
        1 => Op::I32Add,
        3 => Op::I32Sub,
        5 => Op::I32Mul,
        15 => Op::I32Eq,
        _ => unreachable!("checked by Program::new"),
    };

    store_to(f, imports, dst, |f, imports| {
        load(f, imports, lhs);
        load(f, imports, rhs);
        f.instruction(&operation);
    });
}

fn host_tag(kind: SlotType) -> i32 {
    match kind {
        SlotType::Int => 0,
        SlotType::Float => 1,
        SlotType::Bool => 2,
        SlotType::None => 3,
        SlotType::String => 4,
        SlotType::Object => 5,
        SlotType::Array(_) => 6,
    }
}

fn string_span(f: &mut Function, imports: &mut Imports, value: Operand) {
    load(f, imports, value);
    f.instruction(&Op::I32Const(16));
    f.instruction(&Op::I32ShrU);
    load(f, imports, value);
    f.instruction(&Op::I32Const(0xffff));
    f.instruction(&Op::I32And);
}

fn array_value(f: &mut Function, imports: &mut Imports, value: Operand, kind: SlotType) {
    if kind == SlotType::String {
        string_span(f, imports, value);
        return;
    }

    f.instruction(&Op::I32Const(host_tag(kind)));
    load(f, imports, value);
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
        local => load(f, imports, local),
    }
    f.instruction(&Op::I32Const((name >> 16) as i32));
    f.instruction(&Op::I32Const((name & 0xffff) as i32));
    f.instruction(&Op::I32Const(host_tag(kind)));
    if kind == SlotType::String {
        string_span(f, imports, value);
    } else {
        load(f, imports, value);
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
    result_type: SlotType,
    kind: impl Fn(&Operand) -> SlotType,
) {
    use Operand::Int;
    match (step.opcode, step.args.as_slice()) {
        (0, []) => {}
        (23 | 28, [Operand::Text(_), ..]) | (24 | 25, _) => {
            calls::emit_call(f, imports, step, kind, None)
        }
        (30, [dest, length]) => {
            let SlotType::Array(element) = kind(dest) else {
                unreachable!("validated array destination");
            };
            store_to(f, imports, *dest, |f, imports| {
                f.instruction(&Op::I32Const(element as i32));
                load(f, imports, *length);
                f.instruction(&Op::Call(imports.require(Host::ArrayCreate)));
            });
        }
        (31, [dest, array]) => {
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *array);
                f.instruction(&Op::Call(imports.require(Host::ArrayLength)));
            });
        }
        (32, [dest, array, index]) => {
            let element = kind(dest);
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *array);
                load(f, imports, *index);
                if element == SlotType::String {
                    f.instruction(&Op::Call(imports.require(Host::ArrayGetString)));
                } else {
                    f.instruction(&Op::I32Const(host_tag(element)));
                    f.instruction(&Op::Call(imports.require(Host::ArrayGet)));
                    if element == SlotType::Float {
                        f.instruction(&Op::F32ReinterpretI32);
                    }
                }
            });
        }
        (33, [array, index, value]) => {
            let SlotType::Array(elem) = kind(array) else {
                unreachable!("validated array target");
            };
            let elem_kind = elem.scalar();
            load(f, imports, *array);
            load(f, imports, *index);
            array_value(f, imports, *value, elem_kind);
            let host = if elem_kind == SlotType::String {
                Host::ArraySetString
            } else {
                Host::ArraySet
            };
            f.instruction(&Op::Call(imports.require(host)));
            f.instruction(&Op::Drop);
        }
        (34 | 35, [array, dest, value, start]) => {
            let SlotType::Array(elem) = kind(array) else {
                unreachable!("validated array source");
            };
            let elem_kind = elem.scalar();
            let host = if elem_kind == SlotType::String {
                Host::ArrayFindString
            } else {
                Host::ArrayFind
            };
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *array);
                array_value(f, imports, *value, elem_kind);
                load(f, imports, *start);
                f.instruction(&Op::I32Const(i32::from(step.opcode == 35)));
                f.instruction(&Op::Call(imports.require(host)));
            });
        }
        (23, [Operand::Method(method), dest, args @ ..]) => {
            store_to(f, imports, *dest, |f, imports| {
                f.instruction(&Op::Call(imports.require(Host::SelfForm)));
                for arg in args {
                    load(f, imports, *arg);
                }

                f.instruction(&Op::Call(imports.require(Host::Method(*method))));
            });
        }
        (28, [Operand::PropertyHash(hash), dest]) => {
            let host = match kind(dest) {
                SlotType::None | SlotType::Array(_) => {
                    unreachable!("validated property destination")
                }
                SlotType::String => Host::PropertyString,
                SlotType::Object => Host::PropertyObject,
                SlotType::Float => Host::PropertyFloat,
                SlotType::Int | SlotType::Bool => Host::PropertyInt,
            };

            // The property ABI uses form ID zero to select the active instance.
            store_to(f, imports, *dest, |f, imports| {
                f.instruction(&Op::I32Const(0));
                f.instruction(&Op::I32Const(*hash as i32));
                f.instruction(&Op::Call(imports.require(host)));
            });
        }
        (29, [Operand::Text(name), value]) => {
            write_property(f, imports, *name, Operand::Receiver(0), *value, kind(value));
        }
        (29, [Operand::Text(name), receiver, value]) => {
            write_property(f, imports, *name, *receiver, *value, kind(value));
        }
        (14, [dest, value, Operand::Text(type_handle)]) => {
            store_to(f, imports, *dest, |f, imports| {
                if matches!(value, Operand::Null) {
                    f.instruction(&Op::I32Const(0));
                } else {
                    load(f, imports, *value);
                    f.instruction(&Op::I32Const((*type_handle >> 16) as i32));
                    f.instruction(&Op::I32Const((*type_handle & 0xffff) as i32));
                    f.instruction(&Op::Call(imports.require(Host::ObjectCast)));
                }
            });
        }
        (15, [dest, Operand::Null, Operand::Null]) => {
            store_to(f, imports, *dest, |f, _| {
                f.instruction(&Op::I32Const(1));
            });
        }
        (15, [dest, Operand::Null, rhs]) => {
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *rhs);
                f.instruction(&Op::I32Eqz);
            });
        }
        (15, [dest, lhs, Operand::Null]) => {
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *lhs);
                f.instruction(&Op::I32Eqz);
            });
        }
        (15, [dest, lhs, rhs]) if matches!(kind(lhs), SlotType::Array(_)) => {
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *lhs);
                load(f, imports, *rhs);
                f.instruction(&Op::Call(imports.require(Host::ArrayEqual)));
            });
        }
        (opcode, [dest, lhs, rhs]) if kind(lhs) == SlotType::String => {
            let host = if opcode == 27 {
                Host::Concat
            } else {
                Host::StringEqual
            };
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *lhs);
                load(f, imports, *rhs);
                f.instruction(&Op::Call(imports.require(host)));
            });
        }
        (opcode, [dest, lhs, rhs]) => {
            if kind(lhs) == SlotType::Float {
                store_float(f, imports, opcode, *dest, *lhs, *rhs);
            } else {
                store_binary(f, imports, opcode, *dest, *lhs, *rhs);
            }
        }
        (10, [dest, value]) => {
            let source_kind = kind(value);
            store_to(f, imports, *dest, |f, imports| {
                emit_truthy(f, imports, *value, source_kind);
                f.instruction(&Op::I32Eqz);
            });
        }
        (12, [dest, value]) => {
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *value);
                f.instruction(&Op::F32Neg);
            });
        }
        (14, [dest, value]) => {
            let source_kind = kind(value);
            let target_kind = kind(dest);
            store_to(f, imports, *dest, |f, imports| {
                emit_cast(f, imports, *value, source_kind, target_kind);
            });
        }
        (11, [dest, value]) => {
            store_to(f, imports, *dest, |f, imports| {
                f.instruction(&Op::I32Const(0));
                load(f, imports, *value);
                f.instruction(&Op::I32Sub);
            });
        }
        (13, [dest, value]) => {
            store_to(f, imports, *dest, |f, imports| {
                load(f, imports, *value);
            });
        }
        (20, [Int(target)]) => {
            f.instruction(&Op::I32Const(*target));
            f.instruction(&Op::LocalSet(pc));
            f.instruction(&Op::Br(depth));
        }
        (21 | 22, [condition, Int(target)]) => {
            f.instruction(&Op::I32Const(*target));
            f.instruction(&Op::LocalSet(pc));
            emit_truthy(f, imports, *condition, kind(condition));
            if step.opcode == 22 {
                f.instruction(&Op::I32Eqz);
            }

            f.instruction(&Op::BrIf(depth));
        }
        (26, [value]) => {
            if result_type != SlotType::None {
                load(f, imports, *value);
            }
            f.instruction(&Op::Return);
        }
        _ => unreachable!("checked by Program::new"),
    }
}

const FLAT_DISPATCH_LIMIT: usize = 256;
const DISPATCH_CHUNK: usize = 128;
const DISPATCH_SHIFT: i32 = 7;

/// A branch selects an instruction through the loop's table. Consecutive
/// instructions fall through without dispatching. Straight-line bodies omit it.
/// Large functions (> 256 steps) use 2-level chunked dispatch so block nesting
/// stays well below WebAssembly's control-frame depth limit.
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

    if !dispatch {
        for (ip, step) in steps.iter().enumerate() {
            emit(
                &mut f,
                &mut imports,
                step,
                count - ip as u32 - 1,
                pc,
                program.result(),
                |value| program.kind(value).expect("validated slot"),
            );
        }
    } else if steps.len() <= FLAT_DISPATCH_LIMIT {
        f.instruction(&Op::Loop(BlockType::Empty));
        for _ in steps {
            f.instruction(&Op::Block(BlockType::Empty));
        }

        f.instruction(&Op::LocalGet(pc));
        let labels: Vec<_> = (0..count).collect();
        f.instruction(&Op::BrTable(labels.into(), 0));

        for (ip, step) in steps.iter().enumerate() {
            f.instruction(&Op::End);
            emit(
                &mut f,
                &mut imports,
                step,
                count - ip as u32 - 1,
                pc,
                program.result(),
                |value| program.kind(value).expect("validated slot"),
            );
        }

        f.instruction(&Op::End);
        f.instruction(&Op::Unreachable);
    } else {
        let chunks: Vec<&[Step]> = steps.chunks(DISPATCH_CHUNK).collect();
        let chunk_count = chunks.len() as u32;
        f.instruction(&Op::Loop(BlockType::Empty));
        for _ in &chunks {
            f.instruction(&Op::Block(BlockType::Empty));
        }
        f.instruction(&Op::LocalGet(pc));
        f.instruction(&Op::I32Const(DISPATCH_SHIFT));
        f.instruction(&Op::I32ShrU);
        let outer_labels: Vec<_> = (0..chunk_count).collect();
        f.instruction(&Op::BrTable(outer_labels.into(), 0));

        for (chunk_idx, chunk) in chunks.iter().enumerate() {
            f.instruction(&Op::End);
            let outer_depth = chunk_count - chunk_idx as u32 - 1;
            let chunk_len = chunk.len() as u32;
            for _ in *chunk {
                f.instruction(&Op::Block(BlockType::Empty));
            }
            f.instruction(&Op::LocalGet(pc));
            f.instruction(&Op::I32Const((DISPATCH_CHUNK as i32) - 1));
            f.instruction(&Op::I32And);
            let inner_labels: Vec<_> = (0..chunk_len).collect();
            f.instruction(&Op::BrTable(inner_labels.into(), 0));

            for (local_idx, step) in chunk.iter().enumerate() {
                f.instruction(&Op::End);
                let inner_depth = chunk_len - local_idx as u32 - 1;
                emit(
                    &mut f,
                    &mut imports,
                    step,
                    inner_depth + outer_depth,
                    pc,
                    program.result(),
                    |value| program.kind(value).expect("validated slot"),
                );
            }

            if chunk_idx + 1 < chunks.len() {
                let next_pc = ((chunk_idx + 1) * DISPATCH_CHUNK) as i32;
                f.instruction(&Op::I32Const(next_pc));
                f.instruction(&Op::LocalSet(pc));
                f.instruction(&Op::Br(outer_depth));
            }
        }

        f.instruction(&Op::End);
        f.instruction(&Op::Unreachable);
    }

    let result_type = (program.result() != SlotType::None).then(|| wasm_type(program.result()));
    super::finish(
        f,
        &params,
        result_type,
        imports,
        program
            .guest_data()
            .map(|bytes| (papyrus_ir::TEXT_BASE, bytes)),
    )
}
