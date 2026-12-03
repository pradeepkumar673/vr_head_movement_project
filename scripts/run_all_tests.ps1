# Run all automated Windows C++ (Debug+Release), Android TypeScript/Jest, and Android Gradle tests + Debug APK build
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$tp = Join-Path $root "windows-client\third_party"
$vsBat = "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"

if (-not (Test-Path "$tp\mbedtls-debug") -or -not (Test-Path "$tp\mbedtls-release")) {
    & (Join-Path $PSScriptRoot "setup_mbedtls.ps1")
}

$dbgCfg = if (Test-Path "$root\windows-client\build-debug\CMakeCache.txt") { "echo Debug configured" } else { "cmake -S `"$root\windows-client`" -B `"$root\windows-client\build-debug`" -DCMAKE_PREFIX_PATH=`"$tp\mbedtls-debug`"" }
$relCfg = if (Test-Path "$root\windows-client\build-release\CMakeCache.txt") { "echo Release configured" } else { "cmake -S `"$root\windows-client`" -B `"$root\windows-client\build-release`" -DCMAKE_PREFIX_PATH=`"$tp\mbedtls-release`"" }

cmd /c "`"$vsBat`" && $dbgCfg && cmake --build `"$root\windows-client\build-debug`" --config Debug -j 8 && ctest --test-dir `"$root\windows-client\build-debug`" -C Debug --output-on-failure && $relCfg && cmake --build `"$root\windows-client\build-release`" --config Release -j 8 && ctest --test-dir `"$root\windows-client\build-release`" -C Release --output-on-failure"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmd /c "cd /d `"$root\android-app`" && npm run typecheck && npm test"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$javaHome = "C:\Program Files\Eclipse Adoptium\jdk-17.0.21.10002-hotspot"
if (Test-Path $javaHome) { $env:JAVA_HOME = $javaHome; $env:Path = "$javaHome\bin;$env:Path" }
if (-not $env:ANDROID_HOME -and (Test-Path "$env:LOCALAPPDATA\Android\Sdk")) {
    $env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk"
}

Push-Location (Join-Path $root "android-app\android")
try {
    .\gradlew.bat :app:testDebugUnitTest :app:assembleDebug
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} finally {
    Pop-Location
}
Write-Host "ALL WINDOWS AND ANDROID BUILDS + TESTS PASSED."
