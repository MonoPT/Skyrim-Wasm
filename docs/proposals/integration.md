# Skyrim-Wasm integration plan

**The original OpenPapyrus mod is required for in-game use.** Skyrim-Wasm will hook its loaded DLL and inject only the selected execution path. Leave the installed files intact. Never compile, replace or bundle OpenPapyrus. The standalone tools remain independent.

The [decision](../architecture/decisions/0001-original-openpapyrus.md) supersedes the fork, deployment and later extraction steps in the [original proposal](README.md). Keep this boundary through S0, S1, S2 and later milestones, including S7.

## Version scope · 2026-12-15

**OpenPapyrus AE 1.1.0 is the baseline** on Steam Skyrim 1.6.1170.0 with SKSE 2.2.6. The user accepts the original mod as working. Proceed to D10 without repeating startup, save, reload, menu or standalone caller checks. Prior game observations belong to 1.0.2.0.

The [1.1.0 source review](../research/upstream/README.md#openpapyrus-110) explains why native scheduling changes leave this script fixture intact. Use the same 1.1.0 DLL throughout D10–D12.

## First game experiment

1. **D07** established the guest contract. Input 0 returns 41.
2. **I0 and D08–D09** are closed. Use the [Phase E calls](../research/phase-e/README.md) as integration checks. Expect 8, 8 and 42 during observation.
3. **D10** verify the candidate in the loaded binary against matching symbols and the [source map](../research/upstream/README.md). Observe only the nested PhaseECaller.Original call. Forward every call once and repeat the baseline.
4. **D11** inject 41 for that call alone. OpenPapyrus owns the frame, destination assignment and resumption. Expect 42, 8 and 42 with selection enabled and the original results when disabled.
5. **D12** replace the constant with the tested guest. Change only the guest result to 40 and confirm Baseline returns 41. Verify approved failure behavior without replaying a partially executed call.

The Skyrim-Wasm hook still needs in-game verification. Packaging and MO2 deployment remain blocked.
