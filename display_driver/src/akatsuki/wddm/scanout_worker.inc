// SPDX-License-Identifier: MIT
// Portions Copyright (c) Microsoft Corporation. See ../LICENSE-ROS-MIT.txt and ../epi_wddm.cxx.
// Included by ../epi_wddm.cxx in declaration order.
// W-4a: clean VidMem source lines before GPU scanout using the worker's batch MDL (no IPI, 0 stack).
static VOID EpiW4aCleanVidMem(_In_ EPI_WDDM* W, _In_ PUCHAR Base, ULONG Bytes)
{
    PMDL mdl = W->MapMdl[0];
    if (mdl == NULL) { return; }
    const ULONG maxChunk = (EPI_BATCH_PAGES - 1UL) * PAGE_SIZE; // leaves room for non-page-aligned end
    while (Bytes != 0)
    {
        const ULONG chunk = (Bytes < maxChunk) ? Bytes : maxChunk;
        MmInitializeMdl(mdl, Base, chunk);
        MmBuildMdlForNonPagedPool(mdl);
        KeFlushIoBuffers(mdl, FALSE, TRUE);
        Base += chunk;
        Bytes -= chunk;
    }
    KeMemoryBarrier();
}
#define EpiW4aCleanVidMem(Base, Bytes) EpiW4aCleanVidMem(W, (Base), (Bytes))
#include "../epi_w4a_worker.inc"
#undef EpiW4aCleanVidMem
#include "../epi_w4b.inc"

// Scanout: try W-4a GPU 2D blit for VidMem primaries, falling back to CPU RtlCopyMemory to the UEFI framebuffer.
static VOID EpiWddmScanout(_Inout_ EPI_WDDM* W)
{
    EpiW4bService(W);
    const LONG s1 = ReadAcquire(&W->FlipSeq);
    if ((s1 & 1) != 0) { return; }   // writer active: its DPC wakes us again
    const BOOLEAN force = (InterlockedExchange(&W->ScanForce, 0) != 0) ? TRUE : FALSE;
    if (s1 == W->ScanDoneSeq && (!force || s1 == 0)) { return; }
    const UINT source = W->Flip.Source;
    const UINT segment = W->Flip.Segment;
    const LONGLONG address = W->Flip.Address;
    const ULONG width = W->Flip.Width, height = W->Flip.Height, pitch = W->Flip.Pitch;
    KeMemoryBarrier();
    if (ReadAcquire(&W->FlipSeq) != s1) { return; }
    if (s1 == W->ScanDoneSeq) { W->Frame.Rescans++; }
    W->ScanDoneSeq = s1;

    BOOLEAN copied = FALSE;
    BOOLEAN directFlip = FALSE;
    const ULONGLONG bytes = (ULONGLONG)pitch * height;
    // Section 9.21.93: a shared CPU-visible primary lives in the aperture segment; map it through the PFN table.
    PMDL apMdl = NULL;
    PVOID apBase = NULL;
    PUCHAR apSrc = NULL;
    if (segment == EPI_WDDM_SEG_APERTURE && width != 0 && height != 0 && pitch >= width * 4ULL && bytes <= MAXULONG)
    {
        apSrc = EpiMapAperture(W, address, (SIZE_T)bytes, &apMdl, &apBase);
        if (apSrc != NULL) { EPI_COUNT(W, ApScan); } else { EPI_COUNT(W, ApScanFail); }
    }
    if (apSrc != NULL || (segment == EPI_WDDM_SEG_VIDMEM && width != 0 && height != 0 && pitch >= width * 4ULL &&
        address >= 0 && (ULONGLONG)address <= W->VidMemSize && bytes <= W->VidMemSize - (SIZE_T)address))
    {
        const LONGLONG t0 = KeQueryPerformanceCounter(NULL).QuadPart;
        KeWaitForSingleObject(&W->ScanLock, Executive, KernelMode, FALSE, NULL);
        CURRENT_BDD_MODE* m = EpiScanMode(W, source);
        if (m != NULL)
        {
            const ULONG rows = min(height, m->DispInfo.Height);
            ULONG rowBytes = min(width, m->DispInfo.Width) * 4;
            rowBytes = min(rowBytes, m->DispInfo.Pitch);
            PUCHAR dst = static_cast<PUCHAR>(m->FrameBuffer.Ptr);
            if (apSrc == NULL && segment == EPI_WDDM_SEG_VIDMEM && address >= 0 && (ULONGLONG)address <= MAXULONG)
            {
                directFlip = EpiW4bScanout(W, address, width, height, pitch,
                                           dst, m->DispInfo.Width, m->DispInfo.Height, m->DispInfo.Pitch);
            }
            BOOLEAN shown = TRUE;
            if (!directFlip)
            {
                BOOLEAN gpuDone = FALSE;
                if (apSrc == NULL && segment == EPI_WDDM_SEG_VIDMEM && address >= 0 && (ULONGLONG)address <= MAXULONG)
                {
                    gpuDone = EpiW4aScanout(W, (ULONG)address, width, height, pitch,
                                            dst, m->DispInfo.Width, m->DispInfo.Height, m->DispInfo.Pitch);
                }
                if (!gpuDone && apSrc == NULL && pitch == m->DispInfo.Pitch && width == m->DispInfo.Width && height == m->DispInfo.Height)
                {
                    gpuDone = AhloGpuShow((ULONG64)W->VidMemPa.QuadPart, W->VidMemSize, (ULONG64)address, (ULONG64)m->DispInfo.PhysicAddress.QuadPart, pitch * height);
                }
                if (!gpuDone)
                {
                    const ULONG64 start = AhloMicroseconds();
                    const PUCHAR src = (apSrc != NULL) ? apSrc : W->VidMem + address;
                    for (ULONG y = 0; y < rows; ++y)
                    {
                        RtlCopyMemory(dst + (SIZE_T)y * m->DispInfo.Pitch, src + (SIZE_T)y * pitch, rowBytes);
                    }
                    InterlockedIncrement(&AhloCpuCopies);
                    InterlockedAdd64(&AhloCpuTime, (LONG64)(AhloMicroseconds() - start));
                }
                if (W->W4b.Active && W->W4b.CurrentPa != W->W4b.BootFbPa)
                {
                    shown = EpiW4bRestoreBootFb(W, NULL, 1);
                }
            }
            // The MDP still reads the old primary: the copy is not on the screen. Try again with the next wake (1 s at the
            // latest). The address below is reported all the same, or dxgkrnl would wait for this flip forever.
            if (!shown) { InterlockedExchange(&W->ScanForce, 1); }
            copied = shown;
        }
        KeSetEvent(&W->ScanLock, 0, FALSE);
        if (copied)
        {
            LARGE_INTEGER f;
            const LONGLONG t1 = KeQueryPerformanceCounter(&f).QuadPart;
            const ULONG us = f.QuadPart ? (ULONG)((t1 - t0) * 1000000 / f.QuadPart) : 0;
            if (us > W->T.ScanMaxUs) { InterlockedExchange(&EPI_T(W, ScanMaxUs), (LONG)us); }
        }
    }
    EpiUnmapAperture(apMdl, apBase);
    if (copied) { EPI_COUNT(W, ScanCopies); } else { EPI_COUNT(W, ScanSkipped); }
    if (!directFlip) { InterlockedExchange64(&W->Vsync->CrtcAddress, address); }   // else the VSync that latches it
}

// Reads a grid of framebuffer pixels back (and the same grid of the primary) so that what is on the panel can be
// checked without looking at it. Thumb: optional copy of the framebuffer samples, ThumbCount entries.
static VOID EpiWddmProbeFrame(_Inout_ EPI_WDDM* W, _Out_writes_opt_(ThumbCount) ULONG* Thumb, ULONG ThumbCount)
{
    KeWaitForSingleObject(&W->ScanLock, Executive, KernelMode, FALSE, NULL);
    EPI_FRAME_DIAG* d = &W->Frame;
    d->Version = 1;
    d->Bytes = sizeof(*d);
    const CURRENT_BDD_MODE* m = W->Bdd->EpiModeMut(0);
    d->Active = (m != NULL && m->FrameBuffer.Ptr != NULL && m->Flags.FrameBufferIsActive && m->DispInfo.Pitch != 0) ? 1 : 0;
    d->Visible = (m != NULL && !m->Flags.SourceNotVisible) ? 1 : 0;
    if (d->Active)
    {
        d->FbPaLow = m->DispInfo.PhysicAddress.LowPart;
        d->FbPaHigh = (ULONG)m->DispInfo.PhysicAddress.HighPart;
        d->Width = m->DispInfo.Width;
        d->Height = m->DispInfo.Height;
        d->Pitch = m->DispInfo.Pitch;
        const UCHAR* fb = static_cast<const UCHAR*>(m->FrameBuffer.Ptr);
        const LONG seq = ReadAcquire(&W->FlipSeq);
        const LONGLONG at = W->Flip.Address;
        const ULONG pitch = W->Flip.Pitch;
        const UCHAR* primary = ((seq & 1) == 0 && W->Flip.Segment == EPI_WDDM_SEG_VIDMEM && W->Flip.Width == d->Width &&
                                W->Flip.Height == d->Height && at >= 0 && (ULONGLONG)at <= W->VidMemSize &&
                                (ULONGLONG)pitch * d->Height <= W->VidMemSize - (ULONGLONG)at) ? W->VidMem + at : NULL;
        KeMemoryBarrier();
        if (ReadAcquire(&W->FlipSeq) != seq) { primary = NULL; }
        ULONG n = 0, lit = 0, hash = 2166136261UL, primaryLit = 0, differ = 0;
        for (ULONG y = 0; y < d->Height; y += EPI_FRAME_STEP)
        {
            for (ULONG x = 0; x < d->Width; x += EPI_FRAME_STEP, ++n)
            {
                const ULONG v = *reinterpret_cast<const volatile ULONG*>(fb + (SIZE_T)y * d->Pitch + (SIZE_T)x * 4) & 0xFFFFFFUL;
                if (v != 0) { ++lit; }
                hash = (hash ^ v) * 16777619UL;
                if (Thumb != NULL && n < ThumbCount) { Thumb[n] = v; }
                if (primary != NULL)
                {
                    const ULONG q = *reinterpret_cast<const volatile ULONG*>(primary + (SIZE_T)y * pitch + (SIZE_T)x * 4) & 0xFFFFFFUL;
                    if (q != 0) { ++primaryLit; }
                    if (q != v) { ++differ; }
                }
            }
        }
        if (d->Probes != 0 && hash != d->Hash) { d->HashChanges++; }
        d->Probes++;
        d->Samples = n;
        d->NonBlack = lit;
        d->Hash = hash;
        if (lit != 0) { d->LitProbes++; }
        if (lit > d->MaxNonBlack) { d->MaxNonBlack = lit; }
        d->PrimarySamples = (primary != NULL) ? n : 0;
        d->PrimaryNonBlack = primaryLit;
        d->PrimaryDiffer = differ;
    }
    KeSetEvent(&W->ScanLock, 0, FALSE);
}

#include "../../trace.inc"

// The worker runs the DMA buffers of all processes. At the default priority 8 it competes with everything that starts
// at sign-in. 0: leave the priority alone. EpiGpuThreadPriority explains the setting.
static ULONG EpiWddmWorkerPriority(_In_ EPI_WDDM*) { return EpiGpuThreadPriority(1); }

static KSTART_ROUTINE EpiWddmWorker;
static VOID EpiWddmWorker(_In_ PVOID Context)
{
    EPI_WDDM* W = static_cast<EPI_WDDM*>(Context);
    LONG written = -1;
    ULONGLONG lastTrace = 0;
    const ULONG priority = EpiWddmWorkerPriority(W);
    if (priority != 0) { KeSetPriorityThread(KeGetCurrentThread(), static_cast<KPRIORITY>(priority)); }
    for (;;)
    {
        LARGE_INTEGER timeout;
        timeout.QuadPart = -10000000LL;   // 1 s
        W->T.WorkerPhase = 0;
        KeWaitForSingleObject(&W->WorkEvent, Executive, KernelMode, FALSE, &timeout);
        if (W->Exit) { break; }
        KIRQL irql;
        KeAcquireSpinLock(&W->QueueLock,&irql);
        if (W->ResetState) { KeReleaseSpinLock(&W->QueueLock,irql); continue; }
        KeClearEvent(&W->WorkerIdle);
        KeReleaseSpinLock(&W->QueueLock,irql);
        W->T.WorkerLoops++;
        if (const CURRENT_BDD_MODE* m = W->Bdd->EpiModeMut(0))
        {
            if (m->DispInfo.Pitch != 0) { AhloGpuMeet((ULONG64)W->VidMemPa.QuadPart, W->VidMemSize, (ULONG64)m->DispInfo.PhysicAddress.QuadPart, m->DispInfo.Pitch * m->DispInfo.Height); }
        }
        W->T.WorkerPhase = 1;
        EpiWddmRunQueue(W);
        W->T.WorkerPhase = 2;
        if (!W->ResetState) { EpiWddmScanout(W); }
        KeSetEvent(&W->WorkerIdle,0,FALSE);
        const ULONGLONG now = KeQueryInterruptTime();
        if (W->WatchThread == NULL && now - lastTrace >= 10000000ULL)
        {
            lastTrace = now;
            const LONG changes = W->Changes;
            if (changes != written)
            {
                written = changes;
                W->T.WorkerPhase = 3;
                EpiWddmWriteTrace(W);
            }
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

#include "../../watch.inc"

static KDEFERRED_ROUTINE EpiWddmFlipDpc;
static VOID EpiWddmFlipDpc(_In_ PKDPC Dpc, _In_opt_ PVOID Context, _In_opt_ PVOID A1, _In_opt_ PVOID A2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(A1);
    UNREFERENCED_PARAMETER(A2);
    EPI_WDDM* W = static_cast<EPI_WDDM*>(Context);
    KeSetEvent(&W->WorkEvent, 0, FALSE);
}
