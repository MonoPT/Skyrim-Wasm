# Shared Rust compiler and runtime for Skyrim and Mudcrab

Proposed on 2026-12-30. This extends the [original roadmap](README.md). The first milestone is a C++ caller and a Rust caller compiling the same self-authored function and observing the same result.

## Two inputs, one compiler

Skyrim-Wasm at de7c78d translates [OpenPapyrus packed functions](../../src/runtime/pex_translator.h) in process. [Mudcrab's converter](https://github.com/Mudcrab-Team/mudcrab/blob/f3811df10becf379a9f02a86bf6b30227cc00d7d/crates/converter/src/script.rs) reads PEX files and emits Luau. Keep both input paths. Packed functions can contain resolved VM data that a disk file lacks.

- **Skyrim** keeps the C++ SKSE entry point, hooks, VM lifetimes, thread handoffs, native dispatch and save callbacks. Decode packed instructions while the VM data is valid. Pass typed operands and symbolic references to Rust in one batch per function.
- **Mudcrab** uses Rust directly. Map parsed PEX to the same intermediate representation (IR) during asset conversion. Emit Wasm bytes and versioned metadata for binding classes, states, properties and functions. Keep Luau available as the default during evaluation.

Resolve names and object handles in the host. Reject functions when an adapter cannot represent their semantics. Never treat a VM address as a portable ID.

## Cargo workspace under crates/

Create each crate when its first consumer lands. Start with the IR as a module in the compiler and extract it when the second input needs it.

| Proposed crate | Responsibility |
| --- | --- |
| papyrus-wasm | Validate typed instructions and emit core Wasm with wasm-encoder. Check output with wasmparser. |
| skyrim-ffi | Wrap the compiler as a Rust staticlib for Xmake. Keep unsafe conversions here. |
| papyrus-ir | Share typed values, control flow, call targets and suspension points between adapters. |
| papyrus-pex | Reuse Mudcrab's parser if extraction is practical. Otherwise adapt its parsed types in the converter. Preserve provenance and license notices. |
| wasm-api | Define host operations, typed results, errors and pending operation IDs. |
| wasm-runtime | Own Wasmtime stores, execution budgets and resumable execution. |
| wasm-sdk | Expose author-facing bindings from the [WIT proposal](../../wit/README.md) independently of the compiler ABI. |
| wasm-cli | Convert and inspect fixtures offline using the library APIs. |

Keep SKSE, OpenPapyrus, Bevy and mlua out of the compiler. Each converted script is an artifact. Mod authors can also supply Wasm directly without going through PEX.

## Calling Rust from the current mod

Have Xmake invoke Cargo for the matching Windows x64 MSVC profile and link the Rust static library into the existing plugin DLL. This avoids shipping a second DLL and requires rebuilding the plugin when Rust changes. Verify CRT settings and exported symbols. Keep the existing Wasmtime C API during compiler migration so the first build needs only one runtime.

1. C++ checks the C ABI version and submits a bounded, borrowed instruction array. Use fixed-width fields, explicit lengths and C layouts. Keep C++ containers and Rust references private.
2. The [implemented bridge](../development/setup.md) borrows both input and output for one call. Rust validates the decoded function and writes Wasm to a caller-owned buffer. It returns the byte count or a negative status. V4 passes copied literals and property names in a bounded third buffer. No VM string pointer crosses the bridge.
3. Contain panics and exceptions on their originating side. Distinguish unsupported input from malformed data and internal errors. Preserve existing selection and error behavior. Never replay a call after observable effects.
4. Initially run comparisons offline. Enable the Rust path in the plugin for a controlled fixture before expanding eligibility. Keep the current translator as a comparison target until each replacement passes.

## Runtime migration and adoption

The [standalone runtime test](../development/setup.md#rust-owned-runtime-test) now uses Rust-owned Wasmtime stores behind a narrow wait interface. Production integration remains separate. Switch the plugin's execution path as a unit and remove the old runtime linkage for that build. Exchange typed requests and completion IDs through the bridge. Keep VM scheduling in C++ and Bevy scheduling in Mudcrab. Resume once on the permitted thread, reject stale completions after reload and persist only explicitly supported continuation data.

Start Mudcrab integration with a pinned Cargo dependency and an opt-in backend. Respect its [host rules](https://github.com/Mudcrab-Team/mudcrab/blob/f3811df10becf379a9f02a86bf6b30227cc00d7d/docs/specs/engine/papyrus-host.md), attachment order and per-entry and per-frame budgets. Compare event traces, mutations, errors and waits with Luau and recorded Skyrim behavior. Label synthetic traces separately. Measure conversion time, memory and execution cost before proposing any default change.

## Pending work

Follow the SR tasks in the [task tracker](../../.agents/tasks/). SR01 proves linkage and compilation. SR02 adds PEX. SR03 expands semantic coverage. SR04 shares runtime ownership. SR05 tests Mudcrab integration. SR06 exercises the mod SDK. No upstream change or runtime switch is part of this proposal.

## Branch and batches

Use `rust-port` for all three batches. Batch 1 covers SR01 and SR02 (bridge and PEX). Batch 2 covers SR03 and SR04 (translation and runtime). Batch 3 covers SR05 and SR06 (Mudcrab and SDK).

### Next steps by batch

| Batch | Verified so far | Next steps |
| --- | --- | --- |
| 1 · Bridge and PEX | The Linux bridge and disk PEX path both compile synthetic functions. The Windows probe is prepared. | Keep the [Windows and Skyrim probe](../development/rust-probe.md) deferred. When resumed, verify x64 linkage and compare the probe with the interpreter and fallback logs. |
| 2 · Translation and runtime | Standalone tests exercise [all 36 opcode shapes within a subset](../compatibility/opcodes.md), state requests, object calls and member arrays. C++ and Rust hosts share the isolated Rust runtime for waits. | Keep retail verification deferred. The runtime test covers cancellation, traps, budgets, stale completions and session-bound reload. Extend its host imports as needed for Batch 3. |
| 3 · Mudcrab and SDK | The design is documented. Implementation depends on the shared runtime. | Pin the crates for an opt-in Mudcrab comparison with Luau. Check attachment order, properties, events, waits, budgets, time and memory. In parallel, exercise a directly authored notification and wait on two hosts, including capability denial and cancellation. |
