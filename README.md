# Windows on ARM on the Ahlo 1

Christmas 2026 project: get Windows 11 ARM64 running on a Bell Ahlo 1 phone, for fun. It is allowed to be slow.

We looked for an existing Windows or UEFI port for this chip (SM4450) and didn't find one. That was not an exhaustive search.

## Status (2026-12-25)

| Stage | State |
|---|---|
| Boot our own UEFI from RAM | Works |
| Display, volume keys, boot menu | Works |
| USB hub, keyboard | Works, starts automatically (test14) |
| USB drive in UEFI | Works: Windows' boot program was loaded from it |
| ACPI tables | Included. Windows Setup has booted with them |
| USB surviving the handover to Windows | Patched, unproven |
| Windows boot program (`bootaa64.efi`) | Works, and hands over to Windows (test16) |
| Windows Setup / Windows PE | **Booted once (test16)**. Later tries ended in Qualcomm crashdump mode |
| Internal storage (eMMC) in Windows | Deliberately hidden for now |
| Touch, Wi-Fi, GPU, sound, modem | Not started |

Current image: `Mu-cav-test17-acpi-debug.img` (not booted yet)
SHA-256: `6c890c0f2a7da29a6162382ef4fae0f479a640490dbd6b6361500ece319c7eff`

Last image known to reach the boot menu, and Windows Setup once: `Mu-cav-test16-acpi-debug.img`

## Safety rules

- **Nothing gets flashed.** Every test uses `fastboot boot`, which runs from RAM. A restart brings Android back.
- No public firmware exists for this phone, so a bad write to internal storage may not be recoverable.
- Use the `DSDT_NoStorage` tables first, so Windows can't see the eMMC.
- In the boot menu, avoid **Internal Storage**, **Mass Storage Mode** and **FFU Mode**.
- Never switch USB to host mode, or turn on the port's 5 V output, while a PC or charger is attached.
- The phone can't charge and power USB devices at the same time. No charger in the hub; test on battery.
- After a test, keep the hub in until Android is fully up. The charging chip may keep its settings through a restart.
- Don't publish the partition backup (it holds IMEI and calibration data), `live.dtb`, or the built images (they contain this phone's boot arguments).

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
| Android | Daybreak 2.0 (Android 16), kernel 5.10.205, rooted with Magisk |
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

## How the UEFI is built

Based on [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium), commit `afbb34f`, in Arch Linux under WSL at `/root/woa/Mu-Silicium`. Our additions are **not committed there**:

- `Silicon/Qualcomm/RavelinPkg`: chip support, modelled on `NetraniPkg`
- `Platforms/Ahlo/cavPkg`: phone support
- `Binaries/cav`: the phone's own drivers, extracted from its `uefi` partition
- `Silicium-ACPI/Platforms/Ahlo/cav`: ACPI tables
- `Resources/Configs/cav.toml`, `Resources/DTBs/cav.dtb`
- `BootManager.c` and `BootManagerLib.inf` in `BootManagerLib`: USB host start (`.orig` copies kept beside them)

```sh
cd /root/woa/Mu-Silicium
. ../venv/bin/activate
export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
python build_uefi.py -d cav -r DEBUG
```

DEBUG builds print their log on the phone's screen. Release builds print nothing early on, so use DEBUG when something crashes.

To boot it, with the phone in fastboot:

```sh
fastboot boot Mu-cav-test17-acpi-debug.img
```

On Windows, fastboot only sees the phone with the WinUSB driver plus `DeviceInterfaceGUIDs` = `{F72FE0D4-CBCB-407d-8814-9ED673D0DD6B}` in the device's registry parameters.

## Patches to the phone's own drivers

Offsets are into the extracted `.efi` files.

| Driver | Offset | Change | Why |
|---|---|---|---|
| ButtonsDxe | `0x3A08`, `0x3A0C` | Power key sends Enter | Menu selection (not confirmed on the phone) |
| PmicDxe | `0x13054`, `0x13068`, `0x1307C`, `0x13090`, `0x130A4`, `0x130B8`, `0x130CC`, `0x130E0` | Skip 8 register writes | Writing to protected PM6450 registers crashed the boot (crash 1, first seen at `0xD544`) |
| PmicDxe | `0x1518` | Return instead of running `pm_exit_cleanup` | It touched a locked register block when leaving for an OS (crash 2) |
| UsbConfigDxe | `0x1744` | Skip the shutdown call at ExitBootServices | Would shut down USB just as Windows takes over |

## How we got USB working

**Symptom:** the hub had power, the USB controller was running, but both ports always looked empty (`PORTSC = 0x2A0`).

**Cause:** the PMI632 USB-C port was left in what looks like receive-power-only mode, with its 5 V output off. The phone never recognized the hub. We found nothing in this UEFI that turns that output on: the driver's `SetVbusEn` returns "Success" without changing it, and the charger code in PmicDxe is written for a different chip (slave 8).

**Fix** (PMI632, SPMI slave 2):

| Register | Our UEFI before | Android with the hub | Meaning |
|---|---|---|---|
| `0x1544` | `02` | `10` | Port role: receive only / can be either |
| `0x1140` | `00` | `01` | 5 V output |
| `0x150B` | `00` | `C9` | Status: bit 0 = attached, bit 7 = we supply power |

Bit meanings come from Qualcomm's similar "smb5" chargers, and match what we saw.

Order that works:

1. Wait until no outside power is on the port (`0x1310` bit 4 clear).
2. Signal `UsbControllerInit` (`1c0cffce-fc8d-4e44-8c78-9c9e5b530d36`). The driver always starts as a USB *device*.
3. Signal the toggle event (`18174cf5-6fba-4098-bb6e-36f0d06a044c`). This stops it and stores "host" for next time.
4. Remove the leftover device-mode handle, or the host controller gets started twice.
5. Write `0x1544 = 0x10` and wait for `0x150B & 0x81 == 0x81`. The hub attached in about 0.2 s.
6. Write `0x1140 = 1` to turn on 5 V.
7. Signal `UsbControllerInit` again. It now starts as host.

A 200 ms timer turns the 5 V off and restores `0x1544 = 02` if the hub is unplugged. **This has not been tested**, and it stops running once an operating system takes over.

### Calls into the phone's drivers

Worked out by disassembly, slots counted in 8-byte steps with slot 0 = revision:

- **SPMI** `fa5f306b-f47d-4ac4-a47d-882f8204ec30`: slot 1 = read `(this, bus, slave, priority, address, data*, length, done*)`, slot 2 = write (same, without `done`).
- **RPMh** `e1d0b573-f29f-495d-9352-ca0dd42a0a74`: slot 6 = create handle, slot 15 = send a command set. **Set 0 is sent immediately; sets 1 and 2 are only stored.**
- **Command DB** `1c34f691-d33d-4e14-b8f8-32c6c029e95b`: slot 2 = look up an address by name, such as `ldob25`.
- PM6450 LDO *n* sits at `0xC100 + (n - 1) * 0x100`.

### Ideas that turned out wrong

Kept so nobody repeats them:

- **The hub loses power after the switch to host mode.** The hub lights never went off.
- **The debug USB block (EUD) is in the way.** It reads 0, disabled.
- **The USB PHY's 3.05 V supply is off.** It was already on. Our request changed it from 3072 to 3048 mV and nothing else.
- **The FSA4480 audio/USB switch is in the wrong position.** It is in the device tree but never answers, so it is probably not fitted.
- **Patching the driver to start directly as host** (UsbConfigDxe `0x17A4`). No controller appears, because the toggle sets a flag this skips. Reverted.

### Still unexplained

- The hub lights stayed on even while the charging chip said its 5 V output was off.
- We check that our processor owns a power chip register before writing to it. In the test13 photo, the registers that crashed us earlier also appeared to list us as an owner. **So passing that check does not prove a write is safe.**

## ACPI tables

`build_acpi.py` generates them from the phone's device tree: APIC, FACP, GTDT, PPTT and DSDT. They compile, the checksums are right, and the UEFI boots with them. The timer table generator reproduces a known-good table from another phone byte for byte.

- `DSDT_NoStorage`: 8 CPU cores and USB only. **Use this one.**
- `DSDT_eMMC`: adds internal storage. Only for later, and only with the backup safe.
- `APIC_UniCore`: only one core enabled, for debugging early Windows hangs.

## Crash 3: the memory map

On the first Windows attempt (2026-12-25), choosing the `UEFI: SanDisk` entry started Microsoft's boot program. It asked our UEFI for 512 KB, was given `0x80000000`-`0x8007FFFF`, and the first access failed with "Synchronous external abort".

That memory belongs to the hypervisor. The phone's own `uefiplat.cfg` says so (`UnusableDDRMemoryStartAddr = 0x80000000`, size `0x600000`), but not in its memory map section, so our copy missed it. Anything missing from our map is treated as free RAM.

Now reserved in `MemoryMapLib.c`:

| Start | Size | What |
|---|---|---|
| `0x80000000` | `0x600000` | Hypervisor |
| `0x80640000` | `0x1C0000` | Boot firmware RAM dump |
| `0x808E4000` | `0x1C000` | UEFI log, chip info |
| `0xA6000000` | `0xF00000` | Debug dump, boot firmware (was marked free) |
| `0xE9480000` | `0xB80000` | Start of the trusted apps area |

All 34 fixed `reserved-memory` regions in the device tree are now covered. About 2.1 GB is left for Windows.

**How it was traced:** the return addresses in the on-screen stack dump matched `AllocatePages` in the UEFI core, and the allocated range was in the dump.

## Open problem: random crashdumps while Windows starts

test16 reached Windows Setup once. Later tries with the same image and stick showed the yellow and green squares, the spinner, a black screen, then Qualcomm crashdump mode.

- **Not a corrupt stick:** 962 boot files checked, 961 match the ISO. The other one is the boot settings file, changed on purpose (`sos on`, `nocrashautoreboot on`).
- **Keyboard:** plugged in during the first crash. Not known for the later ones. It has never been confirmed working inside Setup.
- **No crash reason recorded:** Android's boot reason only says `bootloader`.
- **Lead, not proven:** Android's RAM list ends at `0x87C700000`. Our UEFI takes its RAM sizes from the phone's firmware instead, and the two were never compared. Extra RAM there could be protected memory.

test17 compares the two on screen before the menu ("RAM CHECK") and reserves any free memory outside Android's list.

Progress squares (test16 and later): white = boot option started, yellow = Windows asked to take over, green = takeover done, red = refused.

## Test history

| Test | Result |
|---|---|
| 1 | First boot of our UEFI. Crash 1: protected power chip write |
| 2 | First ACPI build, made before the crash fixes. Not used |
| 3 | Crash 1 fixed. Crash 2 at the boot manager |
| 4 | **Boot menu works.** Keyboard gets power but no input |
| 5 | USB host driver loads, 0 devices, started twice by mistake |
| 6, 7 | Double start fixed, ports still empty |
| 8 | Built on a wrong theory, never run |
| 9 | Direct host start: no controller |
| 10 | PHY looks healthy, ports still empty |
| 11 | 3.05 V supply was already on |
| 12 | Compared with Android: found the port role and 5 V differences |
| 13 | **USB works:** 6 devices, keyboard Enter works |
| 14 | **Automatic USB start, ACPI on,** arrow keys work. Windows' boot program starts, then crash 3 |
| 15 | Memory map fixed, crash 3 gone. Plain blue screen, then black |
| 16 | Progress squares added. **Windows 11 Setup booted once**, later tries ended in crashdump mode |
| 17 | On-screen RAM check. Not booted yet |

What finally cracked it was recording the chip's registers in Android while the hub worked, then printing only the differences from our UEFI.

## Next steps

1. Boot test17 with only the SanDisk in the hub, and photograph the RAM CHECK lines.
2. If there are 0 bad areas, look at the CPU cores (`APIC_UniCore`) and USB next.
3. Only after Setup works: consider internal storage and a full install.

The stick has an 8 GB FAT32 partition with the boot files and an NTFS partition with `sources\install.wim`. Every file was checked against the ISO.

## Files kept outside this repo

In `Downloads\Ahlo1_WoA` on the PC:

- `Mu-cav-test*.img`: test images (private)
- `BootManager_v9_usbhost_works.c`: first working USB code (test13)
- `acpi\`: ACPI tables and generator
- `uefi_extracted\`: the phone's own UEFI drivers
- `hwinfo\`: device tree and Android register logs (private)
- `backup_2026-12-25\`: 104 verified partitions, without user data (**private, contains IMEI data**)
