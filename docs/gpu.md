# Graphics

Programs can use the phone's graphics chip (Adreno 613) in Windows 11. **Works since 30 December 2026:** Vulkan, OpenGL and Direct3D 11, for ARM64 programs and for normal x64 PC programs.

**The Windows desktop is drawn by the GPU too,** through its own display driver, see [The desktop](#the-desktop).

It isn't in a release yet. The UEFI image contains Qualcomm's GPU firmware, so for now you have to [build it](#building-it) with the firmware from your own phone.

## How it works

1. **The UEFI starts the GPU** before Windows: supplies, clocks, the GPU's own memory protection (SMMU), the command processor and its firmware. The phone's secure firmware checks one part, the "zap shader", and lets the GPU leave secure mode. Then it draws a test picture, checks the pixels, and leaves a page of notes in 2 MB of reserved memory at `0x83800000`. All of it takes about 0.3 s.
2. **The Windows driver takes over** from that page. It only touches the GPU if the page is intact and the power bits say the GPU is on, because a wrong access freezes the phone. It hands out memory, sends command lists, and waits for them.
3. **Mesa's Turnip is the Vulkan driver.** It got a small Windows part that talks to the kernel driver.
4. **OpenGL and Direct3D run on top of Vulkan,** with Mesa's Zink and with DXVK.

| Program uses | Goes through |
|---|---|
| Vulkan | Turnip → `ahlogpu.sys` → GPU |
| OpenGL | Zink → Turnip → `ahlogpu.sys` → GPU |
| Direct3D 8 to 11 | DXVK → Turnip → `ahlogpu.sys` → GPU |

Only Direct3D 11 was tested. The finished picture is copied into the window by the processor, so drawing in a window is slower than the GPU itself.

## Measured

| | |
|---|---|
| Filling with one colour | 1335 million pixels per second, at 340 MHz |
| Vulkan cube, 512 x 512, no window | About 615 frames per second |
| The same cube in a window | 150 to 197 frames per second |
| Windows driver | More than 2000 jobs in a run, no faults |

## How it got there

Each step was a start with `fastboot boot`. Nothing was flashed.

| Step | Result |
|---|---|
| First image | Stopped early in the UEFI. The GPU's registers were already in the memory map, and adding them again is an error |
| Second | The check for that was too strict |
| Third | **The GPU drew the Windows logo.** Switching it off afterwards **crashed the phone** (crashdump) |
| Fourth, without switching it off | Everything works, and the phone restarts normally |
| The Windows driver's core, run in the UEFI | 5000 jobs next to running Wi-Fi and sound |
| First Windows driver | Works. Vulkan crashed: Mesa reads the CPU's cache line size with an instruction that Windows doesn't allow |
| With that fixed | **The cube spins in Windows** |
| OpenGL and Direct3D 11 | A dry run on a PC found two missing pieces in Turnip: it didn't say that it can draw into Windows' windows, and it promised a wait function that doesn't exist there. After that **all four tests worked the first time** |

## Good to know

- **Never switch the GPU off.** That crashed the phone. It stays on until the restart.
- **Only administrators and Windows' window manager (DWM) can use it,** because every program could read the others' memory on the GPU.
- After a hang, the GPU stays off for programs until the phone restarts.
- The driver asks the GPU if it is done instead of waiting for an interrupt.
- DXVK normally wants several viewports at once. This GPU has one, and the patch makes that optional. A program that really uses several draws wrongly.
- The DLLs have to be in the program's folder. `vulkan-1.dll` in `gfx` is a small stand-in for the normal Vulkan loader, for one program and one GPU.

## Building it

**1. UEFI**

Copy three files from `/vendor/firmware` of the phone to a folder on the PC, with root: `a630_sqe.fw`, `gen6_3_26_0_zap.mdt` and `gen6_3_26_0_zap.b01`. Then follow [Building](building.md#uefi) and give `setup.sh` that folder as the third path:

```sh
bash uefi/setup.sh PATH_TO_MU_SILICIUM PATH_TO_BUILD_FILES PATH_TO_GPU_FIRMWARE
```

Only the tested version of these files is accepted. **Don't share the finished image,** it contains them. With `GPU_TEST=1` in front, it becomes a test image that starts everything, tests the GPU, writes `gpu.txt` next to the other logs, and restarts to Android.

Start it with `fastboot boot`, or put it into the one-tap [app](reboot-app.md#building-it). The app on the releases page still has the image without the GPU.

**2. Driver**

Set `WDK`, `SDK` and `MSVC` as explained in `gpu_driver/build.sh` and run it. Then sign it like the [touch driver](touch.md#what-you-need). `gpu_driver/test/pc.sh` tests the core on a PC against a pretend GPU.

**3. Vulkan, OpenGL, Direct3D**

```sh
LLVM_MINGW=PATH bash graphics/build.sh WORK_FOLDER
```

It gets Mesa and DXVK at the tested versions, adds the patches, and puts everything into `graphics/out`.

**4. On the phone**

Put the signed driver, `gpu.cmd`, `devcon.exe` and the contents of `graphics/out/gpu` into one folder. `graphics/out/gfx` is on its own. In an admin cmd:

| Command | Does |
|---|---|
| `gpu` | Installs the driver, tests it, and shows the cube |
| `gpu demo` | Only the test and the cube |
| `gpu off` | Removes the driver |
| `gfx` | Tests OpenGL and Direct3D 11, each as ARM64 and x64. `0` means it works |

## The desktop

For Windows to draw its desktop with the GPU, it needs a real display driver (WDDM). In order:

| Step | State |
|---|---|
| 1. A display-only driver: the same picture, through its own driver | **Works** |
| 2. A full display driver (WDDM 2.2) that still draws with the processor | **Works,** but slower than step 1 |
| 3. The same with the GPU, using the parts above | **Works,** with files copied by hand |
| 4. Speed, and the GPU for normal programs | Next |

### The display-only driver

[`display_driver/`](../display_driver/) is Microsoft's KMDOD sample with a few changes. It takes over the screen that the UEFI set up and copies every changed part of the desktop into it. In the first test: 1080x2408, 2,277 updates in about two minutes, none failed, 1.9 ms each on average.

What it took:

- **The device needs a hardware resource in ACPI.** Windows asks for the resources first, and a device without any never becomes the owner of the boot screen. The driver then gets an empty screen, 0x0. With the display controller's registers in `_CRS` it works, and Windows switches its Basic Display driver off by itself.
- **Drawing has to finish before the call returns.** The sample hands every second update to another thread and reports it later. That needs an interrupt, which this device doesn't have.

**Safe to try:** the device is only in [`DSDT_Disp.asl`](../acpi/DSDT_Disp.asl), so only an image with that table uses the driver. With any other image, Windows uses its own Basic Display driver. The driver also gives up after two starts without a confirmed picture. Its log is `C:\ahlo_log\disp_N.txt`, a new one for every start.

### The full driver

The same `ahlodisp.sys` is also a full WDDM 2.2 driver, with `ahloumd.dll` as the part that programs load. It is the driver of [Akatsuki](https://github.com/frost-1256/akatsuki), fitted to this phone. Desktop, taskbar and Task Manager draw through it: 1,052 updates in the first two and a half minutes, no errors, no resets.

On its own it is **slower than step 1,** because the processor still draws everything and every update copies the whole screen. The point of this step is that Windows accepts the driver.

What it took:

- **No interrupt is needed.** A 60 Hz timer reports the vertical sync, and finished work is reported from a normal thread. Windows only checks that such a report comes at a high enough interrupt level.
- **A DLL for Windows on ARM marked "subsystem 10.0" needs a load config table.** Without one it fails with error 193, the desktop never draws, and the screen stays black after the boot animation. Marked 6.0 it loads.
- **Never swap the full driver while it runs.** `disp` switches it off first and asks for a restart.

**One try:** if the picture isn't good for 30 seconds in a row, the next start uses the display-only driver. `disp simple` chooses that one from the beginning.

### Drawing with the GPU

Windows' window manager (DWM) draws the desktop with Direct3D 11. `ahloumd.dll` now hands it to a second DLL that turns those calls into Vulkan:

DWM → `ahloumd.dll` → `epiumd_vk.dll` → Turnip → `ahlogpu.sys` → GPU

`epiumd_vk.dll` is Akatsuki's too, and it uses [dxbc-spirv](https://github.com/doitsujin/dxbc-spirv) for the shaders. The same moving window on the phone, one after the other without a restart, two runs each:

| | Processor | GPU |
|---|---|---|
| Pictures per second | 23 to 24 | **49 to 51** |
| Typical time for one picture | 51 ms | **28 ms** |
| Processor time DWM needs for a run of about 7 seconds | 31 to 32 s | **1.2 to 1.4 s** |

Before, drawing kept four to five of the eight cores busy. In a test with 12 windows off the screen, every pixel is correct, and a full screen takes about 14 ms instead of 84 ms.

What it took:

- **Never lock pages of the display driver's video memory.** Windows moves that memory around and waits forever for locked pages. DWM hung in the kernel and the phone could not even shut down. Now the display driver tells the GPU driver where its memory is, and nothing gets locked.
- **The GPU has to follow when Windows moves a picture.** After a normal start the desktop flickered black: Windows had moved one of the three screen buffers, and the GPU kept drawing into the old place. The driver now checks the place before every job. In both starts since then one buffer moved, and the flicker is gone.
- **`CP_MEMCPY` hangs this GPU.** The copy to the screen uses the 2D engine instead, with the same commands as Turnip. The GPU does that copy now, about 12 ms each, and that should get faster.
- **Only screen surfaces belong in the 64 MB of video memory.** Everything else is in normal memory.
- **Windows updates can trip the safety check.** An update screen is almost black, so the start counts as a bad one and the next start uses the display-only driver.
- **A changed driver needs a higher `DriverVer`.** With the same number Windows keeps using the old file.

**If the GPU test at the start fails,** DWM draws with the processor as before.

Not done yet: an installer, and normal programs. Direct3D programs still draw with the processor unless they are on the list below.

### Trying it

Build the image with `DISPLAY_TEST=1` in front of `setup.sh` (needs `iasl`), build the driver with `display_driver/build.sh`, sign it like the others, and run `disp` in an admin cmd. The full driver starts with the next boot of that image. `disp off` removes it. `disp` also turns off sleep and the screen timeout.

For the GPU, also build `epiumd_vk.dll`, after `graphics/build.sh` and with the same work folder:

```sh
LLVM_MINGW=PATH WDK=PATH SDK=PATH bash display_driver/build_d3d11.sh WORK_FOLDER
```

1. Install the [GPU driver](#building-it) and the full display driver.
2. Copy `epiumd_vk.dll` to `C:\Windows\System32` and `vulkan_freedreno.dll` (ARM64) to `C:\Program Files\AhloDisp`.
3. Run `display_driver/test/d3d11_test.exe` with `VkApps=d3d11_test.exe` in the file from the next step. It has to end with `ALL GOOD`.
4. Put this into `C:\ProgramData\AhloDisp\umd.cfg` and restart. `VkApps=none` goes back to the processor.

```ini
[umd]
VkApps=dwm.exe
```

`display_driver/test/desktop_speed.exe FILE` moves a window for 6 seconds and writes the speed to `FILE`.

Others have done this on related chips: [Akatsuki](https://github.com/frost-1256/akatsuki) on the Adreno 642L and [topaz-woa](https://github.com/MakrSas/topaz-woa) on the Adreno 610.

## License

The code here is MPL-2.0. The Mesa patch is MIT and the DXVK patch is zlib, like the projects they are for. See the `LICENSES.md` files in [`gpu_driver/`](../gpu_driver/LICENSES.md), [`graphics/`](../graphics/LICENSES.md) and [`display_driver/`](../display_driver/LICENSES.md), which is partly MS-PL and MIT.
