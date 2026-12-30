// SPDX-License-Identifier: MPL-2.0
// Vertical sync by timer, and the places where the GPU will be connected
#include "bdd.hxx"
#include "akatsuki/epi_wddm.hxx"

BOOLEAN AhloFull;
ULONG g_EpiWddmMode = 1, g_EpiWddmProfile = EPI_WDDM_PROFILE_GPUMMU, g_EpiWddmVersionOverride, g_EpiWddmDdiVersionOverride, g_EpiQai24, g_EpiCapsX;

VOID EpiGpuSessionStop(ULONG) {}
VOID EpiGpuSessionRequestStop(ULONG) {}
VOID EpiGpuSessionWake() {}
BOOLEAN EpiGpuSessionQuiesced(VOID) { return TRUE; }
NTSTATUS EpiGpuWddmWarmRestart(VOID) { return STATUS_NOT_FOUND; }

static BOOLEAN Report(PVOID Context)
{
    EPI_VSYNC *v = (EPI_VSYNC *)Context;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA n = {};

    if (!v->Enabled) return FALSE;
    n.InterruptType = DXGK_INTERRUPT_CRTC_VSYNC;
    n.CrtcVsync.VidPnTargetId = 0;
    n.CrtcVsync.PhysicalAddress.QuadPart = InterlockedCompareExchange64(&v->CrtcAddress, 0, 0);
    v->Dxgk->DxgkCbNotifyInterrupt(v->Dxgk->DeviceHandle, &n);
    v->Dxgk->DxgkCbQueueDpc(v->Dxgk->DeviceHandle);
    InterlockedIncrement(&v->Notifies);
    return TRUE;
}

static VOID Tick(PEX_TIMER, PVOID Context)
{
    EPI_VSYNC *v = (EPI_VSYNC *)Context;
    BOOLEAN done;

    if (!v->Enabled) return;
    InterlockedExchange64(&v->Last, (LONG64)AhloMicroseconds());
    v->Dxgk->DxgkCbSynchronizeExecution(v->Dxgk->DeviceHandle, Report, v, 0, &done);
}

NTSTATUS AhloVsyncStart(EPI_VSYNC *V, const DXGKRNL_INTERFACE *Dxgk, ULONG Lines)
{
    RtlZeroMemory(V, sizeof *V);
    V->Dxgk = Dxgk;
    V->Lines = Lines;
    V->Timer = ExAllocateTimer(Tick, V, EX_TIMER_HIGH_RESOLUTION);
    return V->Timer ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

void AhloVsyncStop(EPI_VSYNC *V)
{
    InterlockedExchange(&V->Enabled, 0);
    if (V->Timer) ExDeleteTimer(V->Timer, TRUE, TRUE, NULL);
    V->Timer = NULL;
}

NTSTATUS AhloVsyncControl(EPI_VSYNC *V, BOOLEAN Enable)
{
    if (!V->Timer) return STATUS_NOT_SUPPORTED;
    if (InterlockedExchange(&V->Enabled, Enable ? 1 : 0) == (Enable ? 1 : 0)) return STATUS_SUCCESS;
    if (Enable) ExSetTimer(V->Timer, -10000000ll / AHLO_HZ, 10000000ll / AHLO_HZ, NULL);
    else ExCancelTimer(V->Timer, NULL);
    return STATUS_SUCCESS;
}

NTSTATUS AhloVsyncLine(EPI_VSYNC *V, DXGKARG_GETSCANLINE *p)
{
    if (p->VidPnTargetId != 0) return STATUS_INVALID_PARAMETER;
    ULONG64 t = (AhloMicroseconds() - (ULONG64)V->Last) % (1000000 / AHLO_HZ);
    ULONG line = (ULONG)(t * (V->Lines + V->Lines / 20) * AHLO_HZ / 1000000);
    p->InVerticalBlank = line >= V->Lines;
    p->ScanLine = line >= V->Lines ? V->Lines : line;
    return STATUS_SUCCESS;
}
