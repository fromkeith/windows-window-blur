param(
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
Set-Location $root

if ($Clean) {
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue (Join-Path $root 'build')
}

if (-not (Test-Path (Join-Path $root 'assets\screenblur.ico'))) {
    python (Join-Path $root 'tools\make_icon.py')
}

cmake -S $root -B (Join-Path $root 'build') -A x64
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build (Join-Path $root 'build') --config Release --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $root 'dist\ScreenBlur.exe'
if (Test-Path $exe) {
    $size = [math]::Round((Get-Item $exe).Length / 1KB)
    Write-Host "Built $exe ($size KB)"
} else {
    Write-Error "Build finished but $exe was not produced."
}
