@echo off
rem SPDX-License-Identifier: MPL-2.0
rem Removes the Ahlo 1 touch driver again. Run as admin on the phone.
if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" echo ===== This is only for the phone. Nothing was changed. =====& goto :eof
for /f "tokens=2 delims=:" %%i in ('pnputil /enum-devices /deviceid "ACPI\AHLO0001" ^| find /i "oem"') do for /f %%j in ("%%i") do pnputil /delete-driver %%j /uninstall /force
