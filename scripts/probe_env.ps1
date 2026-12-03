# Environment & Hardware Discovery Script (Step 1)
Write-Output "=== OS & Hardware ==="
Get-CimInstance Win32_OperatingSystem | Select-Object Caption, Version, BuildNumber, OSArchitecture | Format-List
Get-CimInstance Win32_ComputerSystem | Select-Object Manufacturer, Model, TotalPhysicalMemory | Format-List
Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion | Format-List

Write-Output "=== Toolchain ==="
foreach ($cmd in @("git", "cmake", "node", "npm", "python", "java", "adb")) {
    $c = Get-Command $cmd -ErrorAction SilentlyContinue
    if ($c) { Write-Output "$cmd : $($c.Source)" } else { Write-Output "$cmd : NOT FOUND" }
}
