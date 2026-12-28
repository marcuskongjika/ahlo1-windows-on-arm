@echo off
setlocal enabledelayedexpansion
rem SPDX-License-Identifier: MPL-2.0
rem Ahlo 1 speaker. Run as admin, once. After that it starts by itself with Windows.
rem "sound" = install and start, "sound log" = save the log again, "sound off" = remove
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
net session >nul 2>&1
if errorlevel 1 echo ===== Run this from an admin cmd. Nothing was changed. =====& goto :eof
set P=%~dp0
if not exist "%P%devcon.exe" echo ===== devcon.exe is missing. Copy the ARM64 one from the Windows Driver Kit next to this file. Nothing was changed. =====& goto :eof
set KEY=HKLM\SOFTWARE\AhloSound
set LD=%~d0\ahlo_log
set DRV=C:\ahlo_log\sound_driver.txt
md %LD% 2>nul
md C:\ahlo_log 2>nul
set LOG=%LD%\sound_win.txt
if /i "%~1"=="log" goto :log
if /i "%~1"=="off" goto :off
if exist %DRV% type %DRV% > %LD%\sound_driver_before.txt 2>nul
echo AHLO SOUND > %LOG%
reg query %KEY% >> %LOG% 2>&1
echo Installing...
reg add %KEY% /v Trying /t REG_DWORD /d 0 /f >> %LOG% 2>&1
certutil -addstore -f Root "%P%ahlo.cer" >> %LOG% 2>&1
certutil -addstore -f TrustedPublisher "%P%ahlo.cer" >> %LOG% 2>&1
"%P%devcon.exe" remove Root\AhloSound >> %LOG% 2>&1
"%P%devcon.exe" install "%P%ahlosound.inf" Root\AhloSound >> %LOG% 2>&1
echo devcon result %errorlevel% >> %LOG%
for %%s in (AudioEndpointBuilder Audiosrv) do (sc config %%s start= auto >> %LOG% 2>&1& net start %%s >> %LOG% 2>&1)
set OK=
for /l %%i in (1,1,15) do if not defined OK (
  findstr /c:"NEXT: ready to play" %DRV% >nul 2>&1 && set OK=1
  findstr /c:"NOT STARTED" /c:"RESULT:" %DRV% >nul 2>&1 && set OK=0
  if not defined OK ping -n 3 127.0.0.1 >nul
)
if not "!OK!"=="1" goto :sorry
ping -n 4 127.0.0.1 >nul
echo Playing a Windows sound, listen...
powershell -NoProfile -Command "$p=New-Object Media.SoundPlayer 'C:\Windows\Media\Alarm01.wav'; $p.PlaySync(); 'played'" >> %LOG% 2>&1
ping -n 20 127.0.0.1 >nul
call :save
echo ===== DONE. If you heard it, the speaker works. The volume is at the clock. =====
goto :eof
:sorry
call :save
echo ===== NO SOUND. Why: =====
findstr /c:"NOT STARTED" /c:"RESULT:" /c:"NEXT:" %DRV%
findstr /c:"already taken over" %DRV% >nul 2>&1 && echo The new version is installed. It starts at the next start of the phone.
goto :eof
:save
"%P%devcon.exe" status Root\AhloSound >> %LOG% 2>&1
sc query AhloSound >> %LOG% 2>&1
sc query Audiosrv >> %LOG% 2>&1
powershell -NoProfile -Command "Get-PnpDevice -Class MEDIA,AudioEndpoint | fl FriendlyName,Status,Problem,InstanceId; Get-PnpDevice -FriendlyName 'Ahlo 1 speaker' | Get-PnpDeviceProperty DEVPKEY_Device_ProblemCode,DEVPKEY_Device_ProblemStatus,DEVPKEY_Device_DriverVersion | fl KeyName,Data; Get-WinEvent -LogName Microsoft-Windows-Audio/Operational -MaxEvents 20 | fl TimeCreated,Id,Message; Get-CimInstance Win32_Battery | fl BatteryStatus,EstimatedChargeRemaining" >> %LOG% 2>&1
type %DRV% > %LD%\sound_driver.txt 2>nul
copy /y %SystemRoot%\INF\setupapi.dev.log %LD%\sound_setup.log >nul 2>&1
goto :eof
:log
set LOG=%LD%\sound_win_again.txt
echo AHLO SOUND LOG > !LOG!
call :save
echo ===== LOG SAVED =====
goto :eof
:off
"%P%devcon.exe" remove Root\AhloSound
echo ===== SPEAKER DRIVER REMOVED. It can start again after a restart. =====
goto :eof
