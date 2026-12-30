// SPDX-License-Identifier: MPL-2.0
// What the full display driver (akatsuki/) needs from the rest of this driver
#pragma once
#define AHLO_HZ 60
extern BOOLEAN AhloFull;                // full driver, FALSE: display-only driver. Decided once per load

// The vertical sync comes from a 60 Hz timer. A finished flip is reported with the next one
typedef struct _EPI_VSYNC {
    const DXGKRNL_INTERFACE *Dxgk;
    PEX_TIMER Timer;
    ULONG Lines;
    volatile LONG Enabled, Notifies;
    volatile LONG64 CrtcAddress, Last;
    PVOID volatile Flip;
} EPI_VSYNC;
NTSTATUS AhloVsyncStart(EPI_VSYNC *V, const DXGKRNL_INTERFACE *Dxgk, ULONG Lines);
void AhloVsyncStop(EPI_VSYNC *V);
NTSTATUS AhloVsyncControl(EPI_VSYNC *V, BOOLEAN Enable);
NTSTATUS AhloVsyncLine(EPI_VSYNC *V, DXGKARG_GETSCANLINE *p);

typedef struct _EPI_WDDM EPI_WDDM;
// Registers of the display hardware for flips without a copy, not used yet
typedef struct _EPI_HW_RESOURCES { BOOLEAN MdpFound; PHYSICAL_ADDRESS MdpBase; ULONG MdpLength; } EPI_HW_RESOURCES;

// Switches of the original driver, fixed here: page tables per process, WDDM 2.2
extern ULONG g_EpiWddmMode, g_EpiWddmProfile, g_EpiWddmVersionOverride, g_EpiWddmDdiVersionOverride, g_EpiQai24, g_EpiCapsX;
// The GPU session of the original driver. There is none yet, the processor does all work
VOID EpiGpuSessionStop(ULONG Cause);
VOID EpiGpuSessionRequestStop(ULONG Cause);
BOOLEAN EpiGpuSessionQuiesced(VOID);
NTSTATUS EpiGpuWddmWarmRestart(VOID);

// gpulink.cxx: the GPU copies finished pictures to the screen
BOOLEAN AhloGpuShow(ULONG64 VideoPa, ULONG64 VideoBytes, ULONG64 Offset, ULONG64 ScreenPa, ULONG Bytes);
void AhloGpuMeet(ULONG64 VideoPa, ULONG64 VideoBytes, ULONG64 ScreenPa, ULONG Bytes);
void AhloGpuForget(void);
extern volatile LONG AhloGpuCopies, AhloGpuFailed, AhloCpuCopies;
extern volatile LONG64 AhloGpuTime, AhloCpuTime;
