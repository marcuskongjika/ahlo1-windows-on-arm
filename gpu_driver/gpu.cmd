@echo off
setlocal enabledelayedexpansion
set P=%~dp0
set LD=%~d0\ahlo_log
call :main %*
pause
exit /b

:main
rem SPDX-License-Identifier: MPL-2.0
rem Ahlo 1 GPU. Run as admin. "gpu" = install, test, cube. "gpu demo" = only the test and the cube. "gpu off" = remove
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
net session >nul 2>&1
if errorlevel 1 echo ===== Run this from an admin cmd. Nothing was changed. =====& goto :eof
if not exist "%P%devcon.exe" echo ===== devcon.exe is missing. Copy the ARM64 one from the Windows Driver Kit next to this file. Nothing was changed. =====& goto :eof
set DRV=C:\ahlo_log\gpu_driver.txt
md %LD% 2>nul
md C:\ahlo_log 2>nul
set LOG=%LD%\gpu_win.txt
if /i "%~1"=="off" "%P%devcon.exe" remove Root\AhloGpu& echo ===== GPU DRIVER REMOVED =====& goto :eof
echo AHLO GPU > %LOG%
if /i "%~1"=="demo" goto :demo
echo Installing...
certutil -addstore -f Root "%P%ahlo.cer" >> %LOG% 2>&1
certutil -addstore -f TrustedPublisher "%P%ahlo.cer" >> %LOG% 2>&1
del %DRV% 2>nul
"%P%devcon.exe" remove Root\AhloGpu >> %LOG% 2>&1
"%P%devcon.exe" install "%P%ahlogpu.inf" Root\AhloGpu >> %LOG% 2>&1
echo devcon result %errorlevel% >> %LOG%
ping -n 4 127.0.0.1 >nul
"%P%devcon.exe" status Root\AhloGpu >> %LOG% 2>&1
findstr /c:"THE GPU IS READY" %DRV% >nul 2>&1
if errorlevel 1 (
  call :save none
  echo ===== THE DRIVER DID NOT START. Why: =====
  findstr /c:"NOT STARTED" %DRV%
  goto :eof
)
:demo
md C:\ahlo_gpu\x64 2>nul
copy /y "%P%gpudemo.exe" C:\ahlo_gpu\ >nul
copy /y "%P%vulkan_freedreno.dll" C:\ahlo_gpu\ >nul
copy /y "%P%x64\*.*" C:\ahlo_gpu\x64\ >nul
del /q C:\ahlo_gpu\*.bmp C:\ahlo_gpu\*.txt 2>nul
pushd C:\ahlo_gpu
call :try normal .\gpudemo.exe
if "!R!"=="0" goto :cube
echo ===== That did not work. Trying two other ways, for the log =====
set TU_DEBUG=sysmem,noubwc
call :try simple .\gpudemo.exe
if "!R!"=="0" goto :cube
set TU_DEBUG=
call :try x64 .\x64\gpudemo.exe
if "!R!"=="0" goto :cube
popd
echo ===== NOT ALL OF IT WORKED, the log is saved =====
goto :eof
:cube
echo ===== THE GPU WORKS, way: !WAY!. Now the cube in a window. Close it when you have seen enough. =====
!EXE!
call :save window
popd
echo ===== DONE, the log is saved =====
goto :eof

:try
set WAY=%1
set EXE=%2
echo ----- %1 -----
%2 test
set R=!errorlevel!
echo %1: test result !R! >> %LOG%
call :save %1
goto :eof

:save
type %DRV% > %LD%\gpu_driver.txt 2>nul
type C:\ahlo_gpu\gpudemo.txt > %LD%\gpu_demo_%1.txt 2>nul
if exist C:\ahlo_gpu\cube.bmp copy /y C:\ahlo_gpu\cube.bmp %LD%\cube_%1.bmp >nul 2>&1
copy /y C:\ahlo_gpu\logo.bmp %LD%\ >nul 2>&1
copy /y %SystemRoot%\INF\setupapi.dev.log %LD%\gpu_setup.log >nul 2>&1
goto :eof
