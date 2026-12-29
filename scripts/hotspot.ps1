# Embedded into qarch_corelib by CMake; invoked only by the hotspot worker.
$ProgressPreference='SilentlyContinue'
$ErrorActionPreference='Stop'
function Get-SharingEntries {
    param($Manager)
    foreach($connection in @($Manager.EnumEveryConnection)) {
        if(!$connection) { continue }
        try {
            $props=$Manager.NetConnectionProps.Invoke($connection)
            $config=$Manager.INetSharingConfigurationForINetConnection.Invoke($connection)
            if($props -and $config) { [pscustomobject]@{ Guid=[string]$props.Guid; Name=[string]$props.Name; Config=$config } }
        } catch { continue }
    }
}
function Set-TunnelSharing {
    param($Manager,[string]$TunnelGuid,[string]$PrivateGuid)
    $entries=@(Get-SharingEntries $Manager)
    $pub=$entries | Where-Object { [guid]$_.Guid -eq [guid]$TunnelGuid } | Select-Object -First 1
    $priv=$entries | Where-Object { [guid]$_.Guid -eq [guid]$PrivateGuid } | Select-Object -First 1
    if(!$pub -or !$priv -or $TunnelGuid -eq $PrivateGuid) { throw 'The VPN and Wi-Fi sharing interfaces could not be identified.' }
    $pub.Config.EnableSharing(0)
    $priv.Config.EnableSharing(1)
    if(!$pub.Config.SharingEnabled -or [int]$pub.Config.SharingConnectionType -ne 0 -or
       !$priv.Config.SharingEnabled -or [int]$priv.Config.SharingConnectionType -ne 1) {
        throw 'Windows did not attach Wi-Fi sharing to the VPN tunnel.'
    }
    foreach($entry in $entries) {
        if($entry.Config.SharingEnabled -and [int]$entry.Config.SharingConnectionType -eq 0 -and [guid]$entry.Guid -ne [guid]$TunnelGuid) {
            throw 'Another internet connection is still shared. Hotspot was not enabled.'
        }
    }
}
function Wait-WinRT {
    param($Operation,$ResultType,[int]$Timeout=10000)
    if($ResultType) {
        $m=[System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.IsGenericMethod -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
        $task=$m.MakeGenericMethod(@($ResultType)).Invoke($null,@($Operation))
    } else {
        $m=[System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and !$_.IsGenericMethod -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncAction' } | Select-Object -First 1
        $task=$m.Invoke($null,@($Operation))
    }
    if(!$task.Wait($Timeout)) { throw 'Windows hotspot did not respond in time.' }
    if($ResultType) { return $task.Result }
}
function Get-TetherManagers {
    $profiles=@([Windows.Networking.Connectivity.NetworkInformation]::GetConnectionProfiles())
    $internet=[Windows.Networking.Connectivity.NetworkInformation]::GetInternetConnectionProfile()
    if($internet) { $profiles=@($internet)+$profiles }
    $seen=@{}
    foreach($p in $profiles) {
        if(!$p.NetworkAdapter) { continue }
        $id=[string]$p.NetworkAdapter.NetworkAdapterId
        if($seen.ContainsKey($id)) { continue }
        $seen[$id]=$true
        try { [Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager]::CreateFromConnectionProfile($p) } catch {}
    }
}
function Stop-Tether {
    foreach($mgr in @(Get-TetherManagers)) {
        if([string]$mgr.TetheringOperationalState -ne 'Off') {
            $result=Wait-WinRT ($mgr.StopTetheringAsync()) ([Windows.Networking.NetworkOperators.NetworkOperatorTetheringOperationResult]) 8000
            if([string]$result.Status -ne 'Success') { throw ('Unable to stop Wi-Fi: '+$result.Status) }
        }
    }
}
function Restore-Sharing {
    if(!(Test-Path -LiteralPath $QarchStateFile)) { return }
    $saved=Get-Content -LiteralPath $QarchStateFile -Raw | ConvertFrom-Json
    $entries=@(Get-SharingEntries (New-Object -ComObject HNetCfg.HNetShare))
    foreach($entry in $entries) {
        if(([string]$entry.Guid -in @($saved.TunnelGuid,$saved.PrivateGuid)) -and $entry.Config.SharingEnabled) { $entry.Config.DisableSharing() }
    }
    foreach($previous in @($saved.Sharing | Sort-Object Type)) {
        $entry=$entries | Where-Object { $previous.Guid -and [guid]$_.Guid -eq [guid]$previous.Guid } | Select-Object -First 1
        if($entry) { $entry.Config.EnableSharing([int]$previous.Type) }
    }
    foreach($ip in @($saved.Interfaces)) {
        if(Get-NetAdapter -IncludeHidden -InterfaceIndex $ip.Index -ErrorAction SilentlyContinue) {
            $null=Set-NetIPInterface -InterfaceIndex $ip.Index -AddressFamily $ip.Family -Forwarding $ip.Forwarding -AutomaticMetric $ip.AutomaticMetric -InterfaceMetric $ip.Metric -ErrorAction SilentlyContinue
        }
    }
    Remove-Item -LiteralPath $QarchStateFile -Force
}
function Save-QarchSharing {
    $tun=Get-NetAdapter -IncludeHidden -Name 'qarch-tun' | Where-Object Status -eq 'Up' | Select-Object -First 1
    if(!$tun) { throw 'The VPN tunnel is not ready.' }
    $sharing=@(Get-SharingEntries (New-Object -ComObject HNetCfg.HNetShare) | Where-Object { $_.Config.SharingEnabled } | ForEach-Object { @{Guid=$_.Guid;Type=[int]$_.Config.SharingConnectionType} })
    $interfaces=@(Get-NetIPInterface -InterfaceIndex $tun.ifIndex -ErrorAction SilentlyContinue | ForEach-Object {
        @{Index=$_.InterfaceIndex;Family=[string]$_.AddressFamily;Forwarding=[string]$_.Forwarding;AutomaticMetric=[string]$_.AutomaticMetric;Metric=$_.InterfaceMetric}
    })
    $null=New-Item -ItemType Directory -Path (Split-Path -Parent $QarchStateFile) -Force
    @{TunnelGuid=[string]$tun.InterfaceGuid;PrivateGuid='';Sharing=$sharing;Interfaces=$interfaces} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $QarchStateFile -Encoding UTF8
}
function Bind-TunnelSharing {
    $tun=Get-NetAdapter -IncludeHidden -Name 'qarch-tun' | Where-Object Status -eq 'Up' | Select-Object -First 1
    if(!$tun) { throw 'The VPN tunnel is not ready. Connect a server and try again.' }
    $ap=$null
    for($attempt=0;$attempt -lt 20 -and !$ap;$attempt++) {
        $ap=Get-NetAdapter -IncludeHidden | Where-Object {
            $_.Status -eq 'Up' -and $_.InterfaceDescription -match 'Wi-Fi Direct Virtual Adapter|Hosted Network Virtual Adapter'
        } | Sort-Object @{Expression={ if(@(Get-NetIPAddress -InterfaceIndex $_.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object IPAddress -eq '192.168.137.1').Count) {0} else {1} }} | Select-Object -First 1
        if(!$ap) { Start-Sleep -Milliseconds 200 }
    }
    if(!$ap) { throw 'Windows did not create a Wi-Fi hotspot adapter.' }
    $manager=New-Object -ComObject HNetCfg.HNetShare
    if(!(Test-Path -LiteralPath $QarchStateFile)) { Save-QarchSharing }
    $saved=Get-Content -LiteralPath $QarchStateFile -Raw | ConvertFrom-Json
    $saved.TunnelGuid=[string]$tun.InterfaceGuid
    $saved.PrivateGuid=[string]$ap.InterfaceGuid
    if(!@($saved.Interfaces | Where-Object Index -eq $ap.ifIndex).Count) {
        $saved.Interfaces=@($saved.Interfaces)+@(Get-NetIPInterface -InterfaceIndex $ap.ifIndex -ErrorAction SilentlyContinue | ForEach-Object {
            @{Index=$_.InterfaceIndex;Family=[string]$_.AddressFamily;Forwarding=[string]$_.Forwarding;AutomaticMetric=[string]$_.AutomaticMetric;Metric=$_.InterfaceMetric}
        })
    }
    $saved | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $QarchStateFile -Encoding UTF8
    Set-TunnelSharing $manager ([string]$tun.InterfaceGuid) ([string]$ap.InterfaceGuid)
    foreach($adapter in @($tun,$ap)) {
        $metric=if($adapter.ifIndex -eq $tun.ifIndex){5}else{900}
        $null=Set-NetIPInterface -InterfaceIndex $adapter.ifIndex -AddressFamily IPv4 -Forwarding Enabled -AutomaticMetric Disabled -InterfaceMetric $metric
        $v6=Get-NetIPInterface -InterfaceIndex $adapter.ifIndex -AddressFamily IPv6 -ErrorAction SilentlyContinue
        if($v6) { $null=Set-NetIPInterface -InterfaceIndex $adapter.ifIndex -AddressFamily IPv6 -Forwarding Disabled }
    }
    $ip=Get-NetIPAddress -InterfaceIndex $ap.ifIndex -AddressFamily IPv4 | Where-Object IPAddress -eq '192.168.137.1'
    if(!$ip) { throw 'The hotspot did not receive its sharing address (192.168.137.1).' }
}
function Invoke-QarchHotspot {
    Add-Type -AssemblyName System.Runtime.WindowsRuntime
    $null=[Windows.Networking.Connectivity.NetworkInformation,Windows.Networking.Connectivity,ContentType=WindowsRuntime]
    $null=[Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager,Windows.Networking.NetworkOperators,ContentType=WindowsRuntime]
    if($QarchOperation -eq 'Prepare') { Save-QarchSharing; Write-Output 'PREPARED'; return }
    if($QarchOperation -eq 'Restore') { Restore-Sharing; Write-Output 'RESTORED'; return }
    if($QarchOperation -eq 'Stop') {
        if(Test-Path -LiteralPath $QarchStateFile) { Stop-Tether; Restore-Sharing }
        Write-Output 'STOPPED'
        return
    }
    if($QarchOperation -eq 'Bind') { Bind-TunnelSharing; Write-Output 'BOUND'; return }
    if(Test-Path -LiteralPath $QarchStateFile) { Stop-Tether; Restore-Sharing }
    $ssid=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($QarchSsid))
    $pass=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($QarchPassword))
    $managers=@(Get-TetherManagers)
    if(!$managers.Count) { throw 'Windows has no connection available for Wi-Fi sharing.' }
    $lastError='Wi-Fi sharing is unavailable on this adapter.'
    foreach($mgr in $managers) {
        try {
            if([string]$mgr.TetheringOperationalState -ne 'Off') { throw 'Windows Mobile Hotspot is already on. Turn it off in Windows, then start it in Qarch.' }
            $cfg=$mgr.GetCurrentAccessPointConfiguration()
            $cfg.Ssid=$ssid; $cfg.Passphrase=$pass
            $cfg.Band=[Windows.Networking.NetworkOperators.TetheringWiFiBand]::$QarchBand
            Wait-WinRT ($mgr.ConfigureAccessPointAsync($cfg)) $null 6000
            Save-QarchSharing
            $result=Wait-WinRT ($mgr.StartTetheringAsync()) ([Windows.Networking.NetworkOperators.NetworkOperatorTetheringOperationResult]) 15000
            if([string]$result.Status -ne 'Success') { throw ([string]$result.Status+' '+$result.AdditionalErrorMessage) }
            try { Bind-TunnelSharing } catch { Stop-Tether; Restore-Sharing; throw }
            Write-Output 'STARTED|qarch-tun'
            return
        } catch { $lastError=$_.Exception.Message; Restore-Sharing }
    }
    throw $lastError
}
if($QarchOperation) { Invoke-QarchHotspot }
