# SPDX-License-Identifier: MPL-2.0
# Copies Windows' boot files from the USB stick to the PC, for "ahlo.py bootfiles". Only reads the stick.
# Run it in an admin PowerShell, after Windows on the phone reached the desktop:
#   powershell -ExecutionPolicy Bypass -File get_bootfiles.ps1 -To C:\ahlo_bootfiles
param([Parameter(Mandatory)][string]$To)
$ErrorActionPreference = 'Stop'; $mine = $false
try {
  if ((Test-Path $To) -and @(Get-ChildItem $To -Force).Count) { throw "$To is not empty" }
  if (Test-Path 'S:\') { throw 'drive S is in use on this PC' }
  $hit = @(Get-Disk | Where-Object BusType -eq 'USB' | Get-Partition | Where-Object GptType -eq '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}')
  if ($hit.Count -ne 1) { throw "found $($hit.Count) sticks with a boot partition, need exactly one" }
  & mountvol.exe S: "\\?\Volume$($hit[0].Guid)\"; if ($LASTEXITCODE) { throw 'could not open the boot partition. Is this an admin PowerShell?' }; $mine = $true
  if (-not (Test-Path 'S:\ahlo_stick.txt')) { throw 'this is not the stick from make_stick.ps1' }
  $o = (& bcdedit.exe /store S:\EFI\Microsoft\Boot\BCD /enum all /v) -join "`n"
  if ($o -notmatch 'a4100001-c6bb-42d7-93c5-88943ed04be4') { throw 'Windows is not in the boot menu yet. Install it first' }
  New-Item -ItemType Directory -Force $To | Out-Null
  foreach ($d in 'efi','boot') { & robocopy.exe "S:\$d" "$To\$d" /E /R:1 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null; if ($LASTEXITCODE -ge 8) { throw "copying $d failed" } }
  Copy-Item 'S:\bootmgr.efi' $To
  Write-Host "DONE. Next: python ahlo.py bootfiles $To" -ForegroundColor Green
}
catch { Write-Host "FAILED: $_" -ForegroundColor Red; $failed = $true }
finally { if ($mine) { & mountvol.exe S: /D | Out-Null } }
if ($failed) { exit 1 }
