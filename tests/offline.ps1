param([string]$OutDir="$PSScriptRoot\..\build\tests")
$ErrorActionPreference='Stop'
New-Item -ItemType Directory -Force $OutDir | Out-Null
foreach ($name in 'engine','channel') {
    $exe=Join-Path $OutDir "$name.exe"
    & 'C:\raylib\w64devkit\bin\g++.exe' -D_WIN32_WINNT=0x0A00 -std=c++17 -O2 -Wall -Wextra -static -m64 "$PSScriptRoot\$name.cpp" -o $exe -ladvapi32
    if ($LASTEXITCODE) { throw "$name compilation failed" }
    if ($name -eq 'channel') {
        & $exe ([Security.Principal.WindowsIdentity]::GetCurrent().User.Value)
    } else { & $exe }
    if ($LASTEXITCODE) { throw "$name test failed" }
}
