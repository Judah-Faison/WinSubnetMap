param(
    [Parameter(Mandatory)][string]$WixBin,
    [string]$BuildDir = "$PSScriptRoot\build"
)
$ErrorActionPreference = "Stop"
$wix = (Resolve-Path $WixBin).Path
$build = (Resolve-Path $BuildDir).Path
Push-Location $PSScriptRoot
try {
    foreach ($name in "WinSubnetMapHost.exe","WinSubnetMap.exe","Observe.exe","WinDivert.dll","WinDivert64.sys","WinDivert-LICENSE.txt") {
        if (!(Test-Path -LiteralPath (Join-Path $build $name) -PathType Leaf)) {
            throw "Build $name first with build.ps1 -WinDivert <distribution folder>"
        }
    }
    $license = (Get-Content LICENSE) -join "\par "
    $intro = "Fresh installations start with NAT disabled. Upgrades preserve saved gateway policy and development access. Setup starts the LocalSystem gateway service and copies WinDivert 2.2.2 (LGPLv3). See WinDivert-LICENSE.txt. The enable command loads its driver."
    $intro = $intro.Replace("\","\\")
    "{\rtf1\ansi{\fonttbl{\f0 Segoe UI;}}\f0\fs19\b $intro\b0\par\par $license}" |
        Set-Content "$build\license.rtf" -Encoding ascii
    & "$wix\candle.exe" -nologo -arch x64 "-dBuild=$build" -out "$build\Product.wixobj" installer\Product.wxs
    if ($LASTEXITCODE) { throw "WiX compilation failed" }
    & "$wix\light.exe" -nologo -sval -spdb -ext "$wix\WixUIExtension.dll" -out "$build\WinSubnetMap-x64.msi" "$build\Product.wixobj"
    if ($LASTEXITCODE) { throw "WiX linking failed" }
} finally {
    Pop-Location
}
