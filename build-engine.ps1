param([string]$OutDir="$PSScriptRoot\build\engine")
$ErrorActionPreference="Stop"
$tools="C:\raylib\w64devkit\bin"
New-Item -ItemType Directory -Force $OutDir | Out-Null
& "$tools\windres.exe" "$PSScriptRoot\src\version.rc" -O coff -o "$OutDir\engine.o"
if ($LASTEXITCODE) { throw "Engine resources failed" }
& "$tools\g++.exe" -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -std=c++17 -O2 -Wall -Wextra -static -m64 -municode "$PSScriptRoot\src\engine.cpp" "$OutDir\engine.o" -o "$OutDir\WinSubnetMap.exe" -liphlpapi -lws2_32 -ladvapi32
if ($LASTEXITCODE) { throw "Engine compilation failed" }
