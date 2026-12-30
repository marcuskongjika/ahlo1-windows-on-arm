// SPDX-License-Identifier: MPL-2.0
// Lets the GPU driver (ahlogpu.sys) copy finished pictures to the screen. Without it the processor does it as before.
// Only called at PASSIVE_LEVEL, by the worker thread and at the stop
#include "bdd.hxx"
#include "ahlogpu_kernel.h"

volatile LONG AhloGpuCopies, AhloGpuFailed, AhloCpuCopies;
volatile LONG64 AhloGpuTime, AhloCpuTime;
static BOOLEAN Told;
static ULONG64 NextTry;

static NTSTATUS Ask(ULONG Code, PVOID Data, ULONG Bytes)
{
    UNICODE_STRING name = RTL_CONSTANT_STRING(AHLOGPU_DEVICE_NAME);
    PFILE_OBJECT file;
    PDEVICE_OBJECT dev;
    KEVENT done;
    IO_STATUS_BLOCK io;
    NTSTATUS s = IoGetDeviceObjectPointer(&name, FILE_READ_DATA | FILE_WRITE_DATA, &file, &dev);

    if (!NT_SUCCESS(s)) return s;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    PIRP irp = IoBuildDeviceIoControlRequest(Code, dev, Data, Bytes, Data, Bytes, TRUE, &done, &io);
    if (irp)
    {
        IoGetNextIrpStackLocation(irp)->FileObject = file;
        s = IoCallDriver(dev, irp);
        if (s == STATUS_PENDING)
        {
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
            s = io.Status;
        }
    }
    else s = STATUS_INSUFFICIENT_RESOURCES;
    ObDereferenceObject(file);
    return s;
}

static NTSTATUS Tell(ULONG64 VideoPa, ULONG64 VideoBytes, ULONG64 ScreenPa, ULONG Bytes)
{
    ahlogpu_k_video v = { VideoPa, VideoBytes, ScreenPa, (Bytes + PAGE_SIZE - 1) & ~(ULONG64)(PAGE_SIZE - 1) };
    NTSTATUS s = Ask(IOCTL_AHLOGPU_K_VIDEO, &v, sizeof v);

    Told = NT_SUCCESS(s);
    return s;
}

// Programs can only draw into the video memory once the GPU driver knows it, so this happens as early as possible: once a second
// until it works. Called by the worker thread
void AhloGpuMeet(ULONG64 VideoPa, ULONG64 VideoBytes, ULONG64 ScreenPa, ULONG Bytes)
{
    static ULONG64 next;
    ULONG64 t = AhloMicroseconds();

    if (Told || t < next) return;
    next = t + 1000000;
    if (NT_SUCCESS(Tell(VideoPa, VideoBytes, ScreenPa, Bytes))) AhloLog("GPU: knows the video memory");
}

// TRUE: the picture is on the screen
BOOLEAN AhloGpuShow(ULONG64 VideoPa, ULONG64 VideoBytes, ULONG64 Offset, ULONG64 ScreenPa, ULONG Bytes)
{
    ULONG64 t = AhloMicroseconds();

    if (t < NextTry) return FALSE;
    for (int round = 0; ; round++)
    {
        ahlogpu_k_show show = { Offset, Bytes, 0 };
        NTSTATUS s = Ask(IOCTL_AHLOGPU_K_SHOW, &show, sizeof show);

        if (NT_SUCCESS(s))
        {
            InterlockedIncrement(&AhloGpuCopies);
            InterlockedAdd64(&AhloGpuTime, (LONG64)(AhloMicroseconds() - t));
            return TRUE;
        }
        // A GPU driver that has just started does not know the memory yet
        if (s == STATUS_DEVICE_NOT_READY && round == 0)
        {
            s = Tell(VideoPa, VideoBytes, ScreenPa, Bytes);
            AhloLog("GPU: told about the video memory, 0x%08lx", s);
            if (NT_SUCCESS(s)) continue;
        }
        if (InterlockedIncrement(&AhloGpuFailed) <= 20) AhloLog("GPU: cannot copy to the screen, 0x%08lx", s);
        NextTry = AhloMicroseconds() + 3000000;     // the processor does it for the next 3 seconds
        return FALSE;
    }
}

// Before the video memory is freed
void AhloGpuForget(void)
{
    ahlogpu_k_video v = {};

    if (Told) AhloLog("GPU: forgets the video memory, 0x%08lx", Ask(IOCTL_AHLOGPU_K_VIDEO, &v, sizeof v));
    Told = FALSE;
}
