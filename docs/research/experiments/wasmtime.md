# Standalone Wasmtime investigation

14 December 2026 · [Proposal](../../proposals/README.md) · [PEX findings](skyrim-pex.md)

**Use a separate store for each independently suspended call in the next experiment.** On one Linux thread, a host function could wait while a second store completed a call. This establishes that explicit polling can make progress. It does not show that the Skyrim update thread can safely run guest code or that suspended execution survives a save.

## Protocol

Used the [Wasmtime 48.0.11 x86-64 Linux C API release](https://github.com/bytecodealliance/wasmtime/releases/tag/v48.0.11) with GCC -O2 on an Intel Xeon Platinum 8573C cloud host. The temporary C harness ran seven times in fresh processes with a five-second timeout each. Each process used one engine with fuel accounting enabled, one module declaring a single 64 KiB memory page and two stores. WAT conversion happened before timing. Times use CLOCK_MONOTONIC.

1. Time engine creation and compilation separately. Serialize the module, then time deserialization of that same in-memory buffer with the same engine. Instantiate the restored module twice.
2. Run 100,000 calls returning the constant 42, then 100,000 calls returning 42 through a C host import. Check each result. Both paths create, poll and delete a future per call. Values below include that overhead.
3. Poll a guest calling an async host import. Its continuation initially returns false. While pending, call the constant function on the second store and verify 42. Set the first continuation ready, poll again and verify 42.
4. Give an infinite loop 10,000 fuel units with an async yield interval of 1,000. Count pending polls and verify the out-of-fuel trap. Refill, start a second loop, delete its future after one yield and verify that the same store can complete another call returning 42.

All seven runs passed. Each budgeted loop yielded nine times before trapping. Dropping the suspended future allowed reuse. This does not cancel external work already submitted to a game queue. Fuel measures guest work and cannot interrupt a blocking host function.

The initial synchronous linker instantiation and subsequent synchronous call attempts returned errors with this async import. Using async instantiation and async function calls succeeded. The [C API header](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/crates/c-api/include/wasmtime/async.h) requires that the store and call arguments remain valid until the future is deleted. Do not start a second future on the same store while one is outstanding.

## Measurements

| Measurement | Median | Range |
| --- | ---: | ---: |
| Engine creation | 207.2 µs | 151.8–293.6 |
| Module compilation | 2,793.4 µs | 2,234.2–9,411.2 |
| Deserialization | 57.0 µs | 47.7–156.4 |
| Constant call, batch mean | 379.6 ns | 341.0–471.7 |
| Host import call, batch mean | 414.5 ns | 367.9–442.9 |
| Peak process RSS | 14,512 KiB | 14,012–15,092 |

The serialized artifact was 14,264 bytes. Only deserialize trusted artifacts produced by a compatible engine. The [module API](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/crates/c-api/include/wasmtime/module.h) treats deserialization as unsafe for arbitrary input. This measures a compiled module cache, not saved script state. Peak resident memory includes the process, compiler, both modules and both stores. It cannot predict memory per script.

Raw rows follow in execution order. Columns are engine µs, compile µs, restore µs, bytes, constant ns, host ns, yields and peak KiB.

```text
189.6 3239.4 48.7 14264 372.5 414.5 9 14072
151.8 2938.9 47.7 14264 352.3 423.3 9 14016
205.2 2234.2 57.0 14264 341.0 442.9 9 14964
293.6 2653.2 51.0 14264 471.7 424.9 9 14012
234.7 2793.4 82.3 14264 392.9 411.9 9 14576
228.9 2522.2 156.4 14264 430.9 367.9 9 14512
207.2 9411.2 74.1 14264 379.6 405.2 9 15092
```

The timing ranges overlap, so the median difference is a poor estimate of host-call cost. No Papyrus baseline, game handles, Windows DLL or frame timing was measured. Keep the in-game I3 milestone open.

## Next cloud experiment

Measure suspended stores at increasing counts with shared compiled code. Compare idle and touched memory, peak RSS, cancellation latency and time to resume. Test late host completions after cancellation and verify each call resumes at most once. Use these results before choosing how many stores to retain.
