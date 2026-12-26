# Touch: research, nothing built yet

- **Chip:** FocalTech FT8725. It answers with ID `87 25` in the stock boot log. The device tree also lists an FT8726 on I2C, which looks like a leftover.
- **Connection:** SPI at `0xA80000`, chip select 0, up to 9.6 MHz, mode 0. GPIO 0-3 are the SPI pins, 12 is reset, 13 is the interrupt.
- **Pin registers:** `0x0F100000 + pin * 0x1000`.
- **Firmware:** the chip needs a 58,516-byte program after every reset. Android's driver carries it. It belongs to the vendor, so it isn't in this repo.

## Plan

1. In the UEFI: read the pins, then reset the chip and ask for its ID.
2. Load the program, check its checksums and draw touches on screen.
3. In Windows: one small driver that polls the chip and reports fingers through the Virtual HID Framework.

Qualcomm's own Windows drivers depend on a power driver we don't have. [nt36672c_win](https://github.com/degdag/nt36672c_win) and [nt36523_win](https://github.com/map220v/nt36523_win) are open source SPI touch drivers for other phones and tablets, and good references.
