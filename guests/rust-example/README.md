# Skyrim-Wasm Rust Guest Example

Minimal `#![no_std]` Rust guest targeting `wasm32-unknown-unknown` using the `S3`/`S8` host imports (`env.host_native_read` and `env.host_wait_ms`).

## Build

```powershell
rustup target add wasm32-unknown-unknown
cargo build --release --target wasm32-unknown-unknown
```

Output: `target/wasm32-unknown-unknown/release/rust_example.wasm`.
