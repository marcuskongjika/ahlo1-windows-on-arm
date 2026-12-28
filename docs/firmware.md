# Firmware

These downloads come from one Bell Ahlo 1 (FBONT2401A). They belong to Qualcomm, FIH and the other makers, and no license comes with them. They were searched for the phone's serial number and for IMEIs, and nothing was found.

**You don't need them for the [install](install.md).** The UEFI reads the firmware from your own phone. They are here for building, for comparing, and for repairs.

## ahlo1-firmware.zip

| Folder | What |
|---|---|
| `wifi/` | Firmware of the Wi-Fi processor (`wpss.*`) and the board files (`bdwlan*.bin`) |
| `sound/` | Firmware of the audio processor (`adsp.*`), its calibration (`.acdb`) and the amplifier's settings (`aw882xx_acf.bin`) |
| `ver_info.txt` | Version list, from 6 September 2024 |

Versions: `WLAN.HL.3.4.3-00591-QCAHLSWMTPLZ-1` and `ADSP.HT.5.7-01301-WAIPIO`.

## Stock partitions

`ahlo1-stock-partitions.zip` holds eight partitions, for repairs after something went wrong:

- **`boot_a`, `vendor_boot_a`, `dtbo_a`, `recovery_a`, `vbmeta_a`, `vbmeta_system_a`:** as they came with the stock Android 14, saved in August 2026. `boot_a` has no root.
- **`dsp_a`, `bluetooth_a`:** two firmware partitions, copied in December 2026.

They are only right for a phone with the same Android build. **Your own [backup](install.md#2-back-it-up) is always the better choice.** Flashing them onto another phone hasn't been tried.

**Left out on purpose:**

- Partitions with data that belongs to one phone, such as `modemst1`, `modemst2`, `fsg`, `persist`, `rf_nv` and `devinfo`. They hold the IMEI and calibration.
- The bootloader chain, such as `xbl`, `abl`, `tz` and `uefi`. A wrong one bricks the phone, and nothing here needs them flashed.
- `modem_a`. It holds keys that belong to the modem's maker, and every phone has its own copy. The Wi-Fi and audio files above come from it.
- `super`, the Android system.

## ahlo1-uefi-build-files.zip

The phone's own UEFI drivers with [three of them patched](building.md#patches-to-the-phones-own-drivers), its device tree, and the finished ACPI tables. [Building](building.md) needs them.

## Other versions

The UEFI only starts firmware with the exact checksums it knows. With another version, Wi-Fi or the speaker stays off and Windows starts without it. `python ahlo.py check` compares your phone with the list in [`firmware.txt`](../install/firmware.txt).

To try another version:

1. Copy `/vendor/firmware_mnt/image` from your phone to the PC.
2. Make new lists with [`tools/fwlist.py`](../tools/fwlist.py):

   ```
   python tools/fwlist.py uefi/wifi/WtFiles.h FOLDER
   python tools/fwlist.py uefi/sound/SndFiles.h FOLDER
   ```

3. [Build the UEFI](building.md) and start it with `fastboot boot`.

**This is untested.** The drivers were written for exactly these versions, and another one can behave differently or crash the phone. A crash there ends with a restart, nothing is flashed.
