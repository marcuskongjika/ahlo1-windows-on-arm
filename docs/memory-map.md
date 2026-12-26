# Memory map crash

On the first Windows attempt (2026-12-25), choosing the `UEFI: SanDisk` entry started Microsoft's boot program. It asked our UEFI for 512 KB, was given `0x80000000`-`0x8007FFFF`, and the first access failed with "Synchronous external abort".

That memory belongs to the hypervisor. The phone's own `uefiplat.cfg` says so (`UnusableDDRMemoryStartAddr = 0x80000000`, size `0x600000`), but not in its memory map section, so our copy missed it. Anything missing from our map is treated as free RAM.

Now reserved in `MemoryMapLib.c`:

| Start | Size | What |
|---|---|---|
| `0x80000000` | `0x600000` | Hypervisor |
| `0x80640000` | `0x1C0000` | Boot firmware RAM dump |
| `0x808E4000` | `0x1C000` | UEFI log, chip info |
| `0xA6000000` | `0xF00000` | Debug dump, boot firmware (was marked free) |
| `0xE9480000` | `0xB80000` | Start of the trusted apps area |

All 34 fixed `reserved-memory` regions in the device tree are now covered. About 2.1 GB is left for Windows.

**How it was traced:** the return addresses in the on-screen stack dump matched `AllocatePages` in the UEFI core, and the allocated range was in the dump.

## Random crashdumps in Windows Setup

test16 reached Setup once, then kept ending in Qualcomm crashdump mode. test17 compared our free RAM with Android's list and found **0 bad areas**, so extra RAM was not the cause. We have not seen these crashes since `_CCA` was changed in test18, but we never proved that was the reason.
