# Buttons

The power and volume buttons work in Windows. They are part of the [USB-C port driver](power.md#charging), which shows Windows a small keyboard:

| Button | Key |
|---|---|
| Power | Windows key |
| Volume up | Page Up |
| Volume down | Page Down |

There is no sound yet, so the volume buttons scroll instead. The power button never turns the phone off or puts it to sleep from Windows.

Volume up is a normal pin (GPIO 53). Power and volume down come from the PMK8350 power chip, block `0x1300`. The driver reads all three about every 20 ms. A button that was already held when the driver started is ignored until it is let go.

The button code is in [`keycore.h`](../port_driver/keycore.h), with a PC test in [`tools/keytest.c`](../tools/keytest.c).

## The on-screen keyboard

Windows normally only shows its touch keyboard when no keyboard is attached, and it probably counts our buttons as one. If it doesn't pop up, go to **Settings > Time & language > Typing > Touch keyboard** and set **Show the touch keyboard** to **Always**.
