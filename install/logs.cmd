@echo off
setlocal
rem SPDX-License-Identifier: MPL-2.0
rem Only reads the phone's Windows and copies its logs to the stick
if not defined S set S=%~d0
if not defined P set P=%~dp0prep.exe
set O=%S%\ahlo_log\win1
set MINE=
if defined W goto have
if /i not "%SystemDrive%"=="X:" set W=%SystemDrive%& goto have
set W=W:
if exist W:\Windows goto have
mountvol W: \\?\Volume{308aabd9-c6bb-42d7-93c5-88943ed04be4}\
set MINE=1
:have
if not exist %W%\Windows\System32 echo ===== PHONE WINDOWS NOT FOUND =====& goto off
md %O% 2>nul
echo system drive %SystemDrive%, windows on %W% > %O%\info.txt
%P% table >> %O%\info.txt 2>&1
dir /a /o-d %W%\ >> %O%\info.txt 2>&1
dir /a /s /b %W%\Windows\Panther >> %O%\info.txt 2>&1
dir /a %W%\Windows\Minidump %W%\Windows\MEMORY.DMP >> %O%\info.txt 2>&1
if /i not "%SystemDrive%"=="X:" reg query HKLM\SYSTEM\Setup >> %O%\info.txt 2>&1
if /i not "%SystemDrive%"=="X:" reg query HKLM\SYSTEM\CurrentControlSet\Control /v FirmwareBootDevice >> %O%\info.txt 2>&1
if /i not "%SystemDrive%"=="X:" bcdedit /enum all > %O%\bcd.txt 2>&1
echo Copying logs...
robocopy %W%\Windows\Panther %O%\Panther *.log *.xml *.etl *.evtx /S /R:0 /W:0 /MAX:60000000 >> %O%\copy.txt 2>&1
robocopy %W%\Windows\INF %O%\INF setupapi*.log /R:0 /W:0 >> %O%\copy.txt 2>&1
robocopy %W%\Windows\System32\Sysprep\Panther %O%\Sysprep *.log *.xml /S /R:0 /W:0 >> %O%\copy.txt 2>&1
robocopy %W%\Windows\System32\winevt\Logs %O%\evt System.evtx Application.evtx Setup.evtx /R:0 /W:0 >> %O%\copy.txt 2>&1
robocopy %W%\Windows\Minidump %O%\dump *.dmp /R:0 /W:0 >> %O%\copy.txt 2>&1
robocopy %W%\Windows %O% ntbtlog.txt /R:0 /W:0 >> %O%\copy.txt 2>&1
robocopy %W%\Windows\Logs\CBS %O%\CBS CBS.log /R:0 /W:0 >> %O%\copy.txt 2>&1
if exist %O%\Panther\setupact.log echo ===== LOGS SAVED. Now shut down. =====
if not exist %O%\Panther\setupact.log echo ===== SOME LOGS ARE MISSING =====
:off
if defined MINE mountvol W: /D
