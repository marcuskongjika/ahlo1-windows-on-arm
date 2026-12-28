# Battery and charging

**Both work in Windows since 27 December 2026.** The battery level comes from the ACPI table. Charging is done by the phone's own charging chip, with a [small driver](../port_driver/) that frees the port for a charger.

In Android, another processor in the chip (the ADSP) looks after the battery. It didn't run in Windows at first, so the PMI632 power chip is read directly. Since the [speaker](speaker.md#the-audio-processor-also-runs-the-usb-c-port) works it does run, and then it also sets up the charging chip and switches the 5 V. The battery level still comes from that table.

## Reading the PMI632 without a driver

The power bus controller (SPMI arbiter v7) gives each block of the chip its own channel. PMI632 is slave 2.

| What | Address |
|---|---|
| Version, number of channels | `0x0C400000`, `0x0C400004` (bits 0-10, 768 here) |
| Channel list | `0x0C402000 + 4 * channel`, bits 8-19 = slave and block |
| Read channel | `0x0C440000 + 0x20 * channel` |
| Write channel | `0x0C500000 + 0x1000 * channel` |

To read: write `0x08000000 | register << 4 | (bytes - 1)` to `+0`, wait for bit 0 of `+8`, check that bits 1-3 are clear, then take the data from `+0x18`.

To write: put the data in `+0x10`, then write `register << 4` to `+0`, and check `+8` the same way. **Look the channel up in the list first.** Writing to a register that belongs to another processor crashed this phone before.

## Battery level

`BAT0` in [`DSDT_Port.asl`](../acpi/DSDT_Port.asl) is a standard ACPI battery (`PNP0C0A`), so Windows needs no driver for it. It only reads.

| Register | Meaning |
|---|---|
| `0x4804` | `0D` = battery gauge |
| `0x48C0`, `C1` | Voltage, 0.194637 mV per step |
| `0x48C2`, `C3` | Current, signed, 0.152588 mA per step, positive = draining |
| `0x48BF` | The percentage Android last stored, 255 = 100% |

The table starts from Android's percentage, then counts the current going in and out. The first version guessed the level from the voltage and showed 20% on a battery that was about half full, because Windows was pulling around 1.1 A at the time. With the stored percentage, Android showed 50%, the UEFI 49% and Windows 48%, one after the other.

Limits:

- It never reports less than 8%, so a mistake can't make Windows shut down. **So 8% can also mean almost empty.**
- The capacity is fixed at 5000 mAh.

## Charging

The charging chip was already set up when Windows started, and nothing here changes its settings. Without the audio processor they are:

| Register | Value | Meaning |
|---|---|---|
| `0x1042` | `01` | Charging allowed |
| `0x1061` | `14` | About 1 A into the battery |
| `0x1070` | `4B` | Stops at 4.35 V |
| `0x1370` | `1E` | Takes at most 1.5 A from the charger |

Its own temperature limits are on too. The meanings come from Qualcomm's similar "smb5" chargers.

The problem was the port. The phone has one USB-C port, and the UEFI makes it feed 5 V to the hub. That has to stop before a charger goes in, and nothing in Windows did it.

`ahloport` looks at the port every 100 ms:

1. If the hub is gone, or outside power shows up, it turns the 5 V output off after 200 ms.
2. If a hub is plugged in again and there is no outside power, it turns the output back on after 300 ms.

The 5 V switch (`0x1140`) is the only hardware setting it ever changes. It also reads the [buttons](buttons.md). It attaches to `ACPI\AHLO0002` from `DSDT_Port.asl`. `port.cmd` installs it, and the signing notes in [touch.md](touch.md#what-you-need) apply here too.

**Result:** with the hub pulled out and a wall charger plugged in, Windows showed the charging symbol and the battery went from 40% to 41% within a few minutes, with Windows running. Plugging the hub back in works too, and so does charging with the speaker driver running. The speed hasn't been measured, and neither has a charge from empty to full.

Unplug the hub and wait 5 seconds before you plug in a charger. **If Windows is frozen, don't plug one in:** the driver isn't running then, so the 5 V may still be on.

For a while, unplugging the hub froze Windows every time. That had nothing to do with charging, see [windows.md](windows.md#unplugging-the-usb-stick-froze-windows).
