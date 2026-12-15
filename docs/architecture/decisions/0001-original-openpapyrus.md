# 0001 Use the original OpenPapyrus DLL

Accepted 2026-12-14 by the user.

## Context and evidence

The [D06 investigation](../../../.agents/tasks/completed/D06-upstream-build.md) found CommonLib API differences during compilation and identified the shipped x64 AE OpenPapyrus.dll 1.0.2.0 and matching PDB. The intended test pair is Steam Skyrim 1.6.1170.0 and SKSE 2.2.6. Symbols alone cannot establish hook compatibility.

## Options and decision

A fork would require reproducing and maintaining a separate VM build. The user chose to require the original mod and hook its loaded DLL at runtime. Use upstream source and symbols for verification only.

## Consequences

On 2026-12-15 the user selected OpenPapyrus AE 1.1.0 and accepted normal mod operation as an assumption. D06 identifies the historical 1.0.2.0 build only. During D10, establish the original 1.1.0 DLL SHA-256 and match the loaded module to it before activation. If absent, unknown or incompatible, report the reason and leave the hook inactive. Revalidate each new binary. Skyrim-Wasm owns its hook and guest resources. OpenPapyrus retains VM ownership and handles all unselected calls.
