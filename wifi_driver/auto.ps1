# SPDX-License-Identifier: MPL-2.0
# Ahlo 1 built-in Wi-Fi: starts it at every Windows start. Runs as SYSTEM from the scheduled task AhloWifi
# auto.ps1 install = set the task up, auto.ps1 remove = take it away, nothing = one start
param([string]$do = '')
$home2 = 'C:\Program Files\AhloWifi'
$key = 'HKLM:\SOFTWARE\AhloWifi'
$log = 'C:\ahlo_log\wifi_auto.txt'
$from = Split-Path $MyInvocation.MyCommand.Path
$up = [Diagnostics.Stopwatch]::StartNew()

function Say($t) { Add-Content $log ('{0} +{1} s  {2}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), [int]$up.Elapsed.TotalSeconds, $t) }
function State { [string](Get-ItemProperty $key -Name State -ErrorAction SilentlyContinue).State }
function SetState($t) { Set-ItemProperty $key -Name State -Value $t }
# straight to the disk: it has to survive a blue screen a moment later
function PutTries($n) {
  $f = New-Object IO.FileStream("$from\tries.txt", [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::Read, 16, [IO.FileOptions]::WriteThrough)
  $b = [Text.Encoding]::ASCII.GetBytes("$n"); $f.Write($b, 0, $b.Length); $f.Flush($true); $f.Close()
}
function GetTries { $n = 0; if (Test-Path "$from\tries.txt") { [void][int]::TryParse((Get-Content "$from\tries.txt" -TotalCount 1), [ref]$n) }; $n }
# did the last Windows session end with a crash or a hard power off? Unknown counts as yes
function Crashed {
  try {
    $boot = (Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-Kernel-General'; Id = 12 } -MaxEvents 1 -ErrorAction Stop).RecordId
    $bad = Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-Kernel-Power'; Id = 41 } -MaxEvents 1 -ErrorAction SilentlyContinue
    return [bool]($bad -and $bad.RecordId -gt $boot)
  } catch { return $true }
}
# the permission is in a volatile key: Windows forgets it at every restart
function Permit { $k = [Microsoft.Win32.Registry]::LocalMachine.CreateSubKey('SOFTWARE\AhloWifi\Run', $true, [Microsoft.Win32.RegistryOptions]::Volatile); $k.SetValue('Go', 4, 'DWord'); $k.Close() }
function Devcon { $o = & "$from\devcon.exe" @args 2>&1; Say ("devcon $($args -join ' '): " + (($o | Out-String).Trim() -replace '\s+', ' ')) }
function WaitFor($seconds) {	# until the driver says something. "restarts the card" is not the end
  for ($i = 0; $i -lt $seconds; $i++) { $s = State; if ($s -ne 'WAITING FOR THE DRIVER' -and $s -ne 'STOPPED: Windows restarts the card') { return $s }; Start-Sleep 1 }
  return ''
}
function FixClock {	# secure web pages need the right date
  $d = [datetime]::Parse((Invoke-WebRequest -UseBasicParsing -TimeoutSec 15 http://www.msftconnecttest.com/connecttest.txt).Headers.Date)
  $o = ((Get-Date) - $d).TotalMinutes
  if ([math]::Abs($o) -gt 2) { Set-Date $d | Out-Null }
  Say "clock was off by $([math]::Round($o)) minutes"
}

if ($do -eq 'install') {
  $ErrorActionPreference = 'Stop'
  New-Item -ItemType Directory -Force $home2 | Out-Null
  foreach ($f in 'auto.ps1', 'devcon.exe', 'ahlowlan.inf', 'ahlowlan.cat', 'ahlowlan.sys') { Copy-Item "$from\$f" $home2 -Force }
  Remove-Item "$home2\tries.txt" -Force -ErrorAction SilentlyContinue
  $a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$home2\auto.ps1`""
  $s = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Hours 1) -Priority 4
  Register-ScheduledTask -TaskName AhloWifi -Action $a -Trigger (New-ScheduledTaskTrigger -AtStartup) -Settings $s -User 'SYSTEM' -RunLevel Highest -Force | Out-Null
  "auto start: $((Get-ScheduledTask AhloWifi).State)"
  exit 0
}
if ($do -eq 'remove') {
  Unregister-ScheduledTask -TaskName AhloWifi -Confirm:$false -ErrorAction SilentlyContinue
  'auto start: off'
  exit 0
}

if ((Test-Path $log) -and (Get-Item $log).Length -gt 200kb) { Remove-Item $log }
Say '---- Windows started'
if (Test-Path "$key\Run") { Say 'the driver was already started in this session'; exit 0 }
$tries = GetTries
if ($tries -in 1..8 -and -not (Crashed)) { Say 'last session ended early, but not with a crash'; $tries = 0 }
if ($tries -ge 2) { Say 'two crashes in a row while starting: not again until somebody runs wifi'; PutTries 9; SetState 'SWITCHED OFF AFTER TWO CRASHES, RUN wifi AGAIN'; exit 0 }
PutTries ($tries + 1)
SetState 'WAITING FOR THE DRIVER'
Permit
Start-Service wlansvc -ErrorAction SilentlyContinue
Devcon restart 'Root\AhloWlan'
$s = WaitFor 40
if (-not $s) {
  Say 'no answer from the driver, setting it up again'
  Permit
  Devcon remove 'Root\AhloWlan'
  Devcon install "$from\ahlowlan.inf" 'Root\AhloWlan'
  $s = WaitFor 60
}
Say "state $s"
if (-not $s) { SetState 'NO ANSWER FROM THE DRIVER' }
# a minute without a crash is good enough
Start-Sleep 60
PutTries 0
Say "state $(State)"
for ($i = 0; $i -lt 300; $i++) {
  if ((State) -eq 'CONNECTED') { try { FixClock; break } catch { Say "no internet yet: $($_.Exception.Message)" } }
  Start-Sleep 10
}
Say "done, state $(State)"
