@echo off
setlocal enabledelayedexpansion
set P=%~dp0
call :main %*
pause
exit /b

:main
rem Ahlo 1 display driver. Run as admin. "disp" = install. "disp off" = remove
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
net session >nul 2>&1
if errorlevel 1 echo ===== Run this from an admin cmd. Nothing was changed. =====& goto :eof
md C:\ahlo_log 2>nul
set LOG=C:\ahlo_log\disp_setup.txt
echo AHLO DISPLAY %1 > %LOG%
rem Older copies go first, so there is only one in the driver store
for /f "delims=" %%F in ('findstr /m /i /c:"ACPI\AHLO0003" %SystemRoot%\INF\oem*.inf 2^>nul') do (
  echo removing %%~nxF >> %LOG%
  pnputil /delete-driver %%~nxF /uninstall /force >> %LOG% 2>&1
)
if /i "%~1"=="off" echo ===== DISPLAY DRIVER REMOVED. Restart Windows. =====& goto :eof
certutil -addstore -f Root "%P%ahlo.cer" >> %LOG% 2>&1
certutil -addstore -f TrustedPublisher "%P%ahlo.cer" >> %LOG% 2>&1
reg delete HKLM\SYSTEM\CurrentControlSet\Services\AhloDisp\Ahlo /v Tries /f >> %LOG% 2>&1
pnputil /add-driver "%P%ahlodisp.inf" /install >> %LOG% 2>&1
set R=!errorlevel!
echo result !R! >> %LOG%
findstr /m /i /c:"ACPI\AHLO0003" %SystemRoot%\INF\oem*.inf >nul 2>&1
if errorlevel 1 echo ===== NOT INSTALLED, result !R!. The log is saved. =====& goto :eof
ping -n 6 127.0.0.1 >nul
pnputil /enum-devices /class Display >> %LOG% 2>&1
sc query AhloDisp >> %LOG% 2>&1
sc query AhloDisp 2>nul | findstr /i /c:"RUNNING" >nul 2>&1
if errorlevel 1 echo ===== INSTALLED, but not running yet. It needs the display image. =====& goto :eof
echo ===== THE NEW DISPLAY DRIVER IS RUNNING. Leave this open for 30 seconds. =====
goto :eof
