# Skyrim-Wasm Rust guest example

The optional `Probe.RustGuest` example logs a message, reads Skyrim's TimeScale global (form ID `0x3A`), waits 50 ms and returns the input plus TimeScale with wrapping 32-bit addition. The [source](src/lib.rs) imports `env.host_log`, `env.host_read_global_i32` and `env.host_wait_ms`. See the [host interface](../../wit/README.md).

## Build and install

Use a Windows PowerShell session with Rust, Cargo and rustup installed. Follow the [distribution guide](../../docs/development/setup.md#distribution) first. Keep the standard guest in place. The Rust example uses a separate filename.

From the repository root, build the guest.

```powershell
rustup target add wasm32-unknown-unknown
cargo build --manifest-path guests/rust-example/Cargo.toml --release --target wasm32-unknown-unknown
```

With Cargo's default target directory, the output is `guests/rust-example/target/wasm32-unknown-unknown/release/rust_example.wasm`. Copy it beside the deployed plugin as `SKSE/Plugins/skyrim-wasm-rust-example.wasm` inside the MO2 mod. Neither `just dist` nor `just deploy` installs this example.

Restart Skyrim with the mod enabled. Look for `S8 Rust guest module initialized.` in the plugin log. This confirms module preparation. The [G12 record](../../docs/research/phase-e/README.md) separately describes execution through the Papyrus probe.
