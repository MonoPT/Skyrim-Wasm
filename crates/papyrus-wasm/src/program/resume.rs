use super::calls::{emit_call, word};
use super::{
    BlockType, DISPATCH_CHUNK, DISPATCH_SHIFT, FLAT_DISPATCH_LIMIT, Function, Imports, Op, Operand,
    Program, SlotType, Step, ValType, emit, load, wasm_type,
};

fn relocate(value: &Operand, text_shift: u32) -> Operand {
    match value {
        Operand::Local(index) => Operand::Local(index + 1),
        Operand::Text(handle) => Operand::Text(handle + text_shift),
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
    let data_base = papyrus_ir::resumable_data_base(program.slot_count() as usize);
    let text_shift = (data_base - papyrus_ir::TEXT_BASE) << 16;
    let pc = program.slot_count() + 1;
    let locals = slots(program).map(wasm_type).chain([ValType::I32]);
    let mut f = Function::new_with_locals_types(locals);
    let steps = program.steps();
    let count = steps.len() as u32;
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

    let kind = |value: &Operand| match value {
        Operand::Local(index) => program
            .kind(&Operand::Local(index - 1))
            .expect("validated slot"),
        Operand::Text(_) => SlotType::String,
        _ => program.kind(value).expect("validated argument"),
    };
    let mut emit_resumable_step =
        |f: &mut Function, imports: &mut Imports, ip: usize, original: &Step, depth: u32| {
            let step = Step {
                opcode: original.opcode,
                args: original
                    .args
                    .iter()
                    .map(|arg| relocate(arg, text_shift))
                    .collect(),
            };
            let next = ip as u32 + 1;
            match step.opcode {
                23 | 24 | 25 | 28
                    if matches!(step.args.first(), Some(Operand::Text(_)))
                        && (step.opcode == 28 || !can_run_now(ip, target(program, original))) =>
                {
                    emit_call(f, imports, &step, kind, Some(next));
                    f.instruction(&Op::Br(depth + 1));
                }
                26 => {
                    if program.result() != SlotType::None {
                        f.instruction(&Op::LocalGet(0));
                        load(f, imports, step.args[0]);
                        if program.result() == SlotType::Float {
                            f.instruction(&Op::F32Store(word(4)));
                        } else {
                            f.instruction(&Op::I32Store(word(4)));
                        }
                    }
                    f.instruction(&Op::I32Const(0));
                    f.instruction(&Op::Return);
                }
                _ => emit(f, imports, &step, depth, pc, program.result(), kind),
            }
        };

    if steps.len() <= FLAT_DISPATCH_LIMIT {
        for _ in 0..count {
            f.instruction(&Op::Block(BlockType::Empty));
        }
        f.instruction(&Op::LocalGet(pc));
        f.instruction(&Op::BrTable((0..count).collect::<Vec<_>>().into(), 0));

        for (ip, original) in steps.iter().enumerate() {
            f.instruction(&Op::End);
            let depth = count - (ip as u32 + 1);
            emit_resumable_step(&mut f, &mut imports, ip, original, depth);
        }
    } else {
        let chunks: Vec<&[Step]> = steps.chunks(DISPATCH_CHUNK).collect();
        let chunk_count = chunks.len() as u32;
        for _ in &chunks {
            f.instruction(&Op::Block(BlockType::Empty));
        }
        f.instruction(&Op::LocalGet(pc));
        f.instruction(&Op::I32Const(DISPATCH_SHIFT));
        f.instruction(&Op::I32ShrU);
        f.instruction(&Op::BrTable((0..chunk_count).collect::<Vec<_>>().into(), 0));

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
            f.instruction(&Op::BrTable((0..chunk_len).collect::<Vec<_>>().into(), 0));

            for (local_idx, original) in chunk.iter().enumerate() {
                f.instruction(&Op::End);
                let inner_depth = chunk_len - local_idx as u32 - 1;
                let ip = chunk_idx * DISPATCH_CHUNK + local_idx;
                emit_resumable_step(
                    &mut f,
                    &mut imports,
                    ip,
                    original,
                    inner_depth + outer_depth,
                );
            }

            if chunk_idx + 1 < chunks.len() {
                let next_pc = ((chunk_idx + 1) * DISPATCH_CHUNK) as i32;
                f.instruction(&Op::I32Const(next_pc));
                f.instruction(&Op::LocalSet(pc));
                f.instruction(&Op::Br(outer_depth));
            }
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
        Some((data_base, program.guest_data().unwrap_or_default())),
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

#[test]
fn large_chunked_scalar_and_resumable_modules_validate() {
    use papyrus_ir::{Literals, Operand::Int, Operand::Local};

    // 1. 1,500-instruction jumping scalar function exercises 2-level chunked dispatch.
    let mut scalar_steps = Vec::with_capacity(1502);
    scalar_steps.push(Step {
        opcode: 22,
        args: vec![Local(0), Int(1500)],
    });
    for _ in 0..1499 {
        scalar_steps.push(Step {
            opcode: 1,
            args: vec![Local(1), Local(1), Int(1)],
        });
    }
    scalar_steps.push(Step {
        opcode: 26,
        args: vec![Local(1)],
    });
    scalar_steps.push(Step {
        opcode: 26,
        args: vec![Int(-1)],
    });
    let scalar_program = Program::typed(
        vec![SlotType::Bool, SlotType::Int],
        1,
        SlotType::Int,
        scalar_steps,
    )
    .unwrap();
    let scalar_wasm = crate::compile_program(&scalar_program);
    wasmparser::validate(&scalar_wasm).unwrap();

    // 2. 600-slot, 400-instruction resumable function exercises dynamic data_base + 2-level dispatch.
    let mut names = Literals::default();
    let class = names.append(b"Utility").unwrap();
    let method = names.append(b"Wait").unwrap();
    let mut res_steps = Vec::with_capacity(402);
    for _ in 0..200 {
        res_steps.push(Step {
            opcode: 1,
            args: vec![Local(599), Local(599), Int(1)],
        });
    }
    res_steps.push(Step {
        opcode: 25,
        args: vec![
            class,
            method,
            Operand::Discard,
            Operand::FloatBits(0.1f32.to_bits()),
        ],
    });
    for _ in 0..200 {
        res_steps.push(Step {
            opcode: 1,
            args: vec![Local(599), Local(599), Int(1)],
        });
    }
    res_steps.push(Step {
        opcode: 26,
        args: vec![Local(599)],
    });
    let res_program =
        Program::with_literals(vec![SlotType::Int; 600], 1, SlotType::Int, res_steps, names)
            .unwrap();
    let res_wasm = compile_resumable(&res_program);
    wasmparser::validate(&res_wasm).unwrap();
}
