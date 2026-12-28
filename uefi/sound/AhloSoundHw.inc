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
#define WT_ENTRY      SND_ENTRY
#define WT_CB         SND_BANK
#define WT_ENTRIES    127
#define WT_BANKS      79
#define WT_POOL       SND_DATA
#define WT_POOL_SIZE  SND_DATA_SIZE
#define WT_L1         SND_BASE
#define WT_L2         (SND_BASE + 0x1000)
#define WT_L3         (SND_BASE + 0x2000)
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
WtWallOff (VOID)
{
  MmioWrite32 (WT_SMR (WT_ENTRY), 0);
  WtDsb ();
  MmioWrite32 (WT_S2CR (WT_ENTRY), 0x00020000);
  MmioWrite32 (WT_BANK (WT_CB), 0);
  WtDsb ();
}

// The wall: stream 1001 (sound data) can reach the 64 KB of sound and nothing else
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

    if (WtMatches (Smr, 0x1001) || ((Smr & BIT31) != 0 && (S2cr & 0x30000) == 0 && (S2cr & 0xFF) == WT_CB)) {
      WtLog ("wall: entry %d is in the way, smr %08x s2cr %08x\r\n", i, Smr, S2cr);
      return FALSE;
    }
  }

  for (UINT32 i = 0; i < 512; i++) {
    ((volatile UINT64 *)(UINTN)WT_L1)[i] = 0;
    ((volatile UINT64 *)(UINTN)WT_L2)[i] = 0;
    ((volatile UINT64 *)(UINTN)WT_L3)[i] = 0;
  }
  ((volatile UINT64 *)(UINTN)WT_L1)[WT_POOL >> 30] = WT_L2 | 3;
  ((volatile UINT64 *)(UINTN)WT_L2)[(WT_POOL >> 21) & 511] = WT_L3 | 3;
  for (UINT32 i = 0; i < WT_POOL_SIZE / 4096; i++) {
    ((volatile UINT64 *)(UINTN)WT_L3)[((WT_POOL >> 12) & 511) + i] = (WT_POOL + i * 4096) | 0xE43;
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
  MmioWrite32 (WT_SMR (WT_ENTRY), 0x80001001);
  WtDsb ();

  Good = MmioRead32 (WT_SMR (WT_ENTRY)) == 0x80001001 && MmioRead32 (WT_S2CR (WT_ENTRY)) == WT_CB && MmioRead32 (Bank) == 0x127 &&
         MmioRead32 (Bank + 0x30) == 0x00802020 && MmioRead32 (Bank + 0x20) == (UINT32)WT_L1 && MmioRead32 (Bank + 0x24) == 0x00010000 &&
         MmioRead32 (Bank + 0x38) == 0x44 && ((MmioRead32 (WT_CBAR (WT_CB)) >> 16) & 3) == 1 && (MmioRead32 (WT_CBA2R (WT_CB)) & 1) == 1 &&
         WtMem32 (WT_L3 + 8 * ((WT_POOL >> 12) & 511)) == (WT_POOL | 0xE43);
  WtLog ("wall smr %08x s2cr %08x cbar %08x cba2r %08x sctlr %08x tcr %08x %08x ttbr %08x %08x mair %08x fsr %08x gfsr %08x\r\n", MmioRead32 (WT_SMR (WT_ENTRY)), MmioRead32 (WT_S2CR (WT_ENTRY)),
         MmioRead32 (WT_CBAR (WT_CB)), MmioRead32 (WT_CBA2R (WT_CB)), MmioRead32 (Bank), MmioRead32 (Bank + 0x30), MmioRead32 (Bank + 0x10), MmioRead32 (Bank + 0x20), MmioRead32 (Bank + 0x24),
         MmioRead32 (Bank + 0x38), MmioRead32 (Bank + 0x58), MmioRead32 (WT_SMMU + 0x48));
  if (!Good) {
    WtWallOff ();
  }
  return Good;
}
