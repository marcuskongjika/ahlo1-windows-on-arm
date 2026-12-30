#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Builds ahlodisp.sys with clang and lld on Linux or WSL.
# WDK and SDK: the unpacked "c" folders of the Microsoft.Windows.WDK.ARM64 and Microsoft.Windows.SDK.CPP packages
# MSVC: the include folder of Visual Studio's C++ tools
: "${WDK:?}" "${SDK:?}" "${MSVC:?}"
V=10.0.28000.0
cd "$(dirname "$0")" || exit 1
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
for f in ahlo present bdd bdd_ddi bdd_dmm bdd_util bltfuncs memory; do
  clang --driver-mode=cl --target=aarch64-pc-windows-msvc -c /nologo /W3 /O2 /Oi- -fno-builtin /GS- /Zp8 /kernel /GR- /X /std:c++17 \
    -D_ARM64_ -D_WIN64 -DWINNT=1 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A00000C -DNDEBUG '-DDISP_BUILD="disp1-1"' \
    -Wno-everything -Wframe-larger-than=2500 -Wuninitialized -Wreturn-type -Wformat -Wformat-extra-args -Wformat-insufficient-args \
    -imsvc "$WDK/Include/$V/km" -imsvc "$WDK/Include/$V/km/crt" -imsvc "$WDK/Include/$V/shared" -imsvc "$SDK/Include/$V/shared" \
    -imsvc "$SDK/Include/$V/um" -imsvc "$WDK/Include/$V/um" -imsvc "$SDK/Include/$V/ucrt" -imsvc "$MSVC" "/Fo$O/$f.obj" src/$f.cxx || exit 1
done
L="$WDK/Lib/$V/km/ARM64"
lld-link /nologo /machine:arm64 /driver /subsystem:native,10.0 /osversion:10.0 /version:10.0 /tsaware:no \
  /entry:GsDriverEntry /nodefaultlib /release /opt:ref /opt:icf /out:ahlodisp.sys "$O"/*.obj \
  "$L/displib.lib" "$L/ntoskrnl.lib" "$L/hal.lib" "$L/bufferoverflowfastfailk.lib" "$L/libcntpr.lib"
