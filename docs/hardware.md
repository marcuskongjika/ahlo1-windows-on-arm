# The phone

| | |
|---|---|
| Model | Bell Ahlo 1, FBONT2401A, codename Cavendish (`cav`) |
| Maker | FIH (Foxconn), based on Qualcomm's "Ravelin QRD" reference design |
| Chip | Qualcomm SM4450, "Ravelin" (Parrot is a sibling chip) |
| Memory | 4 GB |
| Storage | **eMMC**, not UFS |
| Screen | 1080 x 2408 |
| Slots | A/B, running from `_a`, bootloader unlocked |
| Android | Daybreak 2.0 (Android 16), kernel 5.10.205 |
| Main power chip | PM6450 (SPMI slave 1) |
| Charging / USB-C chip | PMI632 (SPMI slave 2) |
| Speaker amplifier | Awinic, ID `0x2113`, I2C address `0x34` |
| Headphone chip | WCD937x |
| Graphics | Adreno 613, chip ID `0x06010300` |

## Useful addresses

| What | Address | Interrupt (GSI) |
|---|---|---|
| USB controller (DWC3/xHCI) | `0x0A600000` | `0xA5` |
| USB PHY | `0x088E3000` | |
| EUD (debug USB) enable | `0x088E2000` | |
| eMMC controller | `0x007C4000` | `0xA7` |
| GPU / its clocks / its SMMU | `0x03D00000` / `0x03D90000` / `0x03DA0000` | `0x14C` |
| Interrupt controller (GICv3) | `0x17200000` | |
| Timer block | `0x17420000` | |
| Power bus (SPMI arbiter v7), core / config | `0x0C400000` / `0x0C42D000` | |
| Power request block (RPMh), DRV 2 | `0x17A00000` | |

IDs that Windows' built-in drivers match: USB `ACPI\PNP0D15`, eMMC `ACPI\QCOM24BF`.

More in [usb.md](usb.md), [power.md](power.md), [gpu.md](gpu.md) and [touch.md](touch.md).
