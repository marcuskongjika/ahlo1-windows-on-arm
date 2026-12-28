# Install guide

From a stock Bell Ahlo 1 to Windows 11 with one-tap start. Plan an evening for it. Most of it is waiting.

> [!WARNING]
> **This erases everything in Android,** and a mistake can brick the phone. Read the [safety rules](safety.md) first.

**How well tested is this?** Windows was installed this way on one phone, step by step. The scripts here are a cleaned-up version of those steps:

- `ahlo.py` and `prep.exe` were tested on a copy of that phone's partition table. The new table came out identical to the one on the phone.
- `make_stick.ps1` uses the same steps as the original stick, but has not made one from start to finish yet.
- Nobody has tried a second phone. The scripts stop if something doesn't look like the first one. **If one stops, don't work around it.**

## What you need

- **The phone:** Bell Ahlo 1, model FBONT2401A, [unlocked and rooted](unlocking.md), on slot A. Charge it to at least 60%: it can't charge while the hub is plugged in.
- **A Windows PC** with admin rights, about 10 GB free, [Python 3.8 or newer](https://www.python.org/downloads/) and Android's [platform tools](https://developer.android.com/tools/releases/platform-tools) (`adb` and `fastboot`) in the PATH.
- **A USB stick** of 32 GB or more. It gets erased.
- **A USB-C hub and a USB keyboard.** A mouse helps.
- **Windows 11 ARM64** as an ISO, from [Microsoft](https://www.microsoft.com/software-download/windows11arm64). This was made with build 26300, English (US), Pro.
- **From the [releases page](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases):** `ahlo1-install-kit.zip`, `ahlo1-windows-drivers.zip`, `ahlo1-uefi-snd1-4.img` and `RebootToWindows-1.5.apk`. Unpack both zips.

Run the commands below in the install kit's folder.

## 1. Check the phone

Connect the phone with USB debugging on, and allow **Shell** in Magisk under Superuser.

```
python ahlo.py check
```

It only reads. It should end with `OK`. If the layout is different or `modem_b` isn't empty, **stop here**.

It also tells you if the Wi-Fi and speaker firmware is the version the UEFI knows. If not, Windows still works, but without those two. See [Firmware](firmware.md#other-versions).

## 2. Back it up

```
python ahlo.py backup C:\ahlo_backup
```

This copies every partition except Android's system (`super`) and your data (`userdata`), about 2 GB. **Keep a second copy somewhere, and never share it:** it holds your IMEI and calibration data. Copy your photos and other files off the phone yourself.

## 3. Make room for Windows

**This erases Android's data.** Android keeps 32 GB, Windows gets the rest. For another split, add `--android-gb 48`, for example.

```
python ahlo.py split C:\ahlo_backup
```

It shows the new sizes and asks before it writes. The phone restarts, and Android starts like new. Turn USB debugging back on, and install the Magisk app again.

## 4. Make the USB stick

In an **admin** PowerShell:

```
powershell -ExecutionPolicy Bypass -File get_devcon.ps1
powershell -ExecutionPolicy Bypass -File make_stick.ps1 -Iso C:\Win11_Arm64.iso -Backup C:\ahlo_backup -Drivers C:\ahlo1-windows-drivers
```

- The first one downloads `devcon.exe` from Microsoft. Wi-Fi and the speaker need it.
- The second one lists your USB sticks and asks which one to erase. **Check the name and size.**
- The stick only works for this one phone, because it holds its partition table.

## 5. Install Windows

1. Start the UEFI. This doesn't flash anything:

   ```
   adb reboot bootloader
   fastboot boot ahlo1-uefi-snd1-4.img
   ```

2. **Unplug the PC** when it says so, and plug in the hub with the stick and the keyboard.
3. Hold **Volume Down** for the boot menu and pick **UEFI:** followed by your stick's name. Not *USB Storage*. Volume keys move, Power selects.
4. Wait for the installer. The screen can be black for a while. Type `GO` and press Enter.
5. Unpacking takes about 10 minutes. When everything is done it says **WINDOWS IS INSTALLED**. Type `wpeutil shutdown`.

If it stops with an error, the log is in `ahlo_log` on the stick.

## 6. First start

1. Start the UEFI and the stick the same way again. This time, let the menu start **Windows 11 on the phone** by itself.
2. Setup restarts the phone on the way, and that lands in Android. Start the UEFI and the stick again, and it carries on.
3. You end up at the desktop as the user `User`, without a password.

## 7. Install the drivers

Open a cmd **as administrator** in Windows on the phone. `X:` is the stick's big partition.

```
X:\touch\touch real
X:\port\port
X:\wifi\wifi
X:\sound\sound
```

Wait for each one to finish. `port` has to say **PORT DRIVER RUNNING**: only then is it safe to charge the phone in Windows. All four start with Windows from now on.

Installing them makes Windows trust the certificate they are signed with, so anything signed with the same key is trusted too.

Then shut Windows down.

## 8. Start without the stick

Until now, Windows freezes when the stick is unplugged. Put the stick in the PC, and connect the phone with Android running. In an **admin** PowerShell:

```
powershell -ExecutionPolicy Bypass -File get_bootfiles.ps1 -To C:\ahlo_bootfiles
python ahlo.py bootfiles C:\ahlo_bootfiles
```

This is the only step that flashes something: the boot files go into `modem_b`, which has to be empty.

## 9. Install the app

```
adb install RebootToWindows-1.5.apk
```

Allow it in Magisk, **unplug the cable**, and press the button. Windows starts. Restarting brings Android back. [How it works](reboot-app.md)

## Good to know

- **Unplug the hub and wait 5 seconds before you plug in a charger.** Never plug one in while Windows is frozen.
- **Keep the speaker below the point where it rattles.** Android's speaker protection doesn't run in Windows.
- If the on-screen keyboard doesn't pop up, see [Buttons](buttons.md#the-on-screen-keyboard).
- If the phone hangs, hold Power for about 15 seconds.

## Undo it

| To undo | Do this |
|---|---|
| The boot files | `python ahlo.py undo-bootfiles` |
| The Windows partition | `python ahlo.py unsplit C:\ahlo_backup`. **Erases Android's data and Windows** |
| The app's spare recovery | Leave it. `recovery_b` belongs to the unused slot B |

Don't relock the bootloader afterwards.
