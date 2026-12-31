# Restore native static translation tests

Started 2026-12-30. User approved investigating and fixing call_native_static on rust-port. Reproduced on 61a40cc using Wasmtime 48.0.11. Identify the rejected callback, preserve its input contract and rerun translator-tests without weakening assertions.

Completed 2026-12-30. Instrumentation showed ce.ty instead of Utility.GetINIFloat. The packed pointer loses two bits on unaligned literals. BitWriter now owns aligned copies for its lifetime. The full Linux translator-tests binary passed with unchanged assertions. No production decoder edits for this issue.
