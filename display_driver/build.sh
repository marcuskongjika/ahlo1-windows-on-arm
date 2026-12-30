#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Builds ahlodisp.sys (kernel) and ahloumd.dll (user mode) with clang and lld on Linux or WSL.
# WDK and SDK: the unpacked "c" folders of the Microsoft.Windows.WDK.ARM64 and Microsoft.Windows.SDK.CPP packages
# SDKARM: the unpacked "c" folder of Microsoft.Windows.SDK.CPP.arm64
# MSVC: the include folder of Visual Studio's C++ tools
: "${WDK:?}" "${SDK:?}" "${SDKARM:?}" "${MSVC:?}"
V=10.0.28000.0
cd "$(dirname "$0")" || exit 1
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
for f in ahlo present full gpulink akatsuki/epi_wddm bdd bdd_ddi bdd_dmm bdd_util bltfuncs memory; do
  clang --driver-mode=cl --target=aarch64-pc-windows-msvc -c /nologo /W3 /O2 /Oi- -fno-builtin /GS- /Zp8 /kernel /GR- /X /std:c++17 /Isrc /I../gpu_driver \
    -D_ARM64_ -D_WIN64 -DWINNT=1 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A00000C -DNDEBUG '-DDISP_BUILD="disp2-2"' \
    -Wno-everything -Wframe-larger-than=2500 -Wuninitialized -Wreturn-type -Wformat -Wformat-extra-args -Wformat-insufficient-args \
    -imsvc "$WDK/Include/$V/km" -imsvc "$WDK/Include/$V/km/crt" -imsvc "$WDK/Include/$V/shared" -imsvc "$SDK/Include/$V/shared" \
    -imsvc "$SDK/Include/$V/um" -imsvc "$WDK/Include/$V/um" -imsvc "$SDK/Include/$V/ucrt" -imsvc "$MSVC" "/Fo$O/${f##*/}.obj" src/$f.cxx || exit 1
done
L="$WDK/Lib/$V/km/ARM64"
lld-link /nologo /machine:arm64 /driver /subsystem:native,10.0 /osversion:10.0 /version:10.0 /tsaware:no \
  /entry:GsDriverEntry /nodefaultlib /release /opt:ref /opt:icf /out:ahlodisp.sys "$O"/*.obj \
  "$L/displib.lib" "$L/ntoskrnl.lib" "$L/hal.lib" "$L/bufferoverflowfastfailk.lib" "$L/libcntpr.lib" || exit 1

mkdir "$O/umd"
for f in src/akatsuki/umd/epiumd.cpp umd/start.c; do
  clang --driver-mode=cl --target=aarch64-pc-windows-msvc -c /nologo /W3 /O2 /GS- /GR- /EHs-c- /MD /X $([ "${f##*.}" = cpp ] && echo /std:c++17) \
    -D_ARM64_ -D_WIN64 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A00000C -DNDEBUG -D_USE_DECLSPECS_FOR_SAL=1 \
    '-DEPI_UMD_DIR=L"C:\\ProgramData\\AhloDisp\\"' -Wno-everything -Wuninitialized -Wreturn-type -Wformat -Wformat-insufficient-args \
    -imsvc "$SDK/Include/$V/um" -imsvc "$SDK/Include/$V/shared" -imsvc "$WDK/Include/$V/um" -imsvc "$WDK/Include/$V/shared" \
    -imsvc "$WDK/Include/$V/km" -imsvc "$SDK/Include/$V/ucrt" -imsvc "$MSVC" "/Fo$O/umd/$(basename "${f%.*}").obj" "$f" || exit 1
done
llvm-rc /I "$SDK/Include/$V/um" /I "$SDK/Include/$V/shared" /FO "$O/umd/version.res" umd/version.rc >/dev/null || exit 1
llvm-dlltool -m arm64 -d umd/ntdll_mem.def -l "$O/umd/mem.lib" || exit 1
# Subsystem 6.0: Windows on ARM does not load a DLL marked 10.0 without a load config table (error 193)
lld-link /nologo /machine:arm64 /dll /subsystem:windows,6.0 /entry:AhloEntry /nodefaultlib /release /opt:ref /opt:icf \
  /def:umd/ahloumd.def "/implib:$O/umd/ahloumd.lib" /out:ahloumd.dll "$O"/umd/*.obj "$O/umd/version.res" \
  "$SDKARM/um/arm64/OneCoreUAP.Lib" "$SDKARM/ucrt/arm64/ucrt.lib" "$O/umd/mem.lib"
