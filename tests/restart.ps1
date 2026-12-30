param(
    [string]$Engine="$PSScriptRoot\..\build\engine\WinSubnetMap.exe",
    [string]$Adapter="Wi-Fi",
    [string]$Alias="10.10.13.0/24",
    [string]$DnsTarget
)
$ErrorActionPreference="Stop"
$exe=(Resolve-Path $Engine).Path
if (([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run the engine test as a standard user.'
}
function Wait-GatewayState([string]$Prefix) {
    for ($i=0;$i -lt 24;$i++) {
        $state=& $exe status
        if ($state -and $state.StartsWith($Prefix)) { return $state }
        Start-Sleep -Milliseconds 250
    }
    throw "Expected '$Prefix', last state: $state"
}
function Invoke-DnsCheck([string]$Address) {
    $udp=[Net.Sockets.UdpClient]::new()
    try {
        $udp.Client.ReceiveTimeout=3500
        $udp.Connect([Net.IPAddress]::Parse($Address),53)
        [byte[]]$q=71,86,1,0,0,1,0,0,0,0,0,0,7,101,120,97,109,112,108,101,3,99,111,109,0,0,1,0,1
        [void]$udp.Send($q,$q.Length)
        $peer=[Net.IPEndPoint]::new([Net.IPAddress]::Any,0)
        $b=$udp.Receive([ref]$peer)
        if ($peer.Address.ToString() -ne $Address -or $peer.Port -ne 53 -or $b.Length -lt 12 -or
            $b[0] -ne 71 -or $b[1] -ne 86 -or !($b[2] -band 128) -or ($b[3] -band 15)) {
            throw 'Unexpected DNS response'
        }
        "Verified UDP DNS response from $peer"
    } finally { $udp.Close() }
}
$initial=(Get-CimInstance Win32_Service -Filter "Name='WinSubnetMap'").ProcessId
if (!$initial) { throw 'Host unavailable' }
Wait-GatewayState 'idle:'
for ($cycle=1;$cycle -le 2;$cycle++) {
    $child=Start-Process -FilePath $exe -ArgumentList @('run',('"'+$Adapter+'"'),$Alias) -PassThru -WindowStyle Hidden
    try {
        Wait-GatewayState "active $Alias "
        if($child.HasExited){throw "Engine exited: $($child.ExitCode)"}
        if($DnsTarget){
            Invoke-DnsCheck $DnsTarget
            Start-Sleep -Milliseconds 1200
            $stats=& $exe stats
            $stats
            if($stats -notmatch 'sent=[1-9]\d* replies=[1-9]\d*'){throw "No translated round trip"}
        }
    } finally {
        # Simulate a crash of only the engine launched by this test.
        if(!$child.HasExited){$child.Kill(); $child.WaitForExit()}
        Wait-GatewayState 'idle:'
        if(Get-NetRoute -DestinationPrefix $Alias -ErrorAction SilentlyContinue){throw "Route still present"}
    }
    if((Get-CimInstance Win32_Service -Filter "Name='WinSubnetMap'").ProcessId -ne $initial){throw 'Host restarted'}
    "Cycle $cycle passed, host PID $initial unchanged"
}
