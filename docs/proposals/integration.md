# Skyrim-Wasm integration plan

**The original OpenPapyrus mod is required for in-game use.** Skyrim-Wasm will hook its loaded DLL and inject only the selected execution path. Leave the installed files intact. Never compile, replace or bundle OpenPapyrus. The standalone tools remain independent.

The [decision](../architecture/decisions/0001-original-openpapyrus.md) supersedes the fork, deployment and later extraction steps in the [original proposal](README.md). Keep this boundary through S0, S1, S2 and later milestones, including S7.

## First game experiment

1. **D07** independently verify the guest returns 41 for input 0 and reports failures.
2. **D08–D09** verify the original mod alone in an authorized disposable session. Follow the [Phase E baseline](../research/phase-e/README.md). Record startup, exit and two passes of Baseline, Control and Nested(16) returning 8, 8 and 42. Finish I0 save, reload and menu checks before interception.
3. **D10** verify the candidate in the loaded binary against matching symbols and the [source map](../research/upstream/README.md). Observe only the nested PhaseECaller.Original call. Forward every call once and repeat the baseline.
4. **D11** inject 41 for that call alone. OpenPapyrus owns the frame, destination assignment and resumption. Expect 42, 8 and 42 with selection enabled and the original results when disabled.
5. **D12** replace the constant with the tested guest. Change only the guest result to 40 and confirm Baseline returns 41. Verify approved failure behavior without replaying a partially executed call.

No hook or game compatibility has been demonstrated. Packaging and MO2 deployment remain blocked.
