set shell := ["sh", "scripts/pwsh.sh"]
set windows-shell := ["powershell.exe", "-NoProfile", "-NonInteractive", "-File", "scripts/pwsh.ps1"]

# List developer commands.
default:
    @list

# Report required and optional tools.
doctor:
    @doctor

# Create the uv virtual environment and install verified dependencies.
setup:
    @setup

# Build the standalone runner and selector checks.
build:
    @build

# Cross-build the Windows runner with Zig on Linux.
cross:
    @cross

# Build and stage the SKSE plugin into dist.
dist:
    @dist

# Build, stage, and copy dist files into SKYRIM_WASM_MO2_MOD.
deploy:
    @deploy

# Check formatting, static analysis, the Rust workspace and native tests.
check:
    @check

# Format maintained developer tools and tests.
fmt:
    @fmt

# Run the complete standalone suite.
test:
    @test

# Check the PEX decoder, interpreter, translator and policies.
test-papyrus:
    @test-papyrus

# Run native smoke and Wasmtime isolation checks.
test-wasm:
    @test-wasm

# Compare translated PEX with the reference interpreter.
test-compatibility:
    @test-compatibility

# Compare a captured VM trace with both standalone paths.
compare-trace file:
    @compare-trace {{ file }}

# Prepare a local Windows Rust probe without deploying or launching Skyrim.
prepare-rust-probe:
    @prepare-rust-probe

# Prepare the isolated Windows comparison harness.
prepare-rust-validation:
    @prepare-rust-validation

# Compile seven standalone Papyrus fixtures with Caprica.
compile-papyrus:
    @compile-papyrus

# Measure guest calls including Python entry overhead.
benchmark:
    @benchmark

# Show Skyrim PEX functions, values, operations and eligibility.
inspect-pex file:
    @inspect-pex {{ file }}

# Show WebAssembly sections and instructions.
inspect-wasm file:
    @inspect-wasm {{ file }}
