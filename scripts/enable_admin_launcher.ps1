# Run once as administrator. Keeps Windows UAC enabled.
[CmdletBinding()]
param([string]$InstallDir = 'D:\Program Files\Qarch Desktop')
$ErrorActionPreference = 'Stop'
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]$identity
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Run this setup as administrator.' }
$exe = Join-Path $InstallDir 'Qarch.exe'
if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { throw 'Installed Qarch.exe not found.' }
$sid = $identity.User.Value
$name = 'Qarch-Admin-' + $sid
$originalExe = $exe
$secureDir = Join-Path $env:ProgramW6432 'Qarch Desktop'
if ($InstallDir -ine $secureDir) {
    New-Item -ItemType Directory -Path $secureDir -Force | Out-Null
    foreach ($item in @('Qarch.exe','QarchCore.exe','libcronet.dll','libwinpthread-1.dll','assets','resources')) {
        $source = Join-Path $InstallDir $item
        if (Test-Path -LiteralPath $source) { Copy-Item -LiteralPath $source -Destination $secureDir -Recurse -Force }
    }
    $InstallDir = $secureDir
    $exe = Join-Path $InstallDir 'Qarch.exe'
}
# Refuse to register an elevated action in a user-writable directory.
foreach ($path in @($InstallDir, $exe)) {
    $acl = Get-Acl -LiteralPath $path
    foreach ($rule in $acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier])) {
        $ruleSid = $rule.IdentityReference.Value
        if ($rule.AccessControlType -eq 'Allow' -and $ruleSid -in @($sid,'S-1-1-0','S-1-5-11','S-1-5-32-545')) {
            if (([int]$rule.FileSystemRights -band 0xD0156) -ne 0) { throw "Unsafe write permissions: $path" }
        }
    }
}
$action = New-ScheduledTaskAction -Execute $exe -WorkingDirectory $InstallDir
$owner = New-ScheduledTaskPrincipal -UserId $identity.Name -LogonType Interactive -RunLevel Highest
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew
$task = New-ScheduledTask -Action $action -Principal $owner -Settings $settings -Description 'Launch Qarch with approved administrator privileges for this user.'
Register-ScheduledTask -TaskName $name -InputObject $task -Force | Out-Null
$registered = Get-ScheduledTask -TaskName $name
if ($registered.Principal.RunLevel -ne 'Highest' -or $registered.Actions.Execute -ne $exe) { throw 'Task verification failed.' }
$shell = New-Object -ComObject WScript.Shell
$links = @()
foreach ($root in @([Environment]::GetFolderPath('Desktop'),[Environment]::GetFolderPath('CommonDesktopDirectory'),[Environment]::GetFolderPath('StartMenu'),[Environment]::GetFolderPath('CommonStartMenu'))) {
    if (Test-Path -LiteralPath $root) { $links += Get-ChildItem -LiteralPath $root -Filter '*.lnk' -Recurse -ErrorAction SilentlyContinue }
}
$updated = 0
foreach ($file in $links) {
    $link = $shell.CreateShortcut($file.FullName)
    if ($link.TargetPath -ieq $originalExe -or $link.TargetPath -ieq $exe -or ($link.TargetPath -like '*\schtasks.exe' -and $link.Arguments -eq ('/Run /TN "' + $name + '"'))) {
        $link.TargetPath = Join-Path $env:WINDIR 'System32\schtasks.exe'
        $link.Arguments = '/Run /TN "' + $name + '"'
        $link.WorkingDirectory = $InstallDir
        $link.IconLocation = $exe + ',0'
        $link.WindowStyle = 7
        $link.Save()
        $updated++
    }
}
$desktopLink = Join-Path ([Environment]::GetFolderPath('Desktop')) 'Qarch.lnk'
$link = $shell.CreateShortcut($desktopLink)
$link.TargetPath = Join-Path $env:WINDIR 'System32\schtasks.exe'
$link.Arguments = '/Run /TN "' + $name + '"'
$link.WorkingDirectory = $InstallDir
$link.IconLocation = $exe + ',0'
$link.WindowStyle = 7
$link.Save()
Write-Output "Registered $name; updated $updated shortcuts."
