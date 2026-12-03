# Packages Windows Release deliverable & Android Debug APK (v0.2.0) with SHA256 checksums
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root "dist"
$stage = Join-Path $dist "vr_client-v0.2.0-win64"

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$exe = Join-Path $root "windows-client\build-release\Release\vr_client.exe"
if (-not (Test-Path $exe)) {
    Write-Error "Release vr_client.exe not found. Build Release first."
    exit 1
}

Copy-Item $exe $stage
Copy-Item (Join-Path $root "README.md") $stage
Copy-Item (Join-Path $root "LICENSE") $stage
Copy-Item (Join-Path $root "scripts\start_vr_session.ps1") $stage

$zipPath = Join-Path $dist "vr_client-v0.2.0-win64.zip"
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
Compress-Archive -Path "$stage\*" -DestinationPath $zipPath

$winHash = (Get-FileHash $zipPath -Algorithm SHA256).Hash
$lines = @("$winHash  vr_client-v0.2.0-win64.zip")

$apkSrc = Join-Path $root "android-app\android\app\build\outputs\apk\debug\app-debug.apk"
if (Test-Path $apkSrc) {
    $apkDst = Join-Path $dist "vr-head-movement-debug-v0.2.0.apk"
    Copy-Item $apkSrc $apkDst -Force
    $apkHash = (Get-FileHash $apkDst -Algorithm SHA256).Hash
    $lines += "$apkHash  vr-head-movement-debug-v0.2.0.apk"
    Write-Host "Packaged APK: $apkDst"
}

Set-Content -Path (Join-Path $dist "SHA256SUMS.txt") -Value $lines
Write-Host "Packaged Win64: $zipPath"
Get-Content (Join-Path $dist "SHA256SUMS.txt")
