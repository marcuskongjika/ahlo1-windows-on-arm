#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Turns a clean Mu-Silicium checkout (commit afbb34f, with its submodules) into the Ahlo 1 UEFI source:
#   bash uefi/setup.sh PATH_TO_MU_SILICIUM PATH_TO_UNPACKED_BUILD_FILES [PATH_TO_GPU_FIRMWARE]
# The build files are ahlo1-uefi-build-files.zip from the releases page.
# DISPLAY_TEST=1 in front adds the display device for display_driver/ (see docs/gpu.md). Needs iasl
# With the GPU firmware from the phone (see docs/gpu.md), the image also starts the GPU. Don't share that image.
P=$(cd "$(dirname "$0")/.." && pwd); M=$(cd "$1" 2>/dev/null && pwd); B=$(cd "$2" 2>/dev/null && pwd)
FW=$(cd "${3:-/}" 2>/dev/null && pwd) || { echo "STOP: no such folder: $3"; exit 1; }
L=Silicon/Silicium/SiliciumPkg/Library/BootManagerLib
stop() { echo "STOP: $1"; exit 1; }
[ -f "$M/$L/BootManager.c" ] || stop "that is not a Mu-Silicium checkout"
[ -d "$B/Binaries/cav" ] || stop "no Binaries/cav in the build files"
[ ! -e "$M/Platforms/Ahlo" ] || stop "this checkout has the Ahlo files already. Start with a clean one"
cd "$M" || exit 1
cp -r "$P/uefi/Platforms" "$P/uefi/Resources" "$P/uefi/Silicon" . && cp -r "$B"/* . || stop "copying failed"
# Mu-Silicium uses Windows line endings, the patch does not
sed -i 's/\r$//' $L/BootManager.c $L/BootManagerLib.inf
tr -d '\r' < "$P/uefi/bootmanager.patch" | patch -p1 || stop "the patch does not fit. Is this commit afbb34f?"
for f in driver/AhloTouchFw.h uefi/wifi/{AhloWifi.inc,AhloWifiHw.inc,AhloWifiStart.inc,WtFiles.h} wifi_driver/{ipc.c,ipc.h,wlfw.c,hand.h} \
         uefi/sound/{AhloSound.inc,AhloSoundHw.inc,AhloSoundStart.inc,AhloSoundCard.c,AhloSoundCard.h,SndFiles.h} sound_driver/{glink.c,glink.h,snd.h}; do
  cp "$P/$f" $L/ || stop "$f is missing"
done
python3 "$P/uefi/wifi/patch.py" win1-1 . && python3 "$P/uefi/sound/patch.py" snd1-4 . || stop "adding Wi-Fi and sound failed"
if [ -n "$DISPLAY_TEST" ]; then
  A=Silicium-ACPI/Silicon/Qualcomm/Ravelin/DSDT_Port.aml
  [ -f $A ] || stop "$A is missing"
  iasl -p "${A%.aml}" "$P/acpi/DSDT_Disp.asl" > /dev/null || stop "iasl failed"
fi
if [ -n "$3" ]; then
  for f in uefi/gpu/{AhloGpuCard.c,AhloGpuCard.h,GpuBase.inc,GpuCore.inc} gpu_driver/{gpu.c,gpu.h}; do cp "$P/$f" $L/ || stop "$f is missing"; done
  python3 "$P/uefi/gpu/mkfw.py" "$FW" $L/GpuFw.h && python3 "$P/uefi/gpu/patch.py" gpu2-2 . ${GPU_TEST:+test} || stop "adding the GPU failed"
fi
echo "READY. Now build it:"
echo "  export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-"
echo "  python build_uefi.py -d cav -r DEBUG"
