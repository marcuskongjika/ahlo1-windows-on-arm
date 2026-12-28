# Unlocking and rooting (August 2026)

Everything here needs an unlocked bootloader: a locked one refuses `fastboot boot`. The phone was unlocked and rooted on 15 August 2026, on its stock Android 14.

The full log of that day is gone. This is pieced together from notes, Windows' driver log and the saved images. **Commands marked with \* weren't recorded.** They are the standard ones for that step.

**1. Allow it.** Turn on **OEM unlocking** and **USB debugging** in Android's developer options.

**2. Get fastboot to see the phone.** After `adb reboot bootloader`, `fastboot devices` stayed empty. That wasn't a lock. Windows just had no driver for it (`USB\VID_0489&PID_C009`).

- Install the WinUSB driver for that device with [Zadig](https://zadig.akeo.ie/).
- `fastboot.exe` only looks for one interface ID, and Zadig sets a different one. Add `{F72FE0D4-CBCB-407d-8814-9ED673D0DD6B}` to `DeviceInterfaceGUIDs` (multi-string) under `HKLM\SYSTEM\CurrentControlSet\Enum\USB\VID_0489&PID_C009\<serial>\Device Parameters`, then replug the phone.

**3. Unlock. This erases all data on the phone.** Confirm on the phone with the volume and power keys. No code from Bell or the maker shows up in the notes.

```sh
fastboot flashing get_unlock_ability   # *
fastboot flashing unlock               # *
```

Both commands are in this phone's bootloader. Afterwards, turn USB debugging back on.

**4. Get temporary root to back up the stock boot image.** The maker offers no firmware to take it from. But the phone uses Google's standard kernel, so Google's own boot image works for one start:

- Take `boot-5.10.img` from [gki-certified-boot-android12-5.10-2024-03_r1](https://dl.google.com/android/gki/gki-certified-boot-android12-5.10-2024-03_r1.zip). Its kernel is byte-for-byte the same as the phone's.
- Patch it with Magisk 30.7. That was done on the PC, with `magiskboot` from the Magisk APK in WSL.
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
