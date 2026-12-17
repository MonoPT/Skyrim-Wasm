# G08 Hybrid Native, String, and Array Expansion

- Started / last updated: 17 December 2026
- Requested outcome and acceptance criteria: Expand `G08` PEX-to-WASM translation and host bindings for real Skyrim/CC/mod scripts using a hybrid `CommonLibSSE-NG` + synchronous `NativeFunctionBase::MarshallAndDispatch` fallback model, verify in-game with zero runtime traps, and record an A/B latency comparison.
- Established behavior to preserve: Keep standalone translator/replay tests usable without Skyrim; preserve Papyrus VM semantics and reject latent/non-native/unverified targets before translation so OpenPapyrus executes them safely.
- Explicit exclusions and dependencies: `Object` locals/returns, Papyrus-to-Papyrus script calls (`OnStartup`/`OnGameReload`), `PROPSET` (`29`), and `ARRAY_FINDELEMENT`/`ARRAY_RFIND_ELEMENT` (`34..35`) remain excluded.
- Relevant files and evidence:
  - [pex_translator.h](../../src/runtime/pex_translator.h)
  - [pex_translator.cpp](../../src/runtime/pex_translator.cpp)
  - [guest_call.h](../../src/runtime/guest_call.h)
  - [guest_call.cpp](../../src/runtime/guest_call.cpp)
  - [skse_entry.cpp](../../src/plugin/skse_entry.cpp)
  - [translator.cpp](../../tests/translator.cpp)
  - [opcodes.md](../../docs/compatibility/opcodes.md)
  - [elephant-slt-2026-12-17.md](../../docs/benchmarks/elephant-slt-2026-12-17.md)

## Work

- [x] Record baseline and scope
- [x] Add `NativeArg` / `call_native_static` / `call_native_method` ABI and `MarshallAndDispatch` VM fallback
- [x] Add `String` locals, `STRCAT` (`27`), `CAST` to `String`, `AutoReadOnly` / `RETURN mem(k)` `PROPGET` getters, `CALLPARENT` (`24`), `member_raw_types`, and array opcodes `30..33`
- [x] Verify outcomes in unit tests and in-game Skyrim log + Elephant SLT A/B benchmark

## Decisions and handoff

- User authorized the hybrid `CommonLibSSE-NG` + synchronous `NativeFunctionBase::MarshallAndDispatch` fallback, followed by `mem(k)` args, `CALLPARENT`, `STRCAT`, `String` `PROPGET`, `member_raw_types`, arrays `30..33`, and the Elephant SLT A/B comparison.
- In-game verification showed 20 real game/mod functions translated and executed with 0 runtime errors/traps, and ~48 ms (WASM ON) vs. 48 ms (WASM OFF).

## Completion

- Checks, results and limitations: `just fmt` and `just check` passed (`clang-tidy`, 3/3 C++ tests, 17/17 Python tests); `just dist` and `just deploy` succeeded; in-game `skyrimwasm.log` verified 20 translated functions with 0 runtime traps.
- Outcome and completion date: Completed 17 December 2026.
