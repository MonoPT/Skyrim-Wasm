# Phase B · Automatic Papyrus acceleration

14 December 2026 · [Proposal](../../proposals/README.md) · [Phase A](../phase-a/README.md) · [PEX source notes](../experiments/skyrim-pex.md)

**A compiler-produced Skyrim PEX loop ran in Wasmtime without a host call per instruction.** The same approach lost to a small native interpreter on very short loops. Calling a native function for each addition erased the advantage on larger loops. Use these results to select candidates for an in-game comparison. They cannot establish an OpenPapyrus speedup.

All fixtures and tools here are standalone research. Nothing intercepts a game call, selects mods on disk or changes a save. Python was used to test the translation rules quickly. The production compiler language remains open.

## R04 · From source to WASM

Compiled the self-authored [Probe.psc](Probe.psc) with [Caprica 0.3.0](https://github.com/Orvid/Caprica/releases/tag/v0.3.0) under Wine 10.0. The compiler executable SHA-256 was `389fef19a803c36342fa7f733c96b6e27ef10fcd0b171af10427e29cbe153ec6`. Use a directory containing only the fixture and [Probe.flg](Probe.flg). An empty flags file failed because the compiler's internal script requires Hidden.

```sh
Caprica.exe -g skyrim -f Probe.flg --enable-debug-info=0 Probe.psc
```

The original 748-byte file and a second compilation with -O decoded to identical functions. The checked-in [hex fixture](Probe.hex) preserves the object, instruction and string table bytes. It zeroes the timestamp, replaces the source path with Probe.psc and clears the user and computer names. The resulting 709 bytes decode identically. To check a fresh build, pass its path to verify.py.

[Reader](pex.py) consumes the big-endian Skyrim 3.2 header, typed slots, constants, call operands and relative branches. At byte 380 in the original file, the object size bytes were 6C 01 00 00, exactly 364 remaining bytes when read little-endian. [Caprica's object writer](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexWriter.h#L71-L80) directly assigns the length. This is a fixture-specific rule. Do not assume it applies to Creation Kit output.

Independently ran [Champollion's FileReader](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/Pex/FileReader.cpp#L409-L443) on both compiler outputs. The six function names and opcode sequences agreed. This check covers decoding only.

[The translator](compiler.py) maps declared parameters and locals to numbered i32 slots, tracks which have been assigned, and validates one structured loop. For Sum, the conditional exit at instruction 3 targets 9. The back edge at 8 targets 2. They become a WASM block, loop and two branches. The final return reads the accumulator. Both benchmark runs emitted the same Sum module hash, `2058c7535dd40c9a5e79ef075fddcc4c876aed38c5d1b55226928417e4f47905`.

## R05 · Behavior checks

[Verification](verify.py) compares Wasmtime with an [instruction interpreter](reference.py) and a separate mathematical formula for each input.

| Function | Inputs | Outcome |
| --- | --- | --- |
| Sum | Every integer from −64 to 256, then 1,000, 10,000 and 65,536 | 324 matches, including zero iterations and a final value of 2,147,450,880 |
| Affine | 2,000 seeded inputs in ±1,000,000 | All matched 3x − 7 |

The test deliberately exhausted a 100-unit fuel budget and observed the expected trap. All 709 truncated prefixes, a bad signature and an extra trailing byte were rejected. Eight modified instruction sequences tested branch bounds, nonlocal access, uninitialized slots, wrong types and a read that is only initialized inside a loop.

[OpenPapyrus integer comparison](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L38-L51) subtracts unsigned representations, then converts the difference to signed. [Less-than](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L955-L983) tests its sign. The translator mimics that operation. For example, 0 minus INT_MIN wraps to a negative i32, unlike a direct signed comparison. The native timing harness uses ordinary comparison only on small nonnegative inputs where both agree.

The tests cover return values for pure functions. The interpreter and compiler share a decoder. Neither establishes game behavior for overflow, diagnostic messages, state writes, instruction budgets or user-defined types. Keep these questions open until differential tests against the pinned VM run.

## R07 · Automatic selection

| Resolved function | Decision | Evidence |
| --- | --- | --- |
| Sum | Eligible | Integer slots, boolean comparison, bounded test inputs and one loop |
| Affine | Eligible | Integer multiply, subtract and return |
| Divide | Excluded | Zero-divisor handling must preserve the VM error and destination |
| Indirect | Excluded | Static call requires a resolved target and VM return semantics |
| GetState and GotoState | Excluded | Compiler-generated instance helpers |

These two eligible functions came from a deliberately mixed fixture. The ratio says nothing about typical mods. The [policy test](policies.py) checks enablement and normalized allow and deny sets before using a cached result. A deny wins. Unsupported decoded operations exclude their function. An unknown instruction encoding rejects the entire file because the next boundary is uncertain.

This reader accepts a single object, no debug data, one unnamed state and a narrow set of operand forms. The compiler accepts one integer parameter and an integer return. It does not prove a loop terminates. Fuel remains necessary. The caller must supply the actual resolved script bytes and scope names to that object. File discovery and load-order selection remain game work. Never start a second execution after a trap.

## R09 · Handles and lifetimes

[CommonLib's handle policy](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/include/RE/I/IObjectHandlePolicy.h#L20-L31) separates type and availability checks, resolution, persistence and release. [ObjectHandleRef](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/src/RE/O/Object.cpp#L285-L342) persists on the reference transition from one to two, releases on two to one and can transfer a retained handle. Do not treat every copied guest token as a new engine reference.

The [single-owner model](policies.py) gave two tickets for a handle above 32 bits. Both resolved to the same object. Dropping one left the other usable. Wrong types, removed objects, double release, stale tickets and slot reuse across reset were rejected. Three retention periods produced three matching release events.

Keep references with the VM owner, pass opaque tickets to guests and recheck availability and type before each operation. Invalidate tickets when an object is removed, even if a numeric handle might later reappear in the same session. The model tests generation changes and explicit removal. It cannot detect an unreported replacement with the same handle and type. Validate deletion notifications, thread ownership, remapping and object identity in-game before permitting shared state.

## R08 · Cache behavior

The in-memory cache reused a compiled module in one engine. Tests changed the effective PEX hash, function identity, compiler revision, runtime version, target, configuration, ABI and semantics independently. Every changed key missed. Even a timestamp-only edit caused a conservative miss. Avoid normalizing production inputs until all semantic dependencies are known.

The [disk experiment](artifacts.py) stored portable WASM bytes, then read them in a new process and obtained Sum(10) = 45. A compiler revision change missed and truncation failed the checksum check. This still compiles WASM to native code. It avoids translation only. The checksum detects accidental damage in a private directory. It does not establish trust. The fixture has a single writer and no eviction. A production key must also reflect resolved dependencies and exact build options.

## R13 · Timing and crossover

The [native harness](benchmark.cpp) reads the same decoded Sum operations as the guest compiler. A C++ switch interpreter runs those instructions against five local slots. Wasmtime's C API runs the compiled loop with fuel enabled and a reused instance. [The callback comparison](boundary.cpp) uses a separate equivalent loop written in WAT with one C addition per iteration, verified by a counter. It measures the cost of frequent crossings without claiming general PEX call support.

Median nanoseconds per invocation across 11 batches. The two measurements in each cell are independent process runs. All calls checked the expected sum.

| Iterations | C++ interpreter | Compiled WASM | WASM with C addition |
| ---: | ---: | ---: | ---: |
| 0 | 10.9 / 9.9 | 245 / 251 | 258 / 260 |
| 1 | 30 / 29 | 252 / 247 | 326 / 334 |
| 4 | 85 / 89 | 262 / 249 | 586 / 604 |
| 16 | 331 / 352 | 262 / 259 | 1,542 / 1,765 |
| 64 | 1,266 / 1,355 | 303 / 291 | 5,086 / 5,943 |
| 256 | 6,461 / 5,675 | 492 / 489 | 19,646 / 23,082 |
| 1,024 | 27,915 / 21,691 | 1,235 / 1,387 | 76,736 / 88,230 |
| 4,096 | 78,509 / 80,753 | 4,156 / 4,365 | 304,541 / 345,412 |

The first sampled win was 16 iterations in both runs. At 4,096 the WASM batch means ranged from 3.66 to 4.90 µs and 3.68 to 7.28 µs. At 256 one batch reached 4.91 µs despite a 0.49 µs median. Do not use 16 as an automatic cutoff. Measure real frequency and costs. Avoid per-operation host calls. Shared VM array workloads are still outside the eligible subset.

[Preparation](prepare.py) used a separate Python process. Excluding its first sample, median decode, translation, compilation and store plus instance creation took 114, 102, 2,114 and 63 µs in the first run, and 111, 85, 864 and 67 µs in the repeat. First compilation took 3.80 and 1.74 ms. No engine creation, file lookup or game dispatch is included. The Python and C API runtime patch versions differ, so these numbers should not be combined into an exact break-even estimate.

## Reproduction

Linux x86-64, Xeon Platinum 8573C, GCC 14.2.0 with -O2 -g, Python 3.12.14 and the same [Wasmtime dependencies as Phase A](../phase-a/README.md#reproduce-the-cloud-run). Keep assertions enabled. Use a fresh output directory and a trusted C API installation. Run from this directory in a Python virtual environment.

```sh
python3 -m pip install wasmtime==48.0.0
export WASMTIME_ROOT=/absolute/path/to/wasmtime-48.0.11-c-api
sh run.sh /tmp/skyrim-phase-b
python3 summarize.py /tmp/skyrim-phase-b
```

[Runner](run.sh) · [Summary tool](summarize.py) · [First measurements](measurements/first/) · [Repeat measurements](measurements/repeat/)

The native harness warms both paths with 20 calls and alternates their timing order. The callback benchmark discards one warmup batch per size. Each CSV records batch sizes and elapsed wall time per call. The native harness trusts only the local generated instruction file. It is not a general PEX loader.

## Next decision

Proceed to the Phase C host API design with a single batched scalar call as the first example. Keep the PEX compiler explicitly selected. Before enabling automatic acceleration, run the same PEX on unmodified OpenPapyrus, compare frame completion and errors, and measure short, long, array and native-heavy functions with the actual game scheduler.
