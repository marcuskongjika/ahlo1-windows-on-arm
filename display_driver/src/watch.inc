// SPDX-License-Identifier: MPL-2.0
// Once a second, apart from the worker: looks at the picture, writes the log, tells the boot guard when the picture works
static KSTART_ROUTINE EpiWddmWatch;
static VOID EpiWddmWatch(_In_ PVOID Context)
{
    EPI_WDDM* W = static_cast<EPI_WDDM*>(Context);
    LONG written = -1;
    ULONG good = 0;
    BOOLEAN told = FALSE;

    for (ULONG second = 1; !W->Exit && !W->WatchExit; second++) {
        LARGE_INTEGER delay;
        delay.QuadPart = -10000000LL;
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
        if (W->Exit || W->WatchExit) break;
        if (InterlockedCompareExchange(&W->ResetState, 0, 0) == EpiSuspended) continue;
        if (!told || second % 10 == 0) EpiWddmProbeFrame(W, NULL, 0);
        if (!told) {
            good = AhloLit(W->Frame.Active && W->Frame.Visible, W->Frame.NonBlack, W->Frame.Samples) ? good + 1 : 0;
            if (AhloFullWorks(good, W->T.ScanCopies + g_EpiPblt.FbRuns)) { told = TRUE; AhloGuardWorks(); }
        }
        const LONG changes = W->Changes;
        if (changes != written && (second <= 5 || (second <= 60 && second % 5 == 0) || second % 60 == 0)) {
            written = changes;
            EpiWddmWriteTrace(W);
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

