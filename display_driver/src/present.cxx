// SPDX-License-Identifier: MPL-2.0
// Draws the changed parts of the desktop into the screen memory that the UEFI set up.
// Always finishes before it returns: a "finished" message later would need an interrupt, and this device has none.
#include "bdd.hxx"
#include "copy.h"

NTSTATUS AhloPresent(BYTE *Dst, UINT DstPitch, UINT Width, UINT Height, CONST DXGKARG_PRESENT_DISPLAYONLY *p)
{
    ULONG64 start = AhloMicroseconds();
    ULONG bytes = 0;

    if (p->Pitch < (LONG)(Width * 4)) return STATUS_INVALID_PARAMETER;
    PMDL mdl = IoAllocateMdl(p->pSource, (ULONG)p->Pitch * (Height - 1) + Width * 4, FALSE, FALSE, NULL);
    if (!mdl) return STATUS_INSUFFICIENT_RESOURCES;
    __try {
        MmProbeAndLockPages(mdl, (ULONG_PTR)p->pSource <= (ULONG_PTR)MM_USER_PROBE_ADDRESS ? UserMode : KernelMode, IoReadAccess);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        NTSTATUS s = GetExceptionCode();
        IoFreeMdl(mdl);
        return NT_SUCCESS(s) ? STATUS_ACCESS_VIOLATION : s;
    }
    const BYTE *src = (const BYTE *)MmGetSystemAddressForMdlSafe(mdl, NormalPagePriority | MdlMappingNoExecute | MdlMappingNoWrite);
    if (src) {
        for (ULONG i = 0; i < p->NumMoves; i++) {
            CONST RECT *r = &p->pMoves[i].DestRect;
            bytes += AhloCopyRect(Dst, DstPitch, src, (UINT)p->Pitch, Width, Height, r->left, r->top, r->right, r->bottom);
        }
        for (ULONG i = 0; i < p->NumDirtyRects; i++) {
            CONST RECT *r = &p->pDirtyRect[i];
            bytes += AhloCopyRect(Dst, DstPitch, src, (UINT)p->Pitch, Width, Height, r->left, r->top, r->right, r->bottom);
        }
        __dsb(_ARM64_BARRIER_SY);
    }
    MmUnlockPages(mdl);
    IoFreeMdl(mdl);
    if (!src) return STATUS_INSUFFICIENT_RESOURCES;
    AhloDrawn(bytes, AhloMicroseconds() - start, STATUS_SUCCESS);
    return STATUS_SUCCESS;
}
