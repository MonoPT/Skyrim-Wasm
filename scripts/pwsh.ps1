param([string]$Recipe)

$ErrorActionPreference = 'Stop'
$existing = Get-Command pwsh.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($existing) {
    & $existing.Source -NoProfile -NonInteractive -Command 'exit [int]($PSVersionTable.PSVersion.Major -ne 7)'
    if ($LASTEXITCODE -eq 0) {
        & $existing.Source -NoProfile -NonInteractive -File scripts/recipes.ps1 $Recipe
        exit $LASTEXITCODE
    }
}

$version = '7.7.1'
$architecture = $env:PROCESSOR_ARCHITEW6432
if (!$architecture) {
    $architecture = $env:PROCESSOR_ARCHITECTURE
}

switch ($architecture) {
    'AMD64' {
        $arch = 'x64'
        $digest = '8f4c3878c8da9a5a599c23294fd585ab3c4269a4ec140cf18b7904cdca132a48'
    }
    'ARM64' {
        $arch = 'arm64'
        $digest = 'b0717912547d5ec7c1cf02ab61543fe1034ac6d1e91a4bba96d317cab5b9fe42'
    }
    default {
        throw 'Install PowerShell 7 for this architecture.'
    }
}

$runtime = ".tools/pwsh-$version-win-$arch"
$pwsh = Join-Path $runtime 'pwsh.exe'
if (!(Test-Path -LiteralPath $pwsh -PathType Leaf)) {
    $temp = Join-Path '.tools' ([guid]::NewGuid().ToString())
    New-Item -ItemType Directory -Path $temp -Force | Out-Null
    try {
        $archive = Join-Path $temp 'pwsh.zip'
        $url = "https://github.com/PowerShell/PowerShell/releases/download/v$version/PowerShell-$version-win-$arch.zip"
        $ProgressPreference = 'SilentlyContinue'
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $archive
        if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $digest) {
            throw 'PowerShell archive checksum mismatch.'
        }
        Expand-Archive -LiteralPath $archive -DestinationPath "$temp/runtime"
        Move-Item -LiteralPath "$temp/runtime" -Destination $runtime
    }
    finally {
        Remove-Item -LiteralPath $temp -Recurse -Force
    }
}

& $pwsh -NoProfile -NonInteractive -File scripts/recipes.ps1 $Recipe
exit $LASTEXITCODE
