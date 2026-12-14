#requires -Version 7.0
param([string]$Recipe)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

$command, $file = $Recipe -split ' ', 2
$platform = if ($IsWindows) { 'windows' } else { 'linux' }
$bootstrap = if ($IsWindows) { 'python' } else { 'python3' }
$bin = if ($IsWindows) { '.tools/dev/Scripts' } else { '.tools/dev/bin' }
$python = Join-Path $bin 'python'
$requirements = 'tools/requirements.txt'
$stamp = '.tools/dev/requirements.sha256'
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

    $hash = (Get-FileHash $requirements).Hash

    if (!(Test-Path $stamp) -or (Get-Content $stamp -Raw).Trim() -ne $hash -or $command -eq 'setup') {
        Invoke-ProjectTool $bootstrap @('-m', 'venv', '.tools/dev')
        Invoke-ProjectTool $python @(
            '-m', 'pip', 'install', '--disable-pip-version-check',
            '--require-hashes', '--only-binary=:all:', '-r', $requirements
        )

        Set-Content $stamp $hash
    }

    Invoke-ProjectTool $python @('-B', 'tools/dependencies.py', $platform)
}

function Build-Project {
    Invoke-ProjectTool xmake @('config', '-m', 'release', '-o', 'build')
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

    $options += @('docs/research/phase-a/bridge.rs', 'docs/research/phase-c/guests/probe.rs')
    Invoke-ProjectTool rustfmt $options
}

function Test-Formatting {
    Format-Rust -Check
    Invoke-ProjectTool just @('--unstable', '--fmt', '--check')
    Invoke-ProjectTool git @('diff', '--check')
    Invoke-ProjectTool git @('diff', '--cached', '--check')
    Invoke-ProjectTool "$bin/ruff" @('format', '--check', 'tools', 'tests')
    Invoke-ProjectTool "$bin/ruff" @('check', 'tools', 'tests')
    Invoke-ProjectTool "$bin/clang-format" @('--dry-run', '--Werror', 'tools/replay.cpp')
    Invoke-ProjectTool "$bin/clang-tidy" @(
        'tools/replay.cpp', '--', '-std=c++20', '-isystem', ".tools/wasmtime-$platform/include"
    )
}

function Show-Environment {
    $missing = @()

    foreach ($tool in @('git', 'just', 'xmake', 'rustfmt', $bootstrap)) {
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

    & $bootstrap -c 'import sys; print(sys.version); sys.exit(int(sys.version_info < (3, 11)))'

    if ($LASTEXITCODE -ne 0) {
        throw 'Install Python 3.11 or later with venv and pip.'
    }
}

function Compile-Fixtures {
    if (!$env:CAPRICA -or !(Test-Path -LiteralPath $env:CAPRICA -PathType Leaf)) {
        throw 'Set CAPRICA to the full path of Caprica.exe. See docs/development/setup.md.'
    }

    $output = Join-Path $PWD "build/caprica/$([guid]::NewGuid())"
    New-Item -ItemType Directory -Path $output | Out-Null
    Copy-Item docs/research/phase-b/Probe.psc, docs/research/phase-b/Probe.flg, tests/*.psc $output

    Push-Location $output

    try {
        foreach ($script in @('Probe', 'ValueBase', 'ValueChild')) {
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

    Invoke-ProjectTool $python @('-B', 'docs/research/phase-b/verify.py', "$output/Probe.pex")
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
    'dist' {
        throw 'Mod packaging and MO2 deployment are blocked until a real plugin exists.'
    }
}

Initialize-Dependencies

switch ($command) {
    'setup' {
        Show-Environment
    }
    'build' {
        Build-Project
    }
    'cross' {
        if (!$IsLinux) {
            throw 'Use just build on Windows. The cross recipe targets Windows from Linux.'
        }

        Invoke-ProjectTool $python @('-B', 'tools/dependencies.py', 'windows', '--cross')
        Invoke-ProjectTool xmake @('build', 'windows-replay')
    }
    'check' {
        Test-Formatting
        Test-Project
    }
    'fmt' {
        Format-Rust
        Invoke-ProjectTool just @('--unstable', '--fmt')
        Invoke-ProjectTool "$bin/ruff" @('format', 'tools', 'tests')
        Invoke-ProjectTool "$bin/clang-format" @('-i', 'tools/replay.cpp')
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
