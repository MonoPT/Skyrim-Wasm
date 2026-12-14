# 0001 Use the original OpenPapyrus DLL

Accepted 2026-12-14 by the user.

## Context and evidence

The [D06 investigation](../../../.agents/tasks/completed/D06-upstream-build.md) found CommonLib API differences during compilation and identified the shipped x64 AE OpenPapyrus.dll 1.0.2.0 and matching PDB. The intended test pair is Steam Skyrim 1.6.1170.0 and SKSE 2.2.6. Symbols alone cannot establish hook compatibility.

## Options and decision

A fork would require reproducing and maintaining a separate VM build. The user chose to require the original mod and hook its loaded DLL at runtime. Use upstream source and symbols for verification only.

## Consequences

Check the loaded module against the D06 SHA-256 before activation. If absent, unknown or incompatible, report the reason and leave the hook inactive. Revalidate each new binary. Skyrim-Wasm owns its hook and guest resources. OpenPapyrus retains VM ownership and handles all unselected calls.
