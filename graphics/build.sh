#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Builds Vulkan (Turnip), OpenGL (Zink), Direct3D (DXVK) and the test cubes, for ARM64 and x64. Linux or WSL:
#   LLVM_MINGW=PATH bash graphics/build.sh WORK_FOLDER
# Needs llvm-mingw (20261215 was used), glslang, meson, ninja, flex, bison and Python with mako and packaging.
# The result is in graphics/out: "gpu" goes next to the driver, "gfx" is on its own.
: "${LLVM_MINGW:?}" "${1:?}"
MESA=${MESA:-https://gitlab.freedesktop.org/mesa/mesa.git}; DXVK=${DXVK:-https://github.com/doitsujin/dxvk.git}
P=$(cd "$(dirname "$0")" && pwd); mkdir -p "$1" && cd "$1" || exit 1; W=$PWD; O=$P/out; export PATH=$LLVM_MINGW/bin:$PATH
stop() { echo "STOP: $1"; exit 1; }
get() { # folder, address, commit, patch
  [ -d "$1" ] && return
  git init -q "$1" && git -C "$1" fetch -q --depth 1 "$2" "$3" && git -C "$1" -c advice.detachedHead=false checkout -q FETCH_HEAD && git -C "$1" apply "$P/$4" || { rm -rf "$1"; stop "getting $1 failed"; }
}
get mesa "$MESA" dd5574cdd7788214e386b100aff669afe0bd6594 mesa-ahlo1.patch
get dxvk "$DXVK" c3dd74be6baec53786d4e064a572185b70347a17 dxvk-2.7.1.patch
[ -d dxvk/include/vulkan/include ] || git -C dxvk submodule update -q --init --depth 1 || stop "getting DXVK's submodules failed"
rm -rf "$O"; mkdir -p "$O/gpu" "$O/gfx"
for n in cube.vert cube.frag; do glslang -V --vn ${n#cube.}_spv -o "$W/${n#cube.}.h" "$P/demo/$n" > /dev/null || stop "$n"; done
for a in arm64 x64; do
  c=aarch64; [ $a = x64 ] && c=x86_64; T=$c-w64-mingw32
  cat > $a.ini <<X
[binaries]
c='$T-clang'
cpp='$T-clang++'
ar='$T-ar'
strip='$T-strip'
windres='$T-windres'
dlltool='$T-dlltool'
pkg-config='/bin/false'
[host_machine]
system='windows'
cpu_family='$c'
cpu='$c'
endian='little'
X
  [ -f mesa-$a/build.ninja ] || meson setup mesa-$a mesa --cross-file $a.ini --buildtype=release -Db_ndebug=true --wrap-mode=default --default-library=static \
    -Dvulkan-drivers=freedreno -Dfreedreno-kmds= -Dgallium-drivers=zink -Dplatforms=windows -Dopengl=true -Dllvm=disabled -Dzstd=disabled \
    -Dspirv-tools=disabled -Dxmlconfig=disabled -Dvideo-codecs= -Dtools= > mesa-$a.log 2>&1 || stop "Mesa for $a, see mesa-$a.log"
  ninja -C mesa-$a src/freedreno/vulkan/vulkan_freedreno.dll src/gallium/targets/wgl/libgallium_wgl.dll src/gallium/targets/libgl-gdi/opengl32.dll >> mesa-$a.log 2>&1 || stop "Mesa for $a, see mesa-$a.log"
  [ -f dxvk-$a/build.ninja ] || meson setup dxvk-$a dxvk --cross-file $a.ini --buildtype=release --strip > dxvk-$a.log 2>&1 || stop "DXVK for $a, see dxvk-$a.log"
  ninja -C dxvk-$a >> dxvk-$a.log 2>&1 || stop "DXVK for $a, see dxvk-$a.log"
  D=$O/gfx/$a; G=$O/gpu; [ $a = x64 ] && G=$G/x64; mkdir -p "$D" "$G"
  cp mesa-$a/src/freedreno/vulkan/vulkan_freedreno.dll "$G/"; cp mesa-$a/src/freedreno/vulkan/vulkan_freedreno.dll mesa-$a/src/gallium/targets/wgl/libgallium_wgl.dll mesa-$a/src/gallium/targets/libgl-gdi/opengl32.dll "$D/"
  for d in d3d8 d3d9 d3d10/d3d10core d3d11 dxgi; do f=${d#*/}; cp dxvk-$a/src/${d%/*}/$f.dll "$D/"; done
  C="$T-clang -O2 -static -Wall -Wno-missing-braces -Wno-unused-function -Wno-unused-variable -I$W -I$W/dxvk/include/vulkan/include"
  $C -DVK_NO_PROTOTYPES "$P/demo/gpudemo.c" -o "$G/gpudemo.exe" -lgdi32 -luser32 && $C "$P/demo/gldemo.c" -o "$D/gldemo.exe" -lopengl32 -lgdi32 -luser32 \
    && $C "$P/demo/dxdemo.c" -o "$D/dxdemo.exe" -ld3d11 -ldxgi -ld3dcompiler_47 -ldxguid -lgdi32 -luser32 \
    && $C -shared -DVK_USE_PLATFORM_WIN32_KHR -DVK_NO_PROTOTYPES "$P/shim.c" -o "$D/vulkan-1.dll" -luser32 || stop "the cubes for $a"
done
cp "$P/gfx.cmd" "$O/gfx/"; echo READY; ls -l "$O"/gpu "$O"/gpu/x64 "$O"/gfx/*
