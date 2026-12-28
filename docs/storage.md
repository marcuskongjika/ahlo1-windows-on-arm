# Internal storage (eMMC)

Windows' own `sdbus.sys` driver matches `ACPI\QCOM24BF` and starts, but at first it found no drive behind it. The UEFI could read the eMMC the whole time.

A small trace recorder in Windows PE showed where it stopped: the reset, power and clock steps passed, `CMD0` was sent, then `CMD1` (the eMMC hello) timed out.

## The fix

The phone's UEFI driver leaves the controller in a fast mode that Windows doesn't expect. Right after `ExitBootServices` succeeds, the UEFI does this:

| Step | Register | Change |
|---|---|---|
| 1. Stop the card clock | `0x7C402C` | clear bit 2 |
| 2. Slow the source clock from 384 to 192 MHz | `0x1B3014`, then update `0x1B3010` | `0x301` -> `0x303` |
| 3. Leave HS400 mode | `0x7C420C` | `0xA0C` |
| 4. Turn the DLL off | `0x7C4200` | set bits 29 and 30 |

Then Windows found the eMMC and crashed with `SDBUS_INTERNAL_ERROR`. Turning off the fast modes in Windows fixed that:

```
HKLM\SYSTEM\CurrentControlSet\Services\sdbus\Parameters
  DisableHS200Support = 1 (DWORD)
  DisableHS400Support = 1 (DWORD)
```

Reads run at about 34 MB/s. That's slow, but fine for this project. Before anything was written, 102 partitions were read in Windows and compared with a backup: 97 were identical, 0 were wrong, and 5 had been changed by Android itself.

The clock fix alone was not enough (test22). The HS400 step wasn't tested without it.

## Wrong ideas

- **The SMMU blocks Windows' memory access.** Translation was already off for the eMMC. The code that turns it off is still in the build, but does nothing useful.
- **Windows thinks no card is inserted.** The ACPI child device already marks it as fixed.

## Partitions

Android's data partition was shrunk to 32 GB and the rest became a 74 GB Windows partition, using the last free entry in the partition table (104 of 104). Windows' boot files later went into the empty `modem_b`, see [windows.md](windows.md#moving-the-boot-files-to-the-phone).

**Windows can rewrite this partition table.** On a virtual disk with the same layout, switching the disk offline or online made Windows move the table entries from sector 2 to sector 8. The phone's bootloader may not accept that. So:

- Windows PE runs with `SanPolicy = 1`, so the disk is online from the start and nothing switches it.
- The installer compares both copies of the table after every big step, and can put the original back.
- Never pick a disk by number. In Windows PE the eMMC became disk 0 and the USB stick disk 1.

`modem_a` is typed as a normal data partition, so Windows can see it. It is marked read-only, and writing to a copy on the virtual disk was refused.
