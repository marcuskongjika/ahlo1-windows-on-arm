// SPDX-License-Identifier: MPL-2.0
// Log, supplies and calls to the secure firmware. The same functions as in uefi/wifi/, with their own log file
#define WT_LOG_SIZE 65536
STATIC CHAR8  mWt[WT_LOG_SIZE];
STATIC UINTN  mWtLen  = 0;
STATIC UINT64 mWtZero = 0;
STATIC BOOLEAN mWtLast = FALSE;

STATIC UINT64
WtUs (VOID)
{
  UINT64 Count;
  UINT64 Rate;

  __asm__ volatile ("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r" (Count), "=r" (Rate));
  return Rate == 0 ? 0 : (Count / Rate) * 1000000 + (Count % Rate) * 1000000 / Rate;
}

STATIC VOID
WtDsb (VOID)
{
  __asm__ volatile ("dsb sy; isb" : : : "memory");
}

// TRUE after ExitBootServices
STATIC BOOLEAN mWtGone = FALSE;

STATIC UINTN WtRaise (VOID)            { return mWtGone ? 0 : gBS->RaiseTPL (TPL_HIGH_LEVEL); }
STATIC VOID  WtRestore (IN UINTN Tpl)  { if (!mWtGone) { gBS->RestoreTPL (Tpl); } }

STATIC VOID
EFIAPI
WtLog (IN CONST CHAR8 *Format, ...)
{
  VA_LIST Args;

  if (mWtLen > sizeof (mWt) - (mWtLast ? 1000 : 9000)) {
    return;
  }
  VA_START (Args, Format);
  mWtLen += AsciiVSPrint (mWt + mWtLen, sizeof (mWt) - mWtLen, Format, Args);
  VA_END (Args);
}

// Text plus blanks, always 64 KB, in the one partition that holds the Windows boot files. TRUE = written and read back
STATIC BOOLEAN
WtWrite (VOID)
{
  EFI_HANDLE                      *Handles = NULL;
  UINTN                            Count   = 0;
  EFI_BLOCK_IO_PROTOCOL           *Boot    = AhloPartition (AHLO_BOOT_START, AHLO_BOOT_BLOCKS);
  EFI_BLOCK_IO_PROTOCOL           *Block;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL               *Root;
  EFI_FILE_PROTOCOL               *File;
  STATIC CHAR8                     Back[WT_LOG_SIZE];
  BOOLEAN                          Good = FALSE;

  if (Boot == NULL || EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }
  SetMem (mWt + mWtLen, sizeof (mWt) - mWtLen, ' ');
  for (UINTN i = 0; i < Count; i++) {
    UINTN Size = sizeof (mWt);

    if (EFI_ERROR (gBS->HandleProtocol (Handles[i], &gEfiBlockIoProtocolGuid, (VOID **)&Block)) || Block != Boot ||
        EFI_ERROR (gBS->HandleProtocol (Handles[i], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) || EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
      continue;
    }
    if (!EFI_ERROR (Root->Open (Root, &File, L"\\ahlo_log\\gpu.txt", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0))) {
      if (!EFI_ERROR (File->SetPosition (File, 0)) && !EFI_ERROR (File->Write (File, &Size, mWt)) && Size == sizeof (mWt) && !EFI_ERROR (File->Flush (File))) {
        Good = !EFI_ERROR (File->SetPosition (File, 0)) && !EFI_ERROR (File->Read (File, &Size, Back)) && Size == sizeof (mWt) && CompareMem (Back, mWt, sizeof (mWt)) == 0;
      }
      File->Close (File);
    }
    Root->Close (Root);
  }
  gBS->FreePool (Handles);
  return Good;
}

// Names the step that comes next, on screen and in the saved log, so a hang shows where it was
STATIC BOOLEAN
WtSave (IN CONST CHAR8 *Next)
{
  WtLog ("[%ld ms] NEXT: %a\r\n", (WtUs () - mWtZero) / 1000, Next);
  Print (L"%a\n", Next);
  return WtWrite ();
}

#define WT_DB 0x80860000UL
#define WT_RSC 0x17A20000UL
#define WT_TCS 1

STATIC UINT32
WtMem32 (IN UINT64 Address)
{
  return *(volatile UINT32 *)(UINTN)Address;
}
// EFIScm.h, ScmSipSysCall: the eighth pointer of the phone's own driver
STATIC EFI_GUID mWtScmGuid    = { 0x77ed108d, 0x8524, 0x4b8b, { 0x9d, 0x2e, 0x34, 0x98, 0x7a, 0xec, 0xb9, 0xc1 } };
typedef EFI_STATUS (EFIAPI *WT_SIP_CALL)(VOID *This, UINT32 Id, UINT32 ParamId, UINT64 *Parameters, UINT64 *Results);

STATIC VOID **mWtScm = NULL;

STATIC UINT64
WtSip (IN UINT32 Id, IN UINT32 ParamId, IN UINT64 *In, OUT UINT64 *Out)
{
  return ((WT_SIP_CALL)mWtScm[7]) (mWtScm, Id, ParamId, In, Out);
}

STATIC VOID WtPause (IN UINT64 Us)                                                { gBS->Stall (Us); }


STATIC UINT32
WtLookup (IN CONST CHAR8 *Name, IN UINT32 Level, OUT UINT32 *Index)
{
  *Index = 0xFF;
  if (WtMem32 (WT_DB + 4) != 0x0C0330DB) {
    return 0;
  }
  for (UINT32 i = 0; i < 8; i++) {
    UINT32 A     = WtMem32 (WT_DB + 8 + 16 * i);
    UINT32 B     = WtMem32 (WT_DB + 12 + 16 * i);
    UINT32 First = 144 + (A >> 16);

    if ((A & 0xFFFF) == 0 || First + (B >> 16) * 24 > 0x10000) {
      continue;
    }
    for (UINT32 n = 0; n < (B >> 16); n++) {
      UINT64  E    = WT_DB + First + 24 * n;
      BOOLEAN Same = TRUE;
      UINT32  Len, Aux;

      for (UINT32 k = 0, End = 0; k < 8 && Same; k++) {
        CHAR8 C = End ? 0 : Name[k];

        End  = C == 0;
        Same = *(volatile CHAR8 *)(UINTN)(E + k) == C;
      }
      if (!Same) {
        continue;
      }
      Len = WtMem32 (E + 20) & 0xFFFF;
      Aux = 144 + (B & 0xFFFF) + (WtMem32 (E + 20) >> 16);
      for (UINT32 k = 0; Level != 0 && k + 2 <= Len && k < 32 && Aux + Len <= 0x10000; k += 2) {
        if (*(volatile UINT16 *)(UINTN)(WT_DB + Aux + k) >= Level) {
          *Index = k / 2;
          break;
        }
      }
      return WtMem32 (E + 16);
    }
  }
  return 0;
}
STATIC struct { UINT32 Count, Address[3], Data[3]; } mWtVotes[16];
STATIC UINT32 mWtVoted = 0;

STATIC UINT32
WtVote (IN UINT32 Count, IN CONST UINT32 *Address, IN CONST UINT32 *Data)
{
  UINT32 Major   = (MmioRead32 (WT_RSC) >> 16) & 0xFF;
  UINT32 New     = Major >= 3 ? 1 : 0;
  UINT64 Tcs     = WT_RSC + 0xD00 + 672 * WT_TCS;
  UINT64 Control = Tcs + (New ? 0x24 : 0x14);
  UINT64 Enable  = Tcs + (New ? 0x2C : 0x1C);
  UINT64 Command = Tcs + (New ? 0x34 : 0x30);
  UINT64 Stride  = New ? 24 : 20;
  UINT32 All     = (1u << Count) - 1;
  UINT32 Done    = 0;
  UINT64 Start;
  UINTN  Tpl     = WtRaise ();

  if (!mWtGone && mWtVoted < ARRAY_SIZE (mWtVotes)) {
    mWtVotes[mWtVoted].Count = Count;
    for (UINT32 i = 0; i < Count; i++) {
      mWtVotes[mWtVoted].Address[i] = Address[i];
      mWtVotes[mWtVoted].Data[i]    = Data[i];
    }
    mWtVoted++;
  }
  if (Major < 2 || Major > 3 || (MmioRead32 (Tcs + (New ? 0x28 : 0x18)) & 1) == 0) {
    WtRestore (Tpl);
    return 1;
  }
  MmioWrite32 (Enable, 0);
  for (UINT32 i = 0; i < Count; i++) {
    MmioWrite32 (Command + Stride * i, BIT16 | BIT8 | 8);
    MmioWrite32 (Command + Stride * i + 4, Address[i]);
    MmioWrite32 (Command + Stride * i + 8, Data[i]);
  }
  MmioWrite32 (Enable, All);
  MmioWrite32 (Control, 0);
  MmioWrite32 (Control, BIT16);
  MmioWrite32 (Control, BIT16 | BIT24);
  for (Start = WtUs (); Done != All && WtUs () - Start < 10000;) {
    Done = 0;
    for (UINT32 i = 0; i < Count; i++) {
      Done |= (MmioRead32 (Command + Stride * i + 12) & BIT16) != 0 ? 1u << i : 0;
    }
  }
  MmioWrite32 (Control, BIT16);
  MmioWrite32 (Control, 0);
  MmioWrite32 (Enable, 0);
  MmioWrite32 (WT_RSC + 0xD00 + 8, 1 << WT_TCS);
  WtRestore (Tpl);
  return Done == All ? 0 : 2;
}


STATIC BOOLEAN
WtSecure (IN CONST CHAR8 *What, IN UINT32 Id, IN UINT32 ParamId, IN UINT64 A, IN UINT64 B, IN UINT64 C, IN UINT32 Tries, IN UINT64 Want)
{
  for (UINT32 Try = 1; Try <= Tries; Try++) {
    UINT64 In[10] = { A, B, C };
    UINT64 Out[4] = { 0 };
    UINT64 Start  = WtUs ();
    UINT64 Status = WtSip (Id, ParamId, In, Out);

    WtLog ("%a: status %lx result %lx %lx %lx %lx, %ld us\r\n", What, Status, Out[0], Out[1], Out[2], Out[3], WtUs () - Start);
    if (Status == 0) {
      return Out[0] == 1 && Out[1] == Want;
    }
    WtPause (30000);
  }
  return FALSE;
}

STATIC volatile UINT32 *GpuSpot (IN UINT64 Address) { return (volatile UINT32 *)(UINTN)Address; }
