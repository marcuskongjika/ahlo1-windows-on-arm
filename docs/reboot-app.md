# Reboot to Windows

One tap in Android starts Windows, with no PC and no USB stick. **Works since 27 December 2026.** Restarting from Windows brings Android back.

It needs root, and [Windows' boot files on the phone](windows.md#moving-the-boot-files-to-the-phone). **It writes to fixed partitions, so only use it on this exact phone.**

## Borrowing the recovery partition

The phone's bootloader starts whatever is in `recovery_a` after `reboot recovery`. If that image has its own kernel, only that gets started, so the UEFI fits there. To keep Android's recovery, the app only borrows the spot for a few seconds:

1. **The first time only,** the app copies the real recovery to `recovery_b` and compares the two. That partition belongs to the unused slot B and was empty.
2. The app writes the UEFI to `recovery_a`, reads it back and restarts the phone.
3. The UEFI clears the "start recovery" request, so the next restart is Android again.
4. It copies the real recovery back from `recovery_b` and compares it. **This happens before anything else,** so if something later hangs, a restart still ends up in Android.
5. It starts USB, waits up to 5 seconds for a hub, and starts Windows.

After a full round trip, `recovery_a` and `recovery_b` were both identical to the original backup.

**If the power fails while recovery is being copied back:** the first 512 bytes are written last, so the phone still finds the UEFI and the copy starts over. In a simulation the power was cut at each of the 17 writes, and it recovered every time. That hasn't been tried on the phone.

The app stops without writing anything if the phone isn't on slot A, a partition has the wrong size, the image is damaged, or it finds something it doesn't recognise. It also has a button that puts recovery back by hand.

## Using it

- Unplug everything first. The phone can't be charging when the UEFI starts.
- Plug the hub in when "AHLO v31" shows up, if you want a keyboard.
- Hold **Volume Down** for the boot menu.
- There is a Quick Settings tile too. It only opens the app, so a wrong tap can't restart the phone.

If the phone ever keeps starting the UEFI, hold Power and Volume Down for fastboot, and flash the original `recovery_a`.

## Why USB needed a fix

The same UEFI that worked with `fastboot boot` had no USB when the app started it. See [usb.md](usb.md#starting-without-a-pc).

## Building it

The source is in [`reboot_app/`](../reboot_app/). It needs the Android SDK and a JDK, but no Gradle.

1. Put the UEFI image in `assets/uefi.img`. It has to be a boot image with header version 1. Up to test37 it also had the phone's `dtbo_a` as its recovery DTBO. The win1 image was packed without it by mistake, and started fine anyway. Since app 1.5 it is back in.
2. Put its SHA-256 in `HASH` in `Main.java`. The app refuses any other image. Version 1.6 is the one with the [GPU](gpu.md) image. That image contains Qualcomm's GPU firmware, so it isn't on the releases page, and an image you build has a different hash.
3. Run `build.sh`. It makes its own signing key the first time.

The part that writes is [`win.sh`](../reboot_app/assets/win.sh). [`test.sh`](../reboot_app/test/test.sh) runs it on copies of the partitions, not on a phone.
