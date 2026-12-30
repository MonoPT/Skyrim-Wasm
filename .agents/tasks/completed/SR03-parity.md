# SR03 · Port synchronous and resumable translation

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — SR02
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [x] Extend lowering by opcode family using the existing opcode matrix. Include properties, state changes, parent calls and a wait with retained locals.
- [x] Account for all 36 opcodes. Compare returns, side effects, suspension order and rejection reasons with C++ and interpreter traces. Mark unverified cases explicitly.
- [x] Review the diff and record evidence and limitations.

## Decisions and handoff

Started 2026-12-30. Batch 2 begins with ISUB and IMUL alongside IADD. Baseline e92f7f5 passes scalar addition through both inputs.

Completed the first arithmetic slice on Linux. The Xmake bridge comparison passed IADD, ISUB and IMUL against C++ with negative, zero and wrapping inputs. A separate disk experiment ran 60 Wasmtime cases (three opcodes, four signed constants and five arguments) against wrapping i32 arithmetic. Float opcode rejection is covered. These are synthetic inputs. Next extend the IR beyond one temporary before division guards and control flow. SR04 runtime migration remains pending.

Linux verification for 6080793 passed `just check` with 5 Rust tests, 5 Xmake tests, 17 Python tests, formatting, static analysis and compatibility comparisons. Windows and live VM checks remain outstanding.

2026-12-30. User requests continuing Batch 2 with Mudcrab reuse. Verified main f3811df10becf379a9f02a86bf6b30227cc00d7d against the local converter. Adapt its PEX reader and CFG, then test shared integer functions with locals, guards and branches.

Adapted Mudcrab function decoding and CFG checks, pinned and attributed in the PEX crate. Four PEX tests pass including the upstream branching shape, invalid jumps and every truncated scalar prefix.

Shared Program validation and Wasm emission now cover typed slots, integer arithmetic, comparisons, assignment, conditional/unconditional branches and returns. Seven Rust tests and three synthetic disk PEX Wasmtime tests passed, including a sum loop and zero/overflow division guards. Next connect the packed path.

2026-12-30. Packed V2 now borrows decoded slots and steps through caller-owned buffers. Existing Sum loop matched C++ for -1, 0, 1, 10 and 100. Negative tests covered ABI versions, null pointers, invalid slot references and excessive counts. Disk tests exercised all 17 supported opcode shapes, including signed comparisons and overflow. Linux just check passed (7 Rust, 5 Xmake and 22 Python tests). No Windows, in-game or retail interpreter equivalence claim. Next extend typed operands beyond Int and Bool, then add host operations and suspension. The ordinary plugin remains on C++ unless built with the probe option.

2026-12-30. User requests integrating borrowed code directly into papyrus-pex, retaining attribution, and continuing to floating-point support. Baseline 9cebc61.

Integrated the decoder and control-flow checks in lib.rs. All five PEX tests passed. No source-specific module references remain.

Typed PEX and Wasm signatures now support multiple parameters and scalar results. All seven Rust tests and eight disk PEX tests passed. Checked float threshold comparisons, skipped division writes, NaN, signed zero, saturating casts and early branches. Next connect typed packed calls.

V3 bridge passes parameter count, result type and raw float bits. Packed mixed signatures matched C++ on the float arithmetic and Bool comparison fixtures. Checked invalid types, argument counts, versions and null buffers. Linux just check passed (8 Rust, 5 Xmake and 26 Python tests). Synthetic coverage reaches 24 opcode shapes within the scalar subset. Windows, Skyrim traces, host calls and resumable execution remain open. Next add host call lowering.

2026-12-30. User requests continuing Batch 2 with in-game testing deferred. Prepare an isolated caller, Rust execution evidence, verifier and reproducible Windows build. No deployment, launch or live capture. Next extend read-only host calls.

Standalone host slice. Added CALLMETHOD for selected self getters and PROPGET for scalar self properties. Both native targets and 13 disk compiler tests passed. Confirmed missing imports, wrong receivers, mutating calls and incorrect argument counts are rejected. Live testing is deferred.

Linux just check passed with 8 Rust, 5 Xmake and 34 Python tests. The synthetic arithmetic probe returned 42, 0 and 7. Checker rejects explicit fallback even with otherwise correct results. Rust coverage reaches 26 opcode shapes within the documented subset. Windows build and in-game validation are deferred. Next work is property writes and the string ABI.

Continuing SR03 from c416158. Add bounded guest strings and self property writes to both adapters. Keep the live probe deferred.

Disk adapter and emitter now handle String slots, literals, equality, STRCAT and self PROPSET. All 8 Rust and 18 focused Python tests passed, including setter payloads for all four types and trap propagation. Next connect the packed adapter and check native guest execution.

V4 borrows a separate 16 KiB literal buffer. Native comparison confirmed identical concatenation, return string and exactly one self property write. Invalid offsets, missing terminators, lengths and version mismatches were rejected. Reviewed the diff and updated the proposal and compatibility notes. Linux just check passed (9 Rust, 5 Xmake and 38 Python tests). Synthetic coverage reaches 28 of 36 opcode shapes within the documented subset. Windows, Skyrim and interpreter traces remain deferred. Next add array operations, then address remaining calls and suspension.

Continuing from cf9e9ab. Implement array instructions 30–35 for typed primitive arrays in the shared compiler and packed caller. Test offline against host callbacks. Live validation stays deferred.

Disk PEX path now lowers all six primitive array instructions. Nine Rust tests and 22 focused Python tests passed, including type rejection, search direction, Float bits and unsigned String offsets. Next wire four-operand instructions to the C++ caller.

V5 packed bridge accepts four operands and primitive array slot IDs while retaining earlier layouts. Native comparison of all six array instructions produced 5 and [25, 0, 25] on both compilers. Confirmed invalid type, count, buffer and version rejection. Reviewed diff and updated setup and opcode coverage. Linux just check passed (9 Rust, 5 Xmake and 42 Python). Synthetic coverage reaches 34 of 36 opcode shapes. Remaining families are CALLPARENT and CALLSTATIC. Wider receiver support, object and member arrays, suspension and interpreter traces remain open. No Windows build or game launch.

2026-12-30. Continuing SR03 from c773112. Add parent and static host calls and explicit resumable compilation. Compare offline with the C++ host, including a wait and a loop. Keep scheduling and the plugin probe unchanged.

Synchronous disk PEX calls verified. All 9 Rust and 25 focused Python tests passed, including mixed native arguments, parent dispatch, ignored results, Float results and malformed call rejection. Next add resumable output and the explicit packed entry point.

Explicit resumable Wasm output passes 9 Rust and 27 focused Python tests. A synthetic wait retained 32 across a second parent suspension and completed with 42. Invalid resume index trapped before a host call. Next compare the packed loop under PreparedGuest.

V6 packed comparison passed synchronous Debug.Trace plus ParentPing, a wait retaining 48 and completing with 55, and two loop suspensions on Compute(0) and Compute(1) completing with 30. A fresh Wasm instance restored String and Float slots from a synthetic snapshot. Checked ABI bounds, reviewed the diff and updated setup and opcode notes. Linux just check passed (9 Rust, 5 Xmake and 48 Python tests). All 36 opcode shapes have synthetic coverage within the subset. No live VM parity claim. Resumable mode suspends every static and parent call. Next address per-call eligibility, script state changes and wider receiver coverage. Windows and in-game traces stay deferred.

2026-12-30. Continue SR03 at 46d0d3c. Let the host select synchronous parent and static calls within resumable modules. Compare a mixed call sequence against C++ and record next steps for each batch. Keep live testing deferred.

Portable selector receives the original instruction index and borrowed class and method bytes. All 10 Rust tests passed, including validation of a mixed module. Next pass eligibility decisions from the C++ native filter.

V7 passes a bounded per-instruction table to Rust and keeps the native filter in C++. The native mixed fixture produced static/wait/parent exactly once and returned 42 with both translators. Invalid flags, non-call indices, missing buffers, out-of-range entries and ABI mismatch were rejected. Reviewed changes, updated docs and listed next steps for every batch. Linux just check passed (10 Rust, 5 native targets and 48 Python). Next extend script state transitions and receiver support. Windows and live interpreter checks remain deferred.

2026-12-30. Goal is to finish Batch 2 offline. Extend state and receiver calls, object and member arrays and property handling. Retain the existing plugin path and defer retail traces. Prepare the SR04 toolchain while completing SR03.

Completed the offline SR03 subset 2026-12-30. Both native targets, 10 compiler workspace tests and 30 focused Python tests passed. Compared GoToState followed by an object call using a member array, plus invalid cast, raw type and reserved member rejections. Disk tests cover self state requests and an object array property. The Phase B reference interpreter matched four sum-loop results. Reviewed changes and documented the limits. Generic dispatch delegates state events to the host. Multi-state disk scripts, exact rejection diagnostic parity and retail traces are unverified. Keep live testing deferred with SR01. Proceed to isolated SR04.
