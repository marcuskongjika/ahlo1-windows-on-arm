# Windows on ARM on the Bell Ahlo 1

![Windows 11 running on the Bell Ahlo 1, with Notepad and Task Manager open](docs/images/windows11.jpg)

Christmas 2026 project: get Windows 11 ARM64 running on a Bell Ahlo 1 phone, for fun. It is allowed to be slow.

We looked for an existing Windows or UEFI port for this chip (Qualcomm SM4450) and didn't find one. That was not an exhaustive search.

**This is a log of one person's experiment, not an install guide.** The [UEFI image](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases) was only ever started on one phone. Using it, or copying these steps, on another phone can brick it.

## Status (27 December 2026)

| Part | State |
|---|---|
| Our own UEFI, started from RAM | Works |
| Screen, volume keys, boot menu | Works |
| USB hub, keyboard, USB drive | Works, in the UEFI and in Windows |
| Internal storage (eMMC) in Windows | Works, in slow mode |
| Windows PE | Works |
| Windows 11 Pro on the eMMC | **Works, without a USB stick.** Reached the desktop on 26 December 2026 |
| Touch | **[Works in Windows](docs/touch.md)**, with our own driver |
| Battery level | **[Works in Windows](docs/power.md)** |
| Charging | **[Works in Windows](docs/power.md#charging)**, with our own driver. Not tested for long yet |
| Buttons in Windows | Not started |
| Wi-Fi, GPU, sound, modem | Not started |

Touch and the USB-C port use our own drivers, in [`driver/`](driver/) and [`port_driver/`](port_driver/). Everything else that works in Windows runs on Microsoft's built-in drivers.

## Unlocking and rooting (August 2026)

Everything here needs an unlocked bootloader: a locked one refuses `fastboot boot`. The phone was unlocked and rooted on 15 August 2026, on its stock Android 14.

The full log of that day is gone. This is pieced together from notes, Windows' driver log and the saved images. **Commands marked with \* weren't recorded.** They are the standard ones for that step.

**1. Allow it.** Turn on **OEM unlocking** and **USB debugging** in Android's developer options.

**2. Get fastboot to see the phone.** After `adb reboot bootloader`, `fastboot devices` stayed empty. That wasn't a lock. Windows just had no driver for it (`USB\VID_0489&PID_C009`).

- Install the WinUSB driver for that device with [Zadig](https://zadig.akeo.ie/).
- `fastboot.exe` only looks for one interface ID, and Zadig sets a different one. Add `{F72FE0D4-CBCB-407d-8814-9ED673D0DD6B}` to `DeviceInterfaceGUIDs` (multi-string) under `HKLM\SYSTEM\CurrentControlSet\Enum\USB\VID_0489&PID_C009\<serial>\Device Parameters`, then replug the phone.

**3. Unlock. This erases all data on the phone.** Confirm on the phone with the volume and power keys. No code from Bell or the maker shows up in our notes.

```sh
fastboot flashing get_unlock_ability   # *
fastboot flashing unlock               # *
```

Both commands are in this phone's bootloader. Afterwards, turn USB debugging back on.

**4. Get temporary root to back up the stock boot image.** There is no public firmware to take it from. But the phone uses Google's standard kernel, so Google's own boot image works for one start:

- Take `boot-5.10.img` from [gki-certified-boot-android12-5.10-2024-03_r1](https://dl.google.com/android/gki/gki-certified-boot-android12-5.10-2024-03_r1.zip). Its kernel is byte-for-byte the same as the phone's.
- Patch it with Magisk 30.7. We did that on the PC, with `magiskboot` from the Magisk APK in WSL.
- Start it from RAM. Nothing is flashed:

```sh
fastboot boot magisk_patched_gki.img   # * (file name)
```

- Install the Magisk app and allow **Shell** under Superuser. The first request from adb was denied automatically.
- Copy the partitions to the PC. At least `boot_a`, `vendor_boot_a`, `dtbo_a`, `recovery_a` and the `vbmeta` ones.

```sh
adb shell '/debug_ramdisk/su -c "dd if=/dev/block/by-name/boot_a of=/sdcard/boot_a.img"'   # *
adb pull /sdcard/boot_a.img                                                              # *
```

In Git Bash, put `MSYS_NO_PATHCONV=1` in front, or it rewrites the paths.

**5. Make root permanent.** Patch the phone's own `boot_a.img` with Magisk and flash that one, not Google's:

```sh
fastboot flash boot_a magisk_patched_boot_a.img   # *
```

This phone has no `init_boot`, so Magisk goes in `boot`. `vbmeta` could stay stock for this. The later custom Android did need verification turned off.

**Before you copy this:**

- Keep the unpatched `boot_a.img` safe. **Slot B is no backup:** its `boot_b` is all zeros.
- Never relock the bootloader (`fastboot flashing lock`) with changed partitions. The phone may not start again.

## How it starts

1. `fastboot boot` loads our UEFI into RAM. It isn't flashed, so a restart brings Android back.
2. The UEFI switches the USB-C port to host mode and shows a boot menu.
3. **Internal Storage** in that menu starts Windows' boot files, which we put in the [unused `modem_b` partition](docs/windows.md#moving-the-boot-files-to-the-phone).
4. As Windows takes over, our UEFI fixes the storage controller. Coloured squares on the screen show each step.
5. Windows runs from a 74 GB partition on the phone. Android keeps 32 GB.

## Read more

- [USB](docs/usb.md): getting the hub and keyboard to work
- [Memory map](docs/memory-map.md): the crash when Windows first started
- [Storage](docs/storage.md): making Windows see the eMMC, and partition table warnings
- [Windows](docs/windows.md): the install, and the setup error
- [Touch](docs/touch.md): how the chip works, and our Windows driver
- [Battery and charging](docs/power.md): reading the power chip, and one port for both the hub and a charger
- [Test history](docs/test-history.md): all the builds, including the wrong turns

## Safety rules

- **Slot B on this phone is empty.** Never run `fastboot set_active b`. It would probably brick the phone.
- Never flash the `uefi` partition. It is the phone's own firmware.
- We found no public firmware for this phone, so a bad write to internal storage may not be recoverable. Back up every partition first.
- In the boot menu, avoid **Mass Storage Mode** and **FFU Mode**. **Internal Storage** is only useful once Windows' boot files are on the phone.
- Never switch USB to host mode, or turn on the port's 5 V output, while a PC or charger is attached.
- The phone can't charge and power USB devices at the same time. In Windows, unplug the hub and wait 5 seconds before plugging in a charger, and never plug one in while Windows is frozen.
- After a test, keep the hub in until Android is fully up. The charging chip may keep its settings through a restart.
- Never publish partition backups: they hold IMEI and calibration data. Built images contain the phone's device tree and boot arguments, so check those for your serial number first.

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
| `driver/` | Our Windows touch driver, with the chip's program |
| `port_driver/` | Our Windows driver for the USB-C port, needed for charging |
| `tools/` | The fix for Windows' first setup |
| `docs/` | Everything we learned |

The built UEFI is on the [releases page](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases). Start it with `fastboot boot`, **never flash it.**

Not included: the phone's own UEFI drivers and device tree as separate files, partition backups and Windows files. The UEFI won't build without the phone's drivers and device tree.

### Building the UEFI

Copy `uefi/` over a Mu-Silicium checkout, apply `bootmanager.patch`, and add the phone's own files as `Binaries/cav`, `Resources/DTBs/cav.dtb` and the ACPI package. Then:

```sh
export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
python build_uefi.py -d cav -r DEBUG
fastboot boot <image>
```

The touch test also needs `driver/AhloTouchFw.h`, copied next to `BootManager.c`.

DEBUG builds print their log on the phone's screen. Release builds print nothing early on.

If fastboot doesn't see the phone on Windows, see step 2 of [Unlocking and rooting](#unlocking-and-rooting-august-2026).

### ACPI tables

`build_acpi.py` makes APIC, FACP, GTDT, PPTT and the two DSDT sources from the device tree. `DSDT_Port.asl` is the one in use. It is `DSDT_eMMC.asl` plus the touch chip, the battery and the USB-C port, added by hand. `DSDT_Touch.asl` is the step before it, with only the touch chip. `DSDT_NoStorage.asl` hides the eMMC from Windows, so start with that one.

## Patches to the phone's own drivers

Offsets are into the extracted `.efi` files.

| Driver | Offset | Change | Why |
|---|---|---|---|
| ButtonsDxe | `0x3A08`, `0x3A0C` | Power key sends Enter | Menu selection (not confirmed on the phone) |
| PmicDxe | `0x13054`, `0x13068`, `0x1307C`, `0x13090`, `0x130A4`, `0x130B8`, `0x130CC`, `0x130E0` | Skip 8 register writes | Writing to protected PM6450 registers crashed the boot (crash 1, first seen at `0xD544`) |
| PmicDxe | `0x1518` | Return instead of running `pm_exit_cleanup` | It touched a locked register block when leaving for an OS (crash 2) |
| UsbConfigDxe | `0x1744` | Skip the shutdown call at ExitBootServices | Would shut down USB just as Windows takes over |

## Next steps

1. Start Windows without a PC, with a "Reboot to Windows" button in Android.
2. Buttons in Windows.
3. Sleep, and using the touch chip's interrupt instead of reading it all the time.

## Credits

Built on [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) by Project Silicium.

## License

- **Our own work is under [MPL-2.0](LICENSE):** the drivers, ACPI tables, scripts and docs. You can use and change it, but if you share a changed version, those files have to stay open under the same license.
- **`uefi/` keeps Mu-Silicium's license,** BSD-2-Clause, see [`uefi/LICENSE`](uefi/LICENSE). Files marked BSD-2-Clause-Patent keep that one.
- **Not ours to license:** `driver/AhloTouchFw.h` (the touch chip's program), and the phone's own drivers and device tree inside the UEFI image. They belong to their makers.
