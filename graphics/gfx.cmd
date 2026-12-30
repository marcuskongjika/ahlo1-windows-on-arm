@echo off
setlocal enabledelayedexpansion
set P=%~dp0
set LD=%~d0\ahlo_log
call :main %*
pause
exit /b

:main
rem SPDX-License-Identifier: MPL-2.0
rem Ahlo 1: OpenGL and Direct3D 11 on the GPU. Run as admin, needs the driver from gpu.cmd. Changes nothing in Windows, only C:\ahlo_gfx
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
net session >nul 2>&1
if errorlevel 1 echo ===== Run this from an admin cmd. Nothing was changed. =====& goto :eof
md %LD% 2>nul
set LOG=%LD%\gfx.txt
echo AHLO GFX > %LOG%
echo Copying...
xcopy /e /i /y /q "%P%arm64" C:\ahlo_gfx\arm64 >nul
xcopy /e /i /y /q "%P%x64" C:\ahlo_gfx\x64 >nul
del /q C:\ahlo_gfx\arm64\*.txt C:\ahlo_gfx\arm64\*.bmp C:\ahlo_gfx\arm64\*.log C:\ahlo_gfx\x64\*.txt C:\ahlo_gfx\x64\*.bmp C:\ahlo_gfx\x64\*.log 2>nul
set GALLIUM_DRIVER=zink
set MESA_LOG_FILE=mesa.log
set DXVK_LOG_LEVEL=info
call :try arm64 gldemo OpenGL
call :try arm64 dxdemo Direct3D
call :try x64 gldemo OpenGL
call :try x64 dxdemo Direct3D
echo.
echo ===== RESULTS, 0 = works =====
findstr /c:"result" %LOG%
echo ===== DONE, the log is saved =====
goto :eof

:try
echo ----- %3, %1 -----
pushd C:\ahlo_gfx\%1
.\%2.exe test
set R=!errorlevel!
popd
echo %3 %1: result !R!>> %LOG%
md %LD%\gfx_%1 2>nul
copy /y C:\ahlo_gfx\%1\*.txt %LD%\gfx_%1\ >nul 2>&1
copy /y C:\ahlo_gfx\%1\*.log %LD%\gfx_%1\ >nul 2>&1
copy /y C:\ahlo_gfx\%1\*.bmp %LD%\gfx_%1\ >nul 2>&1
goto :eof
