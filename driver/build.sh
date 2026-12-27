#!/bin/bash
# Builds ahlotouch.sys with clang and lld on Linux or WSL.
# WDK and SDK: the unpacked "c" folders of the Microsoft.Windows.WDK.ARM64 and Microsoft.Windows.SDK.CPP packages
# MSVC: the include folder of Visual Studio's C++ tools
# AhloTouchFw.h (the chip's program, see docs/touch.md) must be in this folder. It is not in the repo.
: "${WDK:?}" "${SDK:?}" "${MSVC:?}"
V=10.0.28000.0
cd "$(dirname "$0")" || exit 1
[ -f AhloTouchFw.h ] || { echo "AhloTouchFw.h is missing"; exit 1; }
rm -f ahlotouch.obj ahlotouch.sys
clang --driver-mode=cl --target=aarch64-pc-windows-msvc -c /nologo /O2 /Oi /GS- /Zp8 /kernel /GR- /X \
  -D_ARM64_ -D_WIN64 -DWINNT=1 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A00000C \
  -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33 -DNDEBUG \
  -Wno-everything -Wuninitialized -Wreturn-type -Wint-conversion \
  -Werror=implicit-function-declaration -Werror=incompatible-pointer-types \
  -imsvc "$WDK/Include/$V/km" -imsvc "$WDK/Include/$V/shared" -imsvc "$SDK/Include/$V/shared" \
  -imsvc "$WDK/Include/wdf/kmdf/1.33" -imsvc "$SDK/Include/$V/ucrt" -imsvc "$MSVC" \
  /Foahlotouch.obj ahlotouch.c || exit 1
L="$WDK/Lib/$V/km/ARM64"; F="$WDK/Lib/wdf/kmdf/ARM64/1.33"
# /tsaware:no matters: with that flag set, Windows refuses the driver (code 39, C0000018)
lld-link /nologo /machine:arm64 /driver /subsystem:native,10.0 /osversion:10.0 /version:10.0 /tsaware:no \
  /entry:FxDriverEntry /nodefaultlib /release /opt:ref /opt:icf /out:ahlotouch.sys ahlotouch.obj \
  "$L/ntoskrnl.lib" "$L/hal.lib" "$L/bufferoverflowfastfailk.lib" "$F/wdfldr.lib" "$F/wdfdriverentry.lib" \
  "$L/vhfkm.lib" "$L/libcntpr.lib"
