# Review OpenPapyrus 1.0.3

Started 2026-12-15 at eb15195. Compare upstream, verify the integration sequence, update pending work and identify cloud checks. Preserve the shipped DLL decision and all runtime behavior. No plugin or deployment changes.

## Work

- [x] Compare 15511129 and tag 1.0.3 and review D06–D09, I0 and blocked work.
- [x] Reconcile pending gates and verify references and available checks.

## Decisions and handoff

Keep 1.0.2 evidence scoped to its recorded hash. D10 remains pending local authorization.

## Completion

2026-12-15. Upstream tag 1.0.3 resolves to bb07e5edb11b14f80747507031795a79e7e019ae. In src/engine/BSScript/Internal, ScriptFunction.cpp and CodeTasklet.cpp are unchanged. VirtualMachine.cpp changes only the cleanup loop to continue after erasure within the budget. AttemptFunctionCall still pushes the frame and handles kCompleted via AttemptFunctionReturn. ScriptFunction::Call still uses kSetupForVM on success. src/hook/hooks.h retains the current AE branch for 1.6.1170 and changes older AE through 1.6.659. src/main.cpp separates VR and flat builds. CMakeLists.txt bumps the version.

Updated D10–D12, Phase E and R22. No runtime edits. GitHub release lookup by tag returned 404. No new DLL, symbols or live game verified. Cloud Linux Xmake 3.0.1 replay build and smoke passed. After building the initially missing runner all 13 Python tests passed with Wasmtime 48.0.0, including 2,326 native comparisons. Full just check and Windows tests were not run.
