# Memory map crash

On the first Windows attempt (2026-12-25), choosing the `UEFI: SanDisk` entry started Microsoft's boot program. It asked the UEFI for 512 KB, was given `0x80000000`-`0x8007FFFF`, and the first access failed with "Synchronous external abort".

That memory belongs to the hypervisor. The phone's own `uefiplat.cfg` says so (`UnusableDDRMemoryStartAddr = 0x80000000`, size `0x600000`), but not in its memory map section, so the new map missed it. Anything missing from the map is treated as free RAM.

Now reserved in `MemoryMapLib.c`:

| Start | Size | What |
|---|---|---|
| `0x80000000` | `0x600000` | Hypervisor |
| `0x80640000` | `0x1C0000` | Boot firmware RAM dump |
| `0x808E4000` | `0x1C000` | UEFI log, chip info |
| `0xA6000000` | `0xF00000` | Debug dump, boot firmware (was marked free) |
| `0xE9480000` | `0xB80000` | Start of the trusted apps area |

All 34 fixed `reserved-memory` regions in the device tree are now covered. That left about 2.2 GB for Windows, see below for how it became 3.2 GB.

**How it was traced:** the return addresses in the on-screen stack dump matched `AllocatePages` in the UEFI core, and the allocated range was in the dump.

## Getting 1 GB back

Windows first showed only 2.2 GB. Three large blocks were reserved to be safe, but Android's kernel uses them as normal RAM (`/proc/iomem`):

| Start | Size | Old name here |
|---|---|---|
| `0xA8000000` | 256 MB | Kernel |
| `0xC0000000` | 512 MB | MTE Reserved |
| `0x830000000` | 254 MB | HYP Reserved. The last 2 MB of the block (`0x83FE00000`) stay reserved |

test24 frees them. Before Windows starts, the UEFI writes every byte of them and reads it back, and a part that fails stays reserved. **Task Manager now shows 3.2 GB.**

## Random crashdumps in Windows Setup

test16 reached Setup once, then kept ending in Qualcomm crashdump mode. test17 compared the free RAM with Android's list and found **0 bad areas**, so extra RAM was not the cause. These crashes have not come back since `_CCA` was changed in test18, but that was never proven to be the reason.
