# Installing Windows 11

Windows 11 Pro ARM64 (build 26300) is on the eMMC. Its boot files are on the USB stick, because the partition table has no free entry for an EFI partition.

## How it is installed

1. Boot our UEFI with `fastboot boot`, then Windows PE from the USB stick.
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

Windows wants to update its boot files, but can't find the partition it was started from, because that one is on the USB stick. We already make the boot entry ourselves, so the step isn't needed.

[`tools/strip_spbcd.py`](../tools/strip_spbcd.py) removes it from the setup list. The new file has to replace the original before the first start. `robocopy /B` can overwrite it, although it belongs to TrustedInstaller.

**Not proven yet:** Windows is reinstalled with this change, but the first setup hasn't run again.

## Good to know

- `bcdedit` without `/store` probably fails in the running Windows, for the same reason.
- If a menu entry uses the graphical boot menu, the menu may not show. We use `bootmenupolicy legacy`.
- `bcdedit /enum {id}` returns success even if the entry doesn't exist.
- The phone's clock starts in 2024 in Windows.
