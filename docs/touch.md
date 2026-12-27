# Touch

**Works in Windows 11 since test28, with our own driver.** Before that, test27 drew dots under your fingers in our UEFI.

- **Chip:** FocalTech FT8725, ID `87 25`. The device tree also lists an FT8726 on I2C, which looks like a leftover.
- **Connection:** SPI, mode 0. GPIO 0 is MISO, 1 MOSI, 2 clock, 3 chip select, 12 reset, 13 interrupt.
- **Pin registers:** `0x0F100000 + pin * 0x1000`, with the level at `+4` (bit 0 in, bit 1 out).
- **Program:** the chip needs a 58,516-byte program after every reset. Android's driver carries it. It belongs to the vendor, so it isn't in this repo.

We switch the pins by hand instead of using the phone's SPI controller. That is slower, but needs no clocks, DMA or Qualcomm drivers.

## Talking to it

Chip select stays low for a whole packet. Wait at least 150 µs between packets.

```
write: command, 00, length (2 bytes), then 3 empty bytes and the data if there is any
read:  command, A0, length (2 bytes), 3 empty bytes, data, CRC (2 bytes, low byte first)
```

The CRC starts at `FFFF` and uses the reflected polynomial `8408`.

| Step | What we send |
|---|---|
| Reset | GPIO 12 low for 10 ms, then high, wait 8 ms |
| Ask for the ID | Write `55`, wait 12 ms, read 2 bytes from `90` |
| Load the program | `AD` + 3-byte address, then `AE` + data, up to 32,752 bytes at a time |
| Check it | `CC` + address `000000` + 3-byte length, wait until `CE` reads `A5`, then read `CD` |
| Start it | Write `08`, wait until `A3` reads `87` |
| Read touches | 62 bytes from `01` |

- The first 53,648 bytes go to address `000000`, checksum `cc8c`.
- The other 4,868 bytes go to `D00000`, checksum `6398`. Its check also uses address `000000`.
- **Never send `61`.** It is the erase command.

In a touch report, byte 1 holds the number of fingers. Each finger has 6 bytes, starting at byte 2: 2 bits event (0 down, 1 up, 2 still there), 12 bits X, 4 bits finger number, 12 bits Y. X goes to 1079 and Y to 2407.

Resetting the touch chip does not disturb the screen. According to another vendor's driver, resetting the screen also resets the touch chip.

## The Windows driver

The source is in [`driver/`](../driver/). It is a small KMDF driver that does the same as our UEFI test:

1. `DSDT_Touch.asl`, and `DSDT_Port.asl` after it, adds a device, `ACPI\AHLO0001`, with the registers of GPIO 0-13. The driver attaches to that.
2. It resets the chip, loads the program and starts it.
3. It reads the chip in a loop and reports up to 10 fingers through Microsoft's Virtual HID Framework (`vhf.sys`, part of Windows). To Windows it is a normal touchscreen.
4. If the chip gives only bad answers for about a second, the driver lifts all fingers and starts it again. If that fails, it keeps trying with longer and longer breaks.

**An answer of only `FF` with a good CRC is fine.** It means nobody has touched the screen since the chip started. Our driver 1.1 took that for a dead chip, kept restarting it and would have given up in the end. Version 1.2 fixes that: in its log were 671 of those answers, no bad ones and no restarts. If the bytes are `EF`, the chip has lost its program.

It keeps reading all the time instead of waiting for the chip's interrupt. That is simple, but costs some CPU time and battery. Sleep isn't handled properly yet.

`touch.cmd` installs it. On its own it uses a **pretend finger** that draws three squares, which tests Windows without the chip. `touch.cmd real` uses the chip.

### What you need

- **Test mode:** the driver is signed with our own certificate, so Windows needs `testsigning on`.
- **An old start date on the certificate:** the phone's clock starts in 2024 in Windows, so a certificate made today isn't valid yet. Ours starts in 2020.
- **`AhloTouchFw.h`:** the chip's program from the phone's own driver. It isn't in this repo. Don't publish a built driver either, because the program is inside it.

### The driver that wouldn't load

Our first, empty driver installed fine but didn't start: **code 39, status `C0000018`**. The linker, `lld-link`, sets the "terminal server aware" flag by default. After we turned it off with `/tsaware:no` the driver started. We changed the certificate date in the same build, but the first log already said the driver was installed anyway.

[nt36672c_win](https://github.com/degdag/nt36672c_win) and [nt36523_win](https://github.com/map220v/nt36523_win) are open source SPI touch drivers for other phones and tablets, and good references.
