# SPDX-License-Identifier: MPL-2.0
# Builds the USB stick that installs Windows 11 on the Bell Ahlo 1. ERASES THE STICK. Run it in an admin PowerShell:
#   powershell -ExecutionPolicy Bypass -File make_stick.ps1 -Iso C:\Win11_Arm64.iso -Backup C:\ahlo_backup [-Drivers C:\ahlo1-windows-drivers]
# Backup  = the folder from "ahlo.py backup", after "ahlo.py split" put table_first.bin and table_last.bin in it
# Drivers = the unpacked ahlo1-windows-drivers.zip
param(
  [Parameter(Mandatory)][string]$Iso,
  [Parameter(Mandatory)][string]$Backup,
  [string]$Drivers,
  [string]$Edition = 'Windows 11 Pro',
  [string]$Work = "$env:TEMP\ahlo_stick"
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot; $mounted = $false; $hive = $false; $isoOn = $false; $mount = "$Work\mount"

function Reg { & reg.exe @args | Out-Null; if ($LASTEXITCODE) { throw "reg $($args -join ' ')" } }
function Same($a, $b) { if ((Get-FileHash $a).Hash -ne (Get-FileHash $b).Hash) { throw "the copy of $a is damaged" } }

# Takes the "update the boot files" step out of Windows' first-setup list. It cannot work on this phone
function Remove-BootStep($from, $to) {
  $text = [IO.File]::ReadAllText($from); $n = 0
  foreach ($m in [regex]::Matches($text, '(?s)<imaging.*?</imaging>')) {
    if ($m.Value.Contains('name="Microsoft-Windows-Sysprep-SpBcd"')) { $text = $text.Replace($m.Value, ''); $n++ }
  }
  if (-not $n) { throw 'the setup step SpBcd was not found. Is this another Windows version?' }
  $null = [xml]$text
  [IO.File]::WriteAllText($to, $text, (New-Object Text.UTF8Encoding $false))
}

try {
  if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'run this in an admin PowerShell' }
  foreach ($f in 'install.cmd','logs.cmd','prep.exe','ahlo_unattend.xml') { if (-not (Test-Path "$here\$f")) { throw "$f is missing next to this script" } }
  foreach ($f in 'table_first.bin','table_last.bin') { if (-not (Test-Path "$Backup\$f")) { throw "$f is missing in $Backup. Run ahlo.py split first" } }
  if ($Drivers) { foreach ($d in 'touch','port') { if (-not (Test-Path "$Drivers\$d")) { throw "no $d folder in $Drivers" } } }
  $Iso = (Resolve-Path $Iso).Path
  if ((Get-PSDrive ($env:TEMP.Substring(0,1))).Free -lt 6GB) { throw 'less than 6 GB free for temporary files' }
  if (Test-Path $mount) { if (@(Get-ChildItem $mount -Force).Count) { throw "$mount is not empty. Is an old image still mounted there?" } }
  New-Item -ItemType Directory -Force $mount | Out-Null

  # 1. which stick
  $usb = @(Get-Disk | Where-Object { $_.BusType -eq 'USB' -and -not $_.IsBoot -and -not $_.IsSystem -and $_.Size -gt 28GB -and $_.Size -lt 600GB })
  if (-not $usb) { throw 'no USB stick of 32 GB or more found' }
  $usb | ForEach-Object { '{0,3}  {1}  {2:n0} GB' -f $_.Number, $_.FriendlyName, ($_.Size / 1GB) } | Out-Host
  $n = Read-Host 'Number of the stick. EVERYTHING ON IT WILL BE ERASED'
  $disk = $usb | Where-Object { "$($_.Number)" -eq $n.Trim() }
  if (-not $disk) { throw 'that is not one of the sticks above, nothing was changed' }
  if ((Read-Host "Type ERASE to wipe $($disk.FriendlyName)") -cne 'ERASE') { throw 'stopped by you, nothing was changed' }
  $n = $disk.Number

  # 2. look into the ISO before anything is erased
  $img = Mount-DiskImage -ImagePath $Iso -PassThru; $isoOn = $true
  $src = "$(($img | Get-Volume).DriveLetter):"
  if (-not (Test-Path "$src\sources\install.wim")) { throw 'no sources\install.wim in the ISO. Take the ARM64 ISO from Microsoft' }
  if (-not (Test-Path "$src\efi\boot\bootaa64.efi")) { throw 'this is not an ARM64 Windows' }
  $index = @(Get-WindowsImage -ImagePath "$src\sources\install.wim" | Where-Object ImageName -eq $Edition)[0].ImageIndex
  if (-not $index) { throw "'$Edition' is not in this ISO" }
  Write-Host "Windows: $Edition, number $index"

  # 3. the stick: 8 GB to start from, the rest for the Windows files
  Clear-Disk -Number $n -RemoveData -RemoveOEM -Confirm:$false
  if ((Get-Disk -Number $n).PartitionStyle -eq 'RAW') { Initialize-Disk -Number $n -PartitionStyle GPT }
  if ((Get-Disk -Number $n).PartitionStyle -ne 'GPT') { Set-Disk -Number $n -PartitionStyle GPT }
  $p1 = New-Partition -DiskNumber $n -Size 8GB -AssignDriveLetter
  Format-Volume -Partition $p1 -FileSystem FAT32 -NewFileSystemLabel AHLOBOOT -Confirm:$false | Out-Null
  $p2 = New-Partition -DiskNumber $n -UseMaximumSize -AssignDriveLetter
  Format-Volume -Partition $p2 -FileSystem NTFS -NewFileSystemLabel AHLOWIN -Confirm:$false | Out-Null
  $p1 = Get-Partition -DiskNumber $n -PartitionNumber $p1.PartitionNumber; $p2 = Get-Partition -DiskNumber $n -PartitionNumber $p2.PartitionNumber
  $b = "$($p1.DriveLetter):"; $w = "$($p2.DriveLetter):"
  if ($b -eq ':' -or $w -eq ':') { throw 'the new partitions got no drive letters' }

  Write-Host 'Copying the setup files...'
  & robocopy.exe "$src\" "$b\" /E /XF install.wim boot.wim /R:1 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null; if ($LASTEXITCODE -ge 8) { throw 'copying the setup files failed' }
  Write-Host 'Copying Windows, this takes a while...'
  & robocopy.exe "$src\sources" "$w\sources" install.wim /R:1 /W:1 /NFL /NDL /NJH /NJS | Out-Host; if ($LASTEXITCODE -ge 8) { throw 'copying Windows failed' }
  Same "$src\sources\install.wim" "$w\sources\install.wim"

  # 4. the first-setup list of exactly this Windows
  Write-Host 'Changing the first-setup list...'
  New-Item -ItemType Directory -Force "$w\ahlo_fix" | Out-Null
  Mount-WindowsImage -ImagePath "$w\sources\install.wim" -Index $index -Path $mount -ReadOnly | Out-Null; $mounted = $true
  Remove-BootStep "$mount\Windows\System32\Sysprep\ActionFiles\Specialize.xml" "$w\ahlo_fix\Specialize.xml"
  Dismount-WindowsImage -Path $mount -Discard | Out-Null; $mounted = $false

  # 5. Windows PE: slow storage mode, hands off the disks, and start the installer
  Write-Host 'Changing Windows PE...'
  $pe = "$Work\boot.wim"; Copy-Item "$src\sources\boot.wim" $pe -Force; Set-ItemProperty $pe IsReadOnly $false
  $fs = [IO.File]::OpenRead($pe); $h = New-Object byte[] 124; [void]$fs.Read($h, 0, 124); $fs.Close(); $ix = [BitConverter]::ToInt32($h, 0x78)
  Mount-WindowsImage -ImagePath $pe -Index $ix -Path $mount | Out-Null; $mounted = $true
  Reg load HKLM\AHLOPE "$mount\Windows\System32\config\SYSTEM"; $hive = $true
  $s = 'HKLM\AHLOPE\ControlSet001\Services'
  Reg query "$s\sdbus\Parameters"
  Reg add "$s\sdbus\Parameters" /v DisableHS200Support /t REG_DWORD /d 1 /f
  Reg add "$s\sdbus\Parameters" /v DisableHS400Support /t REG_DWORD /d 1 /f
  Reg add "$s\partmgr\Parameters" /v SanPolicy /t REG_DWORD /d 1 /f
  Reg add "$s\mountmgr" /v NoAutoMount /t REG_DWORD /d 1 /f
  [gc]::Collect(); Start-Sleep 2; Reg unload HKLM\AHLOPE; $hive = $false
  $s32 = "$mount\Windows\System32"
  "[LaunchApps]`r`n%SYSTEMROOT%\System32\wpeinit.exe`r`n%SYSTEMROOT%\System32\cmd.exe, /k %SYSTEMROOT%\System32\look.cmd" | Out-File "$s32\winpeshl.ini" -Encoding ascii
  $vol1 = "\\?\Volume$($p1.Guid)\"; $vol2 = "\\?\Volume$($p2.Guid)\"
  @"
@echo off
rem Runs install.cmd from the stick, so the installer can change without changing this image
echo.
echo ===== AHLO: looking for the USB stick... =====
set N=0
set A=
:find
for %%d in (C D E F G H I J K R) do if exist %%d:\ahlo_fix\Specialize.xml if exist %%d:\install.cmd set A=%%d:
if defined A goto run
set /a N+=1
if %N%==5 mountvol R: $vol2 >nul 2>&1
if %N% geq 30 goto none
ping -n 3 127.0.0.1 >nul
goto find
:run
echo Found it on %A%  To run this again later, type: %A%\install
%A%\install.cmd
:none
echo ===== USB stick not found. Check the hub, then type: look =====
"@ -replace "`r?`n", "`r`n" | Out-File "$s32\look.cmd" -Encoding ascii
  Dismount-WindowsImage -Path $mount -Save | Out-Null; $mounted = $false
  Copy-Item $pe "$b\sources\boot.wim" -Force; Same $pe "$b\sources\boot.wim"

  # 6. installer, partition table, drivers
  Copy-Item "$here\install.cmd","$here\logs.cmd","$here\prep.exe","$here\ahlo_unattend.xml","$Backup\table_first.bin","$Backup\table_last.bin" "$w\" -Force
  "set BOOTVOL=$vol1`r`nset INDEX=$index" | Out-File "$w\ahlo_ids.cmd" -Encoding ascii
  'Windows installer for the Bell Ahlo 1' | Out-File "$b\ahlo_stick.txt" -Encoding ascii
  if ($Drivers) {
    & robocopy.exe $Drivers "$w\" /E /R:1 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null; if ($LASTEXITCODE -ge 8) { throw 'copying the drivers failed' }
    if (Test-Path "$here\devcon.exe") { foreach ($d in 'wifi','sound') { if (Test-Path "$w\$d") { Copy-Item "$here\devcon.exe" "$w\$d\" -Force } } }
    else { Write-Warning 'devcon.exe is not next to this script, so Wi-Fi and sound cannot be installed yet. Run get_devcon.ps1' }
  }

  # 7. boot menu
  $bcd = "$b\efi\microsoft\boot\bcd"; Set-ItemProperty $bcd IsReadOnly $false
  foreach ($a in @('{default}','description','AHLO installer (Windows PE)'), @('{default}','bootmenupolicy','legacy'), @('{default}','sos','on'), @('{default}','nocrashautoreboot','on'), @('{bootmgr}','displaybootmenu','yes'), @('{bootmgr}','timeout','30')) {
    & bcdedit.exe /store $bcd /set $a[0] $a[1] $a[2] | Out-Null; if ($LASTEXITCODE) { throw "boot menu: $($a -join ' ')" }
  }

  # 8. last: mark the first partition as EFI. Windows' first setup insists on it, and it loses its drive letter
  Write-VolumeCache -DriveLetter $p1.DriveLetter; Write-VolumeCache -DriveLetter $p2.DriveLetter
  Set-Partition -DiskNumber $n -PartitionNumber $p1.PartitionNumber -GptType '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'
  Start-Sleep 3; Update-Disk -Number $n
  $q = Get-Partition -DiskNumber $n -PartitionNumber $p1.PartitionNumber
  if ($q.GptType -ne '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}' -or $q.Guid -ne $p1.Guid) { throw 'the first partition could not be marked as EFI' }
  Write-Host "`nDONE. Eject the stick, it is ready for the phone." -ForegroundColor Green
}
catch { Write-Host "`nFAILED: $_ (line $($_.InvocationInfo.ScriptLineNumber))" -ForegroundColor Red; $failed = $true }
finally {
  if ($hive) { [gc]::Collect(); Start-Sleep 2; & reg.exe unload HKLM\AHLOPE | Out-Null }
  if ($mounted) { try { Dismount-WindowsImage -Path $mount -Discard | Out-Null } catch { Write-Host "An image is still mounted in $mount. Remove it with: dism /Unmount-Image /MountDir:$mount /Discard" } }
  if ($isoOn) { Dismount-DiskImage -ImagePath $Iso | Out-Null }
  Remove-Item "$Work\boot.wim" -Force -ErrorAction SilentlyContinue
}
if ($failed) { exit 1 }
