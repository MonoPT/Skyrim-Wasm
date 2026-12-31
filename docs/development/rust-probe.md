# Deferred Rust probe for Skyrim

**Status — prepared in source only.** Windows compilation, deployment and live testing are deferred. The synthetic log tests exercise the checker only. The following steps are for a later authorized session on a disposable profile.

## Prepare locally on Windows

Use the [development setup](setup.md#experimental-skse-loader), MSVC x64 Rust, Caprica, Steam Skyrim 1.6.1170, SKSE 2.2.6 and the pinned OpenPapyrus 1.1.4 fork. Set `CAPRICA` to the executable's absolute path. Start with a clean Xmake configuration using the default probe option.

Run `just prepare-rust-probe`. The dedicated target builds in `build/probe-bin`. Each kit gets a fresh directory under `build/rust-probe` with a SHA-256 manifest. The recipe never installs to a game or mod manager, changes the ordinary plugin's compiler selection or launches a process in Skyrim.

Review the five files under the kit's `Data` directory. Expect two PEX files in Scripts (RustPortCaller and RustPortProbe), plus Skyrim-Wasm.dll, Skyrim-Wasm.ini and skyrim-wasm-guest.wasm in SKSE/Plugins (Wasmtime is statically linked into Skyrim-Wasm.dll). Only the contents of Data belong in the temporary mod. The Debug declaration in source is for compilation only. Never install Debug.pex. Preserve the manifest, Git revision and runtime versions.

## Later live check

1. Use a disposable save and a separate MO2 profile. Ensure no other mod overrides the six files. Enable Papyrus logging and tracing. The [INI](../../tests/rust-probe/Skyrim-Wasm.ini) allows only RustPortProbe.Run. Check initialization before proceeding. Quit if the INI or guest fails to load.
2. Start a fresh session. From an existing test quest or a temporary Papyrus harness, invoke `RustPortCaller.Capture()` once. The [caller](../../tests/rust-probe/RustPortCaller.psc) creates the caller frame required by the plugin. Calling Run directly from the console does not exercise this path.
3. Exit without saving. Before restarting, copy `SKSE/skyrimwasm.log` and `Logs/Script/Papyrus.0.log` from Documents/My Games/Skyrim Special Edition to one capture folder. The plugin overwrites its log at startup.
4. Run `python tools/check_rust_probe.py capture/skyrimwasm.log capture/Papyrus.0.log`. Require Rust selection and three completed Rust returns matching the caller in order. Inputs 35, -7 and 0 must yield 42, 0 and 7. A fallback or incomplete capture is inconclusive. The checker cannot authenticate the logs or prove they came from the same session.
5. Disable the temporary mod and restore the old profile and logging settings. Keep the capture separate from synthetic results. This checks scalar execution only. Host calls, save/load and latent functions need separate live evidence.
