param([Parameter(Mandatory)][string]$BuildDir)
$ErrorActionPreference='Stop'
$build=(Resolve-Path $BuildDir).Path
# Test only a disposable copy. No changes to adapters, services or machine policy.
$dir=Join-Path "$PSScriptRoot\..\build" ("cli test "+[guid]::NewGuid())
New-Item -ItemType Directory -Path $dir | Out-Null
try {
    foreach($file in 'WinSubnetMap.exe','WinSubnetMapHost.exe','WinDivert.dll'){
        Copy-Item -LiteralPath (Join-Path $build $file) -Destination $dir
    }
    $cli=Join-Path $dir 'WinSubnetMap.exe'
    $config=Join-Path $dir 'WinSubnetMap.conf'
    $id=([guid]::NewGuid()).ToString('B').ToUpperInvariant()
    & $cli map $id 10.80.0.0/16
    if($LASTEXITCODE -or (Get-Content -LiteralPath $config -Raw).Trim() -ne "$id 10.80.0.0/16 off"){throw 'map failed'}
    & $cli unmap $id
    if($LASTEXITCODE -or (Get-Item -LiteralPath $config).Length){throw 'unmap failed'}
    # Wrong arity must reach the host usage handler without changing policy.
    foreach($command in 'enable','disable'){
        $usage=& $cli $command invalid extra
        if($LASTEXITCODE -ne 2 -or !($usage -match 'Persistent NAT')){throw "$command dispatch failed"}
    }
} finally {
    foreach($file in 'WinSubnetMap.exe','WinSubnetMapHost.exe','WinDivert.dll','WinSubnetMap.conf'){
        Remove-Item -LiteralPath (Join-Path $dir $file) -ErrorAction SilentlyContinue
    }
    [IO.Directory]::Delete($dir)
}
'CLI compatibility passed'

# Inspect the generated MSI without running its installation sequence.
$installer=New-Object -ComObject WindowsInstaller.Installer
$installer.UILevel=2
$msi=Join-Path $build 'WinSubnetMap-x64.msi'
$db=$installer.OpenDatabase($msi,0)
$view=$db.OpenView('SELECT * FROM InstallExecuteSequence')
$view.Execute()
$order=@{}
$conditions=@{}
while($row=$view.Fetch()){
    $order[$row.StringData(1)]=$row.IntegerData(3)
    $conditions[$row.StringData(1)]=$row.StringData(2)
}
$previous=0
foreach($step in 'AppSearch','SetDEVSID','SetTESTADAPTER','SetTESTPREFIX','RemoveExistingProducts','WriteRegistryValues','StartServices'){
    if($order[$step] -le $previous){throw "Missing or misplaced $step"}
    $previous=$order[$step]
}
$writes=@{Policy='[SAVEDPOLICY]';Developer='[DEVSID]';TestAdapter='[TESTADAPTER]';TestPrefix='[TESTPREFIX]'}
$view=$db.OpenView('SELECT * FROM Registry')
$view.Execute()
while($row=$view.Fetch()){
    $name=$row.StringData(4)
    if($row.IntegerData(2) -eq 2 -and $row.StringData(3) -eq 'SOFTWARE\WinSubnetMap' -and
       $writes.ContainsKey($name) -and $row.StringData(5) -eq $writes[$name]){$writes.Remove($name)}
}
if($writes.Count){throw 'Missing registry restore entries'}
$session=$installer.OpenPackage($msi,1)
if($session.DoAction('AppSearch') -ne 1){throw 'Registry search failed'}
foreach($key in 'Policy','Developer','Adapter','Prefix'){
    $name='SAVED'+$key.ToUpperInvariant()
    $reg=if($key -in 'Adapter','Prefix'){"Test$key"}else{$key}
    $expected=[Microsoft.Win32.Registry]::GetValue("HKEY_LOCAL_MACHINE\SOFTWARE\WinSubnetMap",$reg,"")
    if($session.Property($name) -ne [string]$expected){throw "Failed to read $reg"}
}
foreach($pair in @('DEVSID','SAVEDDEVELOPER'),@('TESTADAPTER','SAVEDADAPTER'),@('TESTPREFIX','SAVEDPREFIX')){
    $target,$source=$pair
    $session.Property($source)='saved'
    $action="Set$target"
    if($session.EvaluateCondition($conditions[$action]) -ne 1 -or $session.DoAction($action) -ne 1 -or $session.Property($target) -ne 'saved'){throw "Failed to restore $target"}
    $session.Property($target)='explicit'
    if($session.EvaluateCondition($conditions[$action]) -ne 0){throw "Would overwrite $target"}
}
'MSI search, property precedence and sequencing passed'
