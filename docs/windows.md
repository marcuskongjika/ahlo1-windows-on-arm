# Installing Windows 11

How the first install went, and why the installer does what it does. To install it yourself, follow the [install guide](install.md).

Windows 11 Pro ARM64 (build 26300) is on the eMMC. Its boot files were on the USB stick at first, because the partition table has no free entry for an EFI partition. Since 27 December they are [on the phone too](#moving-the-boot-files-to-the-phone).

## How it is installed

1. Start the UEFI with `fastboot boot`, then Windows PE from the USB stick.
2. Check the size, partition table and partition ID, then format only the Windows partition.
3. Unpack the image with `dism /Apply-Image`. This took about 10 minutes.
4. In the new Windows' offline registry, set the two slow storage switches from [storage.md](storage.md) and `Start = 0` for `sdbus` and `sdstor`.
5. Add a boot entry to the USB stick with `bcdedit /store`.

Never use Windows Setup's own partition screen on this phone.

## First setup fails: "could not configure Windows to run on this computer's hardware"

The full Windows starts from the eMMC, but its first setup stopped. From `C:\Windows\Panther\setuperr.log`:

```
BCD: Failed to get system partition. Status: c0000452
Failure occurred while executing 'Sysprep_Online_Specialize_Bcd' from C:\Windows\System32\spbcd.dll
```

Windows wants to update its boot files, but can't find the partition it was started from.

[`tools/strip_spbcd.py`](../tools/strip_spbcd.py) removes that step from the setup list. The new file has to replace the original before the first start. `robocopy /B` can overwrite it, although it belongs to TrustedInstaller.

That only led to the next one.

## Second failure: "could not update the computer's boot configuration"

```
IBSLIB BFSVC: Failed to get partition name. Status = 0xc0000452
CallBack_MungeBootEntries:Failed to modify boot entries; GLE = 1168
```

Same cause. In `ntoskrnl.exe`, `SiValidateSystemPartition` only accepts a GPT partition of the **EFI** type (`c12a7328-f81f-11d2-ba4b-00a0c93ec93b`). The boot partition on the USB stick was typed as normal data.

What was changed before the next reinstall:

1. **Marked the stick's boot partition as EFI.** This only changes its type, no files. Windows then stops giving it a drive letter, so scripts have to mount it by its volume ID.
2. **Set `BcdHandledExternally` = 1** (DWORD) in `HKLM\SYSTEM\Setup\Image Based Setup` of the unpacked Windows. In the code, both failing steps check it and skip their work. A normally installed PC has it set, but unpacking with `dism` leaves it out.

**Setup then finished and Windows reached the desktop.** All three changes stayed in, and which ones are really needed wasn't tested.

Two dead ends:

- The registry value `WindowsSysPartDevice` looks like a way to name the partition by hand, but the kernel rewrites or deletes it at every start.
- A failed setup can't simply be continued. It marks the install as broken, so Windows was unpacked again each time.

Setup restarts the phone once on the way, which lands in Android. Start the UEFI again and it carries on.

## Unplugging the USB stick froze Windows

Windows itself was on the eMMC, but it froze as soon as the hub with the stick was unplugged. Some time later came a blue screen: `INACCESSIBLE_BOOT_DEVICE`.

Windows does this on purpose. When a USB disk is in use for booting, `USBHUB3.SYS` registers it with the kernel (`ExRegisterBootDevice`). If it disappears, the kernel freezes everything, waits for it to come back, and then gives up. The stick only held the boot files, but that was enough.

The first suspect was the USB controller going to sleep, and test31 was built around that. It changed nothing.

## Moving the boot files to the phone

The table has no free entry, but `modem_b` belongs to the unused slot B, is 300 MB, and was completely empty in the backup. So the boot files went in there, and the partition table stayed as it was:

1. Copy the boot files from the stick: `efi`, `boot` and `bootmgr.efi`, about 43 MB. Leave out the Windows PE image.
2. Put them in a FAT32 image of exactly 314,572,800 bytes, with 16230400 as its number of hidden sectors (where `modem_b` starts).
3. Check that the phone is on slot A and that `fastboot getvar partition-size:modem_b` says `0x12C00000`.
4. `fastboot flash modem_b <image>`
5. Start the UEFI and pick **Internal Storage**. It starts the first disk that isn't USB and has `EFI\BOOT\BOOTAA64.EFI`. In the backup, no other partition mentioned that file.

Windows then started without the stick and kept running when the hub was unplugged. The Windows PE entry in the menu still needs the stick.

To undo it, flash 300 MB of zeros to `modem_b`. **Check that your own `modem_b` is empty first,** and never switch to slot B.

## Good to know

- `bcdedit` without `/store` probably fails in the running Windows, for the same reason.
- If a menu entry uses the graphical boot menu, the menu may not show. `bootmenupolicy legacy` avoids that.
- `bcdedit /enum {id}` returns success even if the entry doesn't exist.
- The phone's clock starts in 2024 in Windows.
