param([string]$WinDivert,[string]$OutDir="$PSScriptRoot\build")
$ErrorActionPreference="Stop"
$tools="C:\raylib\w64devkit\bin"
$wd=(Resolve-Path $WinDivert).Path
New-Item -ItemType Directory -Force $OutDir | Out-Null
if ((Get-AuthenticodeSignature "$wd\x64\WinDivert64.sys").Status -ne "Valid") { throw "Invalid driver signature" }
Copy-Item "$wd\x64\WinDivert.dll","$wd\x64\WinDivert64.sys" $OutDir
Copy-Item "$wd\LICENSE" "$OutDir\WinDivert-LICENSE.txt"
& "$tools\windres.exe" "$PSScriptRoot\src\version.rc" -O coff -o "$OutDir\version.o"
if ($LASTEXITCODE) { throw "Resource compilation failed" }
& "$PSScriptRoot\build-engine.ps1" -OutDir $OutDir
$flags=@("-D_WIN32_WINNT=0x0A00","-DWINVER=0x0A00","-std=c++17","-O2","-Wall","-Wextra","-static","-m64","-I$wd\include")
& "$tools\g++.exe" @flags -municode "$PSScriptRoot\src\service.cpp" "$OutDir\version.o" "$wd\x64\WinDivert.dll" -o "$OutDir\WinSubnetMapHost.exe" -liphlpapi -lws2_32 -lole32 -ladvapi32 -lfwpuclnt
if ($LASTEXITCODE) { throw "Service compilation failed" }
& "$tools\g++.exe" @flags "$PSScriptRoot\src\observe.cpp" "$OutDir\version.o" -o "$OutDir\Observe.exe"
if ($LASTEXITCODE) { throw "Observer compilation failed" }
