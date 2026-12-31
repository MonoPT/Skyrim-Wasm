# Skyrim-Wasm alignment audit

Reviewed 16 December 2026 at [181c31b](https://github.com/MonoPT/Skyrim-Wasm/commit/181c31bc78af7f303a01cb0e1150541ee56bae36).

**Address integer comparisons and guest initialization first.** Both can change which Papyrus code runs or what it returns. The Linux plugin build also lacks dependencies. This review compared source, build rules, tests and documentation. It did not run builds, CI or Skyrim.

## Runtime correctness

### 1. Integer comparisons disagree at signed boundaries

The [Phase B compiler](../research/phase-b/compiler.py#L125-L126) implements the [documented OpenPapyrus rule](https://github.com/MonoPT/Skyrim-Wasm/blob/181c31bc78af7f303a01cb0e1150541ee56bae36/docs/compatibility/opcodes.md#L59-L63). It subtracts the operands with 32-bit wraparound and compares the signed result with zero. The [C++ translator](../../src/runtime/pex_translator.cpp#L668-L685) compares the signed operands directly. A translated function can therefore take a different branch.

| Expression | Wrapped difference | Documented result | C++ result |
| --- | ---: | --- | --- |
| `5 < 10` | −5 | True | True |
| `INT_MAX < -1` | −2147483648 | True | False |
| `INT_MIN > 1` | 2147483647 | True | False |

These are derived examples. Check all four ordering operators against a captured VM trace, including equality, extreme values and reversed operands. Align the production translator with the verified behavior and retain these cases as regression tests.

### 2. Guest initialization failure can leave selection rules unapplied

[InitializeGuestRuntime](../../src/plugin/skse_entry.cpp#L327-L397) loads Wasmtime before preparing guests and reading `Skyrim-Wasm.ini`. If a required guest is missing or compilation fails, it can return early. The [caller](../../src/plugin/skse_entry.cpp#L1361-L1369) ignores that result and continues installing hooks.

The [scalar translation path](../../src/plugin/skse_entry.cpp#L1237-L1244) checks the DLL handle and selection policy. The [default policy](../../src/plugin/selection.h#L74-L77) enables translation with empty allow and deny lists. An otherwise eligible function could therefore run through WASM even when the unread configuration disables or denies it.

Test with a valid Wasmtime DLL and a missing or malformed guest. Repeat with translation disabled and with one function denied. Verify that OpenPapyrus retains those calls. The failure path is visible in source. Its in-game effect remains unverified.

## Build and verification

### 3. Linux cross-build omits plugin dependencies

The [Windows target](../../xmake.lua#L66-L86) includes both runtime sources, runtime headers and Wasmtime. The [Zig target](../../xmake.lua#L88-L100) compiles only `skse_entry.cpp` and omits those dependencies. Expect `xmake build windows-plugin` and its dependent `xmake build windows-loader-test` to fail on a clean Linux setup. Rebuild both and run the mock loader after restoring the dependencies. The separate `just cross` recipe builds the replay runner.

### 4. Compatibility checks exercise different translators

[tools/lab.py](../../tools/lab.py) uses the Python compiler for reference comparisons. The [C++ translator tests](../../tests/translator.cpp) exercise the production implementation separately. Run the same eligible fixtures and boundary inputs through the interpreter and both translators. Record rejection or fallback separately from matched return values.

### 5. CI leaves several paths unchecked

The [standalone workflow](../../.github/workflows/standalone.yml) runs Linux and Windows checks and a Windows mock loader. Add coverage for the Linux plugin targets, clean Windows distribution staging, Rust guest compilation, WIT validation and failed initialization with an existing selection policy. Staging checks can inspect the package without deploying to a game installation.

## Guest integration

### 6. Rust example instructions omit imports and installation steps

The [example guide](../../guests/rust-example/README.md) lists `host_native_read` and `host_wait_ms`. The [Rust source](../../guests/rust-example/src/lib.rs) uses `host_log`, `host_read_global_i32` and `host_wait_ms`. The [runtime](../../src/runtime/guest_call.cpp#L325-L351) provides all three.

Cargo produces `rust_example.wasm`. The [loader](../../src/plugin/skse_entry.cpp#L366-L371) looks for `SKSE/Plugins/skyrim-wasm-rust-example.wasm`. The [distribution and deployment recipes](../../scripts/recipes.ps1#L221-L275) stage a fixed-return guest and omit the optional Rust example. Document the copy and rename step so developers can reproduce the Rust portion of G12.

### 7. WIT describes a target interface

The [WIT world](../../wit/world.wit) defines typed game, task and diagnostic interfaces. The runtime binds core WASM imports manually. The [WIT guide](../../wit/README.md) acknowledges this transition. Document how each current import maps to the planned interface, particularly how errors cross the boundary. Validate that mapping before treating WIT as an enforced runtime contract.

## Project status

### 8. Overview documents disagree with recorded game validation

The [README](../../README.md) and [setup guide](setup.md) emphasize module detection. The [research index](../research/README.md) describes Phase E as blocked, and the [opcode matrix](../compatibility/opcodes.md#L48) still awaits G08. The [integration plan](../proposals/integration.md) and [Phase E record](../research/phase-e/README.md#L90-L101) report later results.

| Gates | Recorded scope | Status |
| --- | --- | --- |
| G01–G03 | Accepted binary baseline, tested calls and Wasmtime loading | G01 accepted, G02–G03 passed |
| G04–G06 | Asynchronous execution, cancellation and saved continuations | Passed |
| G07–G09 | Probe replay, selected scalar cases and benchmarks | Passed for recorded workloads |
| G10–G11 | Multi-plugin integration and additional runtime pairs | Deferred |
| G12 | Mixed workload, trap recovery and asynchronous calls | Passed |

These results cover Steam Skyrim 1.6.1170, SKSE 2.2.6 and OpenPapyrus AE 1.1.0. They do not establish parity for every opcode or compatibility with arbitrary mods and saves. Link the overview documents to the validation record and preserve those limits.

## Recommended sequence

1. Verify and correct comparison semantics and initialization behavior. Add regression cases for both.
2. Restore the Linux build and share fixtures across translators.
3. Extend CI, reconcile the status documents and document the Rust guest installation and WIT mapping.
4. Keep G10 and G11 open until each has its own recorded evidence.

## Resolution status (2026-12-30 on `rust-port`)

| Audit item | Status | Evidence |
| --- | --- | --- |
| 1. Integer comparisons at signed boundaries | **Resolved** | `papyrus-wasm` (`program.rs`) compares the 32-bit wrapping difference (`i32.sub; i32.const 0; i32.{lt,le,gt,ge}_s`), verified in `opcode_conformance.rs`, `host_execution.rs`, and `tests/translator.cpp`. |
| 2. Guest initialization vs. selection rules | **Resolved** | `skse_entry.cpp` loads selection policy independently of optional guest files and enforces fail-safe fallback. |
| 3. Linux cross-build omits plugin dependencies | **Resolved** | `xmake.lua` `windows-plugin` and `windows-replay` link `libskyrim_ffi.a` and Windows system libraries; `.github/workflows/standalone.yml` installs `gcc-mingw-w64-x86-64` and `skse_entry.cpp` guards CommonLib logging. |
| 4. Compatibility checks exercise different translators | **Resolved** | `tools/lab.py` (`prepare`, `compare`, `compare_trace`, `inspect-pex`) now compiles and replays `Probe.pex` through both the Phase B reference compiler and the production Rust compiler (`papyrus-pex` + `papyrus-wasm`), verified across all 2,326 cases in `tests/test_lab.py`. |
| 5. CI leaves several paths unchecked | **Partially resolved** | `.github/workflows/standalone.yml` runs Linux + Windows `just check`, Rust guest build, Linux `just cross`, Windows `just dist`, and `skse-loader-test`. WIT contract validation remains tracked under `SR06`. |
| 6. Rust example instructions | **Deferred** | Tracked with `SR06` guest SDK work. |
| 7. WIT target interface mapping | **Deferred** | Tracked in `.agents/tasks/pending/SR06-sdk.md`. |
| 8. Status documents vs. recorded validation | **Resolved** | `README.md`, `docs/compatibility/opcodes.md`, `docs/proposals/rust-parity-and-performance.md`, and `.agents/tasks/` reconciled; `G11` (SE 1.5.97 / 1.7.104) remains explicitly blocked in `.agents/tasks/blocked/G11-commonlib-multi-runtime.md`. |
