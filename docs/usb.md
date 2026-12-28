# USB: hub, keyboard and drive

**Symptom:** the hub had power, the USB controller was running, but both ports always looked empty (`PORTSC = 0x2A0`).

**Cause:** the PMI632 USB-C port was left in what looks like receive-power-only mode, with its 5 V output off. The phone never recognized the hub. Nothing in this UEFI turns that output on: the driver's `SetVbusEn` returns "Success" without changing it, and the charger code in PmicDxe is written for a different chip (slave 8).

**Fix** (PMI632, SPMI slave 2):

| Register | UEFI before | Android with the hub | Meaning |
|---|---|---|---|
| `0x1544` | `02` | `10` | Port role: receive only / can be either |
| `0x1140` | `00` | `01` | 5 V output |
| `0x150B` | `00` | `C9` | Status: bit 0 = attached, bit 7 = the phone supplies power |

Bit meanings come from Qualcomm's similar "smb5" chargers, and match what the phone showed.

Order that works after `fastboot boot`. [Without a PC](#starting-without-a-pc) it is different:

1. Wait until no outside power is on the port (`0x1310` bit 4 clear).
2. Signal `UsbControllerInit` (`1c0cffce-fc8d-4e44-8c78-9c9e5b530d36`). The driver always starts as a USB *device*.
3. Signal the toggle event (`18174cf5-6fba-4098-bb6e-36f0d06a044c`). This stops it and stores "host" for next time.
4. Remove the leftover device-mode handle, or the host controller gets started twice.
5. Write `0x1544 = 0x10` and wait for `0x150B & 0x81 == 0x81`. The hub attached in about 0.2 s.
6. Write `0x1140 = 1` to turn on 5 V.
7. Signal `UsbControllerInit` again. It now starts as host.

A 200 ms timer turns the 5 V off and restores `0x1544 = 02` if the hub is unplugged. **This has not been tested**, and it stops running once an operating system takes over. In Windows, [the port driver](power.md#charging) does that job.

## Starting without a PC

Started by the [Android app](reboot-app.md) instead of `fastboot boot`, the same UEFI had no USB at all. In Windows, the keyboard was dead too.

**Cause:** the driver starts as a device, and the toggle event then has to stop it to switch to host. Without fastboot running first, stopping fails, and the driver drops the switch without an error. Why stopping fails isn't known.

**Fix (test37):** never start as a device. Leave the same notes the toggle leaves in the driver's memory, then start it once:

| Offset in UsbConfigDxe | Value | Meaning |
|---|---|---|
| `0x13418` | `1` | Use the override |
| `0x1341C` | `1` | Override mode: host |
| first word of the core structure (pointer at `0x13350`) | `8` | The core's own mode |
| `0x137FC` | `0` | The port timer has had its one turn |

The last one is there because of test36. While the port waits for a hub, its state flickers. A timer in the driver took that for a PC being plugged in and changed the override back to "device". So the fix sets everything and signals `UsbControllerInit` in one step, at `TPL_CALLBACK`, where the timer can't get in between.

The driver's own start, stop, switch and plug-in code was run on the PC in a small interpreter. That reproduced both failures from the phone's logs, and with the fix, all 2,080 orders of plug, unplug and flicker that were tried ended in host mode.

**Wrong first guess:** that the USB supplies were off. Three of them were (LDO 7, 23 and 25), but the driver turns them on. test35 also turned them on itself, and USB still didn't start.

## Calls into the phone's drivers

Worked out by disassembly, slots counted in 8-byte steps with slot 0 = revision:

- **SPMI** `fa5f306b-f47d-4ac4-a47d-882f8204ec30`: slot 1 = read `(this, bus, slave, priority, address, data*, length, done*)`, slot 2 = write (same, without `done`).
- **RPMh** `e1d0b573-f29f-495d-9352-ca0dd42a0a74`: slot 6 = create handle, slot 15 = send a command set. **Set 0 is sent immediately; sets 1 and 2 are only stored.**
- **Command DB** `1c34f691-d33d-4e14-b8f8-32c6c029e95b`: slot 2 = look up an address by name, such as `ldob25`.
- PM6450 LDO *n* sits at `0xC100 + (n - 1) * 0x100`.

## Ideas that turned out wrong

Kept so nobody repeats them:

- **The hub loses power after the switch to host mode.** The hub lights never went off.
- **The debug USB block (EUD) is in the way.** It reads 0, disabled.
- **The USB PHY's 3.05 V supply is off.** It was already on. The request changed it from 3072 to 3048 mV and nothing else.
- **The FSA4480 audio/USB switch is in the wrong position.** It is in the device tree but never answers, so it is probably not fitted.
- **Patching the driver to start directly as host** (UsbConfigDxe `0x17A4`). No controller appears, because the toggle sets a flag this skips. Setting that flag as well is what [finally worked](#starting-without-a-pc).

## Still unexplained

- The hub lights stayed on even while the charging chip said its 5 V output was off.
- Before writing to a power chip register, the UEFI checks that its processor owns it. In the test13 photo, the registers that had crashed the phone also appeared to list it as an owner. **So passing that check does not prove a write is safe.**

## Keeping USB alive in Windows

USB worked in the UEFI but died once Windows took over. The cause was in the ACPI table: `_CCA` for the USB controller was 1 (cache-coherent). Linux gets coherent USB through the SMMU, but Windows has no SMMU driver here. Setting `_CCA` to 0 fixed it (test18).
