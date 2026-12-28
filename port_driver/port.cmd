@echo off
setlocal
rem SPDX-License-Identifier: MPL-2.0
rem Installs the Ahlo 1 USB-C port driver on the phone. Run as admin.
rem "port" = install, "port log" = save what happened to the USB stick, "port off" = switch it off
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
net session >nul 2>&1
if errorlevel 1 echo ===== Run this from an admin cmd. Nothing was changed. =====& goto :eof
set P=%~dp0
set LD=%~d0\ahlo_log
md %LD% 2>nul
set KEY=HKLM\SYSTEM\CurrentControlSet\Services\AhloPort\Parameters
set LOG=%LD%\port.txt
if /i "%~1"=="log" goto :log
if /i "%~1"=="off" goto :off
echo AHLO PORT DRIVER > %LOG%
certutil -addstore -f Root "%P%ahlo.cer" >> %LOG% 2>&1
certutil -addstore -f TrustedPublisher "%P%ahlo.cer" >> %LOG% 2>&1
echo Installing...
pnputil /add-driver "%P%ahloport.inf" /install >> %LOG% 2>&1
echo pnputil result %errorlevel% >> %LOG%
ping -n 9 127.0.0.1 >nul
call :save
copy /y %SystemRoot%\INF\setupapi.dev.log %LD%\port_setup.log >nul 2>&1
set WORD=PORT DRIVER NOT RUNNING. Do not plug in a charger. The reason is in the log.
sc query AhloPort 2>nul | find "RUNNING" >nul
if errorlevel 1 goto :say
set WORD=PORT DRIVER CANNOT READ THE PORT. Do not plug in a charger.
reg query %KEY% /v Errors 2>nul | find "0x0" >nul
if not errorlevel 1 set WORD=PORT DRIVER RUNNING
:say
echo ===== %WORD% =====
goto :eof
:log
set LOG=%LD%\port_log.txt
echo AHLO PORT LOG > %LOG%
call :save
powershell -NoProfile -Command "gcim -Namespace root/wmi BatteryStatus | fl Voltage,DischargeRate,ChargeRate,RemainingCapacity,Charging,Discharging,PowerOnline" >> %LOG% 2>&1
echo ===== LOG SAVED =====
goto :eof
:off
reg query HKLM\SYSTEM\CurrentControlSet\Services\AhloPort >nul 2>&1
if errorlevel 1 echo ===== The port driver is not installed. =====& goto :eof
pnputil /disable-device "ACPI\AHLO0002\0"
goto :eof
:save
pnputil /enum-devices /deviceid "ACPI\AHLO0002" /drivers >> %LOG% 2>&1
pnputil /enum-devices /class Keyboard /drivers >> %LOG% 2>&1
sc query AhloPort >> %LOG% 2>&1
reg query %KEY% >> %LOG% 2>&1
goto :eof
