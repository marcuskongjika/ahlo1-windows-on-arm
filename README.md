# Windows on ARM on the Bell Ahlo 1

Christmas 2026 project: get Windows 11 ARM64 running on a Bell Ahlo 1 phone, for fun. It is allowed to be slow.

We looked for an existing Windows or UEFI port for this chip (Qualcomm SM4450) and didn't find one. That was not an exhaustive search.

**This is a log of one person's experiment, not an install guide.** There are no ready-made images here. Copying these steps onto another phone can brick it.

## Status (2026-12-26)

| Part | State |
|---|---|
| Our own UEFI, started from RAM | Works |
| Screen, volume keys, boot menu | Works |
| USB hub, keyboard, USB drive | Works, in the UEFI and in Windows |
| Internal storage (eMMC) in Windows | Works, in slow mode |
| Windows PE | Works |
| Windows 11 Pro on the eMMC | **Starts.** First setup failed at one step, reinstall with a fix in progress |
| Touch | [Researched](docs/touch.md), nothing built yet |
| Charging, buttons in Windows | Not started |
| Wi-Fi, GPU, sound, modem | Not started |

So far everything in Windows runs on Microsoft's built-in drivers.

## How it starts

1. `fastboot boot` loads our UEFI into RAM. Nothing is flashed to a boot partition, so a restart brings Android back.
2. The UEFI switches the USB-C port to host mode and shows a boot menu.
3. It starts Windows' boot files from a USB stick.
4. As Windows takes over, our UEFI fixes the storage controller. Coloured squares on the screen show each step.
5. Windows runs from a 74 GB partition on the phone. Android keeps 32 GB.

## Read more

- [USB](docs/usb.md): getting the hub and keyboard to work
- [Memory map](docs/memory-map.md): the crash when Windows first started
- [Storage](docs/storage.md): making Windows see the eMMC, and partition table warnings
- [Windows](docs/windows.md): the install, and the setup error
- [Touch](docs/touch.md): research and plan
- [Test history](docs/test-history.md): all 23 builds, including the wrong turns

## Safety rules

- **Slot B on this phone is empty.** Never run `fastboot set_active b`. It would probably brick the phone.
- Never flash the `uefi` partition. It is the phone's own firmware.
- We found no public firmware for this phone, so a bad write to internal storage may not be recoverable. Back up every partition first.
- In the boot menu, avoid **Internal Storage**, **Mass Storage Mode** and **FFU Mode**.
- Never switch USB to host mode, or turn on the port's 5 V output, while a PC or charger is attached.
- The phone can't charge and power USB devices at the same time.
- After a test, keep the hub in until Android is fully up. The charging chip may keep its settings through a restart.
- Never publish partition backups (they hold IMEI and calibration data), device tree dumps or built images. The images contain the phone's boot arguments.

## The phone

| | |
|---|---|
| Model | Bell Ahlo 1, FBONT2401A, codename Cavendish (`cav`) |
| Maker | FIH (Foxconn), based on Qualcomm's "Ravelin QRD" reference design |
| Chip | Qualcomm SM4450, "Ravelin" (Parrot is a sibling chip) |
| Memory | 4 GB |
| Storage | **eMMC**, not UFS |
| Screen | 1080 x 2408 |
| Slots | A/B, running from `_a`, bootloader unlocked |
| Android | Daybreak 2.0 (Android 16), kernel 5.10.205 |
| Main power chip | PM6450 (SPMI slave 1) |
| Charging / USB-C chip | PMI632 (SPMI slave 2) |

## Useful addresses

| What | Address | Interrupt (GSI) |
|---|---|---|
| USB controller (DWC3/xHCI) | `0x0A600000` | `0xA5` |
| USB PHY | `0x088E3000` | |
| EUD (debug USB) enable | `0x088E2000` | |
| eMMC controller | `0x007C4000` | `0xA7` |
| Interrupt controller (GICv3) | `0x17200000` | |
| Timer block | `0x17420000` | |
| Power bus (SPMI arbiter v7), core / config | `0x0C400000` / `0x0C42D000` | |
| Power request block (RPMh), DRV 2 | `0x17A00000` | |

IDs that Windows' built-in drivers match: USB `ACPI\PNP0D15`, eMMC `ACPI\QCOM24BF`.

## What's in this repo

| Folder | Contents |
|---|---|
| `uefi/` | Our additions to [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium), based on commit `afbb34f` |
| `acpi/` | The ACPI tables and the script that makes them from the phone's device tree |
| `tools/` | The fix for Windows' first setup |
| `docs/` | Everything we learned |

Not included: the phone's own UEFI drivers, its device tree, touch firmware, Windows files and built images. The UEFI won't build without the phone's drivers and device tree.

### Building the UEFI

Copy `uefi/` over a Mu-Silicium checkout, apply `bootmanager.patch`, and add the phone's own files as `Binaries/cav`, `Resources/DTBs/cav.dtb` and the ACPI package. Then:

```sh
export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
python build_uefi.py -d cav -r DEBUG
fastboot boot <image>
```

DEBUG builds print their log on the phone's screen. Release builds print nothing early on.

On Windows, fastboot only saw the phone with the WinUSB driver plus `DeviceInterfaceGUIDs` = `{F72FE0D4-CBCB-407d-8814-9ED673D0DD6B}` in the device's registry parameters.

### ACPI tables

`build_acpi.py` makes APIC, FACP, GTDT, PPTT and the two DSDT sources from the device tree. `DSDT_eMMC.asl` is the one in use. `DSDT_NoStorage.asl` hides the eMMC from Windows, so start with that one.

## Patches to the phone's own drivers

Offsets are into the extracted `.efi` files.

| Driver | Offset | Change | Why |
|---|---|---|---|
| ButtonsDxe | `0x3A08`, `0x3A0C` | Power key sends Enter | Menu selection (not confirmed on the phone) |
| PmicDxe | `0x13054`, `0x13068`, `0x1307C`, `0x13090`, `0x130A4`, `0x130B8`, `0x130CC`, `0x130E0` | Skip 8 register writes | Writing to protected PM6450 registers crashed the boot (crash 1, first seen at `0xD544`) |
| PmicDxe | `0x1518` | Return instead of running `pm_exit_cleanup` | It touched a locked register block when leaving for an OS (crash 2) |
| UsbConfigDxe | `0x1744` | Skip the shutdown call at ExitBootServices | Would shut down USB just as Windows takes over |

## Next steps

1. Finish Windows' first setup.
2. Touch, starting with a test in the UEFI.
3. Charging and buttons in Windows.
4. Start without the USB stick, and later without a PC.

## Credits

Built on [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) by Project Silicium. The files in `uefi/` keep its BSD-2-Clause-Patent license.
