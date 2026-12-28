# Speaker

The phone's speaker works in Windows 11 as a normal sound device with the normal volume slider. **Works since 27 December 2026,** and it starts by itself.

UEFI part: [`uefi/sound/`](../uefi/sound/). Driver: [`sound_driver/`](../sound_driver/).

## How it works

The sound path is: audio processor (ADSP) → digital sound bus (I2S) → amplifier → speaker. The headphone chip isn't involved.

1. **Our UEFI starts the audio processor** before Windows, the same way it starts the [Wi-Fi](wifi.md) one. The phone's secure firmware checks and starts its firmware, which takes about 0.13 s. Our UEFI leaves a page of notes in reserved memory.
2. **Our Windows driver takes over** from that page. It talks to the processor through shared memory (SMEM, GLINK, and Qualcomm's audio messages on top).
3. **It opens a small playback chain:** shared memory, decoder, converter, I2S output. 48 kHz, 8 buffers of 10 ms.
4. **It sets up the amplifier** over I2C, then turns it on once the sound clock runs. Two seconds after the last sound, everything goes off again.
5. **Windows sees a normal speaker.** Windows does the volume itself.

The amplifier is an Awinic chip, ID `0x2113`, at I2C address `0x34`. We read its 58 settings from the running phone in Android and use exactly those.

## How we got there

Each step was a start with `fastboot boot`. Nothing was flashed.

| Step | Result |
|---|---|
| Start the audio processor, first try | It started, then our test shut it down again and the phone **crashed** (crashdump) |
| Second try, without shutting it down | **Starts and answers** |
| Play with the amplifier off | Runs at the right speed |
| Play with the amplifier on | **The first beeps** |
| The Windows driver's core, tested in the UEFI | Played twice in a row, next to a running Wi-Fi processor |
| First Windows driver | **Music in Windows,** but quiet |
| Louder | Up to 14 dB more, with a limit on peaks and on long loud parts |
| Hub dead after unplugging it | Fixed, see [below](#the-audio-processor-also-runs-the-usb-c-port) |
| No sound after a restart | Windows loads the driver before the part of the registry with our crash guard exists, so the driver refused to start. Now it waits. **Starts by itself** |

## The audio processor also runs the USB-C port

On this phone, the ADSP also looks after the battery charger and the USB-C port. Once it runs, it sets up the charging chip itself, about 80 registers, and switches the hub's 5 V.

It also uses the 3 V supply of the USB data lines (LDO 25). In our test that supply was off before the processor started and on right after. With sound on, a hub that was unplugged never came back, although it had power again.

Our UEFI now asks for the USB supplies (LDO 5, 23 and 25) itself, so they stay on whatever the audio processor does. After that, unplugging and replugging worked.

## Good to know

- **Never shut the audio processor down while it runs.** That crashed the phone. Restart instead.
- **Android's speaker protection doesn't run in Windows.** It measures the speaker while playing. Ours only limits the level: peaks stay 1 dB under the maximum, and the average is turned down after a few loud seconds. If the sound rattles or crackles, turn it down.
- Lows under 200 Hz are filtered out, because the small speaker can't play them.
- **If Windows crashes while the driver starts,** the driver skips the next start, so it can't cause a crash loop.
- The microphones and the headphone jack don't work yet.

## Building it

**Not in this repo:** the audio firmware. It belongs to Qualcomm and the phone's maker. Our UEFI reads it from the phone's own storage at every start, and `SndFiles.h` holds the names, sizes and checksums it accepts.

**UEFI**

1. Add the Wi-Fi start first, as described in [wifi.md](wifi.md#building-it).
2. Copy the files from `uefi/sound/`, plus `glink.c`, `glink.h` and `snd.h` from `sound_driver/`, next to `BootManager.c`.
3. Run `python3 uefi/sound/patch.py snd1-4 <Mu-Silicium folder>`.

**Driver**

A signed one is on the [releases page](https://github.com/marcuskongjika/ahlo1-windows-on-arm/releases). To build it, set `WDK`, `SDK` and `MSVC` as explained in `sound_driver/build.sh` and run it. Then sign it like the [touch driver](touch.md#what-you-need). `sound.cmd` installs it and needs `devcon.exe` from the WDK next to it.

| Command | Does |
|---|---|
| `sound` | Installs it and plays a test sound. After that it starts with Windows |
| `sound log` | Saves the logs |
| `sound off` | Removes it |

## License

Our own code is MPL-2.0. The sound card part in `sound_driver/ms/` is Microsoft's simpleaudiosample, changed by us, under MS-PL. See [`LICENSES.md`](../sound_driver/LICENSES.md).
