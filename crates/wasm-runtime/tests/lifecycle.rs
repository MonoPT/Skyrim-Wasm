use papyrus_ir::{Literals, Operand, Program, SlotType, Step};
use wasm_runtime::{Failure, Outcome, SAVE_SIZE, Session};

fn guest(method: &[u8], waits: usize) -> Vec<u8> {
    use Operand::{Discard, FloatBits, Int, Local};
    let mut names = Literals::default();
    let utility = names.append(b"Utility").unwrap();
    let function = names.append(method).unwrap();
    let mut steps = vec![Step {
        opcode: 5,
        args: vec![Local(1), Local(0), Int(3)],
    }];
    for _ in 0..waits {
        steps.push(Step {
            opcode: 25,
            args: vec![utility, function, Discard, FloatBits(5.0_f32.to_bits())],
        });
    }
    steps.push(Step {
        opcode: 1,
        args: vec![Local(1), Local(1), Int(7)],
    });
    steps.push(Step {
        opcode: 26,
        args: vec![Local(1)],
    });
    let program =
        Program::with_literals(vec![SlotType::Int; 2], 1, SlotType::Int, steps, names).unwrap();
    papyrus_wasm::compile_resumable(&program)
}

fn ticket(outcome: Outcome) -> u64 {
    let Outcome::Wait { ticket, seconds } = outcome else {
        panic!("expected a suspended guest")
    };
    assert_eq!(seconds, 5.0);
    ticket
}

#[test]
fn wait_resumes_once_and_preserves_locals() {
    let mut session = Session::new(&guest(b"Wait", 1), 10000).unwrap();
    let first = ticket(session.start(16).unwrap());
    assert_eq!(session.start(16), Err(Failure::Stale));
    assert_eq!(session.resume(first), Ok(Outcome::Done(55)));
    assert_eq!(session.resume(first), Err(Failure::Stale));
    assert_eq!(session.cancel(first), Err(Failure::Stale));
}

#[test]
fn rebuilding_a_store_preserves_the_exact_execution_budget() {
    let module = guest(b"Wait", 1);
    let mut limited = Session::new(&module, 1).unwrap();
    assert_eq!(limited.start(16), Err(Failure::Budget));

    let mut session = Session::new(&module, 1000).unwrap();
    let first = ticket(session.start(16).unwrap());
    let image = session.save(first).unwrap();

    let restored = ticket(session.reload(&image).unwrap());
    let saved_again = session.save(restored).unwrap();

    // The ticket changes on reload. Fuel, duration and memory must be identical.
    assert_ne!(first, restored);
    assert_eq!(image[12..], saved_again[12..]);

    let final_ticket = ticket(session.reload(&saved_again).unwrap());
    assert_eq!(session.resume(final_ticket), Ok(Outcome::Done(55)));
}

#[test]
fn reload_retires_old_completions_and_preserves_fuel() {
    let mut session = Session::new(&guest(b"Wait", 2), 10000).unwrap();
    let original = ticket(session.start(16).unwrap());
    let image = session.save(original).unwrap();
    assert_eq!(image.len(), SAVE_SIZE);
    assert_eq!(session.resume(original), Err(Failure::Stale));
    let mut damaged = image.clone();
    damaged[1040] ^= 1;
    assert_eq!(session.reload(&damaged), Err(Failure::BadSave));
    assert_eq!(session.reload(&image[1..]), Err(Failure::BadSave));
    let restored = ticket(session.reload(&image).unwrap());
    assert_ne!(original, restored);
    assert_eq!(session.reload(&image), Err(Failure::Stale));
    assert_eq!(session.resume(original), Err(Failure::Stale));
    let second = ticket(session.resume(restored).unwrap());
    assert_eq!(session.resume(restored), Err(Failure::Stale));
    let later = session.save(second).unwrap();
    let remaining = |bytes: &[u8]| u64::from_le_bytes(bytes[12..20].try_into().unwrap());
    assert!(remaining(&later) < remaining(&image));
    assert_eq!(session.reload(&image), Err(Failure::BadSave));
    let final_ticket = ticket(session.reload(&later).unwrap());
    assert_eq!(session.resume(final_ticket), Ok(Outcome::Done(55)));
}

#[test]
fn cancellation_and_foreign_tickets_do_not_resume() {
    let module = guest(b"Wait", 1);
    let mut a = Session::new(&module, 10000).unwrap();
    let mut b = Session::new(&module, 10000).unwrap();
    let first = ticket(a.start(1).unwrap());
    let second = ticket(b.start(2).unwrap());
    assert_eq!(b.resume(first), Err(Failure::Stale));
    assert_eq!(a.cancel(first), Ok(()));
    assert_eq!(a.resume(first), Err(Failure::Stale));
    assert_eq!(a.save(first), Err(Failure::Stale));
    assert_eq!(b.resume(second), Ok(Outcome::Done(13)));
}

#[test]
fn traps_and_budget_exhaustion_are_terminal() {
    let mut denied = Session::new(&guest(b"Other", 1), 10000).unwrap();
    assert_eq!(denied.start(1), Err(Failure::Trap));
    assert_eq!(denied.start(1), Err(Failure::Stale));
    let program = Program::new(
        vec![SlotType::Int],
        vec![
            Step {
                opcode: 20,
                args: vec![Operand::Int(0)],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Local(0)],
            },
        ],
    )
    .unwrap();
    let mut looping = Session::new(&papyrus_wasm::compile_resumable(&program), 1000).unwrap();
    assert_eq!(looping.start(1), Err(Failure::Budget));
    assert_eq!(looping.start(1), Err(Failure::Stale));
    assert!(matches!(
        Session::new(&[0; 10], 1000),
        Err(Failure::InvalidModule)
    ));
}
