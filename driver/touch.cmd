@echo off
rem SPDX-License-Identifier: MPL-2.0
setlocal
rem Installs the Ahlo 1 touch driver on the phone. Run as admin.
rem "touch" = pretend finger, "touch real" = the real touch chip
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
net session >nul 2>&1
if errorlevel 1 echo ===== Run this from an admin cmd. Nothing was changed. =====& goto :eof
set P=%~dp0
set LD=%~d0\ahlo_log
md %LD% 2>nul
set KEY=HKLM\SYSTEM\CurrentControlSet\Services\AhloTouch\Parameters
set MODE=1
set LOG=%LD%\touch_fake.txt
if /i "%~1"=="real" set MODE=2
if /i "%~1"=="real" set LOG=%LD%\touch_real.txt
echo AHLO TOUCH DRIVER mode %MODE% > %LOG%
reg add %KEY% /v Mode /t REG_DWORD /d %MODE% /f >> %LOG% 2>&1
reg query HKLM\SYSTEM\CurrentControlSet\Control /v SystemStartOptions >> %LOG% 2>&1
certutil -addstore -f Root "%P%ahlo.cer" >> %LOG% 2>&1
certutil -addstore -f TrustedPublisher "%P%ahlo.cer" >> %LOG% 2>&1
echo Installing...
pnputil /add-driver "%P%ahlotouch.inf" /install >> %LOG% 2>&1
echo pnputil result %errorlevel% >> %LOG%
pnputil /restart-device "ACPI\AHLO0001\0" >> %LOG% 2>&1
echo restart result %errorlevel% >> %LOG%
if %MODE%==1 echo Open Paint and pick a brush. The pretend finger starts in 15 seconds and draws 3 squares.
if %MODE%==2 echo Starting the touch chip...
ping -n 13 127.0.0.1 >nul
pnputil /enum-devices /deviceid "ACPI\AHLO0001" /drivers >> %LOG% 2>&1
sc query AhloTouch >> %LOG% 2>&1
sc query vhf >> %LOG% 2>&1
pnputil /enum-devices /class HIDClass /connected >> %LOG% 2>&1
copy /y %SystemRoot%\INF\setupapi.dev.log %LD%\touch_setup.log >nul 2>&1
echo.
sc query AhloTouch 2>nul | find "RUNNING" >nul
if errorlevel 1 set WORD=DRIVER NOT RUNNING. The reason is in the log on the USB stick.& goto :say
set WORD=DRIVER RUNNING, watch for the pretend finger
if %MODE%==1 goto :wait
set WORD=TOUCH CHIP DID NOT START. The reason is in the log on the USB stick.
reg query %KEY% /v Stage 2>nul | find "0x4" >nul
if not errorlevel 1 set WORD=TOUCH CHIP RUNNING, try your finger
:wait
echo ===== %WORD% =====
echo Leave this window open for 30 seconds, it saves the log.
ping -n 31 127.0.0.1 >nul
set WORD=LOG SAVED
:say
reg query %KEY% >> %LOG% 2>&1
echo ===== %WORD% =====
