@echo off
setlocal
rem SPDX-License-Identifier: MPL-2.0
rem Installs Windows 11 on the Bell Ahlo 1. Runs in Windows PE on the phone, from the stick made by make_stick.ps1.
rem Variables can be preset for a test on a PC.
if not defined L set L=X:\ahlo
if not defined PREP set PREP=%~dp0prep.exe
rem BOOTVOL and INDEX, written by make_stick.ps1
if exist "%~dp0ahlo_ids.cmd" call "%~dp0ahlo_ids.cmd"
if not defined FIX set FIX=%~dp0ahlo_fix
if not exist %FIX%\Specialize.xml echo ===== ahlo_fix is missing. Make the stick again. =====& goto end
if not defined INDEX echo ===== ahlo_ids.cmd is missing. Make the stick again. =====& goto end
if not defined WAIT set WAIT=21
set VOL=\\?\Volume{308aabd9-c6bb-42d7-93c5-88943ed04be4}\
set ENTRY={a4100001-c6bb-42d7-93c5-88943ed04be4}
md %L% 2>nul
set LOG=%L%\install.txt
echo AHLO INSTALL > %LOG%
echo.
echo ===== AHLO: INSTALL WINDOWS 11 ON THE PHONE =====
echo Looking for the phone storage and the USB stick...
ping -n %WAIT% 127.0.0.1 >nul
rem The boot partition is marked EFI now, so Windows gives it no letter: mount it by its own id
if not defined LD set LD=%~d0
rem Left over from an earlier run, for example when the stick was pulled
if /i "%SystemDrive%"=="X:" mountvol W: /D >nul 2>&1
if /i "%SystemDrive%"=="X:" mountvol S: /D >nul 2>&1
if defined S goto haves
if not exist S:\EFI\Microsoft\Boot\BCD mountvol S: %BOOTVOL% >> %LOG% 2>&1
if exist S:\EFI\Microsoft\Boot\BCD set S=S:& set MYS=1
rem It can still have a letter of its own, then it cannot be mounted a second time
if not defined S for %%d in (C D E F G H I J K) do if exist %%d:\ahlo_stick.txt if exist %%d:\EFI\Microsoft\Boot\BCD set S=%%d:
if defined FINDONLY echo found boot partition: %S% mounted here: %MYS%& goto end
:haves
if not defined IMG if exist "%~dp0sources\install.wim" set IMG=%~dp0sources\install.wim
if not defined IMG for %%d in (C D E F G H I J K) do if exist %%d:\sources\install.wim set IMG=%%d:\sources\install.wim
if not defined S set WHY=boot partition of the stick not found& goto fail
if not defined IMG set WHY=Windows install file not found& goto fail
if not defined STORE set STORE=%S%\EFI\Microsoft\Boot\BCD
if not exist %STORE% set WHY=boot menu file not found& goto fail
if exist W:\ set WHY=drive W is already in use& goto fail
set FOUND=
%PREP% look >> %LOG% 2>&1
if errorlevel 1 set WHY=phone storage check failed& goto fail
call :t start
if defined TBAD set WHY=the partition table is not the one from ahlo.py& goto fail
set FOUND=1
set N=0
:mount
mountvol W: %VOL% >> %LOG% 2>&1
%PREP% check W >> %LOG% 2>&1
if not errorlevel 1 goto mounted
set /a N+=1
if %N% geq 10 set WHY=Windows partition not found& goto fail
ping -n 4 127.0.0.1 >nul
goto mount
:mounted
if exist W:\ahlo_done.txt goto already
echo.
echo Found the Windows partition. Android and the rest stay untouched.
if exist W:\Windows echo There is a Windows on it already. GO erases that and starts fresh.
echo This takes a long time. Do not unplug the hub.
echo.
set OK=
set /p OK=Type GO and press Enter to install, or just press Enter to stop: 
if /i not "%OK%"=="GO" set WHY=stopped by you, nothing was changed& goto fail
%PREP% check W >> %LOG% 2>&1
if errorlevel 1 set WHY=partition check failed& goto fail
echo [1/5] Formatting only that partition...
format W: /FS:NTFS /V:Windows /Q /Y >> %LOG% 2>&1
if errorlevel 1 set WHY=format failed& goto fail
call :t format
if defined TBAD set WHY=partition table changed during format& goto fail
echo [2/5] Unpacking Windows. This is the long part...
dism /English /Apply-Image /ImageFile:%IMG% /Index:%INDEX% /ApplyDir:W:\ /LogPath:%L%\dism.log
if errorlevel 1 set WHY=unpacking failed& goto fail
call :t unpack
if defined TBAD set WHY=partition table changed during unpacking& goto fail
rem Take the "update the boot files" step out of first setup: it cannot find the stick and stops everything
set AF=W:\Windows\System32\Sysprep\ActionFiles
if not exist %AF%\Specialize.xml set WHY=setup step list not found& goto fail
robocopy %FIX% %AF% Specialize.xml /B /IS /IT /R:1 /W:1 /NP >> %LOG% 2>&1
if errorlevel 8 set WHY=setup step list could not be changed& goto fail
find "WinRE-RecoveryAgent" %AF%\Specialize.xml >nul
if errorlevel 1 set WHY=setup step list is damaged& goto fail
find /i "SpBcd" %AF%\Specialize.xml >nul
if not errorlevel 1 set WHY=setup step is still in the list& goto fail
echo setup step SpBcd removed>> %LOG%
echo [3/5] Slow storage mode and settings...
reg load HKLM\AHLOSYS W:\Windows\System32\config\SYSTEM >> %LOG% 2>&1
if errorlevel 1 set WHY=settings file did not open& goto fail
set BAD=
set C=HKLM\AHLOSYS\ControlSet001
call :r %C%\Services\sdbus\Parameters DisableHS200Support 1
call :r %C%\Services\sdbus\Parameters DisableHS400Support 1
call :r %C%\Services\sdbus Start 0
call :r %C%\Services\sdstor Start 0
call :r %C%\Control\CrashControl AutoReboot 0
call :r %C%\Control\BitLocker PreventDeviceEncryption 1
rem A normal Setup sets this too: Windows' first setup then leaves the boot menu alone
call :r "HKLM\AHLOSYS\Setup\Image Based Setup" BcdHandledExternally 1
reg query "HKLM\AHLOSYS\Setup\Image Based Setup" >> %LOG% 2>&1
reg query %C%\Services\sdbus\Parameters >> %LOG% 2>&1
ping -n 3 127.0.0.1 >nul
reg unload HKLM\AHLOSYS >> %LOG% 2>&1
if errorlevel 1 set WHY=settings file did not close& goto fail
if defined BAD set WHY=a setting could not be written& goto fail
rem No internet on the phone yet: let the first screens go on without it
reg load HKLM\AHLOSOFT W:\Windows\System32\config\SOFTWARE >> %LOG% 2>&1
if errorlevel 1 set WHY=second settings file did not open& goto fail
call :r HKLM\AHLOSOFT\Microsoft\Windows\CurrentVersion\OOBE BypassNRO 1
ping -n 3 127.0.0.1 >nul
reg unload HKLM\AHLOSOFT >> %LOG% 2>&1
if errorlevel 1 set WHY=second settings file did not close& goto fail
if defined BAD set WHY=a setting could not be written& goto fail
if exist "%~dp0ahlo_unattend.xml" md W:\Windows\Panther 2>nul
if exist "%~dp0ahlo_unattend.xml" copy /y "%~dp0ahlo_unattend.xml" W:\Windows\Panther\unattend.xml >> %LOG% 2>&1
echo [4/5] Adding Windows to the boot menu on the stick...
if not exist %STORE%.before_install copy /y %STORE% %STORE%.before_install >> %LOG% 2>&1
if not exist %STORE%.before_install set WHY=boot menu backup failed& goto fail
rem /enum returns ok even for a missing entry, so try to rename it instead
bcdedit /store %STORE% /set %ENTRY% description "Windows 11 on the phone" >nul 2>&1
if errorlevel 1 call :b /create %ENTRY% /d "Windows 11 on the phone" /application osloader
call :b /set %ENTRY% device partition=W:
call :b /set %ENTRY% osdevice partition=W:
call :b /set %ENTRY% path \Windows\system32\winload.efi
call :b /set %ENTRY% systemroot \Windows
call :b /set %ENTRY% nx OptIn
call :b /set %ENTRY% detecthal yes
call :b /set %ENTRY% sos yes
rem The drivers are signed with a test certificate
call :b /set %ENTRY% testsigning on
call :b /set %ENTRY% nocrashautoreboot yes
call :b /set %ENTRY% hypervisorlaunchtype off
call :b /set %ENTRY% recoveryenabled no
call :b /set %ENTRY% bootmenupolicy legacy
call :b /displayorder %ENTRY% /addfirst
call :b /default %ENTRY%
call :b /timeout 30
bcdedit /store %STORE% /enum all >> %LOG% 2>&1
if defined BAD set WHY=boot menu entry incomplete& goto fail
echo [5/5] Checking the new Windows...
chkdsk W: >> %LOG% 2>&1
if errorlevel 1 set WHY=disk check found something& goto fail
for %%f in (winload.efi ntoskrnl.exe drivers\sdbus.sys drivers\sdstor.sys config\SYSTEM) do if not exist W:\Windows\System32\%%f set BAD=1
if defined BAD set WHY=Windows files missing& goto fail
echo done> W:\ahlo_done.txt
call :save
if defined TBAD goto end
echo.
echo ===== WINDOWS IS INSTALLED. Type: wpeutil shutdown =====
goto end
:already
call :save
echo.
echo ===== WINDOWS IS ALREADY INSTALLED, nothing changed =====
goto end
:r
reg add %1 /v %2 /t REG_DWORD /d %3 /f >> %LOG% 2>&1
if errorlevel 1 set BAD=1
goto :eof
:b
bcdedit /store %STORE% %* >> %LOG% 2>&1
if errorlevel 1 set BAD=1
goto :eof
:t
set TBAD=
echo --- table check: %1 >> %LOG%
%PREP% table >> %LOG% 2>&1
if errorlevel 1 set TBAD=1
goto :eof
:save
set TBAD=
if not defined FOUND goto copylogs
mountvol W: /D >> %LOG% 2>&1
call :t end
if not defined TBAD goto copylogs
echo Putting the original partition table back...
%PREP% fix >> %LOG% 2>&1
call :t final
if defined TBAD echo ===== PARTITION TABLE PROBLEM. DO NOT SHUT DOWN. Type: %PREP% fix =====
:copylogs
md %LD%\ahlo_log 2>nul
copy /y %L%\*.* %LD%\ahlo_log\ >nul
ping -n 6 127.0.0.1 >nul
if defined MYS mountvol S: /D >nul 2>&1
goto :eof
:fail
echo STOPPED: %WHY% >> %LOG%
call :save
echo.
echo ===== STOPPED: %WHY%. The log is in ahlo_log on the stick. =====
:end
