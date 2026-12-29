param(
    [Parameter(Mandatory)][string]$WixBin,
    [string]$BuildDir = "$PSScriptRoot\build"
)
$ErrorActionPreference = "Stop"
$wix = (Resolve-Path $WixBin).Path
$build = (Resolve-Path $BuildDir).Path
Push-Location $PSScriptRoot
try {
    foreach ($name in "WinSubnetMap.exe","Observe.exe") {
        if (!(Test-Path -LiteralPath (Join-Path $build $name) -PathType Leaf)) {
            throw "Build $name first with build.ps1 -IncludeDir <header directory>"
        }
    }
    $license = (Get-Content LICENSE) -join "\par "
    $intro = "Monitor-only build. Installs a manual-start service and observation tool. Configure WinSubnetMap.conf in Program Files\WinSubnetMap before starting. No driver is installed."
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
