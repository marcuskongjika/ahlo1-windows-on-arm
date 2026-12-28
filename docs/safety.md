# Safety rules

- **Slot B on this phone is empty.** Never run `fastboot set_active b`. It would probably brick the phone.
- **Never flash the `uefi` partition.** It is the phone's own firmware.
- A bad write to internal storage may not be recoverable. [Back up every partition first](install.md#2-back-it-up).
- In the boot menu, avoid **Mass Storage Mode** and **FFU Mode**. **Internal Storage** is only useful once Windows' boot files are on the phone.
- Never switch USB to host mode, or turn on the port's 5 V output, while a PC or charger is attached.
- The phone can't charge and power USB devices at the same time. In Windows, unplug the hub and wait 5 seconds before plugging in a charger, and never plug one in while Windows is frozen.
- After a test, keep the hub in until Android is fully up. The charging chip may keep its settings through a restart.
- Don't share Wi-Fi logs. They hold network names and addresses.
- Never share a full partition backup: it holds IMEI and calibration data. The [firmware downloads](firmware.md#stock-partitions) leave those partitions out. Built images contain the phone's device tree and boot arguments, so check those for your serial number first.
- Never relock the bootloader with changed partitions.
- Only use the [Reboot to Windows](reboot-app.md) app on this exact phone. It writes to fixed partitions.
- Never shut down the running audio processor (ADSP). It crashes the phone, see [speaker.md](speaker.md#good-to-know).
