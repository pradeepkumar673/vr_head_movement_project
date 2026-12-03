# Downloads and installs MbedTLS v3.6.2 (with MBEDTLS_SSL_DTLS_SRTP enabled) for libdatachannel WebRTC
$ErrorActionPreference = "Stop"
$tp = Join-Path (Split-Path -Parent $PSScriptRoot) "windows-client\third_party"
New-Item -ItemType Directory -Force -Path $tp | Out-Null

$mbedSrc = Join-Path $tp "mbedtls-src"
if (-not (Test-Path $mbedSrc)) {
    git clone --depth 1 --branch v3.6.2 https://github.com/Mbed-TLS/mbedtls.git $mbedSrc
}
python "$mbedSrc\scripts\config.py" -f "$mbedSrc\include\mbedtls\mbedtls_config.h" set MBEDTLS_SSL_DTLS_SRTP

$vsBat = "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
cmd /c "`"$vsBat`" && cmake -S `"$mbedSrc`" -B `"$tp\mbedtls-bld`" -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF && cmake --build `"$tp\mbedtls-bld`" --config Debug -j 8 && cmake --install `"$tp\mbedtls-bld`" --config Debug --prefix `"$tp\mbedtls-debug`" && cmake --build `"$tp\mbedtls-bld`" --config Release -j 8 && cmake --install `"$tp\mbedtls-bld`" --config Release --prefix `"$tp\mbedtls-release`""
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "MbedTLS Debug & Release installed in $tp"
