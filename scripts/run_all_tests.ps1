# Run all automated Windows C++ and Android TypeScript/Jest tests
$ErrorActionPreference = "Stop"
cmd /c '"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" && cmake -S windows-client -B windows-client/build && cmake --build windows-client/build --config Debug && cmake --build windows-client/build --config Release && ctest --test-dir windows-client/build -C Debug --output-on-failure && ctest --test-dir windows-client/build -C Release --output-on-failure'
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmd /c "cd android-app && npm run typecheck && npm test"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "ALL AUTOMATED TESTS PASSED."
