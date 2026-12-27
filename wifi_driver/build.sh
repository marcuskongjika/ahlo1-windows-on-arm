#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Builds ahlowlan.sys with clang and lld on Linux or WSL.
# WDK and SDK: the unpacked "c" folders of the Microsoft.Windows.WDK.ARM64 and Microsoft.Windows.SDK.CPP packages
# MSVC: the include folder of Visual Studio's C++ tools
: "${WDK:?}" "${SDK:?}" "${MSVC:?}"
V=10.0.28000.0; N=5; X=2
cd "$(dirname "$0")" || exit 1
SRC=$PWD; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
# clang refuses two lines of Microsoft's WDF headers in C++, so the C++ files use a changed copy
cp -r "$WDK/Include/wdf/kmdf/1.33" "$O/wdf"
sed -i 's/typedef enum _WDF_REQUEST_TYPE {/typedef enum _WDF_REQUEST_TYPE : int {/' "$O/wdf/wdfrequest.h"
sed -i 's/^#include "[Ww]df.*"/\L&/' "$O"/wdf/*.h   # the file names are lower case, which matters on Linux
sed -i 's/RtlAssert( #exp, __FILE__,/RtlAssert( (PVOID)#exp, (PVOID)__FILE__,/' "$O/wdf/wdfassert.h"
build() {
  local f=$1 wdf="$WDK/Include/wdf/kmdf/1.33"; shift
  case $f in *.cpp) wdf=$O/wdf;; esac
  clang --driver-mode=cl --target=aarch64-pc-windows-msvc -c /nologo /O2 /Oi- /GS- /Zp8 /kernel /GR- /X -fno-builtin "$@" \
    -D_ARM64_ -D_WIN64 -DWINNT=1 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A000010 \
    -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33 -DNDEBUG -D_HAS_EXCEPTIONS=0 -DWL_OWN_STRING=1 '-DWIFI_BUILD="win2-2"' \
    -DNET_VERSION_MAJOR=2 -DNET_VERSION_MINOR=$N -DNETADAPTER_VERSION_MAJOR=2 -DNETADAPTER_VERSION_MINOR=$N \
    -DWIFI_VERSION_MAJOR=1 -DWIFI_VERSION_MINOR=$X -DWIFICX_VERSION_MAJOR=1 -DWIFICX_VERSION_MINOR=$X \
    -Wno-everything -Wuninitialized -Wreturn-type \
    -imsvc "$WDK/Include/$V/km/wlan/2.0" -imsvc "$WDK/Include/$V/km/netcx/kmdf/adapter/2.$N" \
    -imsvc "$WDK/Include/$V/km/wificx/1.$X" -imsvc "$SDK/Include/$V/shared/netcx/shared/1.0" \
    -imsvc "$WDK/Include/$V/km" -imsvc "$WDK/Include/$V/shared" -imsvc "$SDK/Include/$V/shared" \
    -imsvc "$wdf" -imsvc "$SDK/Include/$V/ucrt" -imsvc "$MSVC" -I"$SRC" "/Fo$O/${f%.*}.obj" "$f"
}
for f in ahlowlan.c drv.c whost.c wcore.c ipc.c wlfw.c adrastea_cfg.c; do
  build $f -Wint-conversion -Werror=implicit-function-declaration -Werror=incompatible-pointer-types || exit 1
done
for f in cx.cpp msg.cpp; do build $f /std:c++17 || exit 1; done
L="$WDK/Lib/$V/km/ARM64"; F="$WDK/Lib/wdf/kmdf/ARM64/1.33"
# /tsaware:no matters: with that flag set, Windows refuses the driver (code 39, C0000018)
lld-link /nologo /machine:arm64 /driver /subsystem:native,10.0 /osversion:10.0 /version:10.0 /tsaware:no \
  /entry:FxDriverEntry /nodefaultlib /release /opt:ref /opt:icf /out:ahlowlan.sys "$O"/*.obj \
  "$L/ntoskrnl.lib" "$L/hal.lib" "$L/ntstrsafe.lib" "$L/bufferoverflowfastfailk.lib" "$F/wdfldr.lib" "$F/wdfdriverentry.lib" \
  "$L/netcx/kmdf/adapter/2.$N/netadaptercxstub.lib" "$L/wificx/1.$X/wificxstub.lib" "$L/wlan/2.0/WificxTLVGenParse.lib" \
  "$L/cng.lib" "$L/libcntpr.lib"
