#requires -Version 7.0
param(
    [ValidateSet('list', 'build', 'dist', 'check', 'fmt')]
    [string]$Recipe
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

function Invoke-ProjectTool {
    param([string]$Tool, [string[]]$Arguments)

    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
}

function Build-Project {
    if (!(Test-Path -LiteralPath 'xmake.lua')) {
        throw 'No xmake.lua yet. This checkout has no build targets.'
    }
    Invoke-ProjectTool xmake @('config', '-m', 'release', '-o', 'build')
    Invoke-ProjectTool xmake @('build')
}

switch ($Recipe) {
    'list' {
        Invoke-ProjectTool just @('--list')
    }
    'build' {
        Build-Project
    }
    'dist' {
        Build-Project
        $destination = Join-Path $PWD 'dist'
        Invoke-ProjectTool xmake @('install', '-o', $destination)
        $file = Get-ChildItem -LiteralPath $destination -File -Recurse | Select-Object -First 1
        if (!$file) {
            throw 'Xmake installed no mod files.'
        }
    }
    'check' {
        Invoke-ProjectTool just @('--unstable', '--fmt', '--check')
        Invoke-ProjectTool git @('diff', '--check')
        Invoke-ProjectTool git @('diff', '--cached', '--check')
        if (Test-Path -LiteralPath 'xmake.lua') {
            Build-Project
            Invoke-ProjectTool xmake @('test')
        }
    }
    'fmt' {
        Invoke-ProjectTool just @('--unstable', '--fmt')
    }
}
