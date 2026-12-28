// SPDX-License-Identifier: MPL-2.0
//
// Ahlo 1 sound for Windows: starts the audio processor and leaves it to the driver. AHLO_SOUND_CHECK adds the test with the driver's own core.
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
#include "snd.h"
#include "AhloSoundCard.h"

STATIC UINT32                (*mWtMemoryType) (UINT64 Address);
STATIC EFI_BLOCK_IO_PROTOCOL  *mWtBoot;
#define AhloPartition(Start, Blocks) mWtBoot

#include "AhloSound.inc"

// The USB port's data lines run on L5 and L25 (and L23, which the Wi-Fi part asks for). The boot firmware leaves them on, but nobody asks
// for them, and the audio processor also looks after the charger: when it lets go of them they go off and USB is dead. Same values as Android
BOOLEAN
AhloSoundUsbRails (VOID)
{
  STATIC CONST struct { CONST CHAR8 *Name; UINT32 MilliVolt; } Rail[] = { { "ldob5", 880 }, { "ldob25", 3050 }, { "ldob23", 1800 } };
  UINT32 Address[3], Index, Bad = 0;

  for (UINT32 i = 0; i < 3; i++) {
    Address[i] = WtLookup (Rail[i].Name, 0, &Index);
    if (Address[i] == 0) {
      WtLog ("USB power: %a missing\r\n", Rail[i].Name);
      return FALSE;
    }
  }
  for (UINT32 i = 0; i < 3; i++) {
    UINT32 A[3] = { Address[i], Address[i] + 8, Address[i] + 4 };
    UINT32 D[3] = { Rail[i].MilliVolt, 7, 1 };
    UINT32 Error = WtVote (3, A, D);

    WtLog ("USB power %a %d mV: %d\r\n", Rail[i].Name, Rail[i].MilliVolt, Error);
    Bad += Error != 0;
  }
  return Bad == 0;
}

// Whatever goes wrong here, Windows starts anyway, just without sound
BOOLEAN
AhloSoundStart (IN VOID *Boot, IN UINT32 (*MemoryType)(UINT64))
{
  CONST CHAR8 *Sorry = NULL;

  mWtBoot       = Boot;
  mWtMemoryType = MemoryType;
  mWtZero       = WtUs ();
  Print (L"Starting sound...\n");
  WtLog ("AHLO SOUND FOR WINDOWS build " AHLO_SOUND_BUILD "\r\n");
  if (!WtSave ("firmware files")) {
    Sorry = "log not saved";
  } else if (EFI_ERROR (gBS->LocateProtocol (&mWtScmGuid, NULL, (VOID **)&mWtScm))) {
    Sorry = "no secure protocol";
  } else if (!WtMemoryFacts ()) {
    Sorry = "pool not reserved";
  } else if (!WtFiles ()) {
    Sorry = "firmware files";
  } else {
#ifndef AHLO_SOUND_LATE_RAILS
    AhloSoundUsbRails ();
#endif
    WtSave ("wall");
    Sorry = WtWall () ? WtStart () : "wall";
    if (Sorry == NULL && !WtHandWrite ()) {
      Sorry = "hand-over page";
    }
  }
  if (Sorry != NULL) {
    // The processor itself is never switched off: that crashed the phone (s1-1)
    WtHandClear ();
  }
  for (UINTN n = 0; n < ARRAY_SIZE (mWtFile); n++) {
    if (mWtFile[n].Data != NULL) {
      FreePages (mWtFile[n].Data, EFI_SIZE_TO_PAGES ((UINTN)mWtFile[n].Size));
      mWtFile[n].Data = NULL;
    }
  }
  WtLog ("RESULT: %a\r\n", Sorry == NULL ? "ready for Windows" : Sorry);
  WtSave (Sorry == NULL ? "sound is ready for Windows" : "Windows without sound");
  if (Sorry != NULL) {
    Print (L"SOUND DID NOT START: %a\n", Sorry);
    gBS->Stall (3000000);
  }
  return Sorry == NULL;
}

VOID AhloSoundClear (VOID)     { WtHandClear (); }
VOID AhloSoundAfterExit (VOID) { WtHandExit (); }

#ifdef AHLO_SOUND_CHECK
// ---- the driver's core, running here ----
uint32_t os_rd (uint64_t A)              { return MmioRead32 (A); }
void     os_wr (uint64_t A, uint32_t V)  { MmioWrite32 (A, V); }
void     os_dsb (void)                   { WtDsb (); }
uint64_t os_us (void)                    { return WtUs (); }
void     os_delay (uint32_t Us)          { UINT64 S = WtUs (); while (WtUs () - S < Us) { } }
void     os_pause (uint32_t Us)          { gBS->Stall (Us); }
void     os_step (const char *Next)      { WtSave (Next); }

void
os_log (const char *F, ...)
{
  CHAR8       Format[200];
  UINTN       n = 0;
  __builtin_va_list A;
  UINT64      V[8];
  UINTN       k = 0;

  // The core writes %s and %u, this library wants %a and %d
  __builtin_va_start (A, F);
  for (; F[n] != 0 && n < 199; n++) {
    Format[n] = F[n];
    if (n > 0 && F[n - 1] == '%') {
      Format[n] = F[n] == 's' ? 'a' : F[n] == 'u' ? 'd' : F[n];
      if (k < 8) {
        V[k++] = F[n] == 's' ? (UINT64)(UINTN)__builtin_va_arg (A, const char *) : (UINT64)__builtin_va_arg (A, unsigned int);
      }
    }
  }
  Format[n] = 0;
  __builtin_va_end (A);
  while (k < 8) {
    V[k++] = 0;
  }
  WtLog (Format, V[0], V[1], V[2], V[3], V[4], V[5], V[6], V[7]);
}

STATIC UINT64 mCkZero;
STATIC UINT32 mCkMs (VOID) { return (UINT32)((WtUs () - mCkZero) / 1000); }
int  os_want (void)                      { UINT32 T = mCkMs (); return (T > 2000 && T < 6500) || (T > 12000 && T < 16500); }
int  os_stop (void)                      { return mCkMs () > 20000; }
void os_idle (int Moved, int Playing)    { (VOID)Playing; if (!Moved) { gBS->Stall (1000); } }

STATIC CONST INT32 mCkSine[96] = { 0, 70226075, 140151432, 209476638, 277904834, 345142998, 410903207, 474903865, 536870912, 596538995, 653652607, 707967178, 759250125, 807281846, 851856663, 892783698, 929887697, 963009773, 992008094, 1016758484, 1037154959, 1053110176, 1064555814, 1071442860, 1073741824, 1071442860, 1064555814, 1053110176, 1037154959, 1016758484, 992008094, 963009773, 929887697, 892783698, 851856663, 807281846, 759250125, 707967178, 653652607, 596538995, 536870912, 474903865, 410903207, 345142998, 277904834, 209476638, 140151432, 70226075, 0, -70226075, -140151432, -209476638, -277904834, -345142998, -410903207, -474903865, -536870912, -596538995, -653652607, -707967178, -759250125, -807281846, -851856663, -892783698, -929887697, -963009773, -992008094, -1016758484, -1037154959, -1053110176, -1064555814, -1071442860, -1073741824, -1071442860, -1064555814, -1053110176, -1037154959, -1016758484, -992008094, -963009773, -929887697, -892783698, -851856663, -807281846, -759250125, -707967178, -653652607, -596538995, -536870912, -474903865, -410903207, -345142998, -277904834, -209476638, -140151432, -70226075 };

// Quiet notes, left and right the same
uint32_t
os_pull (int16_t *Lr, uint32_t Frames)
{
  STATIC CONST UINT8 Note[8] = { 2, 3, 4, 0, 3, 4, 4, 0 };
  STATIC UINT32      At = 0, Pos = 0;

  if (Lr == NULL) {
    return 0;
  }
  for (UINT32 i = 0; i < Frames; i++, At++) {
    UINT32 In   = At % 9600;
    UINT32 Step = Note[(At / 9600) % 8];
    INT32  V    = mCkSine[Pos] / 10 / 32768;
    INT32  Edge = In < 480 ? (INT32)In : In > 9120 ? (INT32)(9600 - In) : 480;

    Pos        = Step == 0 ? 0 : (Pos + Step) % 96;
    Lr[2 * i]     = (INT16)(Step == 0 ? 0 : V * Edge / 480);
    Lr[2 * i + 1] = Lr[2 * i];
  }
  return Frames;
}

VOID
AhloSoundNote (IN CONST CHAR8 *Text, IN UINT32 A, IN UINT32 B, IN UINT32 C)
{
  WtLog ("%a %x %x %x\r\n", Text, A, B, C);
}

VOID AhloSoundSave (IN CONST CHAR8 *Next) { WtSave (Next); }

CONST CHAR8 *
AhloSoundCheck (VOID)
{
  CONST CHAR8 *Result;

  mCkZero = WtUs ();
  Result  = snd_run ();
  WtLog ("starts %d faults %d sent %d played %d bad %d dry %d\r\n", snd.starts, snd.faults, snd.sent, snd.done, snd.bad, snd.dry);
  if (Result == NULL) {
    Result = snd.starts != 2 || snd.faults != 0 || snd.bad != 0 || snd.done < 800 ? "PLAYED, BUT NOT AS PLANNED" : "DRIVER CORE PLAYED TWICE";
  }
  mWtLast = TRUE;
  WtLog ("RESULT: %a\r\n", Result);
  Print (L"\nRESULT: %a\n", Result);
  return Result;
}
#endif
