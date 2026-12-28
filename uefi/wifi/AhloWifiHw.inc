// SPDX-License-Identifier: MPL-2.0
//
// Ahlo 1 Wi-Fi test 1, hardware part. Reads facts, asks the secure world one harmless question, checks that interrupts can
// be polled, and builds the memory wall for the Wi-Fi radio. Does NOT power or start anything of the Wi-Fi.
// Uses only: WtLog, WtSave, WtUs, MmioRead32, MmioWrite32, WtDsb, WtRaise, WtRestore, so it also runs on a PC.
//
#define WT_SMMU       0x15000000UL
#define WT_SMR(n)     (WT_SMMU + 0x800 + 4 * (n))
#define WT_S2CR(n)    (WT_SMMU + 0xC00 + 4 * (n))
#define WT_CBAR(n)    (WT_SMMU + 0x1000 + 4 * (n))
#define WT_CBA2R(n)   (WT_SMMU + 0x1800 + 4 * (n))
#define WT_BANK(n)    (WT_SMMU + 0x80000 + 0x1000 * (n))
#define WT_ENTRY      100
#define WT_CB         70
#define WT_ENTRIES    127
#define WT_BANKS      79
#define WT_POOL       0x83A00000UL
#define WT_POOL_SIZE  0x01000000UL
#define WT_L1         0x84A00000UL
#define WT_L2         0x84A01000UL
#define WT_SMEM       0x80900000UL
#define WT_SMEM_SIZE  0x00200000UL
#define WT_GICD       0x17200000UL
#define WT_IPCC       0x0ED18000UL
#define WT_AOP        0x0C300000UL
#define WT_DB         0x80860000UL

STATIC UINT32
WtMem32 (IN UINT64 Address)
{
  return *(volatile UINT32 *)(UINTN)Address;
}

STATIC BOOLEAN
WtMatches (IN UINT32 Smr, IN UINT32 Stream)
{
  return (Smr & BIT31) != 0 && ((Smr ^ Stream) & ~(Smr >> 16) & 0x7FFF) == 0;
}

STATIC VOID
WtSmmuFacts (VOID)
{
  UINT32 On = 0;

  WtLog ("smmu cr0 %08x id %08x %08x gfsr %08x gfsynr %08x %08x\r\n", MmioRead32 (WT_SMMU), MmioRead32 (WT_SMMU + 0x20), MmioRead32 (WT_SMMU + 0x24), MmioRead32 (WT_SMMU + 0x48), MmioRead32 (WT_SMMU + 0x50), MmioRead32 (WT_SMMU + 0x54));
  for (UINT32 i = 0; i < WT_ENTRIES; i++) {
    UINT32 Smr = MmioRead32 (WT_SMR (i));

    if ((Smr & BIT31) != 0) {
      WtLog ("entry %d smr %08x s2cr %08x\r\n", i, Smr, MmioRead32 (WT_S2CR (i)));
    }
  }
  for (UINT32 i = 0; i < WT_BANKS; i++) {
    UINT32 Bar   = MmioRead32 (WT_CBAR (i));
    UINT32 Sctlr = MmioRead32 (WT_BANK (i));

    On += Sctlr & 1;
    if ((Sctlr & 1) != 0 || i < 5 || i == WT_CB) {
      WtLog ("bank %d cbar %08x cba2r %08x sctlr %08x\r\n", i, Bar, MmioRead32 (WT_CBA2R (i)), Sctlr);
    }
  }
  WtLog ("banks translating: %d\r\n", On);
}

// Every item shared with WPSS. Only reads; every offset is checked before it is used
STATIC VOID
WtSmemFacts (VOID)
{
  UINT64 Toc = WT_SMEM + WT_SMEM_SIZE - 0x1000;
  UINT32 Num = WtMem32 (Toc + 8);

  WtLog ("smem version %08x init %x avail %x\r\n", WtMem32 (WT_SMEM + 92), WtMem32 (WT_SMEM + 192), WtMem32 (WT_SMEM + 204));
  WtLog ("smem toc %08x v%d entries %d\r\n", WtMem32 (Toc), WtMem32 (Toc + 4), Num);
  if (WtMem32 (Toc) != 0x434F5424 || Num > 80) {
    WtLog ("SMEM TABLE NOT AS EXPECTED\r\n");
    return;
  }
  for (UINT32 i = 0; i < Num; i++) {
    UINT64 E     = Toc + 32 + 48 * i;
    UINT32 Off   = WtMem32 (E);
    UINT32 Size  = WtMem32 (E + 4);
    UINT32 Hosts = WtMem32 (E + 12);
    UINT64 P     = WT_SMEM + Off;
    UINT32 Free;
    UINT32 At    = 32;

    if (Size == 0) {
      continue;
    }
    WtLog ("part %d off %x size %x flags %x hosts %d:%d\r\n", i, Off, Size, WtMem32 (E + 8), Hosts & 0xFFFF, Hosts >> 16);
    if (Hosts != 0x000D0000 && Hosts != 0x0000000D) {
      continue;
    }
    if ((Off & 7) != 0 || Size < 64 || Off >= WT_SMEM_SIZE || Size > WT_SMEM_SIZE - Off) {
      WtLog ("  outside of smem\r\n");
      continue;
    }
    Free = WtMem32 (P + 12);
    WtLog ("  wifi partition: magic %08x hosts %08x size %x free %x cached %x\r\n", WtMem32 (P), WtMem32 (P + 4), WtMem32 (P + 8), Free, WtMem32 (P + 16));
    if (WtMem32 (P) != 0x54525024 || Free > Size) {
      continue;
    }
    for (UINT32 n = 0; n < 64 && At + 16 <= Free; n++) {
      UINT32 Id  = WtMem32 (P + At);
      UINT32 Len = WtMem32 (P + At + 4);
      UINT32 Pad = WtMem32 (P + At + 8);

      if ((Id & 0xFFFF) != 0xA5A5 || Len > Size || (Len & 7) != 0 || ((Pad >> 16) & 7) != 0) {
        WtLog ("  bad item at %x: %08x %x\r\n", At, Id, Len);
        break;
      }
      WtLog ("  item %d size %d\r\n", Id >> 16, Len - (Pad & 0xFFFF));
      At += 16 + (Pad >> 16) + Len;
    }
  }
}

// Address and level table of one power controller resource
STATIC VOID
WtResource (IN CONST CHAR8 *Name)
{
  for (UINT32 i = 0; i < 8; i++) {
    UINT32 A     = WtMem32 (WT_DB + 8 + 16 * i);
    UINT32 B     = WtMem32 (WT_DB + 12 + 16 * i);
    UINT32 First = 144 + (A >> 16);

    if ((A & 0xFFFF) == 0 || First + (B >> 16) * 24 > 0x10000) {
      continue;
    }
    for (UINT32 n = 0; n < (B >> 16); n++) {
      UINT64  E = WT_DB + First + 24 * n;
      UINT32  Len;
      UINT32  Aux;
      BOOLEAN Same = TRUE;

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
      WtLog ("%a address %x levels", Name, WtMem32 (E + 16));
      for (UINT32 k = 0; k < Len && k < 32 && Aux + Len <= 0x10000; k += 2) {
        WtLog (" %x", *(volatile UINT16 *)(UINTN)(WT_DB + Aux + k));
      }
      WtLog ("\r\n");
      return;
    }
  }
  WtLog ("%a NOT FOUND\r\n", Name);
}

STATIC VOID
WtPowerFacts (VOID)
{
  STATIC CONST CHAR8 *Names[] = { "mx.lvl", "cx.lvl", "xo.lvl", "ldob11", "ldob14", "ldob23", "ldoe7" };

  WtLog ("command db magic %08x\r\n", WtMem32 (WT_DB + 4));
  if (WtMem32 (WT_DB + 4) == 0x0C0330DB) {
    for (UINT32 i = 0; i < ARRAY_SIZE (Names); i++) {
      WtResource (Names[i]);
    }
  }
  WtLog ("aop mailbox");
  for (UINT32 i = 0; i <= 0x38; i += 4) {
    WtLog (" %x", MmioRead32 (WT_AOP + i));
  }
  WtLog ("\r\n");
}

// Rings this processor's own bell (client 8, signal 2) and looks whether the interrupt controller shows it while it is switched off
STATIC BOOLEAN
WtBellTest (VOID)
{
  STATIC CONST UINT16 Lines[] = { 421, 445, 448, 449, 466, 467, 470, 471, 472, 483, 485, 486 };
  UINT32 Seen  = 0;
  UINT32 After = BIT5;
  UINT32 Was;
  UINT64 Start;
  UINTN  Tpl;

  WtLog ("trigger bits");
  for (UINT32 i = 0; i < ARRAY_SIZE (Lines); i++) {
    WtLog (" %d", (MmioRead32 (WT_GICD + 0xC00 + 4 * (Lines[i] / 16)) >> (2 * (Lines[i] % 16) + 1)) & 1);
  }
  WtLog ("\r\nbell config %x pending before %08x\r\n", MmioRead32 (WT_IPCC + 8), MmioRead32 (WT_GICD + 0x220));

  Tpl = WtRaise ();
  Was = MmioRead32 (WT_GICD + 0x120) & BIT5;
  MmioWrite32 (WT_GICD + 0x1A0, BIT5);
  WtDsb ();
  MmioWrite32 (WT_IPCC + 0x14, 0x00080002);
  MmioWrite32 (WT_IPCC + 0x0C, 0x00080002);
  WtDsb ();
  for (Start = WtUs (); Seen == 0 && WtUs () - Start < 1000;) {
    Seen = MmioRead32 (WT_GICD + 0x220) & BIT5;
  }
  MmioWrite32 (WT_IPCC + 0x1C, 0x00080002);
  MmioWrite32 (WT_IPCC + 0x18, 0x00080002);
  WtDsb ();
  for (Start = WtUs (); After != 0 && WtUs () - Start < 1000;) {
    After = MmioRead32 (WT_GICD + 0x220) & BIT5;
  }
  if (Was != 0) {
    MmioWrite32 (WT_GICD + 0x120, BIT5);
  }
  WtDsb ();
  WtRestore (Tpl);
  WtLog ("bell seen %d, gone again %d, was enabled %d, trigger %08x\r\n", Seen != 0, After == 0, Was != 0, MmioRead32 (WT_GICD + 0xC40));
  return Seen != 0 && After == 0;
}

STATIC VOID
WtWallOff (VOID)
{
  MmioWrite32 (WT_SMR (WT_ENTRY), 0);
  WtDsb ();
  MmioWrite32 (WT_S2CR (WT_ENTRY), 0x00020000);
  MmioWrite32 (WT_BANK (WT_CB), 0);
  WtDsb ();
}

// The wall: stream 4c0/4c1 (Wi-Fi) can reach the 16 MB pool and nothing else
STATIC BOOLEAN
WtWall (VOID)
{
  UINT64  Bank = WT_BANK (WT_CB);
  UINT32  Bar  = MmioRead32 (WT_CBAR (WT_CB));
  UINT32  Type = (Bar >> 16) & 3;
  UINT64  Start;
  BOOLEAN Good;

  if ((MmioRead32 (WT_SMR (WT_ENTRY)) & BIT31) != 0) {
    WtLog ("wall: entry in use\r\n");
    return FALSE;
  }
  if (Type == 3 || (Type == 1 && (Bar & 0xFF) != 0xFF)) {
    WtLog ("wall: bank in use, cbar %08x\r\n", Bar);
    return FALSE;
  }
  for (UINT32 i = 0; i < WT_ENTRIES; i++) {
    UINT32 Smr  = MmioRead32 (WT_SMR (i));
    UINT32 S2cr = MmioRead32 (WT_S2CR (i));

    if (WtMatches (Smr, 0x4C0) || WtMatches (Smr, 0x4C1) || ((Smr & BIT31) != 0 && (S2cr & 0x30000) == 0 && (S2cr & 0xFF) == WT_CB)) {
      WtLog ("wall: entry %d is in the way, smr %08x s2cr %08x\r\n", i, Smr, S2cr);
      return FALSE;
    }
  }

  for (UINT32 i = 0; i < 512; i++) {
    ((volatile UINT64 *)(UINTN)WT_L1)[i] = 0;
    ((volatile UINT64 *)(UINTN)WT_L2)[i] = 0;
  }
  ((volatile UINT64 *)(UINTN)WT_L1)[WT_POOL >> 30] = WT_L2 | 3;
  for (UINT32 i = 0; i < WT_POOL_SIZE / SIZE_2MB; i++) {
    ((volatile UINT64 *)(UINTN)WT_L2)[((WT_POOL >> 21) & 511) + i] = (WT_POOL + i * SIZE_2MB) | 0xE41;
  }
  WtDsb ();

  MmioWrite32 (Bank, 0);
  MmioWrite32 (WT_CBA2R (WT_CB), 1);
  MmioWrite32 (WT_CBAR (WT_CB), 0x0001F300);
  MmioWrite32 (Bank + 0x10, 0x00038011);
  MmioWrite32 (Bank + 0x30, 0x00802020);
  MmioWrite32 (Bank + 0x20, (UINT32)WT_L1);
  MmioWrite32 (Bank + 0x24, 0x00010000);
  MmioWrite32 (Bank + 0x28, 0);
  MmioWrite32 (Bank + 0x2C, 0x00010000);
  MmioWrite32 (Bank + 0x38, 0x44);
  MmioWrite32 (Bank + 0x3C, 0);
  MmioWrite32 (Bank + 0x58, MmioRead32 (Bank + 0x58));
  WtDsb ();
  MmioWrite32 (Bank + 0x618, 0);
  MmioWrite32 (Bank + 0x7F0, 0);
  WtDsb ();
  for (Start = WtUs (); (MmioRead32 (Bank + 0x7F4) & 1) != 0;) {
    if (WtUs () - Start > 100000) {
      WtLog ("wall: flush never finished\r\n");
      WtWallOff ();
      return FALSE;
    }
  }
  MmioWrite32 (Bank, 0x127);
  MmioWrite32 (WT_S2CR (WT_ENTRY), WT_CB);
  WtDsb ();
  MmioWrite32 (WT_SMR (WT_ENTRY), 0x800104C0);
  WtDsb ();

  Good = MmioRead32 (WT_SMR (WT_ENTRY)) == 0x800104C0 && MmioRead32 (WT_S2CR (WT_ENTRY)) == WT_CB && MmioRead32 (Bank) == 0x127 &&
         MmioRead32 (Bank + 0x30) == 0x00802020 && MmioRead32 (Bank + 0x20) == (UINT32)WT_L1 && MmioRead32 (Bank + 0x24) == 0x00010000 &&
         MmioRead32 (Bank + 0x38) == 0x44 && ((MmioRead32 (WT_CBAR (WT_CB)) >> 16) & 3) == 1 && (MmioRead32 (WT_CBA2R (WT_CB)) & 1) == 1 &&
         WtMem32 (WT_L2 + 8 * ((WT_POOL >> 21) & 511)) == (WT_POOL | 0xE41);
  WtLog ("wall smr %08x s2cr %08x cbar %08x cba2r %08x sctlr %08x tcr %08x %08x ttbr %08x %08x mair %08x fsr %08x gfsr %08x\r\n", MmioRead32 (WT_SMR (WT_ENTRY)), MmioRead32 (WT_S2CR (WT_ENTRY)),
         MmioRead32 (WT_CBAR (WT_CB)), MmioRead32 (WT_CBA2R (WT_CB)), MmioRead32 (Bank), MmioRead32 (Bank + 0x30), MmioRead32 (Bank + 0x10), MmioRead32 (Bank + 0x20), MmioRead32 (Bank + 0x24),
         MmioRead32 (Bank + 0x38), MmioRead32 (Bank + 0x58), MmioRead32 (WT_SMMU + 0x48));
  if (!Good) {
    WtWallOff ();
  }
  return Good;
}
