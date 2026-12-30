param(
    [string]$Msi="$PSScriptRoot\build\devhost\WinSubnetMap-x64.msi",
    [string]$Adapter='Wi-Fi',
    [string]$Prefix='10.10.13.0/24'
)
$ErrorActionPreference='Stop'
$path=(Resolve-Path -LiteralPath $Msi).Path
if($Prefix -notmatch '^\d{1,3}(\.\d{1,3}){3}/(1[6-9]|2\d|30)$'){ throw 'Expected private network /16 through /30.' }
$nic=([guid](Get-NetAdapter -Name $Adapter).InterfaceGuid).ToString('B').ToUpperInvariant()
$sid=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
if(Get-Process WinSubnetMap,WinSubnetMap-next -ErrorAction SilentlyContinue){throw 'Close existing gateway consoles first.'}
$arguments='/i "'+$path+'" /passive /norestart DEVSID='+$sid+' TESTADAPTER='+$nic+' TESTPREFIX='+$Prefix
"Installing LocalSystem host for $Adapter $Prefix with engine access for $sid"
$installer=Start-Process -FilePath "$env:SystemRoot\System32\msiexec.exe" -Verb RunAs -ArgumentList $arguments -PassThru -Wait
if($installer.ExitCode -ne 0){throw "Windows Installer exit code $($installer.ExitCode)"}
Get-Service WinSubnetMap
