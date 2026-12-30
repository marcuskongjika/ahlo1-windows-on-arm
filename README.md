# Windows 11 on the Bell Ahlo 1

![Windows 11 running on the Bell Ahlo 1, with Notepad and Task Manager open](docs/images/windows11.jpg)

Windows 11 ARM64 on a Bell Ahlo 1 phone (Qualcomm SM4450, 4 GB RAM), next to Android. It started as a Christmas 2026 project, for fun. It is allowed to be slow.

One tap in Android starts Windows. Restarting brings Android back.

> [!WARNING]
> **Only for the Bell Ahlo 1, model FBONT2401A.** Installing erases everything in Android, and a mistake can brick the phone for good. So far it has run on one phone. Read the [safety rules](docs/safety.md) first.

## Install it

**[Follow the install guide](docs/install.md).** You need an unlocked and rooted Ahlo 1, a Windows PC, a USB stick of 32 GB or more, a USB-C hub and a keyboard. In short:

1. [Unlock and root](docs/unlocking.md) the phone.
2. Check and back up the phone with [`ahlo.py`](install/ahlo.py), then make room for Windows.
3. Make the USB stick with [`make_stick.ps1`](install/make_stick.ps1) and install Windows from it.
4. Install the drivers, move the boot files to the phone, and install the [Android app](docs/reboot-app.md).

## Downloads

Everything is on the [releases page](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases).

| File | What it is |
|---|---|
| `ahlo1-install-kit.zip` | The scripts for the install, same as [`install/`](install/) |
| `ahlo1-uefi-snd1-4.img` | The UEFI, for `fastboot boot`. **Don't flash it** |
| `RebootToWindows-1.5.apk` | The Android app, with the UEFI inside |
| `ahlo1-windows-drivers.zip` | Signed drivers for touch, charging and buttons, Wi-Fi and the speaker |
| `ahlo1-firmware.zip` | The phone's [Wi-Fi and audio firmware](docs/firmware.md) |
| `ahlo1-stock-partitions.zip` | The phone's [stock boot, recovery and firmware partitions](docs/firmware.md#stock-partitions) |
| `ahlo1-uefi-build-files.zip` | The phone's UEFI drivers and device tree, to [build the UEFI](docs/building.md) |

Windows itself comes from [Microsoft](https://www.microsoft.com/software-download/windows11arm64).

## What works

| Part | State |
|---|---|
| [Windows 11 Pro on the phone's storage](docs/windows.md) | Works, no USB stick needed |
| [Start from Android with one tap](docs/reboot-app.md) | Works, no PC needed |
| [Touch](docs/touch.md) | Works |
| [Wi-Fi](docs/wifi.md) | Works with the normal Wi-Fi menu, up to 87 Mbit/s down |
| [Speaker](docs/speaker.md) | Works |
| [Charging and battery level](docs/power.md) | Work |
| [Buttons](docs/buttons.md) | Work: power is the Windows key, volume changes the volume |
| [USB hub, keyboard, mouse, sticks](docs/usb.md) | Work, but not while charging |
| [Internal storage](docs/storage.md) | Works, in slow mode (about 34 MB/s) |
| [Graphics chip](docs/gpu.md) | Works for programs: Vulkan, OpenGL, Direct3D 11. The desktop has its own [display driver](docs/gpu.md#the-desktop), still drawn by the processor. Not in a release yet |
| Brightness, sleep, Bluetooth, headphones, cameras, calls | Not yet, see [Up next](#up-next) |

## How it starts

1. The [app](docs/reboot-app.md) borrows the recovery partition for a custom UEFI and restarts the phone.
2. The UEFI puts recovery back, [starts USB](docs/usb.md), and starts the [Wi-Fi](docs/wifi.md) and [audio](docs/speaker.md) processors.
3. It starts Windows' boot files from the [unused `modem_b` partition](docs/windows.md#moving-the-boot-files-to-the-phone).
4. As Windows takes over, it [fixes the storage controller](docs/storage.md#the-fix).
5. Windows runs from its own partition, 74 GB here. Android keeps 32 GB.

## Docs

| | |
|---|---|
| **Using it** | |
| [Install guide](docs/install.md) | From a stock phone to a Windows desktop |
| [Safety rules](docs/safety.md) | What can brick the phone |
| [Unlocking and rooting](docs/unlocking.md) | How the bootloader was unlocked |
| [Reboot to Windows](docs/reboot-app.md) | The Android app |
| [Firmware](docs/firmware.md) | What's in the firmware downloads, and other firmware versions |
| **How it works** | |
| [The phone](docs/hardware.md) | Chips and useful addresses |
| [Building](docs/building.md) | Building the UEFI, the drivers and the app |
| [Windows](docs/windows.md) | The install and its setup errors |
| [USB](docs/usb.md) | Getting the hub and keyboard to work |
| [Storage](docs/storage.md) | Making Windows see the eMMC |
| [Touch](docs/touch.md) | How the chip works, and the driver |
| [Battery and charging](docs/power.md) | One port for both a hub and a charger |
| [Wi-Fi](docs/wifi.md) | Starting the radio from the UEFI, and the driver |
| [Speaker](docs/speaker.md) | Starting the audio processor, the amplifier, and the driver |
| [Graphics](docs/gpu.md) | Starting the GPU, the driver, and Vulkan, OpenGL and Direct3D |
| [Buttons](docs/buttons.md) | What the power and volume buttons do |
| [Memory map](docs/memory-map.md) | The first crash, and getting 1 GB back |
| [Test history](docs/test-history.md) | Every build, including the wrong turns |

## Up next

None of this has been started, unless it says so.

**Sound**
- Headphone jack. It has its own chip (WCD937x)
- Microphones
- Bluetooth, for sound and everything else

**Screen**
- **The desktop on the graphics chip,** in progress. [Step 2 of 4 works](docs/gpu.md#the-desktop)
- Brightness
- Refresh rate above what the UEFI sets
- Turning the screen off, and sleep. The power button can't do either yet
- Automatic rotation, and the other sensors

**Phone things**
- Modem: mobile data, calls and texts
- GPS
- Cameras and flash
- Vibration and the notification light
- Fingerprint reader and NFC. Both are in the phone's device tree, more than that hasn't been checked

**Making what works better**
- Storage in fast mode. It runs in slow mode now
- Wi-Fi speed. The radio can do more than the 87 Mbit/s it reaches now
- Real speaker protection, like Android has
- A charging symbol that also shows when the battery is nearly full
- The clock. It is wrong after a start until Windows gets the time from the internet
- Connecting Windows to a PC over USB. The port only works for hubs and chargers now
- Measuring charging speed and battery life

## Credits and license

Built on [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) by Project Silicium.

- **The code written for this project is under [MPL-2.0](LICENSE).** If you share a changed version, those files have to stay open under the same license.
- **Some Wi-Fi files are ISC or MIT,** see [`wifi_driver/LICENSES.md`](wifi_driver/LICENSES.md). They follow Linux' ath10k and the x-Glass project's AppleCentauriWifi driver.
- **The patches in `graphics/` keep their projects' licenses,** MIT for Mesa and zlib for DXVK, see [`graphics/LICENSES.md`](graphics/LICENSES.md).
- **`sound_driver/ms/` is Microsoft's sample with changes,** under [MS-PL](sound_driver/ms/LICENSE).
- **`display_driver/` is partly Microsoft's sample (MS-PL) and partly [Akatsuki](https://github.com/frost-1256/akatsuki) (MIT),** and those parts keep their licenses, see [`display_driver/LICENSES.md`](display_driver/LICENSES.md).
- **`uefi/` keeps Mu-Silicium's license,** BSD-2-Clause, see [`uefi/LICENSE`](uefi/LICENSE). Files marked BSD-2-Clause-Patent keep that one. `uefi/setup.sh`, `uefi/wifi/`, `uefi/sound/` and `uefi/gpu/` are MPL-2.0.
- **No license comes with the phone's own files:** the firmware, stock partitions, UEFI drivers and device tree on the releases page, and `driver/AhloTouchFw.h`. They belong to Qualcomm, FIH, FocalTech and the other makers.
