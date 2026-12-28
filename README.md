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
| [USB hub and keyboard](docs/usb.md) | Works, also after unplugging and plugging back in |
| [Touch](docs/touch.md) | Works, with our own driver |
| [Battery level](docs/power.md) | Works |
| [Charging](docs/power.md#charging) | Works, with our own driver. Not tested for long yet |
| [Internal storage](docs/storage.md) | Works, in slow mode |
| [Wi-Fi](docs/wifi.md) | Works, with our own driver and the normal Wi-Fi menu. Up to 87 Mbit/s down, and it starts by itself |
| [Speaker](docs/speaker.md) | Works, with our own driver, and it starts by itself |
| [Buttons](docs/buttons.md) | Work: power is the Windows key, volume changes the volume |
| Everything else | See [Up next](#up-next) |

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
| [Speaker](docs/speaker.md) | Starting the audio processor, the amplifier, and our driver |
| [Buttons](docs/buttons.md) | What the power and volume buttons do |
| [Memory map](docs/memory-map.md) | The first crash, and getting 1 GB back |
| [Test history](docs/test-history.md) | Every build, including the wrong turns |

Built images and signed drivers are on the [releases page](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases). The newest one is snd1-4, which starts the [speaker](docs/speaker.md) and the [Wi-Fi](docs/wifi.md).

## Up next

None of this has been started, unless it says so.

**Sound**
- Headphone jack. It has its own chip (WCD937x)
- Microphones
- Bluetooth, for sound and everything else

**Screen**
- Graphics (GPU). Windows draws everything with the processor now
- Brightness
- Refresh rate above what the UEFI sets
- Turning the screen off, and sleep. The power button can't do either yet
- Automatic rotation, and the other sensors

**Phone things**
- Modem: mobile data, calls and texts
- GPS
- Cameras and flash
- Vibration and the notification light
- Fingerprint reader and NFC. Both are in the phone's device tree, we haven't checked more than that

**Making what works better**
- Storage in fast mode. It runs in slow mode now
- Wi-Fi speed. The radio can do more than the 87 Mbit/s we get
- Real speaker protection, like Android has
- A charging symbol that also shows when the battery is nearly full
- The clock. It is wrong after a start until Windows gets the time from the internet
- Connecting Windows to a PC over USB. The port only works for hubs and chargers now
- Measuring charging speed and battery life

## Credits and license

Built on [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) by Project Silicium.

- **Our own work is under [MPL-2.0](LICENSE).** If you share a changed version, those files have to stay open under the same license.
- **Some Wi-Fi files are ISC or MIT,** see [`wifi_driver/LICENSES.md`](wifi_driver/LICENSES.md). They follow Linux' ath10k and the x-Glass project's AppleCentauriWifi driver.
- **`sound_driver/ms/` is Microsoft's sample,** changed by us, under [MS-PL](sound_driver/ms/LICENSE).
- **`uefi/` keeps Mu-Silicium's license,** BSD-2-Clause, see [`uefi/LICENSE`](uefi/LICENSE). Files marked BSD-2-Clause-Patent keep that one, and `uefi/wifi/` and `uefi/sound/` are MPL-2.0.
- **Not ours to license:** `driver/AhloTouchFw.h`, and the phone's own drivers and device tree inside the UEFI images. They belong to their makers.
