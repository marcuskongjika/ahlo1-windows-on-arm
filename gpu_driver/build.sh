#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Builds ahlogpu.sys with clang and lld on Linux or WSL.
# WDK and SDK: the unpacked "c" folders of the Microsoft.Windows.WDK.ARM64 and Microsoft.Windows.SDK.CPP packages
# MSVC: the include folder of Visual Studio's C++ tools
: "${WDK:?}" "${SDK:?}" "${MSVC:?}"
V=10.0.28000.0
cd "$(dirname "$0")" || exit 1
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
for f in gpu ahlogpu; do
  clang --driver-mode=cl --target=aarch64-pc-windows-msvc -c /nologo /W3 /WX /O2 /Oi- -fno-builtin /GS- /Zp8 /kernel /GR- /X \
    -D_ARM64_ -D_WIN64 -DWINNT=1 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A00000C \
    -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33 -DNDEBUG '-DGPU_BUILD="gpu1-2"' \
    -Wno-everything -Wframe-larger-than=2500 -Wuninitialized -Wreturn-type -Wint-conversion -Wformat \
    -Werror=implicit-function-declaration -Werror=incompatible-pointer-types \
    -imsvc "$WDK/Include/$V/km" -imsvc "$WDK/Include/$V/shared" -imsvc "$SDK/Include/$V/shared" -imsvc "$WDK/Include/wdf/kmdf/1.33" \
    -imsvc "$SDK/Include/$V/ucrt" -imsvc "$MSVC" "/Fo$O/$f.obj" $f.c || exit 1
done
L="$WDK/Lib/$V/km/ARM64"; F="$WDK/Lib/wdf/kmdf/ARM64/1.33"
lld-link /nologo /machine:arm64 /driver /subsystem:native,10.0 /osversion:10.0 /version:10.0 /tsaware:no \
  /entry:FxDriverEntry /nodefaultlib /release /opt:ref /opt:icf /out:ahlogpu.sys "$O"/*.obj \
  "$L/ntoskrnl.lib" "$L/hal.lib" "$L/bufferoverflowfastfailk.lib" "$F/wdfldr.lib" "$F/wdfdriverentry.lib" "$L/wdmsec.lib" "$L/libcntpr.lib"
