# Phase E · Windows execution and Skyrim validation

14 December 2026 · [Research index](../README.md) · [Initial VM source map](../upstream/README.md) · [Build research](../phase-d/README.md)

**OpenPapyrus AE 1.1.0 is the working baseline.** The user accepts G01 by assumption. G02–G09 and G12 have recorded passes for the cases below. G10 and G11 remain deferred. The D10 observation procedure describes the initial baseline.

For 1.0.2.0, the [I0 closeout](../../../.agents/tasks/completed/i0-runtime.md) records local startup, exit and user-confirmed save, reload and menu checks. [D09](../../../.agents/tasks/completed/D09-baseline-calls.md) records six caller-observed passes of 8, 8 and 42. Frame ownership and VM completion counts remain unverified. G02 is next.

## G01 · Original OpenPapyrus launch

Follow the [integration plan](../../proposals/integration.md) for D10 authorization and observation. No separate mod-only run is required.

### Historical build attempts

Used an archive of [OpenPapyrus 15511129](https://github.com/Nightfallstorm/OpenPapyrus/tree/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2), [alandtse CommonLibSSE-NG ea5d53a6](https://github.com/alandtse/CommonLibSSE-NG/tree/ea5d53a6422ac604d8dbfaf245c09775ea8a9445) and the [vcpkg baseline](https://github.com/microsoft/vcpkg/tree/ee12231b20c95013c6638d845d04c91559a1d1ff) declared in the OpenPapyrus manifest. No upstream flags or source files changed. The local settings file came from the template. The SDK and LLVM MinGW paths were unpopulated.

The previous [configuration attempt](../experiments/openpapyrus-cross-build.md) lacked vcpkg and clang-cl. For this attempt the vcpkg toolchain loaded and chainloaded the upstream compiler settings. CMake 4.5.1 and Ninja 1.13.2 ran with Debian LLVM 19.1.7, including the clang-cl driver, lld-link, llvm-rc and llvm-mt. The earlier WASI SDK clang installation advertised only wasm32 and wasm64. Its driver cannot serve as the Windows compiler.

All three presets failed the C++ compiler test before compiling VM code. The [shared flags](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/CMakePresets.json#L100) include -fwrapv and /WX. The diagnostic was identical in SE debug, flatrim and VR.

```text
clang-cl: error: unknown argument ignored in clang-cl: '-fwrapv' [-Werror,-Wunknown-argument]
```

To reproduce this diagnostic, use an isolated upstream checkout with local-env.cmake and the compiler tools on PATH. Set VCPKG_ROOT in both the environment and local settings. The command intentionally disables manifest installation to isolate compiler detection. It does not resolve or validate the complete dependency graph.

```sh
export VCPKG_ROOT=/absolute/path/to/vcpkg

for preset in build-debug-linux-se build-relwithdebinfo-linux-flatrim build-relwithdebinfo-linux-vr
do
    cmake --preset "$preset" -B "build/$preset" \
        -DCMAKE_MAKE_PROGRAM="$(command -v ninja)" \
        -DVCPKG_MANIFEST_INSTALL=OFF
done
```

Do not infer that the compiler flag is the only blocker. The Windows SDK, CRT, LLVM MinGW and installed dependency graph remain outstanding. Verify signed overflow behavior before considering any flag change. Preserve the upstream baseline for comparison.

## Windows test results

[Runner](check.sh) · [PEX checks](prepare.py) · [Windows program](replay.c) · [Callback DLL source](../phase-c/extension.cpp)

Each of two independent runs compiled three self-authored scripts into a fresh directory. The six decoded functions from [Probe.psc](../phase-b/Probe.psc) matched the Phase B fixture. The input file metadata can vary. The comparison uses decoded instructions and signatures. The existing translator produced Sum and Affine modules and rejected Divide and Indirect.

The executable linked the Windows Wasmtime import library and the callback DLL import library. The PE import table listed wasmtime.dll and extension.dll. The test ran against the full Windows C API 48.0.11. Python generated WASM and independent expected results using the Phase B interpreter. The Windows code executed that WASM.

| Check per run | Result |
| --- | --- |
| Two worker threads, one engine, separate stores | Each worker ran seven inputs 1,000 times. All 14,000 results matched, including signed integer boundaries and Sum(4096) = 8,386,560. |
| Fuel exhaustion | Sum(4096) trapped on one fuel unit. The output sentinel stayed 123. A replenished store subsequently returned correct results. |
| Deferred calls across the DLL | The host queued 1,000 calls to Sum(10) and received 45 once each. While occupied, the slot refused a second request. Stale generations, duplicates, cancellation and requests after detach were rejected. |
| Process restart | A process queued Affine(16), saved the schema, operation and input, detached and exited. A new process rebuilt the guest and returned 41. The C program modeled the caller’s final addition and reported 42. A schema 2 record failed with exit 1. |

The workers share the engine but never use each other's stores. The main thread tests deferred work after they join. This does not exercise concurrent detach, VM locks or real latent functions. The queue is a single host-owned slot. Its −1 rejection value is ambiguous for general integer functions. The fixture uses positive completion results only. Keep status and payload separate in a real interface.

The restart record is a narrow text fixture for a pure computation. The runner compares a separate module checksum across the restart. There is no game save, authenticated record, persisted VM frame or protection against replaying an external side effect. Never reissue a mutation based on this evidence.

### Reproduce the cloud run

Use Linux x86-64, Zig 0.14.1, Python with wasmtime 48.0.0, GNU coreutils, Wine 10 with working x64 dependencies and the [Phase D Windows C API archive](../phase-d/artifacts.sha256). The [Caprica 0.3.0 compiler](https://github.com/Orvid/Caprica/releases/tag/v0.3.0) tested here had SHA-256 `389fef19a803c36342fa7f733c96b6e27ef10fcd0b171af10427e29cbe153ec6`. Run from this directory. The output directory must be new.

```sh
export WIN_ROOT=/absolute/path/to/wasmtime-v48.0.11-x86_64-windows-c-api
export CAPRICA=/absolute/path/to/Caprica.exe
export WINE=/absolute/path/to/wine

sh check.sh /tmp/skyrim-phase-e-1
sh check.sh /tmp/skyrim-phase-e-2
```

The last message, “unexpected checkpoint”, is the deliberate rejection. The runner checks its error text and status. Only a successful runner exit counts as a pass. Keep these experimental DLLs out of the game directory.

## First in-game baseline

The [caller](PhaseECaller.psc) and [control](PhaseEControl.psc) compile without game assets. The tests verified both zero-argument callees return 7 in the PEX and that both callers assign, increment and return the result. The following values are predictions until observed in Skyrim.

| Call | Unmodified VM | Later targeted test |
| --- | ---: | ---: |
| PhaseECaller.Baseline() | 8 | 42 if only PhaseECaller.Original() returns 41 |
| PhaseECaller.Control() | 8 | 8 because PhaseEControl.Original() is a different function |
| PhaseECaller.Nested(16) | 42 | 42 with the same argument and return semantics |

Use a disposable game profile. Invoke from a known Papyrus caller and capture script, function, stack ID, input, return slot, next instruction, frame depth and completion count. The compiled functions do not invoke themselves. Verify one completion and restored frame depth on every call. Record the three unchanged results during observation in D10. Stop on a mismatch and retain the failing log.

## Validation status

| ID | Game test and acceptance evidence |
| --- | --- |
| G01 | **Passed (2026-12-15).** Accepted by user for AE 1.1.0 (`afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`). |
| G02 | **Passed (2026-12-15).** Verified `8, 8, 42` in D10, `42` (`41 + 1`) and `41` (`40 + 1`) for `Baseline()` in D11/D12, and `8, 8, 42` with `Probe.Affine(16) -> 41` in G07. |
| G03 | **Passed (2026-12-15).** Loaded `wasmtime.dll` (`48.0.11`) in Skyrim at `PostLoad` and executed `skyrim-wasm-guest.wasm` (`41` and `40`). |
| G04 | **Passed (2026-12-16).** `Probe.LatentRead(16)` suspended (`kCallResultInProgress`, VM thread `21388`), ran `host_native_read` on Skyrim main thread (`4672`, `ok=1`), waited 150 ms off-VM while `OnUpdate()` ran concurrently (`[G04] CONCURRENT_TASK_OK`), and resumed once via `AttemptFunctionReturn` (`116`). |
| G05 | **Passed (2026-12-16).** `Probe.LatentCancel(16)` (`stackID=2823`, 15 s wait) was interrupted mid-wait by `load g06_before`. `PreLoadGame` bumped `g_world_epoch`, `AbortAsyncContext` aborted the stack via `AttemptFunctionReturn(vm, &smart, false, false)` under `runningStacksLock`, the worker trapped on `wait_ms cancelled` and drained before `Freeze`, and `DropAllRunningData` / `LoadGame` / `PostLoadGame` completed with `VM is thawing...` (no stall). |
| G06 | **Passed (2026-12-16).** Two-stage WASM continuation (`Probe.DurableStart(16)` -> `acc=48` -> `Utility.Wait(5.0)` -> `Probe.DurableFinish(tid)` -> `55`) persisted via SKSE co-save (`'SWSM'`/`'CONT'`). Observed order: `PreLoadGame` -> `DropAllRunningData` -> `SKSE Revert` -> `LoadGame` -> `SKSE Load` -> `PostLoadGame`. Reloading `g06_waiting` twice after process exit completed `55` once per timeline; `g06_after` and `g06_before` restored `1` (consumed) and `0` tasks without duplicate execution. |
| G07 | **Passed for `Probe` (2026-12-15).** In-process translator compiled `Probe.Affine` and `Probe.Sum` from `PackedInstructionStream`; all 2,326 R22 cases (`324` `Sum`, `2,002` `Affine`) matched the interpreter and standalone C API, while `Probe.Divide` and `Probe.Indirect` fell back to OpenPapyrus. |
| G08 | **Passed (2026-12-16).** General scalar translation (`Int`/`Float`/`Bool`, `0..N` args, hash + script/state/function cache key, `Skyrim-Wasm.ini` allow/deny) verified in Skyrim: `G08Math.WeightedSum(1.5, 0.5, 4) = 10.0`, `SafeDiv(42, 0) = 0`, `SafeDiv(INT_MIN, -1) = INT_MIN`, `G08Math.Compute(5) = 15` (`dac11926e7938581`), `G08Alt.Compute(5) = 205` (`01388a024651d0f9`), and safe interpreter fallback for early-return `G08Math.IsCloseOrEven` (`TRUE, TRUE, False`). |
| G09 | **Passed (2026-12-16).** Benchmarked `Probe.Affine(16)` and `Probe.Sum(0..10000)` in Skyrim (`500`–`50` calls). `Sum(1000)` dropped from `48 ms` to `<= 16 ms` and `Sum(10000)` from `208 ms` to `<= 16 ms` (`7.4 µs` total median, `1.4 µs` store+instantiation). See [G09 benchmark](../../benchmarks/g09-in-game-benchmark.md). |
| G10 | **Passed (2026-12-16).** `SkyrimWasmApiV1` (`PostPostLoad` broadcast + `SkyrimWasm_GetApiV1`) verified with second SKSE plugin `Skyrim-Wasm-G10-Consumer.dll` in Skyrim: `G10 registered external guest mod='g10-consumer' -> Probe.G10External`, `G10 g10-consumer(16) suspended`, and `resumed(16) -> 216` (`[G10] G10External(16)=216 expected=216`). |
| G11 | Confirm each runtime pair separately. The [pinned headers](../upstream/README.md#first-build-candidate) identify SE 1.5.97 with SKSE 2.0.20 and 1.7.104 with SKSE 2.3.1. Neither pairing was launched. |
| G12 | **Passed (2026-12-16).** Ran sustained mixed workload in Skyrim (`7.32 s` total): `2,000` `Probe.Sum(500)` (`124750`) + `1,000` `G08Math.WeightedSum(1.5, 0.5, 20)` (`50.0`), `Probe.TrapTest(16)` aborting cleanly with `Probe.Sum(10) = 45` and `Probe.Affine(16) = 41` recovery, and `10` `Probe.LatentRead(16)` + `10` `Probe.RustGuest(16)` calls (`20/20` resumed, `ok1=20`, `ok0=0`, `aborted=0`, `[G12] CONCURRENT_UPDATE_OK`). Private memory: `4725.03 MB` (start) -> `4725.15 MB` (after 3,000 sync) -> `4725.15 MB` (after trap) -> `4737.52 MB` (after async drain). |
