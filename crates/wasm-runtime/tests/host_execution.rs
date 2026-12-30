use papyrus_ir::{IntBody, Literals, Operand, Program, SlotType, Step};
use std::ffi::{c_char, c_void};
use wasm_runtime::host::{HostGuest, HostScalar, PreparedHost, RawHostCallbacks, ScalarKind};

#[test]
fn host_guest_and_prepared_host_run_scalars() {
    let wasm = papyrus_wasm::compile(IntBody::AddConstant(7));
    let mut guest = HostGuest::new(&wasm).expect("valid module");
    assert_eq!(guest.invoke(35).unwrap(), 42);
    assert_eq!(guest.invoke(-7).unwrap(), 0);

    let prepared = PreparedHost::new(&wasm).expect("valid prepared module");
    assert_eq!(prepared.invoke(35).unwrap(), 42);
    let (val, _store_ns, _exec_ns) = prepared.invoke_timed(-10).unwrap();
    assert_eq!(val, -3);
}

#[test]
fn prepared_host_runs_builtin_string_ops() {
    let mut literals = Literals::default();
    let suffix = literals.append(b"!").unwrap();
    let steps = vec![
        Step {
            opcode: 27,
            args: vec![Operand::Local(1), Operand::Local(0), suffix],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Local(1)],
        },
    ];
    let program = Program::with_literals(
        vec![SlotType::String, SlotType::String],
        1,
        SlotType::String,
        steps,
        literals,
    )
    .unwrap();
    let wasm = papyrus_wasm::compile_program(&program);
    let prepared = PreparedHost::new(&wasm).unwrap();

    let arg = HostScalar {
        kind: ScalarKind::String,
        raw_bits: 0,
        str_value: b"skyrim".to_vec(),
    };
    let out = prepared
        .invoke_scalar_timed(&[arg], ScalarKind::String, None)
        .unwrap();
    assert_eq!(out.value.str_value, b"skyrim!");
}

#[test]
fn prepared_host_runs_member_callbacks_and_traps_on_failure() {
    let steps = vec![
        Step {
            opcode: 13,
            args: vec![
                Operand::Member(2, papyrus_ir::Element::Int),
                Operand::Local(0),
            ],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Member(2, papyrus_ir::Element::Int)],
        },
    ];
    let program = Program::typed(vec![SlotType::Int], 1, SlotType::Int, steps).unwrap();
    let wasm = papyrus_wasm::compile_program(&program);
    let prepared = PreparedHost::new(&wasm).unwrap();

    #[derive(Default)]
    struct State {
        index: u32,
        value: i32,
    }

    unsafe extern "C" fn write_i32(ud: *mut c_void, index: u32, value: i32) -> bool {
        let state = unsafe { &mut *(ud.cast::<State>()) };
        state.index = index;
        state.value = value;
        true
    }

    unsafe extern "C" fn read_i32(ud: *mut c_void, index: u32, out: *mut i32) -> bool {
        let state = unsafe { &*(ud.cast::<State>()) };
        if index != 2 {
            return false;
        }
        unsafe { *out = state.value };
        true
    }

    let mut state = State::default();
    let callbacks = RawHostCallbacks {
        user_data: (&mut state as *mut State).cast::<c_void>(),
        write_member_i32: Some(write_i32),
        read_member_i32: Some(read_i32),
        ..Default::default()
    };

    let arg = HostScalar {
        kind: ScalarKind::Int,
        raw_bits: 99,
        str_value: Vec::new(),
    };
    let out = prepared
        .invoke_scalar_timed(&[arg], ScalarKind::Int, Some(&callbacks))
        .unwrap();
    assert_eq!(state.index, 2);
    assert_eq!(state.value, 99);
    assert_eq!(out.value.raw_bits, 99);

    // Missing callback should fail instantiation cleanly.
    let err = prepared.invoke_scalar_timed(
        &[HostScalar {
            kind: ScalarKind::Int,
            raw_bits: 1,
            str_value: Vec::new(),
        }],
        ScalarKind::Int,
        None,
    );
    assert!(err.is_err());
}

#[test]
fn prepared_host_runs_resumable_suspend_and_resume() {
    let mut literals = Literals::default();
    let class = literals.append(b"Helper").unwrap();
    let method = literals.append(b"Compute").unwrap();
    let steps = vec![
        Step {
            opcode: 25,
            args: vec![class, method, Operand::Local(1), Operand::Local(0)],
        },
        Step {
            opcode: 1,
            args: vec![Operand::Local(1), Operand::Local(1), Operand::Int(5)],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Local(1)],
        },
    ];
    let program = Program::with_literals(
        vec![SlotType::Int, SlotType::Int],
        1,
        SlotType::Int,
        steps,
        literals,
    )
    .unwrap();
    let wasm = papyrus_wasm::compile_resumable(&program);
    let prepared = PreparedHost::new(&wasm).unwrap();

    #[derive(Default)]
    struct SuspendLog {
        calls: u32,
        dst_local: i32,
        arg0: u32,
    }

    unsafe extern "C" fn suspend_cb(
        ud: *mut c_void,
        is_static: bool,
        _rk: i32,
        _obj: u32,
        cls_ptr: *const c_char,
        cls_len: usize,
        fn_ptr: *const c_char,
        fn_len: usize,
        args_ptr: *const wasm_runtime::host::RawNativeArg,
        args_len: usize,
        _ret_kind: u32,
        dst_local: i32,
    ) -> bool {
        let log = unsafe { &mut *(ud.cast::<SuspendLog>()) };
        let cls = unsafe { std::slice::from_raw_parts(cls_ptr.cast::<u8>(), cls_len) };
        let func = unsafe { std::slice::from_raw_parts(fn_ptr.cast::<u8>(), fn_len) };
        let args = unsafe { std::slice::from_raw_parts(args_ptr, args_len) };
        if !is_static || cls != b"Helper" || func != b"Compute" || args.len() != 1 {
            return false;
        }
        log.calls += 1;
        log.dst_local = dst_local;
        log.arg0 = args[0].raw_bits;
        true
    }

    let mut log = SuspendLog::default();
    let callbacks = RawHostCallbacks {
        user_data: (&mut log as *mut SuspendLog).cast::<c_void>(),
        suspend_call: Some(suspend_cb),
        ..Default::default()
    };

    let mut snapshot = Vec::new();
    let init = HostScalar {
        kind: ScalarKind::Int,
        raw_bits: 12,
        str_value: Vec::new(),
    };
    let (status0, _) = prepared
        .invoke_resumable_step(
            &mut snapshot,
            1028,
            &[init],
            -1,
            None,
            ScalarKind::Int,
            Some(&callbacks),
        )
        .unwrap();
    assert_eq!(status0, 1);
    assert_eq!(log.calls, 1);
    assert_eq!(log.dst_local, 1);
    assert_eq!(log.arg0, 12);

    let resume = HostScalar {
        kind: ScalarKind::Int,
        raw_bits: 37,
        str_value: Vec::new(),
    };
    let (status1, ret) = prepared
        .invoke_resumable_step(
            &mut snapshot,
            1028,
            &[],
            log.dst_local,
            Some(&resume),
            ScalarKind::Int,
            Some(&callbacks),
        )
        .unwrap();
    assert_eq!(status1, 0);
    assert_eq!(ret.raw_bits, 42);
}

#[test]
fn supports_none_local_slot_void_return_and_wrapping_compare() {
    // 1. Wrapping comparison: i32::MAX < -1 evaluates (MAX - -1) = MIN < 0 -> true (1).
    let cmp_steps = vec![
        Step {
            opcode: 16,
            args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Local(2)],
        },
    ];
    let cmp_program = Program::typed(
        vec![SlotType::Int, SlotType::Int, SlotType::Bool],
        2,
        SlotType::Bool,
        cmp_steps,
    )
    .unwrap();
    let cmp_wasm = papyrus_wasm::compile_program(&cmp_program);
    let cmp_host = PreparedHost::new(&cmp_wasm).unwrap();
    let args = [
        HostScalar {
            kind: ScalarKind::Int,
            raw_bits: i32::MAX as u32,
            str_value: Vec::new(),
        },
        HostScalar {
            kind: ScalarKind::Int,
            raw_bits: (-1i32) as u32,
            str_value: Vec::new(),
        },
    ];
    let out = cmp_host
        .invoke_scalar_timed(&args, ScalarKind::Bool, None)
        .unwrap();
    assert_eq!(out.value.raw_bits, 1);

    // 2. ::nonevar local slot used as discarded call destination in a void function.
    let mut literals = Literals::default();
    let class = literals.append(b"Utility").unwrap();
    let method = literals.append(b"Wait").unwrap();
    let void_steps = vec![
        Step {
            opcode: 25,
            args: vec![
                class,
                method,
                Operand::Local(0),
                Operand::FloatBits(0.1f32.to_bits()),
            ],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Discard],
        },
    ];
    let void_program = Program::with_literals(
        vec![SlotType::None],
        0,
        SlotType::None,
        void_steps,
        literals,
    )
    .unwrap();
    let void_wasm = papyrus_wasm::compile_resumable(&void_program);
    let void_host = PreparedHost::new(&void_wasm).unwrap();

    unsafe extern "C" fn accept_wait(
        _ud: *mut c_void,
        is_static: bool,
        _rk: i32,
        _obj: u32,
        _cls_ptr: *const c_char,
        _cls_len: usize,
        _fn_ptr: *const c_char,
        _fn_len: usize,
        _args_ptr: *const wasm_runtime::host::RawNativeArg,
        args_len: usize,
        ret_kind: u32,
        dst_local: i32,
    ) -> bool {
        is_static && args_len == 1 && ret_kind == ScalarKind::None as u32 && dst_local == -1
    }

    let callbacks = RawHostCallbacks {
        suspend_call: Some(accept_wait),
        ..Default::default()
    };
    let mut snapshot = Vec::new();
    let (status0, _) = void_host
        .invoke_resumable_step(
            &mut snapshot,
            1028,
            &[],
            -1,
            None,
            ScalarKind::None,
            Some(&callbacks),
        )
        .unwrap();
    assert_eq!(status0, 1);
    let (status1, _) = void_host
        .invoke_resumable_step(
            &mut snapshot,
            1028,
            &[],
            -1,
            None,
            ScalarKind::None,
            Some(&callbacks),
        )
        .unwrap();
    assert_eq!(status1, 0);
}
