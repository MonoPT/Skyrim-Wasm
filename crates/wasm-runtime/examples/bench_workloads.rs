//! Standalone workload benchmark for `wasm-runtime` (`PreparedHost`).
//!
//! Measures cold compile + warmed steady-state execution across six workloads,
//! separating store/instantiation setup (`store_ns`) from inner Wasm execution
//! (`exec_ns`). Run in release mode:
//!   cargo run --release -p wasm-runtime --example bench_workloads

use papyrus_ir::{Element, IntBody, Literals, Operand, Program, SlotType, Step};
use std::ffi::{c_char, c_void};
use std::time::Instant;
use wasm_runtime::host::{HostScalar, PreparedHost, RawHostCallbacks, ScalarKind};

const WARMUP_ITERS: usize = 200;
const SAMPLE_COUNT: usize = 2000;

struct Stats {
    min: u64,
    p50: u64,
    p95: u64,
    p99: u64,
    max: u64,
    mean: f64,
}

fn summarize(samples: &mut [u64]) -> Stats {
    samples.sort_unstable();
    let n = samples.len();
    let sum: u128 = samples.iter().map(|&v| u128::from(v)).sum();
    let pct = |p: usize| samples[((n - 1) * p) / 100];
    Stats {
        min: samples[0],
        p50: pct(50),
        p95: pct(95),
        p99: pct(99),
        max: samples[n - 1],
        mean: (sum as f64) / (n as f64),
    }
}

fn print_row(name: &str, store: &Stats, exec: &Stats, total: &Stats) {
    println!(
        "{name:<26} | store p50={:>6.2}us p95={:>6.2}us p99={:>6.2}us | exec p50={:>6.2}us p95={:>6.2}us | total p50={:>6.2}us mean={:>6.2}us (min={:.2} max={:.2})",
        store.p50 as f64 / 1000.0,
        store.p95 as f64 / 1000.0,
        store.p99 as f64 / 1000.0,
        exec.p50 as f64 / 1000.0,
        exec.p95 as f64 / 1000.0,
        total.p50 as f64 / 1000.0,
        total.mean / 1000.0,
        total.min as f64 / 1000.0,
        total.max as f64 / 1000.0,
    );
}

fn bench_scalar<F>(name: &str, mut run_once: F)
where
    F: FnMut() -> (u64, u64),
{
    for _ in 0..WARMUP_ITERS {
        let _ = run_once();
    }
    let mut store_samples = Vec::with_capacity(SAMPLE_COUNT);
    let mut exec_samples = Vec::with_capacity(SAMPLE_COUNT);
    let mut total_samples = Vec::with_capacity(SAMPLE_COUNT);
    for _ in 0..SAMPLE_COUNT {
        let t0 = Instant::now();
        let (store_ns, exec_ns) = run_once();
        let total_ns = t0.elapsed().as_nanos() as u64;
        store_samples.push(store_ns);
        exec_samples.push(exec_ns);
        total_samples.push(total_ns);
    }
    let store = summarize(&mut store_samples);
    let exec = summarize(&mut exec_samples);
    let total = summarize(&mut total_samples);
    print_row(name, &store, &exec, &total);
}

fn build_sum_loop() -> Vec<u8> {
    // Int Sum(Int n): acc = 0; i = 0; while i < n { acc += i; i += 1 }; return acc
    let steps = vec![
        Step {
            opcode: 16,
            args: vec![Operand::Local(3), Operand::Local(2), Operand::Local(0)],
        },
        Step {
            opcode: 22,
            args: vec![Operand::Local(3), Operand::Int(5)],
        },
        Step {
            opcode: 1,
            args: vec![Operand::Local(1), Operand::Local(1), Operand::Local(2)],
        },
        Step {
            opcode: 1,
            args: vec![Operand::Local(2), Operand::Local(2), Operand::Int(1)],
        },
        Step {
            opcode: 20,
            args: vec![Operand::Int(0)],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Local(1)],
        },
    ];
    let program = Program::typed(
        vec![SlotType::Int, SlotType::Int, SlotType::Int, SlotType::Bool],
        1,
        SlotType::Int,
        steps,
    )
    .unwrap();
    papyrus_wasm::compile_program(&program)
}

fn build_array_sum_loop() -> Vec<u8> {
    // Int ArraySum(Int[] arr): len = arr.Length; i = 0; acc = 0;
    // while i < len { v = arr[i]; acc += v; i += 1 }; return acc
    let steps = vec![
        Step {
            opcode: 31,
            args: vec![Operand::Local(1), Operand::Local(0)],
        },
        Step {
            opcode: 16,
            args: vec![Operand::Local(5), Operand::Local(2), Operand::Local(1)],
        },
        Step {
            opcode: 22,
            args: vec![Operand::Local(5), Operand::Int(7)],
        },
        Step {
            opcode: 32,
            args: vec![Operand::Local(4), Operand::Local(0), Operand::Local(2)],
        },
        Step {
            opcode: 1,
            args: vec![Operand::Local(3), Operand::Local(3), Operand::Local(4)],
        },
        Step {
            opcode: 1,
            args: vec![Operand::Local(2), Operand::Local(2), Operand::Int(1)],
        },
        Step {
            opcode: 20,
            args: vec![Operand::Int(1)],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Local(3)],
        },
    ];
    let program = Program::typed(
        vec![
            SlotType::Array(Element::Int),
            SlotType::Int,
            SlotType::Int,
            SlotType::Int,
            SlotType::Int,
            SlotType::Bool,
        ],
        1,
        SlotType::Int,
        steps,
    )
    .unwrap();
    papyrus_wasm::compile_program(&program)
}

fn build_string_loop() -> Vec<u8> {
    // String RepeatAppend(String prefix, Int n):
    // out = prefix; i = 0; while i < n { out = out + "ab"; i += 1 }; return out
    let mut literals = Literals::default();
    let chunk = literals.append(b"ab").unwrap();
    let steps = vec![
        Step {
            opcode: 13,
            args: vec![Operand::Local(2), Operand::Local(0)],
        },
        Step {
            opcode: 16,
            args: vec![Operand::Local(4), Operand::Local(3), Operand::Local(1)],
        },
        Step {
            opcode: 22,
            args: vec![Operand::Local(4), Operand::Int(6)],
        },
        Step {
            opcode: 27,
            args: vec![Operand::Local(2), Operand::Local(2), chunk],
        },
        Step {
            opcode: 1,
            args: vec![Operand::Local(3), Operand::Local(3), Operand::Int(1)],
        },
        Step {
            opcode: 20,
            args: vec![Operand::Int(1)],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Local(2)],
        },
    ];
    let program = Program::with_literals(
        vec![
            SlotType::String,
            SlotType::Int,
            SlotType::String,
            SlotType::Int,
            SlotType::Bool,
        ],
        2,
        SlotType::String,
        steps,
        literals,
    )
    .unwrap();
    papyrus_wasm::compile_program(&program)
}

fn build_member_loop() -> Vec<u8> {
    // Int BumpMember(Int n): i = 0; while i < n { mem(2) = mem(2) + 1; i += 1 }; return mem(2)
    let mem2 = Operand::Member(2, Element::Int);
    let steps = vec![
        Step {
            opcode: 16,
            args: vec![Operand::Local(2), Operand::Local(1), Operand::Local(0)],
        },
        Step {
            opcode: 22,
            args: vec![Operand::Local(2), Operand::Int(6)],
        },
        Step {
            opcode: 1,
            args: vec![Operand::Local(3), mem2, Operand::Int(1)],
        },
        Step {
            opcode: 13,
            args: vec![mem2, Operand::Local(3)],
        },
        Step {
            opcode: 1,
            args: vec![Operand::Local(1), Operand::Local(1), Operand::Int(1)],
        },
        Step {
            opcode: 20,
            args: vec![Operand::Int(0)],
        },
        Step {
            opcode: 26,
            args: vec![mem2],
        },
    ];
    let program = Program::typed(
        vec![SlotType::Int, SlotType::Int, SlotType::Bool, SlotType::Int],
        1,
        SlotType::Int,
        steps,
    )
    .unwrap();
    papyrus_wasm::compile_program(&program)
}

fn build_single_member_read() -> Vec<u8> {
    let program = Program::typed(
        vec![],
        0,
        SlotType::Int,
        vec![Step {
            opcode: 26,
            args: vec![Operand::Member(2, Element::Int)],
        }],
    )
    .unwrap();
    papyrus_wasm::compile_program(&program)
}

fn build_resumable_wait() -> Vec<u8> {
    let mut literals = Literals::default();
    let cls = literals.append(b"Helper").unwrap();
    let method = literals.append(b"Compute").unwrap();
    let steps = vec![
        Step {
            opcode: 25,
            args: vec![cls, method, Operand::Local(1), Operand::Local(0)],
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
    papyrus_wasm::compile_resumable(&program)
}

fn main() {
    println!(
        "Standalone wasm-runtime benchmark (warmup={WARMUP_ITERS}, samples={SAMPLE_COUNT}, release)"
    );
    println!("{}", "-".repeat(138));

    // 1. Minimal single-call (zero imports, zero memory)
    let add_wasm = papyrus_wasm::compile(IntBody::AddConstant(7));
    let add_host = PreparedHost::new(&add_wasm).unwrap();
    assert_eq!(add_host.invoke(35).unwrap(), 42);
    let add_arg = [HostScalar {
        kind: ScalarKind::Int,
        raw_bits: 35,
        str_value: Vec::new(),
    }];
    bench_scalar("single_add_no_imports", || {
        let out = add_host
            .invoke_scalar_timed(&add_arg, ScalarKind::Int, None)
            .unwrap();
        assert_eq!(out.value.raw_bits, 42);
        (out.store_ns, out.exec_ns)
    });

    // 2. Single callback call (1 import, isolates Linker/InstancePre cost)
    let mem_read_wasm = build_single_member_read();
    let mem_read_host = PreparedHost::new(&mem_read_wasm).unwrap();
    unsafe extern "C" fn read_const(_ud: *mut c_void, _idx: u32, out: *mut i32) -> bool {
        unsafe { *out = 123 };
        true
    }
    let read_cb = RawHostCallbacks {
        read_member_i32: Some(read_const),
        ..Default::default()
    };
    assert_eq!(
        mem_read_host
            .invoke_scalar_timed(&[], ScalarKind::Int, Some(&read_cb))
            .unwrap()
            .value
            .raw_bits,
        123
    );
    bench_scalar("single_member_read", || {
        let out = mem_read_host
            .invoke_scalar_timed(&[], ScalarKind::Int, Some(&read_cb))
            .unwrap();
        assert_eq!(out.value.raw_bits, 123);
        (out.store_ns, out.exec_ns)
    });

    // 3. Tight math loop: Sum(1000)
    let sum_wasm = build_sum_loop();
    let sum_host = PreparedHost::new(&sum_wasm).unwrap();
    assert_eq!(sum_host.invoke(1000).unwrap(), 499_500);
    let sum_arg = [HostScalar {
        kind: ScalarKind::Int,
        raw_bits: 1000,
        str_value: Vec::new(),
    }];
    bench_scalar("math_sum_loop_1000", || {
        let out = sum_host
            .invoke_scalar_timed(&sum_arg, ScalarKind::Int, None)
            .unwrap();
        assert_eq!(out.value.raw_bits, 499_500);
        (out.store_ns, out.exec_ns)
    });

    // 4. Array loop: ArraySum(200) via host callbacks
    let arr_wasm = build_array_sum_loop();
    let arr_host = PreparedHost::new(&arr_wasm).unwrap();
    let array_data: Vec<i32> = (1..=200).collect();
    unsafe extern "C" fn arr_len(ud: *mut c_void, _h: i32, out: *mut i32) -> bool {
        let data = unsafe { &*(ud.cast::<Vec<i32>>()) };
        unsafe { *out = data.len() as i32 };
        true
    }
    unsafe extern "C" fn arr_get(
        ud: *mut c_void,
        _h: i32,
        idx: i32,
        _kind: u32,
        out: *mut u32,
    ) -> bool {
        let data = unsafe { &*(ud.cast::<Vec<i32>>()) };
        let Some(&val) = data.get(idx as usize) else {
            return false;
        };
        unsafe { *out = val as u32 };
        true
    }
    let arr_cb = RawHostCallbacks {
        user_data: (&array_data as *const Vec<i32>).cast_mut().cast::<c_void>(),
        array_length: Some(arr_len),
        array_get: Some(arr_get),
        ..Default::default()
    };
    let arr_arg = [HostScalar {
        kind: ScalarKind::Array,
        raw_bits: 1,
        str_value: Vec::new(),
    }];
    assert_eq!(
        arr_host
            .invoke_scalar_timed(&arr_arg, ScalarKind::Int, Some(&arr_cb))
            .unwrap()
            .value
            .raw_bits,
        20_100
    );
    bench_scalar("array_sum_loop_200", || {
        let out = arr_host
            .invoke_scalar_timed(&arr_arg, ScalarKind::Int, Some(&arr_cb))
            .unwrap();
        assert_eq!(out.value.raw_bits, 20_100);
        (out.store_ns, out.exec_ns)
    });

    // 5. String concat loop (50 iterations, uses 64 KiB guest linear memory + string heap)
    let str_wasm = build_string_loop();
    let str_host = PreparedHost::new(&str_wasm).unwrap();
    let str_args = [
        HostScalar {
            kind: ScalarKind::String,
            raw_bits: 0,
            str_value: b"go:".to_vec(),
        },
        HostScalar {
            kind: ScalarKind::Int,
            raw_bits: 50,
            str_value: Vec::new(),
        },
    ];
    let expected_len = 3 + 50 * 2;
    assert_eq!(
        str_host
            .invoke_scalar_timed(&str_args, ScalarKind::String, None)
            .unwrap()
            .value
            .str_value
            .len(),
        expected_len
    );
    bench_scalar("string_concat_loop_50", || {
        let out = str_host
            .invoke_scalar_timed(&str_args, ScalarKind::String, None)
            .unwrap();
        assert_eq!(out.value.str_value.len(), expected_len);
        (out.store_ns, out.exec_ns)
    });

    // 6. Member read/write callback loop (100 iterations = 201 callbacks per call)
    let mem_wasm = build_member_loop();
    let mem_host = PreparedHost::new(&mem_wasm).unwrap();
    let mut counter: i32 = 0;
    unsafe extern "C" fn mem_read(ud: *mut c_void, _idx: u32, out: *mut i32) -> bool {
        unsafe { *out = *(ud.cast::<i32>()) };
        true
    }
    unsafe extern "C" fn mem_write(ud: *mut c_void, _idx: u32, val: i32) -> bool {
        unsafe { *(ud.cast::<i32>()) = val };
        true
    }
    let mem_cb = RawHostCallbacks {
        user_data: (&mut counter as *mut i32).cast::<c_void>(),
        read_member_i32: Some(mem_read),
        write_member_i32: Some(mem_write),
        ..Default::default()
    };
    let mem_arg = [HostScalar {
        kind: ScalarKind::Int,
        raw_bits: 100,
        str_value: Vec::new(),
    }];
    counter = 0;
    assert_eq!(
        mem_host
            .invoke_scalar_timed(&mem_arg, ScalarKind::Int, Some(&mem_cb))
            .unwrap()
            .value
            .raw_bits,
        100
    );
    bench_scalar("member_rw_loop_100", || {
        counter = 0;
        let out = mem_host
            .invoke_scalar_timed(&mem_arg, ScalarKind::Int, Some(&mem_cb))
            .unwrap();
        assert_eq!(out.value.raw_bits, 100);
        (out.store_ns, out.exec_ns)
    });

    // 7. Resumable 2-step suspend + resume (with 64 KiB linear memory snapshot)
    let res_wasm = build_resumable_wait();
    let res_host = PreparedHost::new(&res_wasm).unwrap();
    unsafe extern "C" fn suspend_cb(
        _ud: *mut c_void,
        _is_static: bool,
        _rk: i32,
        _obj: u32,
        _cls_ptr: *const c_char,
        _cls_len: usize,
        _fn_ptr: *const c_char,
        _fn_len: usize,
        _args_ptr: *const wasm_runtime::host::RawNativeArg,
        _args_len: usize,
        _ret_kind: u32,
        _dst_local: i32,
    ) -> bool {
        true
    }
    let res_cb = RawHostCallbacks {
        suspend_call: Some(suspend_cb),
        ..Default::default()
    };
    let init = [HostScalar {
        kind: ScalarKind::Int,
        raw_bits: 12,
        str_value: Vec::new(),
    }];
    let resume_val = HostScalar {
        kind: ScalarKind::Int,
        raw_bits: 37,
        str_value: Vec::new(),
    };
    let mut snapshot = Vec::new();
    bench_scalar("resumable_2step_cycle", || {
        snapshot.clear();
        let t0 = Instant::now();
        let (s0, _) = res_host
            .invoke_resumable_step(
                &mut snapshot,
                1028,
                &init,
                -1,
                None,
                ScalarKind::Int,
                Some(&res_cb),
            )
            .unwrap();
        let (s1, ret) = res_host
            .invoke_resumable_step(
                &mut snapshot,
                1028,
                &[],
                1,
                Some(&resume_val),
                ScalarKind::Int,
                Some(&res_cb),
            )
            .unwrap();
        assert_eq!(s0, 1);
        assert_eq!(s1, 0);
        assert_eq!(ret.raw_bits, 42);
        let total = t0.elapsed().as_nanos() as u64;
        (total, 0)
    });
}
