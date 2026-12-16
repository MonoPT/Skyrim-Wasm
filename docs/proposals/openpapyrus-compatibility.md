# OpenPapyrus compatibility and automatic profile updates

**Draft for review · 16 December 2026**

A player who updates OpenPapyrus should be able to keep using Skyrim-Wasm when a verified compatibility profile exists for the new build. If the build is unknown, explain what happened and let the player continue with ordinary OpenPapyrus execution.

This proposal adds no version support by itself. The [integration plan](integration.md) and [decision 0001](../architecture/decisions/0001-original-openpapyrus.md) still require the original OpenPapyrus mod and verification of each binary. The [Phase E record](../research/phase-e/README.md) covers OpenPapyrus AE 1.1.0 on Steam Skyrim 1.6.1170 with SKSE 2.2.6. Those results apply only to the recorded combination.

## What players would see

| Situation | Outcome |
| --- | --- |
| A bundled or cached profile matches | Verify locally and start acceleration without waiting for GitHub. |
| A new profile arrives before activation | Verify it against the loaded DLL and enable supported features during this launch. |
| A profile arrives after activation has closed | Stage it for the next launch. Offer to restart or continue without acceleration. |
| No match, no connection or a failed check | Leave the integration inactive unless a valid local match exists. Explain the specific reason. |
| A newer native plugin is required | Show the required version and a release link. Leave installation to the player. |

Show one warning at the main menu when possible. Include the detected versions, affected features and a link to details. Distinguish an unavailable update service from a confirmed incompatibility. For example, after a successful check with no match the message could read as follows.

> No verified profile matches your OpenPapyrus build. Papyrus acceleration is off for this session. You can continue playing with OpenPapyrus, check again, or view compatibility details.

## Startup and activation

1. At SKSE PostLoad, identify the loaded OpenPapyrus DLL by SHA-256. Record the Skyrim runtime, SKSE version and Skyrim-Wasm version locally. If OpenPapyrus is missing, leave its integration inactive.
2. Select a verified local profile for the exact combination. Never infer compatibility from a version string, a nearby release or matching symbols alone.
3. If the player enabled online checks, check for updates asynchronously. A new local build may trigger a fresh check even within the normal cache interval. Never wait for the network on the VM or game thread.
4. Before registering any hooks, validate the required interfaces, layouts, configuration and runtime readiness. Address the [initialization failure described in the audit](../development/alignment-audit.md) before relying on this step. If any prerequisite fails, discard partial state and leave dispatch with OpenPapyrus.
5. Freeze the selected profile for the session. The updater can only stage files once activation begins. Never replace active hooks in response to a download.

The compatibility layer would own profile selection, registration and cleanup. OpenPapyrus retains its VM, stacks and scheduling. Skyrim-Wasm owns guest resources and must cancel or drain outstanding work before releasing them. A call declined before execution follows the original path exactly once. Never replay a partially executed guest call.

## GitHub distribution and offline use

Offer separate settings for startup checks and automatic profile downloads. Default to local operation until the player opts in. A network connection alone grants no permission. These choices grant no network access to WASM mods.

Publish a signed manifest and signed, data-only profiles as GitHub Release assets. Fetch a common index over HTTPS and match it locally. Send no saves, modlists, local paths or DLL hashes. Explain that GitHub receives normal request metadata. Public distribution requires an endpoint players can access without repository credentials.

Each profile would declare its schema and revision, exact binary hash, runtime pair, supported Skyrim-Wasm versions, required layout metadata, capabilities and validation evidence. Accept only fields understood by the installed adapter. A change to calling conventions or ownership may require a new plugin release.

- Verify signatures against a trusted key embedded in the plugin. Keep signing credentials separate from release hosting. Check the manifest digest for each profile and reject malformed, revoked or superseded entries.
- Bound download sizes and timeouts. Stage and verify files before atomic replacement. Preserve the previous valid cache on failure and never restore a known revoked revision.
- Recheck cached signatures and identity at each launch. Offline clients can enforce only revocations they have already received. Show the last successful check in diagnostics.
- Allow manual import of the same signed assets for offline installations. Never download or replace native DLLs through this mechanism.

## Restart and Mod Organizer 2

An optional MO2 pre-launch checker could inspect the selected profile's effective mod files and stage updates before SKSE starts. The plugin must still verify the DLL actually loaded. This is the preferred path for avoiding a second launch.

If the update arrives too late, offer **Restart now** and **Continue without acceleration** at the main menu. A save reload leaves native plugins loaded. A restart requires a clean process exit and a fresh SKSE launch through the same MO2 profile. Only offer automatic relaunch when a launcher can preserve that context and the player consents. Otherwise show manual steps. Never force-quit gameplay or automatically load a save. Limit automatic relaunch to one attempt per update and report failure without looping.

## Rollout and alternatives

1. **Local profiles.** Move version-specific dependencies behind a compatibility layer. Reproduce the existing verified baseline with a bundled profile before adding downloads. Metadata-only changes could then ship independently.
2. **Release monitoring.** Have CI monitor upstream releases and compare published binaries, matching symbols and pinned source where available. Generate candidate profiles and review reports. Require maintainer review and recorded tests for each new binary before signing. Missing evidence leaves the build unsupported.
3. **Optional online updates.** Introduce the signed GitHub channel and MO2 pre-launch flow after offline selection and failure handling pass validation.
4. **Upstream API.** Propose a versioned OpenPapyrus interface for execution providers, instruction access, results, suspension, resumption and VM lifecycle events. Prefer negotiated capabilities when available. Relaxing exact-build verification would require a separate decision backed by evidence.

A future standalone host could let Rust or AssemblyScript guests use independent SKSE services without OpenPapyrus. Guests requiring Papyrus dispatch or VM callbacks would still need a compatible provider. Changing the current in-game dependency requires separate approval under decision 0001.

## Acceptance checks before release

- Compare the bundled baseline with the recorded Phase E cases. Verify unselected calls execute once and cancellation and save transitions preserve VM ownership.
- Test missing, unknown and modified DLLs, including two binaries reporting the same version. Confirm no hooks activate on mismatches or failed guest initialization.
- Test opt-out with zero network requests, offline cache hits, timeouts, interrupted writes, invalid signatures, revoked revisions and downgrade attempts.
- Exercise updates before and after activation. Confirm late downloads leave the running session unchanged, declining restart preserves play, and a failed relaunch cannot loop.
- Verify MO2 profile selection and manual startup separately. Record each tested runtime pair and capability before advertising support.
