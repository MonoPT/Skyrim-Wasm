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

#[test]
fn casts_and_truthiness_match_openpapyrus_semantics() {
    let cast_steps = || {
        vec![
            Step {
                opcode: 14,
                args: vec![Operand::Local(1), Operand::Local(0)],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Local(1)],
            },
        ]
    };

    // 1. Int, Float, Bool, None, and Object -> String casts.
    {
        let int_to_str = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::Int, SlotType::String],
                1,
                SlotType::String,
                cast_steps(),
            )
            .unwrap(),
        ))
        .unwrap();
        let out = int_to_str
            .invoke_scalar_timed(
                &[HostScalar {
                    kind: ScalarKind::Int,
                    raw_bits: (-42i32) as u32,
                    str_value: Vec::new(),
                }],
                ScalarKind::String,
                None,
            )
            .unwrap();
        assert_eq!(out.value.str_value, b"-42");

        let float_to_str = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::Float, SlotType::String],
                1,
                SlotType::String,
                cast_steps(),
            )
            .unwrap(),
        ))
        .unwrap();
        let out = float_to_str
            .invoke_scalar_timed(
                &[HostScalar {
                    kind: ScalarKind::Float,
                    raw_bits: 1.5f32.to_bits(),
                    str_value: Vec::new(),
                }],
                ScalarKind::String,
                None,
            )
            .unwrap();
        assert_eq!(out.value.str_value, b"1.500000");

        let bool_to_str = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::Bool, SlotType::String],
                1,
                SlotType::String,
                cast_steps(),
            )
            .unwrap(),
        ))
        .unwrap();
        for (raw, expected) in [(1u32, b"True".as_slice()), (0u32, b"False".as_slice())] {
            let out = bool_to_str
                .invoke_scalar_timed(
                    &[HostScalar {
                        kind: ScalarKind::Bool,
                        raw_bits: raw,
                        str_value: Vec::new(),
                    }],
                    ScalarKind::String,
                    None,
                )
                .unwrap();
            assert_eq!(out.value.str_value, expected);
        }

        let none_to_str = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::String],
                0,
                SlotType::String,
                vec![
                    Step {
                        opcode: 14,
                        args: vec![Operand::Local(0), Operand::Null],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(0)],
                    },
                ],
            )
            .unwrap(),
        ))
        .unwrap();
        let out = none_to_str
            .invoke_scalar_timed(&[], ScalarKind::String, None)
            .unwrap();
        assert_eq!(out.value.str_value, b"None");

        unsafe extern "C" fn obj_to_str_cb(
            _ud: *mut c_void,
            handle: i32,
            out_buf: *mut c_char,
            out_cap: usize,
            out_len: *mut usize,
        ) -> bool {
            let text = if handle == 0 {
                b"None".as_slice()
            } else {
                b"[Actor <0x14>]".as_slice()
            };
            if text.len() > out_cap {
                return false;
            }
            unsafe {
                std::ptr::copy_nonoverlapping(text.as_ptr(), out_buf.cast::<u8>(), text.len());
                *out_len = text.len();
            }
            true
        }
        let obj_to_str = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::Object, SlotType::String],
                1,
                SlotType::String,
                cast_steps(),
            )
            .unwrap(),
        ))
        .unwrap();
        let callbacks = RawHostCallbacks {
            obj_to_str: Some(obj_to_str_cb),
            ..Default::default()
        };
        let out = obj_to_str
            .invoke_scalar_timed(
                &[HostScalar {
                    kind: ScalarKind::Object,
                    raw_bits: 7,
                    str_value: Vec::new(),
                }],
                ScalarKind::String,
                Some(&callbacks),
            )
            .unwrap();
        assert_eq!(out.value.str_value, b"[Actor <0x14>]");
    }

    // 2. String -> Int and String -> Float (OpenPapyrus strtol/strtod tolerance).
    {
        let str_to_int = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::String, SlotType::Int],
                1,
                SlotType::Int,
                cast_steps(),
            )
            .unwrap(),
        ))
        .unwrap();
        for (text, expected) in [
            (b" 42abc".as_slice(), 42i32),
            (b"-17".as_slice(), -17),
            (b"+99".as_slice(), 99),
            (b"garbage".as_slice(), 0),
            (b"".as_slice(), 0),
            (b"999999999999".as_slice(), i32::MAX),
            (b"-999999999999".as_slice(), i32::MIN),
        ] {
            let out = str_to_int
                .invoke_scalar_timed(
                    &[HostScalar {
                        kind: ScalarKind::String,
                        raw_bits: 0,
                        str_value: text.to_vec(),
                    }],
                    ScalarKind::Int,
                    None,
                )
                .unwrap();
            assert_eq!(out.value.raw_bits as i32, expected);
        }

        let str_to_float = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::String, SlotType::Float],
                1,
                SlotType::Float,
                cast_steps(),
            )
            .unwrap(),
        ))
        .unwrap();
        for (text, expected) in [
            (b" -3.25xyz".as_slice(), -3.25f32),
            (b"1.5e2".as_slice(), 150.0f32),
            (b"garbage".as_slice(), 0.0f32),
            (b"".as_slice(), 0.0f32),
        ] {
            let out = str_to_float
                .invoke_scalar_timed(
                    &[HostScalar {
                        kind: ScalarKind::String,
                        raw_bits: 0,
                        str_value: text.to_vec(),
                    }],
                    ScalarKind::Float,
                    None,
                )
                .unwrap();
            assert!((f32::from_bits(out.value.raw_bits) - expected).abs() < 1e-5);
        }
    }

    // 3. Object -> Object 3-arg CAST and Null -> Object cast.
    {
        let mut literals = Literals::default();
        let target_type = literals.append(b"Actor").unwrap();
        let program = Program::with_literals(
            vec![SlotType::Object, SlotType::Object],
            1,
            SlotType::Object,
            vec![
                Step {
                    opcode: 14,
                    args: vec![Operand::Local(1), Operand::Local(0), target_type],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Local(1)],
                },
            ],
            literals,
        )
        .unwrap();
        let host = PreparedHost::new(&papyrus_wasm::compile_program(&program)).unwrap();
        unsafe extern "C" fn obj_cast_cb(
            _ud: *mut c_void,
            handle: i32,
            type_ptr: *const c_char,
            type_len: usize,
            out_handle: *mut i32,
        ) -> bool {
            let name = unsafe { std::slice::from_raw_parts(type_ptr.cast::<u8>(), type_len) };
            unsafe {
                *out_handle = if handle == 11 && name == b"Actor" {
                    22
                } else {
                    0
                };
            }
            true
        }
        let callbacks = RawHostCallbacks {
            obj_cast: Some(obj_cast_cb),
            ..Default::default()
        };
        let ok = host
            .invoke_scalar_timed(
                &[HostScalar {
                    kind: ScalarKind::Object,
                    raw_bits: 11,
                    str_value: Vec::new(),
                }],
                ScalarKind::Object,
                Some(&callbacks),
            )
            .unwrap();
        assert_eq!(ok.value.raw_bits, 22);
        let fail = host
            .invoke_scalar_timed(
                &[HostScalar {
                    kind: ScalarKind::Object,
                    raw_bits: 12,
                    str_value: Vec::new(),
                }],
                ScalarKind::Object,
                Some(&callbacks),
            )
            .unwrap();
        assert_eq!(fail.value.raw_bits, 0);
    }

    // 4. Truthiness in NOT, CAST -> Bool, and JMPF for Float, String, Object, Array, and None.
    {
        // Float truthiness uses |v| >= 0.0001f (CommonLibSSE-OpenPapyrus Variable.cpp:236).
        let float_bool = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::Float, SlotType::Bool],
                1,
                SlotType::Bool,
                vec![
                    Step {
                        opcode: 14,
                        args: vec![Operand::Local(1), Operand::Local(0)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(1)],
                    },
                ],
            )
            .unwrap(),
        ))
        .unwrap();
        for (value, expected) in [
            (0.0f32, 0u32),
            (0.00001f32, 0),
            (-0.00009f32, 0),
            (0.0001f32, 1),
            (-0.0001f32, 1),
            (f32::NAN, 0),
        ] {
            let out = float_bool
                .invoke_scalar_timed(
                    &[HostScalar {
                        kind: ScalarKind::Float,
                        raw_bits: value.to_bits(),
                        str_value: Vec::new(),
                    }],
                    ScalarKind::Bool,
                    None,
                )
                .unwrap();
            assert_eq!(out.value.raw_bits, expected);
        }

        // String truthiness via NOT: empty string is falsy -> NOT "" == 1; "x" -> 0.
        let str_not = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::String, SlotType::Bool],
                1,
                SlotType::Bool,
                vec![
                    Step {
                        opcode: 10,
                        args: vec![Operand::Local(1), Operand::Local(0)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(1)],
                    },
                ],
            )
            .unwrap(),
        ))
        .unwrap();
        for (text, expected) in [(b"".as_slice(), 1u32), (b"hi".as_slice(), 0u32)] {
            let out = str_not
                .invoke_scalar_timed(
                    &[HostScalar {
                        kind: ScalarKind::String,
                        raw_bits: 0,
                        str_value: text.to_vec(),
                    }],
                    ScalarKind::Bool,
                    None,
                )
                .unwrap();
            assert_eq!(out.value.raw_bits, expected);
        }

        // Array truthiness via JMPF: empty array is falsy (length == 0), non-empty is truthy.
        let arr_branch = PreparedHost::new(&papyrus_wasm::compile_program(
            &Program::typed(
                vec![SlotType::Array(papyrus_ir::Element::Int)],
                1,
                SlotType::Int,
                vec![
                    Step {
                        opcode: 22,
                        args: vec![Operand::Local(0), Operand::Int(2)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Int(10)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Int(20)],
                    },
                ],
            )
            .unwrap(),
        ))
        .unwrap();
        unsafe extern "C" fn arr_len_cb(_ud: *mut c_void, handle: i32, out_len: *mut i32) -> bool {
            unsafe {
                *out_len = match handle {
                    1 => 0,
                    2 => 3,
                    _ => 0,
                };
            }
            true
        }
        let callbacks = RawHostCallbacks {
            array_length: Some(arr_len_cb),
            ..Default::default()
        };
        for (handle, expected) in [(0u32, 20u32), (1, 20), (2, 10)] {
            let out = arr_branch
                .invoke_scalar_timed(
                    &[HostScalar {
                        kind: ScalarKind::Array,
                        raw_bits: handle,
                        str_value: Vec::new(),
                    }],
                    ScalarKind::Int,
                    Some(&callbacks),
                )
                .unwrap();
            assert_eq!(out.value.raw_bits, expected);
        }
    }
}

#[test]
fn null_operand_reserved_members_and_array_equality() {
    // 1. mem(0) (`self`) is read-only; write must be rejected by IR validation.
    let bad_self_write = Program::typed(
        vec![SlotType::Object],
        1,
        SlotType::Object,
        vec![
            Step {
                opcode: 13,
                args: vec![
                    Operand::Member(0, papyrus_ir::Element::Object),
                    Operand::Local(0),
                ],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Local(0)],
            },
        ],
    );
    assert!(bad_self_write.is_none());

    // 2. mem(0) read returns self handle; mem(1) (`::State`) reads and writes string state.
    let mut literals = Literals::default();
    let new_state = literals.append(b"Busy").unwrap();
    let member_prog = Program::with_literals(
        vec![SlotType::Object, SlotType::String],
        0,
        SlotType::String,
        vec![
            Step {
                opcode: 13,
                args: vec![
                    Operand::Local(0),
                    Operand::Member(0, papyrus_ir::Element::Object),
                ],
            },
            Step {
                opcode: 13,
                args: vec![Operand::Member(1, papyrus_ir::Element::String), new_state],
            },
            Step {
                opcode: 13,
                args: vec![
                    Operand::Local(1),
                    Operand::Member(1, papyrus_ir::Element::String),
                ],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Local(1)],
            },
        ],
        literals,
    )
    .unwrap();
    let member_host = PreparedHost::new(&papyrus_wasm::compile_program(&member_prog)).unwrap();

    #[derive(Default)]
    struct MemberState {
        read_self: bool,
        state_name: Vec<u8>,
    }
    unsafe extern "C" fn read_obj_cb(ud: *mut c_void, index: u32, out_handle: *mut i32) -> bool {
        if index != 0 {
            return false;
        }
        let st = unsafe { &mut *(ud.cast::<MemberState>()) };
        st.read_self = true;
        unsafe { *out_handle = 77 };
        true
    }
    unsafe extern "C" fn write_str_cb(
        ud: *mut c_void,
        index: u32,
        ptr: *const c_char,
        len: usize,
    ) -> bool {
        if index != 1 {
            return false;
        }
        let st = unsafe { &mut *(ud.cast::<MemberState>()) };
        st.state_name = unsafe { std::slice::from_raw_parts(ptr.cast::<u8>(), len) }.to_vec();
        true
    }
    unsafe extern "C" fn read_str_cb(
        ud: *mut c_void,
        index: u32,
        out_buf: *mut c_char,
        out_cap: usize,
        out_len: *mut usize,
    ) -> bool {
        if index != 1 {
            return false;
        }
        let st = unsafe { &*(ud.cast::<MemberState>()) };
        if st.state_name.len() > out_cap {
            return false;
        }
        unsafe {
            std::ptr::copy_nonoverlapping(
                st.state_name.as_ptr(),
                out_buf.cast::<u8>(),
                st.state_name.len(),
            );
            *out_len = st.state_name.len();
        }
        true
    }
    let mut member_state = MemberState::default();
    let callbacks = RawHostCallbacks {
        user_data: (&mut member_state as *mut MemberState).cast::<c_void>(),
        read_member_obj: Some(read_obj_cb),
        read_member_str: Some(read_str_cb),
        write_member_str: Some(write_str_cb),
        ..Default::default()
    };
    let out = member_host
        .invoke_scalar_timed(&[], ScalarKind::String, Some(&callbacks))
        .unwrap();
    assert!(member_state.read_self);
    assert_eq!(out.value.str_value, b"Busy");

    // 3. Array CMP_EQ invokes array_eq callback, and Null CMP_EQ checks handle == 0.
    let arr_eq_prog = Program::typed(
        vec![
            SlotType::Array(papyrus_ir::Element::Int),
            SlotType::Array(papyrus_ir::Element::Int),
            SlotType::Bool,
        ],
        2,
        SlotType::Bool,
        vec![
            Step {
                opcode: 15,
                args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Local(2)],
            },
        ],
    )
    .unwrap();
    let arr_eq_host = PreparedHost::new(&papyrus_wasm::compile_program(&arr_eq_prog)).unwrap();

    unsafe extern "C" fn array_eq_cb(
        _ud: *mut c_void,
        lhs: i32,
        rhs: i32,
        out_eq: *mut bool,
    ) -> bool {
        // Treat handle 0 (null) and handle 1 (empty) as equal per OpenPapyrus CompareVariables.
        let eq = lhs == rhs || (lhs <= 1 && rhs <= 1);
        unsafe { *out_eq = eq };
        true
    }
    let arr_callbacks = RawHostCallbacks {
        array_eq: Some(array_eq_cb),
        ..Default::default()
    };
    let out = arr_eq_host
        .invoke_scalar_timed(
            &[
                HostScalar {
                    kind: ScalarKind::Array,
                    raw_bits: 0,
                    str_value: Vec::new(),
                },
                HostScalar {
                    kind: ScalarKind::Array,
                    raw_bits: 1,
                    str_value: Vec::new(),
                },
            ],
            ScalarKind::Bool,
            Some(&arr_callbacks),
        )
        .unwrap();
    assert_eq!(out.value.raw_bits, 1);

    // 4. Null in Object[] ARRAY_SET and ARRAY_FIND passes ScalarKind::Object with raw_bits == 0.
    let arr_null_prog = Program::typed(
        vec![SlotType::Array(papyrus_ir::Element::Object), SlotType::Int],
        1,
        SlotType::Int,
        vec![
            Step {
                opcode: 33,
                args: vec![Operand::Local(0), Operand::Int(1), Operand::Null],
            },
            Step {
                opcode: 34,
                args: vec![
                    Operand::Local(0),
                    Operand::Local(1),
                    Operand::Null,
                    Operand::Int(0),
                ],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Local(1)],
            },
        ],
    )
    .unwrap();
    let arr_null_host = PreparedHost::new(&papyrus_wasm::compile_program(&arr_null_prog)).unwrap();

    #[derive(Default)]
    struct ObjArrLog {
        set_ok: bool,
        find_ok: bool,
    }
    unsafe extern "C" fn obj_arr_set(
        ud: *mut c_void,
        handle: i32,
        idx: i32,
        kind: u32,
        bits: u32,
    ) -> bool {
        let log = unsafe { &mut *(ud.cast::<ObjArrLog>()) };
        log.set_ok = handle == 5 && idx == 1 && kind == ScalarKind::Object as u32 && bits == 0;
        true
    }
    unsafe extern "C" fn obj_arr_find(
        ud: *mut c_void,
        handle: i32,
        kind: u32,
        bits: u32,
        start: i32,
        reverse: bool,
        out_index: *mut i32,
    ) -> bool {
        let log = unsafe { &mut *(ud.cast::<ObjArrLog>()) };
        log.find_ok =
            handle == 5 && kind == ScalarKind::Object as u32 && bits == 0 && start == 0 && !reverse;
        unsafe { *out_index = 1 };
        true
    }
    let mut obj_log = ObjArrLog::default();
    let obj_callbacks = RawHostCallbacks {
        user_data: (&mut obj_log as *mut ObjArrLog).cast::<c_void>(),
        array_set: Some(obj_arr_set),
        array_find: Some(obj_arr_find),
        ..Default::default()
    };
    let out = arr_null_host
        .invoke_scalar_timed(
            &[HostScalar {
                kind: ScalarKind::Array,
                raw_bits: 5,
                str_value: Vec::new(),
            }],
            ScalarKind::Int,
            Some(&obj_callbacks),
        )
        .unwrap();
    assert!(obj_log.set_ok);
    assert!(obj_log.find_ok);
    assert_eq!(out.value.raw_bits, 1);
}

#[test]
fn large_chunked_programs_execute_scalar_and_resumable() {
    // 1. 420-instruction scalar loop spanning multiple 128-instruction chunks:
    //    loops `n` times across chunk boundaries, accumulating +300 per iteration.
    let mut scalar_steps = Vec::with_capacity(306);
    // ip 0: CMP_LT cond(2), i(1), n(0)
    scalar_steps.push(Step {
        opcode: 16,
        args: vec![Operand::Local(2), Operand::Local(1), Operand::Local(0)],
    });
    // ip 1: JMPF cond(2) -> exit (ip 304)
    scalar_steps.push(Step {
        opcode: 22,
        args: vec![Operand::Local(2), Operand::Int(304)],
    });
    // ip 2..302: 300 x (acc(3) = acc(3) + 1) across chunks 0, 1, and 2
    for _ in 0..300 {
        scalar_steps.push(Step {
            opcode: 1,
            args: vec![Operand::Local(3), Operand::Local(3), Operand::Int(1)],
        });
    }
    // ip 302: i(1) = i(1) + 1
    scalar_steps.push(Step {
        opcode: 1,
        args: vec![Operand::Local(1), Operand::Local(1), Operand::Int(1)],
    });
    // ip 303: JMP 0 (cross-chunk backward branch from chunk 2 to chunk 0)
    scalar_steps.push(Step {
        opcode: 20,
        args: vec![Operand::Int(0)],
    });
    // ip 304: RETURN acc(3)
    scalar_steps.push(Step {
        opcode: 26,
        args: vec![Operand::Local(3)],
    });
    let scalar_program = Program::typed(
        vec![SlotType::Int, SlotType::Int, SlotType::Bool, SlotType::Int],
        1,
        SlotType::Int,
        scalar_steps,
    )
    .unwrap();
    let scalar_wasm = papyrus_wasm::compile_program(&scalar_program);
    let scalar_host = PreparedHost::new(&scalar_wasm).unwrap();
    assert_eq!(scalar_host.invoke(0).unwrap(), 0);
    assert_eq!(scalar_host.invoke(5).unwrap(), 1500);

    // 2. 500-slot, 350-instruction resumable function exercising dynamic data_base (> 2560),
    //    2-level dispatch, string literals, and high local preservation across suspension.
    let mut literals = Literals::default();
    let class = literals.append(b"Helper").unwrap();
    let method = literals.append(b"Step").unwrap();
    let mut res_steps = Vec::with_capacity(352);
    for _ in 0..175 {
        res_steps.push(Step {
            opcode: 1,
            args: vec![Operand::Local(499), Operand::Local(499), Operand::Int(1)],
        });
    }
    res_steps.push(Step {
        opcode: 25,
        args: vec![class, method, Operand::Local(498), Operand::Local(499)],
    });
    for _ in 0..174 {
        res_steps.push(Step {
            opcode: 1,
            args: vec![Operand::Local(498), Operand::Local(498), Operand::Int(1)],
        });
    }
    res_steps.push(Step {
        opcode: 1,
        args: vec![
            Operand::Local(498),
            Operand::Local(498),
            Operand::Local(499),
        ],
    });
    res_steps.push(Step {
        opcode: 26,
        args: vec![Operand::Local(498)],
    });
    let res_program = Program::with_literals(
        vec![SlotType::Int; 500],
        1,
        SlotType::Int,
        res_steps,
        literals,
    )
    .unwrap();
    let res_wasm = papyrus_wasm::compile_resumable(&res_program);
    let res_host = PreparedHost::new(&res_wasm).unwrap();

    #[derive(Default)]
    struct BigSuspend {
        saw_call: bool,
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
        let log = unsafe { &mut *(ud.cast::<BigSuspend>()) };
        let cls = unsafe { std::slice::from_raw_parts(cls_ptr.cast::<u8>(), cls_len) };
        let func = unsafe { std::slice::from_raw_parts(fn_ptr.cast::<u8>(), fn_len) };
        let args = unsafe { std::slice::from_raw_parts(args_ptr, args_len) };
        if !is_static || cls != b"Helper" || func != b"Step" || args.len() != 1 {
            return false;
        }
        log.saw_call = true;
        log.dst_local = dst_local;
        log.arg0 = args[0].raw_bits;
        true
    }
    let mut big = BigSuspend::default();
    let callbacks = RawHostCallbacks {
        user_data: (&mut big as *mut BigSuspend).cast::<c_void>(),
        suspend_call: Some(suspend_cb),
        ..Default::default()
    };
    let mut snapshot = Vec::new();
    let (s0, _) = res_host
        .invoke_resumable_step(
            &mut snapshot,
            1028,
            &[HostScalar {
                kind: ScalarKind::Int,
                raw_bits: 0,
                str_value: Vec::new(),
            }],
            -1,
            None,
            ScalarKind::Int,
            Some(&callbacks),
        )
        .unwrap();
    assert_eq!(s0, 1);
    assert!(big.saw_call);
    assert_eq!(big.dst_local, 498);
    assert_eq!(big.arg0, 175);

    let (s1, ret) = res_host
        .invoke_resumable_step(
            &mut snapshot,
            1028,
            &[],
            big.dst_local,
            Some(&HostScalar {
                kind: ScalarKind::Int,
                raw_bits: 1000,
                str_value: Vec::new(),
            }),
            ScalarKind::Int,
            Some(&callbacks),
        )
        .unwrap();
    assert_eq!(s1, 0);
    // 1000 (resume value) + 174 (post-suspend adds) + 175 (preserved slot 499) = 1349.
    assert_eq!(ret.raw_bits, 1349);
}

#[test]
fn pooled_instance_pre_isolates_memory_and_supports_concurrent_calls() {
    use std::sync::Arc;
    use std::thread;

    let mut literals = Literals::default();
    let suffix = literals.append(b"!").unwrap();
    let program = Program::with_literals(
        vec![SlotType::String, SlotType::String],
        1,
        SlotType::String,
        vec![
            Step {
                opcode: 27,
                args: vec![Operand::Local(1), Operand::Local(0), suffix],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Local(1)],
            },
        ],
        literals,
    )
    .unwrap();
    let wasm = papyrus_wasm::compile_program(&program);
    let host = Arc::new(PreparedHost::new(&wasm).unwrap());

    // Run 8 concurrent threads x 50 calls each to verify pooled memory zeroing and Send+Sync.
    let mut handles = Vec::new();
    for tid in 0..8u32 {
        let h = Arc::clone(&host);
        handles.push(thread::spawn(move || {
            for iter in 0..50u32 {
                let input = format!("t{tid}_i{iter}");
                let expected = format!("{input}!");
                let out = h
                    .invoke_scalar_timed(
                        &[HostScalar {
                            kind: ScalarKind::String,
                            raw_bits: 0,
                            str_value: input.into_bytes(),
                        }],
                        ScalarKind::String,
                        None,
                    )
                    .unwrap();
                assert_eq!(out.value.str_value, expected.as_bytes());
            }
        }));
    }
    for handle in handles {
        handle.join().unwrap();
    }
}
