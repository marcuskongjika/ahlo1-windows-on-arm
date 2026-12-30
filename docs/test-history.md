# Test history

Builds up to test32 were started with `fastboot boot`. Later ones came from the [Android app](reboot-app.md), which borrows the recovery partition for a few seconds. The only thing flashed with fastboot for this port is the partition with [Windows' boot files](windows.md#moving-the-boot-files-to-the-phone).

| Test | Result |
|---|---|
| 1 | First boot of the UEFI. Crash 1: protected power chip write |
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
| 17 | RAM check: 0 bad areas. Setup booted again, but the keyboard died once Windows ran |
| 18 | **USB works in Windows Setup:** `_CCA` changed from 1 to 0 |
| 19 | Storage added to the ACPI tables. The controller starts, but no eMMC shows up |
| 20 | The UEFI reads the eMMC fine and saves its own log to the USB stick |
| 21 | SMMU switched off for the eMMC. No change: it was already off |
| 22 | Storage clock slowed from 384 to 192 MHz. Still no eMMC |
| 23 | HS400 mode cleared too. First a crash, then with Windows' fast modes off: **eMMC visible in Windows** |
| 24 | 1 GB of RAM freed: Windows now has 3.2 GB instead of 2.2 |
| 25 | Touch pins read, they look right |
| 26 | **The touch chip answers** with its ID, `87 25`. The screen doesn't blink when it resets |
| 27 | **Touch works in the UEFI:** loads the chip's program and draws dots under your fingers |
| 28 | Touch chip added to the ACPI tables. With a custom driver, **touch works in Windows** |
| 29 | Battery added to the ACPI tables. Works, but shows 20% instead of about 50% |
| 30 | **Battery level right.** USB-C port device added for the charging driver. Boot logo removed. Windows freezes when the hub is unplugged |
| 31 | Kept the USB PHY awake, on a wrong theory. Still froze, then `INACCESSIBLE_BOOT_DEVICE`. After moving the boot files to the phone, the same build **runs without the USB stick and charges** |
| 32 | **Windows starts by itself,** also without a hub |
| 33 | Old test prompts removed. Not run on its own |
| 34 | Puts Android's recovery back. **First start from the Android app.** Windows runs, but USB is dead. The same build works with `fastboot boot` |
| 35 | Turns on the USB supplies, on a wrong theory. Still no USB, but the log now goes to the phone |
| 36 | USB driver set to host mode before its first start. Its port timer changed it back |
| 37 | Set and started in one step. **USB works from the Android app** |
| Wi-Fi 1 to 6 | From the first look to online, all from the UEFI. The second one froze once. See [wifi.md](wifi.md#how-it-got-there) |
| win1 | test37 plus the Wi-Fi start for Windows. **Wi-Fi works in Windows,** also from the Android app |
| Sound 1 to 3 | From starting the audio processor to the first beeps, all from the UEFI. The first one crashed when it shut the processor down again. See [speaker.md](speaker.md#how-it-got-there) |
| Sound 4 | The Windows driver's core, run in the UEFI. Played twice next to a running Wi-Fi processor |
| snd1-1 | win1 plus the sound start for Windows. **Music in Windows** |
| snd1-3 | For the louder driver. The hub doesn't come back after unplugging it |
| Sound 5 | Read the supplies of the USB port. The audio processor turns one of them on |
| snd1-4 | Keeps the USB supplies on. **Speaker, Wi-Fi, hub and charging work together,** also from the Android app. **Current public build** |
| GPU 1 | From the first start of the graphics chip to a drawn logo, four tries. The third one crashed when it switched the GPU off. See [gpu.md](gpu.md#how-it-got-there) |
| GPU 2 | The Windows driver's core, run in the UEFI next to Wi-Fi and sound |
| gpu2-2 | snd1-4 plus the GPU start for Windows. **Vulkan, OpenGL and Direct3D 11 work in Windows.** Not public, it contains Qualcomm's GPU firmware |
| disp1-1 | gpu2-2 plus a display device. The driver started, but Windows gave it an empty screen |
| disp1-2 | The device now lists the display controller. **The desktop runs on its own display driver** |
| disp1-2 with driver disp2-1 | The full display driver. First a black desktop, because the user-mode DLL did not load. With that fixed, **the desktop runs on a full WDDM driver** |

With test23:

- Read test passed: 0 wrong partitions.
- Phone repartitioned, Windows 11 Pro installed to the eMMC.
- **The full Windows started from the eMMC.** Its first setup failed twice, then finished and reached the **desktop**, see [windows.md](windows.md).
