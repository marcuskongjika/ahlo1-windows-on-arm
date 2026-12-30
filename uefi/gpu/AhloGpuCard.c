// SPDX-License-Identifier: MPL-2.0
// Ahlo 1 GPU for Windows: starts it, tests it, and leaves it running for the driver. AHLO_GPU_CHECK adds a test with the driver's own core
//
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/SimpleFileSystem.h>
#pragma clang diagnostic ignored "-Wunused-function"
#include "gpu.h"
#include "AhloGpuCard.h"

STATIC UINT32                (*mGpuMemoryType) (UINT64 Address);
STATIC EFI_BLOCK_IO_PROTOCOL  *mWtBoot;
#define AhloPartition(Start, Blocks) mWtBoot

#include "GpuBase.inc"
#include "GpuFw.h"
#include "GpuCore.inc"

VOID
AhloGpuClear (VOID)
{
  for (UINT32 i = 0; i < 1024; i++) {
    GpuSpot (GP_HAND)[i] = 0;
  }
  WtDsb ();
}

STATIC BOOLEAN
GpuIsRegister (IN UINT64 Address)
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR D;

  return !EFI_ERROR (gDS->GetMemorySpaceDescriptor (Address, &D)) && D.GcdMemoryType == EfiGcdMemoryTypeMemoryMappedIo && (D.Attributes & (EFI_MEMORY_UC | EFI_MEMORY_WC | EFI_MEMORY_WT | EFI_MEMORY_WB)) == EFI_MEMORY_UC;
}

STATIC VOID
GpuHand (VOID)
{
  volatile UINT32 *H   = GpuSpot (GP_HAND);
  UINT32           Sum = 0;

  AhloGpuClear ();
  H[G_MAGIC0]  = GP_MAGIC0;
  H[G_MAGIC1]  = GP_MAGIC1;
  H[G_VERSION] = 1;
  H[G_SELF]    = GP_HAND;
  H[G_CHIP]    = 0x06010300;
  H[G_WPTR]    = mGpuW;
  H[G_SPEED]   = mGpuSpeed;
  for (UINT32 i = 0; i < G_SUM; i++) {
    Sum += H[i] * (i + 1);
  }
  H[G_SUM] = Sum;
  WtDsb ();
}

STATIC CONST CHAR8 *
GpuAll (VOID)
{
  CONST CHAR8 *Sorry;

  if (!WtSave ("GPU: power")) { return "log not saved"; }
  if ((Sorry = GpuPowerUp ()) != NULL) { return Sorry; }
  if (!WtSave ("GPU: first question")) { return "log not saved"; }
  if ((Sorry = GpuAnswers ()) != NULL) { return Sorry; }
  if (!WtSave ("GPU: SMMU")) { return "log not saved"; }
  if ((Sorry = GpuWall ()) != NULL) { return Sorry; }
  if (!WtSave ("GPU: start commands")) { return "log not saved"; }
  if ((Sorry = GpuStart (mSqe, sizeof (mSqe))) != NULL) { return Sorry; }
  if ((Sorry = GpuUnlock (mZapMeta, sizeof (mZapMeta), mZapCode, sizeof (mZapCode))) != NULL) { return Sorry; }
  if (!WtSave ("GPU: work")) { return "log not saved"; }
  if ((Sorry = GpuWrites ()) != NULL) { return Sorry; }
  if ((Sorry = GpuDraws ()) != NULL) { return Sorry; }
  return GpuSpeed ();
}

// Whatever goes wrong here, Windows starts anyway, just without the GPU driver. The GPU is never switched off again: that crashed the phone
BOOLEAN
AhloGpuStart (IN VOID *Boot, IN UINT32 (*MemoryType)(UINT64))
{
  STATIC CONST UINT64 Register[] = { 0x181004, 0x3D00000, 0x3D90000, 0x3D9A000, 0x3DA0000, 0x3DAF000 };
  CONST CHAR8        *Sorry      = NULL;

  mWtBoot        = Boot;
  mGpuMemoryType = MemoryType;
  mWtZero        = WtUs ();
  Print (L"Starting the GPU...\n");
  WtLog ("AHLO GPU FOR WINDOWS build " AHLO_GPU_BUILD "\r\n");
  for (UINTN i = 0; i < ARRAY_SIZE (Register); i++) {
    if (!GpuIsRegister (Register[i])) {
      Sorry = "registers are not mapped";
    }
  }
  if (mGpuMemoryType (GP_POOL) != EfiReservedMemoryType || mGpuMemoryType (GP_POOL + GP_POOL_SIZE - 1) != EfiReservedMemoryType || mGpuMemoryType (GPU_ZAP) != EfiReservedMemoryType) {
    Sorry = "memory is not reserved";
  }
  if (Sorry == NULL && EFI_ERROR (gBS->LocateProtocol (&mWtScmGuid, NULL, (VOID **)&mWtScm))) {
    Sorry = "no secure protocol";
  }
  if (Sorry == NULL) {
    Sorry = GpuAll ();
  }
  if (Sorry == NULL) {
    GpuHand ();
  } else {
    AhloGpuClear ();
  }
  WtLog ("RESULT: %a\r\n", Sorry == NULL ? "ready for Windows" : Sorry);
  WtSave (Sorry == NULL ? "the GPU is ready for Windows" : "Windows without the GPU");
  if (Sorry != NULL) {
    Print (L"THE GPU DID NOT START: %a\n", Sorry);
    gBS->Stall (3000000);
  }
  return Sorry == NULL;
}

// After the real exit: is it still on?
VOID
AhloGpuAfterExit (VOID)
{
  volatile UINT32 *H = GpuSpot (GP_HAND);

  if (H[G_MAGIC0] != GP_MAGIC0) {
    return;
  }
  if ((MmioRead32 (GCC (0x81004)) & (BIT31 | BIT0)) == BIT0) {
    H[G_EXIT_CX]   = MmioRead32 (GCP (0x953C));
    H[G_EXIT_GX]   = MmioRead32 (GCP (0x905C));
    H[G_EXIT_CORE] = MmioRead32 (GCP (0x90A8));
    H[G_EXIT_VOTE] = MmioRead32 (GCP (0x7000));
  }
  WtDsb ();
  H[G_EXIT] = GP_EXITED;
  WtDsb ();
}

#ifdef AHLO_GPU_CHECK
// ---- the driver's core, running here ----
#include <Library/PrintLib.h>
STATIC UINT32 mCkTables = 0;
uint32_t os_rd (uint32_t O)              { return MmioRead32 (GP_GPU + O); }
void     os_wr (uint32_t O, uint32_t V)  { MmioWrite32 (GP_GPU + O, V); }
uint32_t os_gcc (uint32_t O)             { return MmioRead32 (GP_GCC + O); }
volatile uint32_t *os_pool (uint32_t A)  { return GpuSpot (A); }
void     os_dsb (void)                   { WtDsb (); }
uint64_t os_us (void)                    { return WtUs (); }
void     os_delay (uint32_t Us)          { gBS->Stall (Us); }

// The free part of the pool: tables from +40000, test memory from +80000 on
uint64_t *
os_table (uint64_t *Phys)
{
  UINT64 At = GP_POOL + 0x40000 + 0x1000 * mCkTables;

  if (mCkTables >= 64) {
    return NULL;
  }
  mCkTables++;
  for (UINT32 i = 0; i < 1024; i++) {
    GpuSpot (At)[i] = 0;
  }
  *Phys = At;
  return (uint64_t *)(UINTN)At;
}

void
os_log (const char *F, ...)
{
  CHAR8             Format[400];
  UINTN             n = 0;
  __builtin_va_list A;
  UINT64            V[20] = { 0 };
  UINTN             k     = 0;

  __builtin_va_start (A, F);
  for (; F[n] != 0 && n < 399; n++) {
    Format[n] = F[n];
    if (n > 0 && F[n - 1] == '%') {
      Format[n] = F[n] == 's' ? 'a' : F[n] == 'u' ? 'd' : F[n];
      if (k < 20) {
        V[k++] = F[n] == 's' ? (UINT64)(UINTN)__builtin_va_arg (A, const char *) : (UINT64)__builtin_va_arg (A, unsigned int);
      }
    }
  }
  Format[n] = 0;
  __builtin_va_end (A);
  WtLog (Format, V[0], V[1], V[2], V[3], V[4], V[5], V[6], V[7], V[8], V[9], V[10], V[11], V[12], V[13], V[14], V[15], V[16], V[17], V[18], V[19]);
}

STATIC struct gp mCk;

STATIC CONST CHAR8 *
GpuCheckAll (VOID)
{
  CONST CHAR8    *Sorry;
  UINT32          Iova, Seq = 0, N = 0, Color = 0;
  UINT64          Start, Mem = GP_POOL + 0x80000;
  struct gp_ib    Ib[3];
  volatile UINT32 *P = GpuSpot (Mem);

  AhloGpuAfterExit ();
  if ((Sorry = gp_take (&mCk)) != NULL) { return Sorry; }
  Iova = gp_va_alloc (&mCk, 128, 16);
  if (Iova == 0) { return "no address"; }
  // Backwards, so the GPU really has to use the page tables
  for (UINT32 i = 0; i < 128; i++) {
    if (gp_map (&mCk, Iova + 4096 * i, Mem + 4096 * (127 - i), 0) != 0) { return "map"; }
  }
  WtDsb ();
#define SPOT(o) (GpuSpot (Mem + 4096 * (127 - (o) / 4096))[((o) & 4095) / 4])
  // List 1 writes a number, list 2 fills 256 x 128 pixels at +40000 and lists 3 cleans up after that
  mGpuW = 0;
#define PUT(v) do { SPOT (0x1000 + 4 * N) = (v); N++; } while (0)
#define P7(op, c) PUT (0x70000000 | (c) | GpuOdd (c) << 15 | (op) << 16 | GpuOdd (op) << 23)
#define P4(r, v) do { PUT (0x40000001 | GpuOdd (1) << 7 | (r) << 8 | GpuOdd (r) << 27); PUT (v); } while (0)
  P7 (0x3D, 3); PUT (Iova + 0x3000); PUT (0); PUT (0x600DCAFE);
  Ib[0] = (struct gp_ib){ Iova + 0x1000, N, 0 };
  UINT32 First = N;
  P7 (0x65, 1); PUT (12); P7 (0x26, 0);
  P4 (0x8C01, 0); P4 (0x8C00, 0x00F03080); P4 (0x8400, 0x00F03080); P4 (0xACC0, 0x0000F180);
  P4 (0x8C17, 0x30 | 1 << 10); P4 (0x8C18, Iova + 0x40000); P4 (0x8C19, 0); P4 (0x8C1A, 16);
  P4 (0x8405, 0); P4 (0x8406, 255 | 127 << 16);
  P4 (0x8C2C, 0x12); P4 (0x8C2D, 0x34); P4 (0x8C2E, 0x56); P4 (0x8C2F, 0xFF);
  P7 (0x26, 0); P7 (0x2C, 1); PUT (3);
  Ib[1]  = (struct gp_ib){ Iova + 0x1000 + 4 * First, N - First, 0 };
  First  = N;
  P7 (0x46, 4); PUT (0x1D); PUT (Iova + 0x3040); PUT (0); PUT (0xF00D0005); P7 (0x26, 0);
  Ib[2]  = (struct gp_ib){ Iova + 0x1000 + 4 * First, N - First, 0 };
  WtDsb ();
  if (!WtSave ("driver core: first job")) { return "log not saved"; }
  Start = WtUs ();
  if (gp_submit (&mCk, Ib, 3, &Seq) != 0) { return "submit"; }
  while (!gp_done (Seq) && gp_health (&mCk) == 0) {
  }
  WtLog ("job %d done %d after %ld us: %08x %08x, pixels %08x %08x %08x, faults %d\r\n", Seq, gp_retired (), WtUs () - Start, SPOT (0x3000), SPOT (0x3040), SPOT (0x40000), SPOT (0x50010), SPOT (0x5FFFC), mCk.faults);
  if (!gp_done (Seq) || SPOT (0x3000) != 0x600DCAFE || SPOT (0x3040) != 0xF00D0005 || mCk.faults != 0) { return "first job"; }
  for (UINT32 i = 0; i < 0x20000; i += 4) {
    Color += SPOT (0x40000 + i) != 0xFF123456;
  }
  if (Color != 0) { WtLog ("%d wrong pixels\r\n", Color); return "pixels"; }
  if (!WtSave ("driver core: 5000 jobs, many times around the ring")) { return "log not saved"; }
  Start = WtUs ();
  for (UINT32 i = 0; i < 5000; i++) {
    INT32 E;

    while ((E = gp_submit (&mCk, Ib, 1 + i % 3, &Seq)) == 1) {
      if (gp_health (&mCk) != 0) { return "hang"; }
    }
    if (E != 0) { return "submit"; }
  }
  while (!gp_done (Seq) && gp_health (&mCk) == 0) {
  }
  WtLog ("job %d done %d, %ld us for 5000, faults %d, ticks %d\r\n", Seq, gp_retired (), WtUs () - Start, mCk.faults, (UINT32)P[0]);
  if (!gp_done (Seq) || mCk.faults != 0) { return "many jobs"; }
  gp_unmap (&mCk, Iova, 128);
  if (gp_flush (&mCk) != 0) { return "flush"; }
  gp_va_free (&mCk, Iova, 128);
  gp_leave (&mCk);
  mCkTables = 0;
  if ((Sorry = gp_take (&mCk)) != NULL) { return Sorry; }
  return NULL;
}

VOID
AhloGpuNote (IN CONST CHAR8 *Text, IN UINT32 A, IN UINT32 B)
{
  WtLog ("%a %x %x\r\n", Text, A, B);
  mWtLast = TRUE;
  WtSave ("restart, test finished");
}

VOID
AhloGpuCheck (VOID)
{
  CONST CHAR8 *Sorry = GpuCheckAll ();

  WtLog ("DRIVER CORE: %a\r\n", Sorry == NULL ? "EVERYTHING WORKED" : Sorry);
  Print (L"DRIVER CORE: %a\n", Sorry == NULL ? "EVERYTHING WORKED" : Sorry);
}
#endif
