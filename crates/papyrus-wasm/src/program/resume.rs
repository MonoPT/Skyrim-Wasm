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

/// Names borrow the original program and preserve the PEX byte encoding.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CallTarget<'a> {
    Method { method: &'a [u8], receiver: Operand },
    Parent { method: &'a [u8] },
    Static { class: &'a [u8], method: &'a [u8] },
}

fn target<'a>(program: &'a Program, step: &Step) -> CallTarget<'a> {
    let bytes = program.guest_data().expect("validated call names");
    let name = |handle: u32| {
        let start = ((handle >> 16) - papyrus_ir::TEXT_BASE) as usize;
        &bytes[start..start + (handle & 0xffff) as usize]
    };
    match (step.opcode, step.args.as_slice()) {
        (23, [Operand::Text(method), receiver, ..]) => CallTarget::Method {
            method: name(*method),
            receiver: *receiver,
        },
        (24, [Operand::Text(method), ..]) => CallTarget::Parent {
            method: name(*method),
        },
        (25, [Operand::Text(class), Operand::Text(method), ..]) => CallTarget::Static {
            class: name(*class),
            method: name(*method),
        },
        _ => unreachable!("validated parent or static call"),
    }
}

/// Emit run(frame) -> status. Static and parent calls suspend. The host
/// restores guest memory and fills the destination before the next step.
pub fn compile_resumable(program: &Program) -> Vec<u8> {
    compile_resumable_with(program, |_, _| false)
}

/// Ask the host once per call site at compile time. Returning true selects
/// the synchronous import. False requests suspension, not access denial.
pub fn compile_resumable_with(
    program: &Program,
    mut can_run_now: impl FnMut(usize, CallTarget<'_>) -> bool,
) -> Vec<u8> {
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
            23 | 24 | 25 | 28
                if matches!(step.args.first(), Some(Operand::Text(_)))
                    && (step.opcode == 28 || !can_run_now(ip, target(program, original))) =>
            {
                emit_call(&mut f, &mut imports, &step, kind, Some(next));
                f.instruction(&Op::Br(depth + 1));
            }
            26 => {
                if program.result() != SlotType::None {
                    f.instruction(&Op::LocalGet(0));
                    load(&mut f, &mut imports, step.args[0]);
                    if program.result() == SlotType::Float {
                        f.instruction(&Op::F32Store(word(4)));
                    } else {
                        f.instruction(&Op::I32Store(word(4)));
                    }
                }
                f.instruction(&Op::I32Const(0));
                f.instruction(&Op::Return);
            }
            _ => emit(
                &mut f,
                &mut imports,
                &step,
                depth,
                pc,
                program.result(),
                kind,
            ),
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
        Some(ValType::I32),
        imports,
        Some((DATA_BASE, program.guest_data().unwrap_or_default())),
    )
}

#[test]
fn selects_each_call_before_relocating_names() {
    use papyrus_ir::{Literals, Operand::Local};
    let mut names = Literals::default();
    let class = names.append(b"Helper").unwrap();
    let method = names.append(b"Compute").unwrap();
    let steps = vec![
        Step {
            opcode: 25,
            args: vec![class, method, Local(0)],
        },
        Step {
            opcode: 24,
            args: vec![method, Local(0)],
        },
        Step {
            opcode: 26,
            args: vec![Local(0)],
        },
    ];
    let program =
        Program::with_literals(vec![SlotType::Int], 0, SlotType::Int, steps, names).unwrap();
    let mut seen = Vec::new();
    let module = compile_resumable_with(&program, |ip, call| {
        seen.push(ip);
        match call {
            CallTarget::Static { class, method } => {
                assert_eq!(
                    (class, method),
                    (b"Helper".as_slice(), b"Compute".as_slice())
                );
                true
            }
            CallTarget::Method { .. } => unreachable!(),
            CallTarget::Parent { method } => {
                assert_eq!(method, b"Compute");
                false
            }
        }
    });
    assert_eq!(seen, [0, 1]);
    wasmparser::validate(&module).unwrap();
}
