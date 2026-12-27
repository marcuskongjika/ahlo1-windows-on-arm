# Touch

**Works in our UEFI since test27:** it draws dots under your fingers. Windows doesn't have a driver yet.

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

## Next: Windows

1. Check that the chip still answers once Windows takes over.
2. A small driver that reads the chip and reports fingers through Microsoft's Virtual HID Framework.

Qualcomm's own Windows drivers depend on a power driver we don't have. [nt36672c_win](https://github.com/degdag/nt36672c_win) and [nt36523_win](https://github.com/map220v/nt36523_win) are open source SPI touch drivers for other phones and tablets, and good references.
