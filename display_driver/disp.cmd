@echo off
setlocal enabledelayedexpansion
set P=%~dp0
call :main %*
pause
exit /b

:main
rem Ahlo 1 display driver. Run as admin. "disp" = install, full driver from the next start. "disp simple" = display-only driver. "disp off" = remove
set K=HKLM\SYSTEM\CurrentControlSet\Services\AhloDisp\Ahlo
set D=%ProgramData%\AhloDisp
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
net session >nul 2>&1
if errorlevel 1 echo ===== Run this from an admin cmd. Nothing was changed. =====& goto :eof
md C:\ahlo_log 2>nul
set LOG=C:\ahlo_log\disp_setup.txt
echo AHLO DISPLAY %1 > %LOG%
rem The full driver cannot be replaced while it runs. It is switched off first, then this script runs again after a restart
reg query %K% /v Full 2>nul | findstr /i /c:"0x1" >nul 2>&1
if not errorlevel 1 (
  reg add %K% /v Full /t REG_DWORD /d 0 /f >> %LOG% 2>&1
  echo ===== FULL DRIVER SWITCHED OFF. Restart Windows, then run this again. =====
  goto :eof
)
rem Older copies go first, so there is only one in the driver store
for /f "delims=" %%F in ('findstr /m /i /c:"ACPI\AHLO0003" %SystemRoot%\INF\oem*.inf 2^>nul') do (
  echo removing %%~nxF >> %LOG%
  pnputil /delete-driver %%~nxF /uninstall /force >> %LOG% 2>&1
)
if /i "%~1"=="off" echo ===== DISPLAY DRIVER REMOVED. Restart Windows. =====& goto :eof
certutil -addstore -f Root "%P%ahlo.cer" >> %LOG% 2>&1
certutil -addstore -f TrustedPublisher "%P%ahlo.cer" >> %LOG% 2>&1
reg delete %K% /v Tries /f >> %LOG% 2>&1
rem The full driver never starts during the installation, only with Windows
reg add %K% /v Full /t REG_DWORD /d 0 /f >> %LOG% 2>&1
md "%D%" 2>nul
icacls "%D%" /grant *S-1-1-0:(OI)(CI)M *S-1-15-2-1:(OI)(CI)M *S-1-15-2-2:(OI)(CI)M >> %LOG% 2>&1
pnputil /add-driver "%P%ahlodisp.inf" /install >> %LOG% 2>&1
set R=!errorlevel!
echo result !R! >> %LOG%
findstr /m /i /c:"ACPI\AHLO0003" %SystemRoot%\INF\oem*.inf >nul 2>&1
if errorlevel 1 echo ===== NOT INSTALLED, result !R!. The log is saved. =====& goto :eof
ping -n 6 127.0.0.1 >nul
pnputil /enum-devices /class Display >> %LOG% 2>&1
sc query AhloDisp >> %LOG% 2>&1
if /i "%~1"=="simple" echo ===== INSTALLED, display-only. Restart Windows. =====& goto :eof
reg delete %K% /v FullTries /f >> %LOG% 2>&1
reg add %K% /v Full /t REG_DWORD /d 1 /f >> %LOG% 2>&1
if errorlevel 1 echo ===== INSTALLED, but the full driver could not be switched on. =====& goto :eof
reg query %K% >> %LOG% 2>&1
rem The screen stays on and the phone awake during the tests
powercfg /change monitor-timeout-ac 0 >> %LOG% 2>&1
powercfg /change monitor-timeout-dc 0 >> %LOG% 2>&1
powercfg /change standby-timeout-ac 0 >> %LOG% 2>&1
powercfg /change standby-timeout-dc 0 >> %LOG% 2>&1
echo ===== INSTALLED. The full driver starts with the next start of Windows. =====
goto :eof
