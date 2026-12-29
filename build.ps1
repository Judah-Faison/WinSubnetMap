param([string]$IncludeDir, [string]$OutDir = "$PSScriptRoot\build")
$ErrorActionPreference = "Stop"
$compiler = "C:\raylib\w64devkit\bin\g++.exe"
$flags = @("-std=c++17","-O2","-Wall","-Wextra","-static","-m64")
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
& $compiler @flags -municode "$PSScriptRoot\src\service.cpp" -o "$OutDir\WinSubnetMap.exe" -liphlpapi -lws2_32 -lole32 -ladvapi32
if ($LASTEXITCODE) { throw "Service compilation failed" }
if ($IncludeDir) {
    $hash = (Get-FileHash (Join-Path $IncludeDir "windivert.h") -Algorithm SHA256).Hash
    if ($hash -ne "5017A1768C1592FD664C0C2D3D2D30F81FAD4AB98D322B1914C6F0A33FCACDF9") {
        throw "Expected the unmodified v2.2.2 repository header (LF)"
    }
    & $compiler @flags "-I$IncludeDir" "$PSScriptRoot\src\observe.cpp" -o "$OutDir\Observe.exe"
    if ($LASTEXITCODE) { throw "Observer compilation failed" }
}
