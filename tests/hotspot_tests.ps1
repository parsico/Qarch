$ErrorActionPreference='Stop'
$QarchOperation=$null
. (Join-Path $PSScriptRoot '..\scripts\hotspot.ps1')
$nativeEnumeration=(Get-Command Get-SharingEntries).ScriptBlock
if(@(& $nativeEnumeration ([pscustomobject]@{EnumEveryConnection=@()})).Count) { throw 'Empty adapter enumeration must be handled cleanly' }
$source=Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\scripts\hotspot.ps1') -Raw
$encodedLength=[Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($source+(' ' * 600))).Length
if($encodedLength+150 -ge 32767) { throw 'Hotspot script exceeds the Windows process command-line limit' }
$global:QarchMockEntries=@()
function Get-SharingEntries { param($Manager) $global:QarchMockEntries }
function New-MockEntry([string]$Guid,[string]$Name,[bool]$Enabled,[int]$Type,[bool]$Reject=$false) {
    $config=[pscustomobject]@{SharingEnabled=$Enabled;SharingConnectionType=$Type;Reject=$Reject}
    $config | Add-Member ScriptMethod EnableSharing {
        param($Mode)
        if($this.Reject) { return }
        foreach($e in $global:QarchMockEntries) { if($e.Config.SharingEnabled -and $e.Config.SharingConnectionType -eq $Mode) { $e.Config.SharingEnabled=$false } }
        $this.SharingEnabled=$true; $this.SharingConnectionType=$Mode
    }
    [pscustomobject]@{Guid=$Guid;Name=$Name;Config=$config}
}
$tun='00000000-0000-0000-0000-000000000001'
$wifi='00000000-0000-0000-0000-000000000002'
$physical='00000000-0000-0000-0000-000000000003'
$global:QarchMockEntries=@((New-MockEntry $tun 'qarch-tun' $false 0),(New-MockEntry $wifi 'Wi-Fi Direct' $true 1),(New-MockEntry $physical 'Ethernet' $true 0))
Set-TunnelSharing $null $tun $wifi
if(!$global:QarchMockEntries[0].Config.SharingEnabled -or $global:QarchMockEntries[0].Config.SharingConnectionType -ne 0) { throw 'Tunnel is not the public connection' }
if(!$global:QarchMockEntries[1].Config.SharingEnabled -or $global:QarchMockEntries[1].Config.SharingConnectionType -ne 1) { throw 'Hotspot is not the private connection' }
if($global:QarchMockEntries[2].Config.SharingEnabled) { throw 'Physical internet was left shared' }
$threw=$false
try { Set-TunnelSharing $null $tun $tun } catch { $threw=$true }
if(!$threw) { throw 'Same interface must never be shared to itself' }
$threw=$false
try { Set-TunnelSharing $null '00000000-0000-0000-0000-000000000099' $wifi } catch { $threw=$true }
if(!$threw) { throw 'Missing tunnel must not silently use the physical connection' }
$global:QarchMockEntries=@((New-MockEntry $tun 'qarch-tun' $false 0 $true),(New-MockEntry $wifi 'Wi-Fi Direct' $false 1))
$threw=$false
try { Set-TunnelSharing $null $tun $wifi } catch { $threw=$true }
if(!$threw) { throw 'ICS failure must be reported instead of showing Sharing' }
$errorsFound=$null
[System.Management.Automation.Language.Parser]::ParseFile((Join-Path $PSScriptRoot '..\scripts\hotspot.ps1'),[ref]$null,[ref]$errorsFound) | Out-Null
if($errorsFound.Count) { throw ($errorsFound.Message -join "`n") }
Write-Host 'Hotspot sharing regressions: PASS (no network changes performed)'
