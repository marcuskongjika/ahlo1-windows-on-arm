# Building it yourself

The phone's own UEFI drivers and device tree aren't in the repo. They are in `ahlo1-uefi-build-files.zip` on the [releases page](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases), and the UEFI won't build without them.

| Folder | Contents |
|---|---|
| [`install/`](../install/) | The scripts of the [install guide](install.md) |
| [`uefi/`](../uefi/) | The additions to [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium), based on commit `afbb34f` |
| [`acpi/`](../acpi/) | The ACPI tables and the script that makes them from the phone's device tree |
| [`driver/`](../driver/) | The Windows [touch driver](touch.md), with the chip's program |
| [`port_driver/`](../port_driver/) | The Windows [USB-C port driver](power.md#charging), needed for charging and the [buttons](buttons.md) |
| [`wifi_driver/`](../wifi_driver/) | The Windows [Wi-Fi driver](wifi.md) |
| [`sound_driver/`](../sound_driver/) | The Windows [speaker driver](speaker.md) |
| [`gpu_driver/`](../gpu_driver/) | The Windows [graphics driver](gpu.md) for programs |
| [`display_driver/`](../display_driver/) | The [display-only driver](gpu.md#the-display-only-driver), for the test image with `DSDT_Disp.asl` |
| [`graphics/`](../graphics/) | Patches and build script for [Vulkan, OpenGL and Direct3D](gpu.md), and the test cubes |
| [`reboot_app/`](../reboot_app/) | The [Reboot to Windows](reboot-app.md) app for Android |
| [`tools/`](../tools/) | The fix for [Windows' first setup](windows.md), a PC test for the [buttons](buttons.md), and new [firmware lists](firmware.md#other-versions) |

## UEFI

This needs Linux or WSL. Set up Mu-Silicium at commit `afbb34f` with its submodules, as its own docs describe. Then unpack `ahlo1-uefi-build-files.zip` and run:

```sh
bash uefi/setup.sh PATH_TO_MU_SILICIUM PATH_TO_BUILD_FILES
cd PATH_TO_MU_SILICIUM
export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
python build_uefi.py -d cav -r DEBUG
fastboot boot Mu-cav.img
```

`setup.sh` adds the platform files, `bootmanager.patch`, the touch chip's program, and the [Wi-Fi](wifi.md) and [speaker](speaker.md) start. The result is the same source as the snd1-4 image. A third path adds the [graphics chip](gpu.md#building-it).

DEBUG builds print their log on the phone's screen. Release builds print nothing early on.

If fastboot doesn't see the phone on Windows, see step 2 of [Unlocking and rooting](unlocking.md).

## ACPI tables

`build_acpi.py` makes APIC, FACP, GTDT, PPTT and the two DSDT sources from the device tree. `DSDT_Port.asl` is the one in use. It is `DSDT_eMMC.asl` plus the touch chip, the battery and the USB-C port, added by hand. `DSDT_Touch.asl` is the step before it, with only the touch chip. `DSDT_NoStorage.asl` hides the eMMC from Windows, so start with that one.

## The Android app

See [reboot-app.md](reboot-app.md#building-it).

## Patches to the phone's own drivers

Offsets are into the extracted `.efi` files.

| Driver | Offset | Change | Why |
|---|---|---|---|
| ButtonsDxe | `0x3A08`, `0x3A0C` | Power key sends Enter | Menu selection (not confirmed on the phone) |
| PmicDxe | `0x13054`, `0x13068`, `0x1307C`, `0x13090`, `0x130A4`, `0x130B8`, `0x130CC`, `0x130E0` | Skip 8 register writes | Writing to protected PM6450 registers crashed the boot (crash 1, first seen at `0xD544`) |
| PmicDxe | `0x1518` | Return instead of running `pm_exit_cleanup` | It touched a locked register block when leaving for an OS (crash 2) |
| UsbConfigDxe | `0x1744` | Skip the shutdown call at ExitBootServices | Would shut down USB just as Windows takes over |
