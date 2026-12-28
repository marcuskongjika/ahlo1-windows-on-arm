# Wi-Fi

The phone's built-in Wi-Fi works in Windows 11 with a custom driver, including the normal Wi-Fi menu. **Works since 27 December 2026.** The fastest test so far was 87 Mbit/s down and 39 up.

## How it works

The radio (a WCN3990-type part) isn't on a bus Windows knows. It has its own processor inside the SM4450, called WPSS, that needs firmware and has to be started first.

1. **The UEFI starts the Wi-Fi processor** before Windows. It fences off the memory the radio may use, turns on the supplies, and has the phone's secure firmware check and start the Wi-Fi firmware. Then it leaves a page of notes in reserved memory.
2. **Windows starts,** also when the Wi-Fi didn't.
3. **The driver takes over** from that page. It talks to the processor through shared memory (SMEM, GLINK, QRTR, QMI), sends the board file and turns the radio on.
4. **From there it works much like Linux' ath10k:** HTC, WMI and HTT messages over the copy engines.
5. **Windows sees a normal Wi-Fi card** through WiFiCx. Windows does the WPA2 key exchange itself, so the password never reaches the driver.

UEFI part: [`uefi/wifi/`](../uefi/wifi/). Driver: [`wifi_driver/`](../wifi_driver/).

## How it got there

Each step was one short start with `fastboot boot`. Nothing was flashed.

| Step | Result |
|---|---|
| Look around | Shared memory, firmware files and the memory fence are as expected |
| Start the processor, first try | **Froze** before the start. Three things were changed at once, so the exact cause isn't proven |
| Second try | **Firmware ready** 69 ms after the start |
| Send the board file | Accepted. This phone needs `bdwlanu.bin`, not `bdwlan.bin` |
| First contact with the radio | It answers, and survives being turned off and on 4 times |
| Scan | **Sees 41 networks** |
| Connect from the UEFI | **Online:** 180 of 180 pings answered in 3 minutes |
| Windows, as a pretend wired card | Failed with `0xC0000033`, a mistake in how the card was created. Then **online**, about 9 Mbit/s |
| Windows, as a real Wi-Fi card | **The Wi-Fi menu works.** About 8 Mbit/s |
| Faster rates | **87 and 81 Mbit/s down, 39 up** |
| Starting with Windows | **Works.** `wifi` is run once, after that a startup task does it |

The speed step added the fast rates (HT and VHT, up to 80 MHz wide) and a better choice of access point. Before that, the driver took the first one Windows offered, a weak one on 2.4 GHz.

The phone has one antenna, so 433 Mbit/s is the most it can do on paper. In the test every fast frame came in at the top rate and none were dropped, so the radio link isn't the limit. What does limit it hasn't been measured.

## Limits

- The driver can take over the Wi-Fi processor once per start of the phone.
- Not tested: WPA3, sleep, long use and range.
- Radar channels are only listened to.
- No power saving.

## Safety

- The driver only touches registers on a fixed list, and asks whether the radio is awake before every access.
- It does nothing without a valid page from the UEFI.
- Two crashes in a row right after the start switch the automatic start off.
- By the time the Wi-Fi starts, the UEFI has already put Android's recovery back. If it hangs, a forced restart leads back to Android.

## Building it

**Not in this repo:** the Wi-Fi firmware and the board files. They are a [separate download](firmware.md) and belong to Qualcomm and the phone's maker. The UEFI doesn't contain them, it reads them from the phone's own storage at every start. The win1 image on the releases page is this one. The newer snd1-4 adds the [speaker](speaker.md).

**UEFI**

The files are in `uefi/wifi/`, and [`uefi/setup.sh`](building.md#uefi) adds them.

`WtFiles.h` holds the names, sizes and checksums of the files on this phone, and anything else is refused.

**Driver**

A signed one is on the [releases page](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases). To build it, set `WDK`, `SDK` and `MSVC` as explained in `wifi_driver/build.sh` and run it. Then sign it like the [touch driver](touch.md#what-you-need). `wifi.cmd` installs it and needs `devcon.exe` from the WDK next to it.

| Command | Does |
|---|---|
| `wifi` | Installs and starts it, and sets it to start with Windows |
| `wifi slow`, `wifi fast` | Old rates only, or the fast ones (default) |
| `wifi manual`, `wifi auto` | Automatic start off or on |
| `wifi log` | Saves the logs |

## License

The files here have different licenses, see [`LICENSES.md`](../wifi_driver/LICENSES.md).
