#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Builds epiumd_vk.dll: Direct3D 11 for the Windows desktop on top of Vulkan. Linux or WSL:
#   LLVM_MINGW=PATH WDK=PATH SDK=PATH bash display_driver/build_d3d11.sh WORK_FOLDER
# WORK_FOLDER can be the one of graphics/build.sh, the Vulkan headers come from its DXVK. WDK and SDK: see build.sh
: "${LLVM_MINGW:?}" "${WDK:?}" "${SDK:?}" "${1:?}"
V=10.0.28000.0; T=aarch64-w64-mingw32; SPV=${DXBC_SPIRV:-https://github.com/doitsujin/dxbc-spirv.git}; COMMIT=e5fc1fc1d1a5eff130c76d37dbe0c62b45e17659
P=$(cd "$(dirname "$0")" && pwd); mkdir -p "$1" && cd "$1" || exit 1; W=$PWD; export PATH=$LLVM_MINGW/bin:$PATH
stop() { echo "STOP: $1"; exit 1; }
H=$W/dxvk/include/vulkan/include; [ -f "$H/vulkan/vulkan.h" ] || stop "no Vulkan headers, run graphics/build.sh with this work folder first"
if [ ! -d dxbc-spirv ]; then
  git init -q dxbc-spirv && git -C dxbc-spirv remote add origin "$SPV" && git -C dxbc-spirv fetch -q --depth 1 origin $COMMIT && git -C dxbc-spirv -c advice.detachedHead=false checkout -q FETCH_HEAD \
    && git -C dxbc-spirv submodule update -q --init --depth 1 submodules/spirv_headers || { rm -rf dxbc-spirv; stop "getting dxbc-spirv failed"; }
fi
cat > dxbc.ini <<X
[binaries]
c='$T-clang'
cpp='$T-clang++'
ar='$T-ar'
strip='$T-strip'
[host_machine]
system='windows'
cpu_family='aarch64'
cpu='aarch64'
endian='little'
X
[ -f dxbc/build.ninja ] || meson setup dxbc dxbc-spirv --cross-file dxbc.ini --buildtype=release -Db_ndebug=true --default-library=static \
  -Denable_tests=false -Denable_tools=false -Denable_sm3=true -Denable_sm5=true -Denable_spirv=true > dxbc.log 2>&1 || stop "dxbc-spirv, see dxbc.log"
ninja -C dxbc libdxbc_spv.a >> dxbc.log 2>&1 || stop "dxbc-spirv, see dxbc.log"
# The driver interface headers, MinGW does not have them. Only the ones that are asked for, the rest would hide MinGW's own
rm -rf ddi; mkdir ddi; C="$T-clang++ -std=c++17 -O2 -fno-exceptions -fms-extensions -DDXBC_SPV_ENABLE_SM3 -DDXBC_SPV_ENABLE_SM5 -DDXBC_SPV_ENABLE_SPIRV -DNDEBUG
  -D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A00000C -Wno-everything -Wreturn-type -Wuninitialized -Wframe-larger-than=8000 -Iddi -isystem dxbc-spirv -isystem dxbc-spirv/submodules/spirv_headers/include -I$H"
S=$P/src/akatsuki/umd_vk
copy() { local d; for d in "$WDK/Include/$V/um" "$SDK/Include/$V/shared" "$SDK/Include/$V/um" "$WDK/Include/$V/shared"; do [ -f "$d/$1" ] && cp "$d/$1" ddi/ && return; done; return 1; }
for f in d3d10umddi.h dxmini.h d3dkmddi.h d3dkmdt.h d3dukmdt.h d3dkmthk.h dxgiddi.h d3dhal.h d3dcaps.h d3dumddi.h d3d9types.h dxva.h dxgitype.h dxgicommon.h d3d10effect.h; do copy $f; done
for i in 1 2 3 4 5 6 7 8 9 10; do
  m=$($C -M "$S/epiumd_vk_dev.cpp" 2>&1 > /dev/null | sed -n "s/.*fatal error: '\([^']*\)' file not found.*/\1/p" | head -n 1); [ -n "$m" ] || break; copy "$m" || stop "header $m not found"
done
for f in dxbc dev entry; do $C -c "$S/epiumd_vk_$f.cpp" -o umd_$f.o || stop "$f"; done
$T-clang++ -shared -static -s -o "$P/epiumd_vk.dll" "$S/epiumd_vk.def" umd_dxbc.o umd_dev.o umd_entry.o dxbc/libdxbc_spv.a -ladvapi32 -lgdi32 -luser32 || stop "linking"
$T-clang -O2 -static -Wno-everything -Wl,--stack,524288 "$P/test/d3d11_test.c" -o "$P/test/d3d11_test.exe" -ld3d11 -ldxgi -ld3dcompiler_47 -ldxguid -luser32 \
  && $T-clang -O2 -static -mwindows "$P/test/desktop_speed.c" -o "$P/test/desktop_speed.exe" -ldwmapi -lgdi32 -luser32 || stop "the tests"
echo READY; ls -l "$P/epiumd_vk.dll" "$P"/test/*.exe
