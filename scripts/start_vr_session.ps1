# Quick-start launcher for Windows PC VR session (Step 10)
param(
    [string]$WindowTitle = "Euro Truck Simulator 2",
    [switch]$EnableEts2Bridge,
    [switch]$Preview,
    [int]$Seconds = 0
)

$adb = Get-Command adb -ErrorAction SilentlyContinue
if (-not $adb) {
    $adbPath = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Recurse -Filter "adb.exe" -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
} else {
    $adbPath = $adb.Source
}

if ($adbPath) {
    Write-Host "Checking ADB devices..."
    & $adbPath devices -l
    Write-Host "Forwarding USB tracking socket tcp:27183 -> tcp:27183..."
    & $adbPath forward tcp:27183 tcp:27183
} else {
    Write-Warning "adb.exe not found; USB tracking requires Android Platform Tools."
}

$exe = Join-Path $PSScriptRoot "..\windows-client\build\Release\vr_client.exe"
if (-not (Test-Path $exe)) {
    Write-Error "vr_client.exe not built yet. Build Release first."
    exit 1
}

$argsList = @("--session", "--window", $WindowTitle)
if ($EnableEts2Bridge) { $argsList += "--enable-ets2" }
if ($Preview) { $argsList += "--preview" }
if ($Seconds -gt 0) { $argsList += @("--seconds", "$Seconds") }

Write-Host "Starting vr_client.exe $($argsList -join ' ')"
& $exe @argsList
