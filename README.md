# Windows on ARM on the Bell Ahlo 1

![Windows 11 running on the Bell Ahlo 1, with Notepad and Task Manager open](docs/images/windows11.jpg)

Christmas 2026 project: Windows 11 ARM64 on a Bell Ahlo 1 phone (Qualcomm SM4450, 4 GB RAM), for fun. It is allowed to be slow.

It starts from Android with [one tap](docs/reboot-app.md). Restarting brings Android back.

**This is a log of one person's experiment, not an install guide.** It has only ever run on one phone, and copying it to another one can brick it. Read the [safety rules](docs/safety.md) first.

## Status (27 December 2026)

| Part | State |
|---|---|
| [Our own UEFI](docs/building.md) | Works |
| [Windows 11 Pro on the phone's storage](docs/windows.md) | Works, no USB stick needed |
| [Reboot to Windows from Android](docs/reboot-app.md) | Works, no PC needed |
| [USB hub and keyboard](docs/usb.md) | Works |
| [Touch](docs/touch.md) | Works, with our own driver |
| [Battery level](docs/power.md) | Works |
| [Charging](docs/power.md#charging) | Works, with our own driver. Not tested for long yet |
| [Internal storage](docs/storage.md) | Works, in slow mode |
| [Wi-Fi](docs/wifi.md) | Works, with our own driver and the normal Wi-Fi menu. Up to 87 Mbit/s down. Starting by itself is built, not confirmed yet |
| [Buttons](docs/buttons.md) | Work, as keyboard keys |
| Speaker | Next |
| Headphone jack, GPU, Bluetooth, sleep, modem | Not started |

## How it starts

1. The [app](docs/reboot-app.md) borrows the recovery partition for our UEFI and restarts the phone. `fastboot boot` works too.
2. The UEFI puts recovery back and [starts USB](docs/usb.md).
3. It starts Windows' boot files from the [unused `modem_b` partition](docs/windows.md#moving-the-boot-files-to-the-phone).
4. As Windows takes over, it [fixes the storage controller](docs/storage.md#the-fix).
5. Windows runs from a 74 GB partition. Android keeps 32 GB.

## Docs

| | |
|---|---|
| [Safety rules](docs/safety.md) | **Read this first.** What can brick the phone |
| [The phone](docs/hardware.md) | Chips and useful addresses |
| [Unlocking and rooting](docs/unlocking.md) | How the bootloader was unlocked |
| [Building](docs/building.md) | What's in this repo and how to build it |
| [Reboot to Windows](docs/reboot-app.md) | The Android app |
| [Windows](docs/windows.md) | The install and its setup errors |
| [USB](docs/usb.md) | Getting the hub and keyboard to work |
| [Storage](docs/storage.md) | Making Windows see the eMMC |
| [Touch](docs/touch.md) | How the chip works, and our driver |
| [Battery and charging](docs/power.md) | One port for both a hub and a charger |
| [Wi-Fi](docs/wifi.md) | Starting the radio from our UEFI, and our driver |
| [Buttons](docs/buttons.md) | Power and volume as keyboard keys |
| [Memory map](docs/memory-map.md) | The first crash, and getting 1 GB back |
| [Test history](docs/test-history.md) | Every build, including the wrong turns |

Built images are on the [releases page](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases). The newest one there is test37, which doesn't start the [Wi-Fi](docs/wifi.md) yet.

## Next

The speaker. It needs the phone's audio processor first, then the amplifier. The headphone jack comes after that.

## Credits and license

Built on [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) by Project Silicium.

- **Our own work is under [MPL-2.0](LICENSE).** If you share a changed version, those files have to stay open under the same license.
- **Some Wi-Fi files are ISC or MIT,** see [`wifi_driver/LICENSES.md`](wifi_driver/LICENSES.md). They follow Linux' ath10k and the x-Glass project's AppleCentauriWifi driver.
- **`uefi/` keeps Mu-Silicium's license,** BSD-2-Clause, see [`uefi/LICENSE`](uefi/LICENSE). Files marked BSD-2-Clause-Patent keep that one, and `uefi/wifi/` is MPL-2.0.
- **Not ours to license:** `driver/AhloTouchFw.h`, and the phone's own drivers and device tree inside the UEFI images. They belong to their makers.
