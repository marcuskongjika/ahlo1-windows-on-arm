@echo off
rem SPDX-License-Identifier: MPL-2.0
setlocal enabledelayedexpansion
rem Ahlo 1 built-in Wi-Fi. Run as admin, once. After that it starts by itself with Windows.
rem "wifi" = start it, "wifi log" = save the log again, "wifi off" = stop and remove it, "wifi test" = speed test
rem "wifi manual" = do not start by itself any more, "wifi auto" = start by itself again
rem "wifi slow" and "wifi fast" = old or new rates, from the next time you connect
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
net session >nul 2>&1
if errorlevel 1 echo ===== Run this from an admin cmd. Nothing was changed. =====& goto :eof
set P=%~dp0
if not exist "%P%devcon.exe" echo ===== devcon.exe is missing. Copy the ARM64 one from the Windows Driver Kit next to this file. Nothing was changed. =====& goto :eof
set KEY=HKLM\SOFTWARE\AhloWifi
set LD=%~d0\ahlo_log
set DRV=C:\ahlo_log\wifi_driver.txt
md %LD% 2>nul
md C:\ahlo_log 2>nul
set LOG=%LD%\wifi_win.txt
if /i "%~1"=="log" goto :log
if /i "%~1"=="off" goto :off
if /i "%~1"=="manual" powershell -NoProfile -ExecutionPolicy Bypass -File "%P%auto.ps1" remove& goto :eof
if /i "%~1"=="auto" powershell -NoProfile -ExecutionPolicy Bypass -File "%P%auto.ps1" install& goto :eof
if /i "%~1"=="test" set LOG=%LD%\wifi_win_test.txt& goto :test
if /i "%~1"=="slow" reg add %KEY% /v Speed /t REG_DWORD /d 0 /f& goto :eof
if /i "%~1"=="fast" reg delete %KEY% /v Speed /f& goto :eof
rem the radio can be taken over only once per start: hands off if it runs already
reg query %KEY%\Run >nul 2>&1
if errorlevel 1 goto :fresh
call :look
if "!STATE:~0,7!"=="STOPPED" echo ===== Restart the phone, then try again. =====& goto :eof
echo ===== WI-FI WAS ALREADY STARTED. "wifi test" = speed, "wifi manual" and a restart = set it up again. =====
goto :eof
:fresh
rem the log of the last try, in case it ended in a blue screen
if exist %DRV% type %DRV% > %LD%\wifi_driver_before.txt 2>nul
echo AHLO WI-FI > %LOG%
echo Preparing...
powercfg /h off >> %LOG% 2>&1
reg add %KEY% /f >> %LOG% 2>&1
powershell -NoProfile -Command "$a=Get-Acl HKLM:\SOFTWARE\AhloWifi; $a.SetSecurityDescriptorSddlForm('D:PAI(A;CI;KA;;;SY)(A;CI;KA;;;BA)'); Set-Acl HKLM:\SOFTWARE\AhloWifi $a" >> %LOG% 2>&1
rem Windows keeps the password itself now, the first version of the driver kept it here
reg delete %KEY% /v Net /f >nul 2>&1
certutil -addstore -f Root "%P%ahlo.cer" >> %LOG% 2>&1
certutil -addstore -f TrustedPublisher "%P%ahlo.cer" >> %LOG% 2>&1
"%P%devcon.exe" remove Root\AhloWifi >> %LOG% 2>&1
"%P%devcon.exe" remove Root\AhloWlan >> %LOG% 2>&1
net start wlansvc >> %LOG% 2>&1
reg add %KEY% /v State /t REG_SZ /d "WAITING FOR THE DRIVER" /f >nul
rem the permission to start is in a volatile key: Windows forgets it at every restart
reg delete %KEY% /v Go /f >nul 2>&1
powershell -NoProfile -Command "$k=[Microsoft.Win32.Registry]::LocalMachine.CreateSubKey('SOFTWARE\AhloWifi\Run',$true,[Microsoft.Win32.RegistryOptions]::Volatile); $k.SetValue('Go',4,'DWord'); 'permission '+$k.GetValue('Go')" >> %LOG% 2>&1
echo Starting the driver...
"%P%devcon.exe" install "%P%ahlowlan.inf" Root\AhloWlan >> %LOG% 2>&1
echo devcon result %errorlevel% >> %LOG%
set LAST=
set STATE=
for /l %%i in (1,1,60) do (
  call :look
  if "!STATE:~0,5!"=="READY" goto :ready
  if "!STATE:~0,7!"=="LOGGING" goto :ready
  if "!STATE!"=="CONNECTED" goto :online
  if "!STATE:~0,7!"=="STOPPED" if not "!STATE!"=="STOPPED: Windows restarts the card" goto :sorry
  ping -n 3 127.0.0.1 >nul
)
goto :sorry
:ready
echo.
echo ===== THE RADIO IS ON. Open the Wi-Fi menu at the clock, pick your network, type the password. =====
echo This window waits up to 10 minutes and saves the log by itself.
for /l %%i in (1,1,200) do (
  call :look
  if "!STATE!"=="CONNECTED" goto :online
  if "!STATE:~0,7!"=="STOPPED" goto :sorry
  if %%i==20 call :save
  if %%i==70 call :save
  ping -n 4 127.0.0.1 >nul
)
:sorry
call :save
echo ===== NO WI-FI: !STATE! =====
goto :eof
:online
echo Waiting for an address...
set WORD=CONNECTED, BUT NO INTERNET YET
for /l %%i in (1,1,20) do (
  ping -n 1 -w 2000 1.1.1.1 | find "TTL=" >nul && goto :internet
  ping -n 2 127.0.0.1 >nul
)
goto :done
:internet
set WORD=WI-FI WORKS, OPEN A BROWSER
echo Internet answers, short speed test...
ping -n 10 1.1.1.1 >> %LOG% 2>&1
curl -s -m 15 http://www.msftconnecttest.com/connecttest.txt >> %LOG% 2>&1
echo. >> %LOG%
rem secure web pages need the right date
powershell -NoProfile -Command "$d=[datetime]::Parse((Invoke-WebRequest -UseBasicParsing -TimeoutSec 15 http://www.msftconnecttest.com/connecttest.txt).Headers.Date); $o=((Get-Date)-$d).TotalMinutes; 'clock was off by '+[math]::Round($o)+' minutes'; if([math]::Abs($o) -gt 5){Set-Date $d}" >> %LOG% 2>&1
call :speed
:done
powershell -NoProfile -ExecutionPolicy Bypass -File "%P%auto.ps1" install >> %LOG% 2>&1
if errorlevel 1 (echo    Starting by itself could not be set up, see the log.) else (echo    From now on it starts by itself with Windows.)
call :look
call :save
echo ===== !WORD! =====
goto :eof
:test
echo AHLO WI-FI TEST > !LOG!
call :speed
call :look
call :save
goto :eof
rem two downloads and one upload of zeros, for the log and for the screen
:speed
set UP=%TEMP%\ahlo_up.bin
del "%UP%" >nul 2>&1
fsutil file createnew "%UP%" 10000000 >nul
call :one download "https://speed.cloudflare.com/__down?bytes=10000000"
call :one download "https://speed.cloudflare.com/__down?bytes=50000000"
call :one upload "https://speed.cloudflare.com/__up"
del "%UP%" >nul 2>&1
goto :eof
:one
set B=0
if "%~1"=="download" (curl -s -o NUL -m 30 -w "%%{speed_download} %%{size_download} %%{http_code}" "%~2" > "%TEMP%\ahlo_sp.txt" 2>nul) else (curl -s -o NUL -m 30 --data-binary "@%UP%" -w "%%{speed_upload} %%{size_upload} %%{http_code}" "%~2" > "%TEMP%\ahlo_sp.txt" 2>nul)
for /f "usebackq tokens=1-3" %%a in ("%TEMP%\ahlo_sp.txt") do (set B=%%a& echo %~1 %%a bytes per second, %%b bytes, http %%c >> %LOG%)
for /f "tokens=1 delims=." %%a in ("!B!") do set /a M=%%a/125000
echo    %~1: about !M! Mbit/s
del "%TEMP%\ahlo_sp.txt" >nul 2>&1
goto :eof
:look
for /f "tokens=2,*" %%a in ('reg query %KEY% /v State 2^>nul ^| find "State"') do set STATE=%%b
if not "!STATE!"=="!LAST!" echo    !STATE!
set LAST=!STATE!
goto :eof
:save
echo ---- state !STATE! >> %LOG%
"%P%devcon.exe" status Root\AhloWlan >> %LOG% 2>&1
sc query AhloWlan >> %LOG% 2>&1
ipconfig /all >> %LOG% 2>&1
sc query wlansvc >> %LOG% 2>&1
netsh wlan show drivers >> %LOG% 2>&1
netsh wlan show interfaces >> %LOG% 2>&1
netsh wlan show networks mode=bssid >> %LOG% 2>&1
netsh interface ipv4 show subinterfaces >> %LOG% 2>&1
powershell -NoProfile -Command "Get-PnpDevice -FriendlyName 'Ahlo 1 Wi-Fi' | Get-PnpDeviceProperty DEVPKEY_Device_ProblemCode,DEVPKEY_Device_ProblemStatus,DEVPKEY_Device_DriverVersion | fl KeyName,Data; Get-WinEvent -FilterHashtable @{LogName='System';StartTime=(Get-Date).AddMinutes(-20)} -MaxEvents 60 -ErrorAction SilentlyContinue | fl TimeCreated,ProviderName,Id,Message; Get-WinEvent -LogName Microsoft-Windows-WLAN-AutoConfig/Operational -MaxEvents 40 -ErrorAction SilentlyContinue | fl TimeCreated,Id,Message" >> %LOG% 2>&1
type %DRV% > %LD%\wifi_driver.txt 2>nul
type C:\ahlo_log\wifi_auto.txt > %LD%\wifi_auto.txt 2>nul
copy /y %SystemRoot%\INF\setupapi.dev.log %LD%\wifi_setup.log >nul 2>&1
goto :eof
:log
set LOG=%LD%\wifi_win_again.txt
echo AHLO WI-FI LOG > !LOG!
call :look
call :save
echo ===== LOG SAVED =====
goto :eof
:off
powershell -NoProfile -ExecutionPolicy Bypass -File "%P%auto.ps1" remove
"%P%devcon.exe" remove Root\AhloWlan
echo ===== WI-FI OFF. It can start again after a restart. =====
goto :eof
