#requires -Version 7.0
param([string]$Recipe)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

$command, $file = $Recipe -split ' ', 2
$platform = if ($IsWindows) { 'windows' } else { 'linux' }
$pythonVersion = '3.12'
$venv = '.tools/dev'
$bin = if ($IsWindows) { "$venv/Scripts" } else { "$venv/bin" }
$python = if ($IsWindows) { "$bin/python.exe" } else { "$bin/python" }
$requirements = 'tools/requirements.txt'
$stamp = "$venv/dependencies.stamp"
$nativeSources = @(
    'tools/replay.cpp'
    'src/runtime/guest_call.cpp'
    'src/runtime/pex_translator.cpp'
    'src/plugin/skse_entry.cpp'
    'tests/selection.cpp'
    'tests/skse_loader.cpp'
    'tests/g10_consumer_plugin.cpp'
    'tests/translator.cpp'
    'tests/rust_bridge.cpp'
    'tests/rust_runtime.cpp'
)
$portableNativeSources = $nativeSources | Where-Object {
    $_ -notin @('src/plugin/skse_entry.cpp', 'tests/skse_loader.cpp', 'tests/g10_consumer_plugin.cpp')
}
$nativeHeaders = @(
    'src/runtime/guest_call.h'
    'src/runtime/pex_translator.h'
    'src/runtime/rust_bridge.h'
    'src/runtime/rust_runtime.h'
    'src/plugin/openpapyrus_abi.h'
    'src/plugin/batch_validation.inl'
    'src/plugin/selection.h'
    'src/plugin/skse_abi.h'
    'src/plugin/skyrim_wasm_api.h'
)
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:RUFF_CACHE_DIR = Join-Path $PWD 'build/ruff'

function Invoke-ProjectTool {
    param([string]$Tool, [string[]]$Arguments)

    & $Tool @Arguments

    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
}

function Initialize-Dependencies {
    if (!$IsLinux -and !$IsWindows) {
        throw 'The standalone toolchain supports Windows and Linux x64.'
    }

    $requirementsHash = (Get-FileHash $requirements).Hash
    $expectedStamp = "uv $pythonVersion $requirementsHash"
    $environmentReady = (Test-Path $python -PathType Leaf) -and
        (Test-Path $stamp -PathType Leaf) -and
        ((Get-Content $stamp -Raw).Trim() -eq $expectedStamp)

    if (!$environmentReady -or $command -eq 'setup') {
        Invoke-ProjectTool uv @('venv', '--python', $pythonVersion, '--clear', $venv)
        Invoke-ProjectTool uv @(
            'pip', 'sync', '--python', $python,
            '--require-hashes', '--only-binary', ':all:', $requirements
        )

        Set-Content $stamp $expectedStamp
    }

    Invoke-ProjectTool $python @('-B', 'tools/dependencies.py', $platform)
}

function Build-Project {
    $options = @('config', '-y', '-m', 'release', '-o', 'build')

    if ($IsWindows) {
        $options += @('--plat=windows', '--arch=x64', '--toolchain=msvc')
    }

    Invoke-ProjectTool xmake $options
    Invoke-ProjectTool xmake @('build')
}

function Test-Papyrus {
    Invoke-ProjectTool $python @('-B', 'docs/research/phase-b/verify.py')
    Invoke-ProjectTool $python @('-B', 'docs/research/phase-b/artifacts.py')
}

function Test-Wasm {
    Invoke-ProjectTool xmake @('test')
    Invoke-ProjectTool $python @('-B', 'docs/research/phase-a/isolation.py')
}

function Test-Compatibility {
    Invoke-ProjectTool $python @('-B', 'tools/lab.py', 'compare')
}

function Test-Project {
    Invoke-ProjectTool cargo @('test', '--workspace', '--locked')
    Build-Project
    Test-Papyrus
    Test-Wasm
    Test-Compatibility

    Invoke-ProjectTool $python @('-B', '-m', 'unittest', 'discover', '-s', 'tests', '-v')
}

function Format-Rust([switch]$Check) {
    $options = @('--edition', '2021')

    if ($Check) {
        $options += '--check'
    }

    $options += @(
        'docs/research/phase-a/bridge.rs',
        'docs/research/phase-c/guests/probe.rs',
        'guests/rust-example/src/lib.rs'
    )
    Invoke-ProjectTool rustfmt $options
}

function Test-Formatting {
    Invoke-ProjectTool cargo @('fmt', '--all', '--check')
    Format-Rust -Check
    Invoke-ProjectTool just @('--unstable', '--fmt', '--check')
    Invoke-ProjectTool git @('diff', '--check')
    Invoke-ProjectTool git @('diff', '--cached', '--check')
    Invoke-ProjectTool "$bin/ruff" @('format', '--check', 'tools', 'tests')
    Invoke-ProjectTool "$bin/ruff" @('check', 'tools', 'tests')
    Invoke-ProjectTool "$bin/clang-format" (@('--dry-run', '--Werror') + $nativeSources + $nativeHeaders)
    Invoke-ProjectTool "$bin/clang-tidy" ($portableNativeSources + @(
        '--header-filter=(guest_call|pex_translator|rust_bridge|rust_runtime|selection)\.h$', '--', '-std=c++20', '-DSKYRIM_RUST_COMPILER', '-Isrc/runtime',
        '-isystem', ".tools/wasmtime-$platform/include"
    ))
}

function Show-Environment {
    $missing = @()

    foreach ($tool in @('git', 'just', 'xmake', 'cargo', 'rustfmt', 'uv')) {
        $path = Get-Command $tool -CommandType Application -ErrorAction SilentlyContinue |
            Select-Object -First 1

        if (!$path) {
            $missing += $tool
            continue
        }

        Write-Host "$tool $($path.Source)"
    }

    $compilers = if ($IsWindows) { @('cl') } else { @('g++', 'clang++') }
    $compiler = Get-Command $compilers -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1

    if ($compiler) {
        Write-Host "Compiler $($compiler.Source)"
    } elseif ($IsWindows) {
        Write-Host 'Compiler: Xmake will look for Visual Studio C++ tools at build time.'
    } else {
        $missing += ($compilers -join ' or ')
    }

    Write-Host "PowerShell $($PSVersionTable.PSVersion)"
    Write-Host "Dependency stamp present $(Test-Path $stamp)"
    Write-Host "Optional Caprica configured $([bool]$env:CAPRICA)"
    Write-Host "Optional Zig available $([bool](Get-Command zig -ErrorAction SilentlyContinue))"

    if ($missing.Count) {
        throw "Install the missing prerequisites listed in README.md — $($missing -join ', ')"
    }

    Invoke-ProjectTool uv @('--version')
}

function Prepare-RustProbe {
    if (!$IsWindows) {
        throw 'The Rust probe requires Windows x64, MSVC and Caprica.'
    }

    if (!$env:CAPRICA -or !(Test-Path -LiteralPath $env:CAPRICA -PathType Leaf)) {
        throw 'Set CAPRICA to the full path of Caprica.exe.'
    }

    $caprica = (Resolve-Path -LiteralPath $env:CAPRICA).Path
    $root = Join-Path $PWD "build/rust-probe/$([guid]::NewGuid())"
    $source = Join-Path $root 'source'
    $data = Join-Path $root 'Data'
    $scripts = Join-Path $data 'Scripts'
    $plugins = Join-Path $data 'SKSE/Plugins'
    New-Item -ItemType Directory -Path $source, $scripts | Out-Null
    Copy-Item tests/RustPortProbe.psc, tests/rust-probe/*.psc, docs/research/phase-b/Probe.flg $source

    Push-Location $source
    try {
        foreach ($name in @('RustPortProbe', 'RustPortCaller')) {
            Invoke-ProjectTool $caprica @('-g', 'skyrim', '-f', 'Probe.flg', '--enable-debug-info=0', "$name.psc")
            Copy-Item -LiteralPath "$name.pex" -Destination $scripts
        }
    }
    finally {
        Pop-Location
    }

    Invoke-ProjectTool xmake @('config', '-y', '-m', 'release', '-o', 'build', '--plat=windows', '--arch=x64', '--toolchain=msvc')
    Invoke-ProjectTool xmake @('build', 'rust-probe-plugin')
    Invoke-ProjectTool xmake @('install', '-o', $data, 'rust-probe-plugin')
    Copy-Item tests/rust-probe/Skyrim-Wasm.ini $plugins
    Invoke-ProjectTool $python @(
        '-c',
        "import pathlib, sys, wasmtime; pathlib.Path(sys.argv[1]).write_bytes(wasmtime.wat2wasm(pathlib.Path('tests/fixtures/fixed_return.wat').read_text()))",
        (Join-Path $plugins 'skyrim-wasm-guest.wasm')
    )

    foreach ($file in @('Skyrim-Wasm.dll', 'wasmtime.dll', 'Skyrim-Wasm.ini', 'skyrim-wasm-guest.wasm')) {
        if (!(Test-Path -LiteralPath (Join-Path $plugins $file) -PathType Leaf)) {
            throw "Missing probe component $file"
        }
    }

    Get-ChildItem -LiteralPath $data -File -Recurse | Get-FileHash -Algorithm SHA256 |
        Export-Csv -NoTypeInformation -Path (Join-Path $root 'sha256.csv')
    Write-Host "Prepared local probe at $root. Nothing deployed."
}

function Prepare-RustValidation {
    if (!$IsWindows -or !$env:CAPRICA -or !$env:SKYRIM_SCRIPT_SOURCE -or !$env:SR25_QUEST) {
        throw 'Set CAPRICA, SKYRIM_SCRIPT_SOURCE and SR25_QUEST on Windows.'
    }

    $questHash = 'FAE9DA43C646A5A5A13C66A135B44B8B85ABD6F20FED7417CED8950830415E55'
    if ((Get-FileHash -LiteralPath $env:SR25_QUEST).Hash -ne $questHash) {
        throw 'Expected the original D09 manual quest.'
    }

    $root = Join-Path $PWD "build/validation/$([guid]::NewGuid())"
    $source = Join-Path $root 'source'
    $data = Join-Path $root 'Data'
    $scripts = Join-Path $data 'Scripts'
    $plugins = Join-Path $data 'SKSE/Plugins'
    New-Item -ItemType Directory -Path $source, $scripts | Out-Null
    Copy-Item tests/validation/BatchHelper.psc, tests/validation/BatchParent.psc $source
    Copy-Item tests/RustPortProbe.psc, tests/rust-probe/RustPortCaller.psc $source
    Invoke-ProjectTool $python @('-B', 'tools/validation_cases.py', $source)

    $imports = (Resolve-Path -LiteralPath $env:SKYRIM_SCRIPT_SOURCE).Path
    $flags = Join-Path $imports 'TESV_Papyrus_Flags.flg'
    Push-Location $source
    try {
        Invoke-ProjectTool $env:CAPRICA @('-g', 'skyrim', '-i', $imports, '-f', $flags, '--enable-debug-info=0', '.')
        foreach ($script in Get-ChildItem -File -Filter '*.psc') {
            Copy-Item -LiteralPath "$($script.BaseName).pex" -Destination $scripts
        }
    }
    finally {
        Pop-Location
    }

    Copy-Item -LiteralPath $env:SR25_QUEST -Destination "$data/PhaseEBaselineManual.esp"
    Invoke-ProjectTool xmake @('config', '-y', '-m', 'release', '-o', 'build', '--plat=windows', '--arch=x64', '--toolchain=msvc', '--rust_probe=n')
    Invoke-ProjectTool xmake @('build', 'rust-validation-plugin')
    Invoke-ProjectTool xmake @('install', '-o', $data, 'rust-validation-plugin')
    Copy-Item tests/rust-probe/Skyrim-Wasm.ini $plugins
    Invoke-ProjectTool $python @(
        '-c',
        "import pathlib, sys, wasmtime; pathlib.Path(sys.argv[1]).write_bytes(wasmtime.wat2wasm(pathlib.Path('tests/fixtures/fixed_return.wat').read_text()))",
        (Join-Path $plugins 'skyrim-wasm-guest.wasm')
    )

    $files = Get-ChildItem -LiteralPath $data -File -Recurse
    if ($files.Count -ne 13 -or $files.Name -contains 'Debug.pex') {
        throw 'Unexpected validation kit contents.'
    }

    $files | Get-FileHash -Algorithm SHA256 | Export-Csv -Path "$root/sha256.csv"
    Write-Host "Prepared validation kit at $root. Nothing deployed."
}

function Compile-Fixtures {
    if (!$env:CAPRICA -or !(Test-Path -LiteralPath $env:CAPRICA -PathType Leaf)) {
        throw 'Set CAPRICA to the full path of Caprica.exe. See docs/development/setup.md.'
    }

    $output = Join-Path $PWD "build/caprica/$([guid]::NewGuid())"
    New-Item -ItemType Directory -Path $output | Out-Null
    Copy-Item docs/research/phase-b/*.psc, docs/research/phase-b/Probe.flg, tests/*.psc $output
    Copy-Item docs/research/phase-e/PhaseEControl.psc, docs/research/phase-e/PhaseECaller.psc $output

    Push-Location $output

    try {
        foreach ($script in @('Probe', 'Negate', 'CompareInt', 'ValueBase', 'ValueChild', 'PhaseEControl', 'PhaseECaller')) {
            $options = @('-g', 'skyrim', '-f', 'Probe.flg', '--enable-debug-info=0', "$script.psc")

            if ($IsWindows) {
                Invoke-ProjectTool $env:CAPRICA $options
            } else {
                $wine = if ($env:WINE) { $env:WINE } else { 'wine' }
                Invoke-ProjectTool $wine (@($env:CAPRICA) + $options)
            }
        }
    }
    finally {
        Pop-Location
    }

    Invoke-ProjectTool $python @('-B', 'docs/research/phase-b/verify.py', "$output/Probe.pex", "$output/Negate.pex", "$output/CompareInt.pex")
    Invoke-ProjectTool $python @('-B', 'tools/verify_fixtures.py', $output)
    Write-Host "Compiled fixtures in $output"
}

switch ($command) {
    'list' {
        Invoke-ProjectTool just @('--list')
        return
    }
    'doctor' {
        Show-Environment
        return
    }
}

Initialize-Dependencies

switch ($command) {
    'setup' {
        Show-Environment
        Invoke-ProjectTool $python @('--version')
    }
    'build' {
        Build-Project
    }
    'dist' {
        if (!$IsWindows) {
            throw 'Use just dist on Windows to build and stage the MSVC SKSE plugin.'
        }

        $config = @('config', '-y', '-m', 'release', '-o', 'build', '--plat=windows', '--arch=x64', '--toolchain=msvc')
        Invoke-ProjectTool xmake $config
        Invoke-ProjectTool xmake @('build', 'skyrim-wasm-plugin')

        if (Test-Path -LiteralPath 'dist') {
            Remove-Item -LiteralPath 'dist' -Recurse -Force
        }

        Invoke-ProjectTool xmake @('install', '-o', 'dist', 'skyrim-wasm-plugin')

        Invoke-ProjectTool $python @(
            '-c',
            "import pathlib, wasmtime; pathlib.Path('dist/SKSE/Plugins/skyrim-wasm-guest.wasm').write_bytes(wasmtime.wat2wasm(pathlib.Path('tests/fixtures/fixed_return.wat').read_text()))"
        )

        foreach ($required in @('dist/SKSE/Plugins/Skyrim-Wasm.dll', 'dist/SKSE/Plugins/wasmtime.dll', 'dist/SKSE/Plugins/skyrim-wasm-guest.wasm')) {
            if (!(Test-Path -LiteralPath $required -PathType Leaf)) {
                throw "Expected staged file $required was not created."
            }
        }

        Write-Host 'Staged mod files in dist/SKSE/Plugins/'
    }
    'deploy' {
        if (!$IsWindows) {
            throw 'Use just deploy on Windows to deploy to Mod Organizer 2.'
        }
        if (!$env:SKYRIM_WASM_MO2_MOD) {
            throw 'Set SKYRIM_WASM_MO2_MOD to your MO2 mod folder (for example C:\Modding\MO2\mods\Skyrim WASM).'
        }

        $config = @('config', '-y', '-m', 'release', '-o', 'build', '--plat=windows', '--arch=x64', '--toolchain=msvc')
        Invoke-ProjectTool xmake $config
        Invoke-ProjectTool xmake @('build', 'skyrim-wasm-plugin')

        if (Test-Path -LiteralPath 'dist') {
            Remove-Item -LiteralPath 'dist' -Recurse -Force
        }

        Invoke-ProjectTool xmake @('install', '-o', 'dist', 'skyrim-wasm-plugin')
        Invoke-ProjectTool $python @(
            '-c',
            "import pathlib, wasmtime; pathlib.Path('dist/SKSE/Plugins/skyrim-wasm-guest.wasm').write_bytes(wasmtime.wat2wasm(pathlib.Path('tests/fixtures/fixed_return.wat').read_text()))"
        )

        $targetPlugins = Join-Path $env:SKYRIM_WASM_MO2_MOD 'SKSE\Plugins'
        New-Item -ItemType Directory -Path $targetPlugins -Force | Out-Null
        Copy-Item -Path 'dist\SKSE\Plugins\*' -Destination $targetPlugins -Force
        Write-Host "Deployed SKSE/Plugins/* to $targetPlugins"
    }
    'cross' {
        if (!$IsLinux) {
            throw 'Use just build on Windows. The cross recipe targets Windows from Linux.'
        }

        Invoke-ProjectTool $python @('-B', 'tools/dependencies.py', 'windows', '--cross')
        Invoke-ProjectTool xmake @('build', 'windows-replay')
        Invoke-ProjectTool xmake @('build', 'windows-plugin')
        Invoke-ProjectTool xmake @('build', 'windows-loader-test')
    }
    'check' {
        Test-Formatting
        Test-Project
    }
    'fmt' {
        Invoke-ProjectTool cargo @('fmt', '--all')
        Format-Rust
        Invoke-ProjectTool just @('--unstable', '--fmt')
        Invoke-ProjectTool "$bin/ruff" @('format', 'tools', 'tests')
        Invoke-ProjectTool "$bin/clang-format" (@('-i') + $nativeSources + $nativeHeaders)
    }
    'test' {
        Test-Project
    }
    'test-papyrus' {
        Test-Papyrus
    }
    'test-wasm' {
        Build-Project
        Test-Wasm
    }
    'test-compatibility' {
        Build-Project
        Test-Compatibility
    }
    'prepare-rust-probe' {
        Prepare-RustProbe
    }
    'prepare-rust-validation' {
        Prepare-RustValidation
    }
    'compile-papyrus' {
        Compile-Fixtures
    }
    'compare-trace' {
        Build-Project
        Invoke-ProjectTool $python @('-B', 'tools/lab.py', 'trace', $file)
    }
    'inspect-pex' {
        Invoke-ProjectTool $python @('-B', 'tools/lab.py', 'inspect-pex', $file)
    }
    'inspect-wasm' {
        $path = (Resolve-Path -LiteralPath $file).Path
        Invoke-ProjectTool '.tools/wasm-objdump' @('-x', '-d', $path)
    }
    'benchmark' {
        Invoke-ProjectTool $python @('-B', 'tools/lab.py', 'benchmark')
    }
    default {
        throw "Unknown recipe $command"
    }
}
