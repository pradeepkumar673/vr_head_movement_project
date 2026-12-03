# Packages Windows Release deliverable (v0.1.0) with SHA256 checksums
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root "dist"
$stage = Join-Path $dist "vr_client-v0.1.0-win64"

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$exe = Join-Path $root "windows-client\build\Release\vr_client.exe"
if (-not (Test-Path $exe)) {
    Write-Error "Release vr_client.exe not found. Build Release first."
    exit 1
}

Copy-Item $exe $stage
Copy-Item (Join-Path $root "README.md") $stage
Copy-Item (Join-Path $root "LICENSE") $stage
Copy-Item (Join-Path $root "scripts\start_vr_session.ps1") $stage

$zipPath = Join-Path $dist "vr_client-v0.1.0-win64.zip"
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
Compress-Archive -Path "$stage\*" -DestinationPath $zipPath

$hash = (Get-FileHash $zipPath -Algorithm SHA256).Hash
Set-Content -Path (Join-Path $dist "SHA256SUMS.txt") -Value "$hash  vr_client-v0.1.0-win64.zip"
Write-Host "Packaged: $zipPath"
Write-Host "SHA256:   $hash"
