// SPDX-License-Identifier: MPL-2.0
// Counters of the full driver, as text in the log
static VOID EpiWddmWriteTrace(_Inout_ EPI_WDDM* W)
{
    const EPI_WDDM_TRACE* t = &W->T;
    char s[330];
    int n = 0;

    W->T.Writes++;
    for (ULONG i = 0; i < EpiDdiCount && n >= 0 && n < (int)sizeof s - 20; i++)
        if (t->Ddi[i]) { int m = _snprintf(s + n, sizeof s - 1 - n, " %lu:%lu", i, t->Ddi[i]); if (m < 0) break; n += m; }
    s[n] = 0;
    AhloLog("calls%s", s);
    AhloLog("failed %lu (last call %lu, 0x%08lx), questions 0x%08lx 0x%08lx, unknown %lu", t->FailCount, t->LastFailDdi, t->LastFailStatus,
            t->QaiMask, t->QaiMaskHi, t->QaiUnknownCount);
    AhloLog("fences sent %lu done %lu, finished %lu, preempted %lu, full %lu, notify failed %lu, resets %lu/%lu, vsyncs %ld, worker at %lu loop %lu",
            t->LastSubmitFence, t->LastDoneFence, t->DmaCompleted, t->Preempted, t->QueueFull, t->NotifyFail, t->Resets, t->EngineResets,
            W->Vsync->Notifies, t->WorkerPhase, t->WorkerLoops);
    AhloLog("presents: blt %lu flip %lu fill %lu other %lu no buffer %lu; flips %lu (planes %lu/%lu) without surface %lu, segment %lu", t->PresentBlt, t->PresentFlip,
            t->PresentColorFill, t->PresentOther, t->PresentNoDma, t->Flips, t->FlipMpo, t->FlipMpo2, t->FlipNoAlloc, t->LastFlipSeg);
    AhloLog("shown: %lu copies, %lu skipped, longest %lu us; blts %lu bad %lu on screen %lu hidden %lu, longest %lu us", t->ScanCopies, t->ScanSkipped, t->ScanMaxUs,
            g_EpiPblt.Runs, g_EpiPblt.RunBad, g_EpiPblt.FbRuns, g_EpiPblt.FbHidden, g_EpiPblt.MaxUs);
    AhloLog("to the screen: GPU %ld, average %lld us, failed %ld; processor %ld, average %lld us", AhloGpuCopies, AhloGpuTime / (AhloGpuCopies ? AhloGpuCopies : 1),
            AhloGpuFailed, AhloCpuCopies, AhloCpuTime / (AhloCpuCopies ? AhloCpuCopies : 1));
    AhloLog("surfaces %lu (most %lu), %lu KB, refused %lu; paging %lu, page table changes %lu bad %lu/%lu, errors %lu (0x%lx, 0x%08lx), missed %lu, ambiguous %lu, rejected %lu",
            t->AllocLive, t->AllocMax, t->AllocBytesLive / 1024, t->AllocBadData, t->PagingBuffers, t->PtUpdates, t->PtBad, t->PtPaBad, t->PagingError,
            (ULONG)W->PagingErrorMask, W->PagingFirstStatus, t->PagingVaMiss, W->PagingAmbiguous, W->PagingRejected);
    AhloLog("picture: active %lu visible %lu, %lu of %lu points lit, %lu of %lu lit in the source, %lu differ, changed %lu times", W->Frame.Active, W->Frame.Visible,
            W->Frame.NonBlack, W->Frame.Samples, W->Frame.PrimaryNonBlack, W->Frame.PrimarySamples, W->Frame.PrimaryDiffer, W->Frame.HashChanges);
}
