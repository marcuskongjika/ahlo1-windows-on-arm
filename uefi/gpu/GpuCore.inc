// SPDX-License-Identifier: MPL-2.0
//
// Wakes up the Adreno 613 and lets it run commands. Uses only: MmioRead32, MmioWrite32, WtLog, WtSave, WtUs, WtDsb, WtPause,
// WtVote, WtLookup, WtSecure and GpuSpot (what the memory at a GPU address looks like for the CPU), so it also runs on a PC.
//
#define GCC(o)     (0x00100000UL + (o))
#define GCP(o)     (0x03D90000UL + (o))
#define GPU(r)     (0x03D00000UL + 4UL * (r))
#define GMMU(o)    (0x03DA0000UL + (o))
#define GPU_RING   GP_RING
#define GPU_SQE    GP_SQE
#define GPU_FENCE  GP_FENCE
#define GPU_PIC    GP_PIC
#define GPU_L1     GP_L1
#define GPU_L2     GP_L2
#define GPU_META   GP_META
#define GPU_ZAP    0x8941A000UL
#define GPU_PAS    13
#define GPU_RING_DW GP_RING_DW
#define GPU_SIDE   256

STATIC BOOLEAN mGpuCx = FALSE, mGpuGx = FALSE, mGpuCore = FALSE, mGpuSmmu = FALSE, mGpuSqe = FALSE;
STATIC UINT32  mGpuW = 0, mGpuSpeed = 0;

STATIC UINT32
GpuSet (IN UINT64 A, IN UINT32 Clear, IN UINT32 Set)
{
  UINT32 V = (MmioRead32 (A) & ~Clear) | Set;

  MmioWrite32 (A, V);
  WtDsb ();
  return V;
}

// Waits until (register & Mask) == Want
STATIC BOOLEAN
GpuWait (IN CONST CHAR8 *What, IN UINT64 A, IN UINT32 Mask, IN UINT32 Want, IN UINT32 Us)
{
  UINT64 Start = WtUs ();
  UINT32 V;

  do {
    V = MmioRead32 (A);
    if ((V & Mask) == Want) {
      WtLog ("ok %a %08x after %ld us\r\n", What, V, WtUs () - Start);
      return TRUE;
    }
  } while (WtUs () - Start < Us);
  WtLog ("NO %a: %08x\r\n", What, V);
  return FALSE;
}

STATIC BOOLEAN
GpuClock (IN CONST CHAR8 *What, IN UINT64 A)
{
  GpuSet (A, 0, 1);
  return GpuWait (What, A, BIT31, 0, 1500);
}

STATIC BOOLEAN
GpuRate (IN CONST CHAR8 *What, IN UINT64 Cmd, IN UINT32 Cfg)
{
  MmioWrite32 (Cmd + 4, Cfg);
  GpuSet (Cmd, 0, 1);
  return GpuWait (What, Cmd, 1, 0, 1500);
}

STATIC BOOLEAN
GpuRails (VOID)
{
  STATIC CONST CHAR8 *Name[] = { "mx.lvl", "cx.lvl" };

  for (UINT32 i = 0; i < 2; i++) {
    UINT32 Index, Address = WtLookup (Name[i], 0x180, &Index), Error;

    if (Address == 0 || Index > 15) {
      WtLog ("rail %a missing\r\n", Name[i]);
      return FALSE;
    }
    Error = WtVote (1, &Address, &Index);
    WtLog ("rail %a index %d: %d\r\n", Name[i], Index, Error);
    if (Error != 0) {
      return FALSE;
    }
  }
  return TRUE;
}

STATIC CONST CHAR8 *
GpuPowerUp (VOID)
{
  UINT32 V;

  if (!GpuRails ()) {
    return "rails";
  }
  if (!WtSave ("GPU: main clock block")) {
    return "log not saved";
  }
  WtLog ("gcc cfg %08x votes %08x memnoc %08x dvm %08x ddr %08x\r\n", MmioRead32 (GCC (0x81004)), MmioRead32 (GCC (0x62000)), MmioRead32 (GCC (0x81010)), MmioRead32 (GCC (0x81018)), MmioRead32 (GCC (0x81154)));
  GpuSet (GCC (0x81004), 0, 1);
  if (!GpuWait ("gpu config bus", GCC (0x81004), BIT31, 0, 1500)) {
    return "config bus";
  }
  if (!WtSave ("GPU: its own clock block, first read")) {
    return "log not saved";
  }
  WtLog ("gpucc cx %08x hw %08x gx %08x clamp %08x pll %08x core %08x smmu vote %08x\r\n", MmioRead32 (GCP (0x9108)), MmioRead32 (GCP (0x953C)), MmioRead32 (GCP (0x905C)), MmioRead32 (GCP (0x9504)), MmioRead32 (GCP (0)), MmioRead32 (GCP (0x90A8)), MmioRead32 (GCP (0x7000)));
  if ((MmioRead32 (GCP (0x953C)) & BIT31) != 0 || (MmioRead32 (GCP (0x905C)) & BIT31) != 0) {
    return "GPU is on already";
  }
  GpuSet (GCC (0x62000), 0, BIT15 | BIT16);
  GpuSet (GCC (0x81010), 0, 1);
  GpuSet (GCC (0x81018), 0, 1);
  GpuSet (GCC (0x81154), 0, 1);

  if (!WtSave ("GPU: outer power switch")) {
    return "log not saved";
  }
  GpuSet (GCP (0x911C), 0, 1);
  V = GpuSet (GCP (0x9108), BIT1 | BIT2 | 0xF000, 0x8000);
  mGpuCx = TRUE;
  MmioWrite32 (GCP (0x9108), V & ~1u);
  WtDsb ();
  WtPause (2);
  if (!GpuWait ("outer power", GCP (0x953C), BIT31, BIT31, 1500)) {
    return "outer power";
  }
  GpuSet (GCP (0x9108), 0, BIT11);

  if (!WtSave ("GPU: clock generator")) {
    return "log not saved";
  }
  if ((MmioRead32 (GCP (0)) & BIT31) == 0) {
    MmioWrite32 (GCP (0x10), 0x00440023);
    MmioWrite32 (GCP (0x14), 0x6AAA);
    MmioWrite32 (GCP (0x20), 0x20485699);
    MmioWrite32 (GCP (0x24), 0x00182261);
    MmioWrite32 (GCP (0x28), 0x32AA299C);
    MmioWrite32 (GCP (0x18), 0x1);
    MmioWrite32 (GCP (0x1C), 0x805);
    GpuSet (GCP (0x00), BIT0, 0);
    MmioWrite32 (GCP (0x04), 0);
    GpuSet (GCP (0x00), 0, BIT2);
    MmioWrite32 (GCP (0x04), 1);
    WtDsb ();
  }
  if (!GpuWait ("generator 680 MHz", GCP (0), BIT31, BIT31, 1500)) {
    return "clock generator";
  }
  GpuSet (GCP (0x18), 0, 7);
  GpuSet (GCP (0x00), 0, BIT0);
  if (!GpuRate ("gmu rate", GCP (0x9318), 0x602) || !GpuRate ("hub rate", GCP (0x93EC), 0x603)) {
    return "helper rates";
  }
  if (!GpuClock ("cxo", GCP (0x9144)) || !GpuClock ("cx gmu", GCP (0x913C)) || !GpuClock ("hub cx", GCP (0x9148)) || !GpuClock ("hub aon", GCP (0x93E8))) {
    return "helper clocks";
  }
  GpuSet (GCP (0x9130), 0, 1);
  GpuSet (GCP (0x9150), 0, 1);
  GpuSet (GCP (0x7000), 0, 1);
  WtPause (10);
  WtLog ("dvm %08x memnoc %08x smmu vote %08x\r\n", MmioRead32 (GCP (0x9130)), MmioRead32 (GCP (0x9150)), MmioRead32 (GCP (0x7000)));

  if (!WtSave ("GPU: inner power switch")) {
    return "log not saved";
  }
  GpuSet (GCP (0x9058), 0, 1);
  WtPause (2);
  GpuSet (GCP (0x9058), 1, 0);
  GpuSet (GCP (0x9504), 0, BIT4);
  WtPause (2);
  GpuSet (GCP (0x9504), BIT4, 0);
  GpuSet (GCP (0x9504), BIT0, 0);
  V = GpuSet (GCP (0x905C), BIT1 | BIT2, 0);
  mGpuGx = TRUE;
  MmioWrite32 (GCP (0x905C), V & ~1u);
  WtDsb ();
  WtPause (2);
  if (!GpuWait ("inner power", GCP (0x905C), BIT31, BIT31, 1500)) {
    return "inner power";
  }
  GpuSet (GCP (0x905C), 0, BIT11);
  if (!GpuRate ("core rate 340 MHz", GCP (0x9070), 0x103) || !GpuClock ("core clock", GCP (0x90A8))) {
    return "core clock";
  }
  mGpuCore = TRUE;
  return NULL;
}

STATIC CONST CHAR8 *
GpuAnswers (VOID)
{
  UINT32 A, B;

  if (!mGpuCore || (MmioRead32 (GCP (0x905C)) & BIT31) == 0 || (MmioRead32 (GCP (0x90A8)) & BIT31) != 0) {
    return "not on";
  }
  WtLog ("status %08x fault %08x\r\n", MmioRead32 (GPU (0x210)), MmioRead32 (GPU (0x821)));
  A = MmioRead32 (GPU (0x980));
  WtPause (1000);
  B = MmioRead32 (GPU (0x980));
  MmioWrite32 (GPU (0x8C3), 48);
  WtDsb ();
  WtLog ("counter %08x -> %08x, %d ticks in about 1 ms, test register %x\r\n", A, B, B - A, MmioRead32 (GPU (0x8C3)));
  return B - A > 10000 && B - A < 200000 && MmioRead32 (GPU (0x8C3)) == 48 ? NULL : "no sane answer";
}

// The GPU can reach its own 2 MB and nothing else
STATIC CONST CHAR8 *
GpuWall (VOID)
{
  UINT32 Cr0, Id0, Id1, Page, Groups, Banks;
  UINT64 Bank, Start;

  if ((MmioRead32 (GCP (0x7000)) & 1) == 0) {
    return "no SMMU vote";
  }
  Cr0    = MmioRead32 (GMMU (0));
  Id0    = MmioRead32 (GMMU (0x20));
  Id1    = MmioRead32 (GMMU (0x24));
  Page   = (Id1 & BIT31) != 0 ? 0x10000 : 0x1000;
  Bank   = GMMU ((UINT64)Page << (((Id1 >> 28) & 7) + 1));
  Groups = Id0 & 0xFF;
  Banks  = Id1 & 0xFF;
  WtLog ("smmu cr0 %08x id %08x %08x: page %x bank 0 at %lx, %d groups, %d banks, faults %08x\r\n", Cr0, Id0, Id1, Page, Bank, Groups, Banks, MmioRead32 (GMMU (0x48)));
  if (Page != 0x1000 || Bank != GMMU (0x8000) || Groups == 0 || Banks == 0) {
    return "SMMU looks different";
  }
  for (UINT32 i = 0; i < Groups && i < 7; i++) {
    UINT32 Smr = MmioRead32 (GMMU (0x800 + 4 * i));

    WtLog ("group %d smr %08x s2cr %08x\r\n", i, Smr, MmioRead32 (GMMU (0xC00 + 4 * i)));
    if ((Smr & BIT31) != 0) {
      return "SMMU group in use";
    }
  }
  WtLog ("bank 0 type %08x %08x sctlr %08x\r\n", MmioRead32 (GMMU (0x1000)), MmioRead32 (GMMU (0x1800)), MmioRead32 (Bank));
  if ((Cr0 & 1) != 0) {
    return "SMMU is switched off";
  }

  for (UINT32 i = 0; i < 512; i++) {
    GpuSpot (GPU_L1)[2 * i] = 0;
    GpuSpot (GPU_L1)[2 * i + 1] = 0;
    GpuSpot (GPU_L2)[2 * i] = 0;
    GpuSpot (GPU_L2)[2 * i + 1] = 0;
    GpuSpot (GP_L3)[2 * i] = i < ((GP_RING - GP_POOL) >> 12) ? 0 : (UINT32)(GP_POOL + 4096 * i) | (GP_POOL + 4096 * i - GP_SQE < GP_SQE_SIZE ? GP_PTE_RO : GP_PTE_RW);
    GpuSpot (GP_L3)[2 * i + 1] = 0;
  }
  GpuSpot (GPU_L1)[2 * (GP_POOL >> 30)]         = (UINT32)GPU_L2 | GP_TABLE;
  GpuSpot (GPU_L2)[2 * ((GP_POOL >> 21) & 511)] = (UINT32)GP_L3 | GP_TABLE;
  WtDsb ();
  if (!WtSave ("GPU: memory wall")) {
    return "log not saved";
  }
  MmioWrite32 (Bank, 0);
  MmioWrite32 (GMMU (0x1800), 1);
  MmioWrite32 (GMMU (0x1000), 0x0001F300);
  MmioWrite32 (Bank + 0x10, 0x00038011);
  MmioWrite32 (Bank + 0x30, 0x00802020);
  MmioWrite32 (Bank + 0x20, (UINT32)GPU_L1);
  MmioWrite32 (Bank + 0x24, 0);
  MmioWrite32 (Bank + 0x28, 0);
  MmioWrite32 (Bank + 0x2C, 0);
  MmioWrite32 (Bank + 0x38, 0x44);
  MmioWrite32 (Bank + 0x3C, 0);
  MmioWrite32 (Bank + 0x58, MmioRead32 (Bank + 0x58));
  WtDsb ();
  MmioWrite32 (Bank + 0x618, 0);
  MmioWrite32 (Bank + 0x7F0, 0);
  WtDsb ();
  for (Start = WtUs (); (MmioRead32 (Bank + 0x7F4) & 1) != 0;) {
    if (WtUs () - Start > 100000) {
      return "SMMU flush";
    }
  }
  MmioWrite32 (Bank, 0x127);
  MmioWrite32 (GMMU (0xC00), 0);
  WtDsb ();
  mGpuSmmu = TRUE;
  MmioWrite32 (GMMU (0x800), 0x84000000);
  WtDsb ();
  WtLog ("wall smr %08x s2cr %08x type %08x %08x sctlr %08x tcr %08x %08x ttbr %08x %08x mair %08x\r\n", MmioRead32 (GMMU (0x800)), MmioRead32 (GMMU (0xC00)), MmioRead32 (GMMU (0x1000)), MmioRead32 (GMMU (0x1800)),
         MmioRead32 (Bank), MmioRead32 (Bank + 0x30), MmioRead32 (Bank + 0x10), MmioRead32 (Bank + 0x20), MmioRead32 (Bank + 0x24), MmioRead32 (Bank + 0x38));
  return MmioRead32 (GMMU (0x800)) == 0x84000000 && MmioRead32 (GMMU (0xC00)) == 0 && MmioRead32 (Bank) == 0x127 && MmioRead32 (Bank + 0x20) == (UINT32)GPU_L1 && MmioRead32 (Bank + 0x30) == 0x00802020 ? NULL : "the wall did not stick";
}

STATIC VOID
GpuCoreSetup (VOID)
{
  STATIC CONST struct { UINT32 Reg, Value; } R[] = {
    { 0x3C45, 0 }, { 0x0016, 0 },
    { 0x0842, 1 }, { 0x0C01, 1 }, { 0x8601, 1 }, { 0x8E05, 1 }, { 0x9E01, 1 }, { 0xBE05, 1 }, { 0xA601, 1 }, { 0x9601, 1 }, { 0x0E00, 1 }, { 0xAE01, 1 }, { 0xB601, 1 }, { 0xF810, 1 },
    { 0x3C03, 0x00071620 }, { 0x3C04, 0x00071620 }, { 0x3C05, 0x00071620 }, { 0x3C06, 0x00071620 }, { 0x0011, 3 },
    { 0x050B, 0xFFFFFFFF },
    { 0x0E05, 0xFFFFFFC0 }, { 0x0E06, 0x0001FFFF }, { 0x0E09, 0xFFFFF000 }, { 0x0E0A, 0x0001FFFF }, { 0x0E07, 0xFFFFF000 }, { 0x0E08, 0x0001FFFF },
    { 0x0E0B, 0x00100000 }, { 0x0E0C, 0 }, { 0x0E0D, 0x00120FFF }, { 0x0E0E, 0 }, { 0x0E18, 0x804 }, { 0x0E17, 4 },
    { 0x08C2, 0x00800060 }, { 0x08C1, 0x40201B16 }, { 0x08C3, 48 }, { 0x090E, 47 },
    { 0x9E00, 0x00080000 }, { 0x098D, 1 }, { 0x0500, 1 },
    { 0x8E08, 2 }, { 0xB604, 2 }, { 0xAE02, 2 }, { 0x0E01, 0x00200000 },
    { 0x001F, 0x403FFFFF }, { 0x0E19, 0x80 },
    { 0x0038, 0 }, { 0x0037, 0xFFFFFFFF },
  };

  for (UINT32 i = 0; i < ARRAY_SIZE (R); i++) {
    MmioWrite32 (GPU (R[i].Reg), R[i].Value);
  }
  WtDsb ();
}

// ---- commands ----

STATIC UINT32
GpuOdd (IN UINT32 V)
{
  V ^= V >> 16;
  V ^= V >> 8;
  V ^= V >> 4;
  return (0x9669 >> (V & 15)) & 1;
}

STATIC VOID
GpuPut (IN UINT32 V)
{
  if (mGpuW < GPU_RING_DW - 16) {
    GpuSpot (GPU_RING)[mGpuW++] = V;
  }
}

STATIC VOID GpuPkt7 (IN UINT32 Op, IN UINT32 Count)  { GpuPut (0x70000000 | Count | GpuOdd (Count) << 15 | Op << 16 | GpuOdd (Op) << 23); }
STATIC VOID GpuReg (IN UINT32 Reg, IN UINT32 Value)  { GpuPut (0x40000000 | 1 | GpuOdd (1) << 7 | Reg << 8 | GpuOdd (Reg) << 27); GpuPut (Value); }

STATIC VOID
GpuTrouble (VOID)
{
  UINT64 Bank = GMMU (0x8000);

  WtLog ("rptr %d wptr %d status %08x int %08x hw fault %08x cp int %08x protect %08x\r\n", MmioRead32 (GPU (0x806)), MmioRead32 (GPU (0x807)), MmioRead32 (GPU (0x210)), MmioRead32 (GPU (0x201)), MmioRead32 (GPU (0x821)), MmioRead32 (GPU (0x823)), MmioRead32 (GPU (0x824)));
  WtLog ("smmu fsr %08x far %08x%08x syndrome %08x global %08x\r\n", MmioRead32 (Bank + 0x58), MmioRead32 (Bank + 0x64), MmioRead32 (Bank + 0x60), MmioRead32 (Bank + 0x68), MmioRead32 (GMMU (0x48)));
}

STATIC BOOLEAN
GpuGo (IN CONST CHAR8 *What)
{
  UINT64 Start = WtUs ();

  WtDsb ();
  MmioWrite32 (GPU (0x807), mGpuW);
  WtDsb ();
  while (WtUs () - Start < 500000) {
    if (MmioRead32 (GPU (0x806)) == mGpuW && (MmioRead32 (GPU (0x210)) & ~1u) == 0) {
      WtLog ("GPU DID: %a, %ld us\r\n", What, WtUs () - Start);
      return TRUE;
    }
  }
  WtLog ("GPU STUCK: %a\r\n", What);
  GpuTrouble ();
  return FALSE;
}

STATIC CONST CHAR8 *
GpuStart (IN CONST UINT8 *Sqe, IN UINT32 SqeSize)
{
  STATIC CONST UINT32 Init[] = { 0x2F, 3, 0x20000000, 0, 0, 0, 0, 0 };

  for (UINT64 At = GP_RING; At < GP_POOL + GP_POOL_SIZE; At += 4) {
    GpuSpot (At)[0] = 0;
  }
  // The first word of the file is not code
  for (UINT32 i = 4; i + 4 <= SqeSize; i += 4) {
    GpuSpot (GPU_SQE)[i / 4 - 1] = Sqe[i] | Sqe[i + 1] << 8 | Sqe[i + 2] << 16 | (UINT32)Sqe[i + 3] << 24;
  }
  WtDsb ();
  GpuCoreSetup ();
  MmioWrite32 (GPU (0x802), 0x0800020C);
  MmioWrite32 (GPU (0x800), (UINT32)GPU_RING);
  MmioWrite32 (GPU (0x801), 0);
  MmioWrite32 (GPU (0x830), (UINT32)GPU_SQE);
  MmioWrite32 (GPU (0x831), 0);
  WtDsb ();
  mGpuW   = 0;
  mGpuSqe = TRUE;
  MmioWrite32 (GPU (0x808), 1);
  WtDsb ();
  GpuPkt7 (0x48, 8);
  for (UINT32 i = 0; i < 8; i++) {
    GpuPut (Init[i]);
  }
  return GpuGo ("start of the command processor") ? NULL : "command processor";
}

STATIC CONST CHAR8 *
GpuUnlock (IN CONST UINT8 *Meta, IN UINT32 MetaSize, IN CONST UINT8 *Code, IN UINT32 CodeSize)
{
  if (MetaSize > 0x2000 || CodeSize > 0x1000) {
    return "zap file size";
  }
  for (UINT32 i = 0; i < 0x2000; i += 4) {
    UINT32 V = 0;

    for (UINT32 k = 0; k < 4 && i + k < MetaSize; k++) {
      V |= (UINT32)Meta[i + k] << (8 * k);
    }
    GpuSpot (GPU_META)[i / 4] = V;
  }
  WtDsb ();
  if (!WtSecure ("zap header", 0x02000201, 0x82, GPU_PAS, GPU_META, 0, 3, 0)) {
    return "zap header refused";
  }
  if (!WtSecure ("zap memory", 0x02000202, 3, GPU_PAS, GPU_ZAP, 0x1000, 3, 0)) {
    return "zap memory refused";
  }
  for (UINT32 i = 0; i < 0x1000; i += 4) {
    UINT32 V = 0;

    for (UINT32 k = 0; k < 4 && i + k < CodeSize; k++) {
      V |= (UINT32)Code[i + k] << (8 * k);
    }
    GpuSpot (GPU_ZAP)[i / 4] = V;
  }
  WtDsb ();
  if (!WtSave ("GPU: secure start")) {
    return "log not saved";
  }
  if (!WtSecure ("zap start", 0x02000205, 1, GPU_PAS, 0, 0, 1, 0)) {
    return "zap start refused";
  }
  GpuPkt7 (0x66, 1);
  GpuPut (0);
  return GpuGo ("leave secure mode") ? NULL : "leave secure mode";
}

STATIC VOID
GpuEvent (IN UINT32 Event, IN UINT32 Value)
{
  GpuPkt7 (0x46, 4);
  GpuPut (Event);
  GpuPut ((UINT32)GPU_FENCE + 64);
  GpuPut (0);
  GpuPut (Value);
}

// Which lines wait at the interrupt controller: remembers them, or reports what changed since then
STATIC VOID
GpuLines (IN CONST CHAR8 *When)
{
  STATIC UINT32 Was[32];
  UINT32        Changed = 0;

  for (UINT32 i = 1; i < 32; i++) {
    UINT32 Now = MmioRead32 (0x17200200 + 4 * i);

    if (When != NULL && Now != Was[i]) {
      WtLog ("%a: lines %d-%d were %08x, now %08x\r\n", When, 32 * i, 32 * i + 31, Was[i], Now);
      Changed++;
    }
    Was[i] = Now;
  }
  if (When != NULL) {
    WtLog ("%a: %d words changed. gpu status %08x mask %08x, line 332: group %d edge %d active %d route %08x\r\n", When, Changed, MmioRead32 (GPU (0x201)), MmioRead32 (GPU (0x38)),
           (MmioRead32 (0x172000A8) >> 12) & 1, (MmioRead32 (0x17200C50) >> 25) & 1, (MmioRead32 (0x17200328) >> 12) & 1, MmioRead32 (0x17206000 + 8 * 332));
  }
}

STATIC CONST CHAR8 *
GpuWrites (VOID)
{
  GpuPkt7 (0x3D, 3);
  GpuPut ((UINT32)GPU_FENCE);
  GpuPut (0);
  GpuPut (0x600DF00D);
  GpuPkt7 (0x12, 0);
  GpuPkt7 (0x26, 0);
  if (!GpuGo ("memory write")) {
    return "memory write";
  }
  WtLog ("the GPU wrote %08x\r\n", GpuSpot (GPU_FENCE)[0]);
  if (GpuSpot (GPU_FENCE)[0] != 0x600DF00D) {
    return "wrong value in memory";
  }
  // Fence with interrupt. The line stays closed at the interrupt controller, only its waiting bit is read
  GpuLines (NULL);
  MmioWrite32 (GPU (0x38), 0x03D0E242);
  WtDsb ();
  GpuEvent (BIT31 | 4, 0xF00D0001);
  if (!GpuGo ("fence")) {
    return "fence";
  }
  WtPause (100);
  WtLog ("fence %08x, gpu interrupts %08x, controller 332 enabled %d waiting %d\r\n", GpuSpot (GPU_FENCE)[16], MmioRead32 (GPU (0x201)), (MmioRead32 (0x17200128) >> 12) & 1, (MmioRead32 (0x17200228) >> 12) & 1);
  GpuLines ("after the fence");
  MmioWrite32 (GPU (0x37), 0xFFFFFFFF);
  WtDsb ();
  WtPause (100);
  GpuLines ("after clearing it");
  MmioWrite32 (GPU (0x38), 0);
  return GpuSpot (GPU_FENCE)[16] == 0xF00D0001 ? NULL : "fence value";
}

STATIC VOID
GpuFill (IN UINT32 X, IN UINT32 Y, IN UINT32 W, IN UINT32 H, IN UINT32 Rgb)
{
  GpuReg (0x8405, X | Y << 16);
  GpuReg (0x8406, (X + W - 1) | (Y + H - 1) << 16);
  GpuReg (0x8C2C, (Rgb >> 16) & 0xFF);
  GpuReg (0x8C2D, (Rgb >> 8) & 0xFF);
  GpuReg (0x8C2E, Rgb & 0xFF);
  GpuReg (0x8C2F, 0xFF);
  GpuPkt7 (0x26, 0);
  GpuPkt7 (0x2C, 1);
  GpuPut (3);
}

STATIC CONST UINT32 mGpuLogo[4] = { 0xF25022, 0x7FBA00, 0x00A4EF, 0xFFB900 };

STATIC CONST CHAR8 *
GpuDraws (VOID)
{
  UINT32 Bad = 0;

  GpuPkt7 (0x65, 1);
  GpuPut (12);
  GpuPkt7 (0x46, 1);
  GpuPut (0x19);
  GpuPkt7 (0x26, 0);
  GpuReg (0x8E04, 0x04100000);
  GpuReg (0x8E01, 1);
  GpuReg (0x8E07, 0x01000000);
  GpuReg (0x8C01, 0);
  GpuReg (0x8C00, 0x00F03080);
  GpuReg (0x8400, 0x00F03080);
  GpuReg (0xACC0, 0x0000F180);
  GpuReg (0x8C17, 0x30 | 1 << 10);
  GpuReg (0x8C18, (UINT32)GPU_PIC);
  GpuReg (0x8C19, 0);
  GpuReg (0x8C1A, GPU_SIDE * 4 / 64);
  GpuFill (0, 0, GPU_SIDE, GPU_SIDE, 0x101820);
  for (UINT32 i = 0; i < 4; i++) {
    GpuFill ((i & 1) ? 132 : 12, (i & 2) ? 132 : 12, 112, 112, mGpuLogo[i]);
  }
  GpuEvent (BIT30 | 0x1D, 0xF00D0002);
  GpuEvent (4, 0xF00D0003);
  GpuPkt7 (0x26, 0);
  if (!GpuGo ("drawing")) {
    return "drawing";
  }
  WtPause (1000);
  WtLog ("fence %08x, pixels", GpuSpot (GPU_FENCE)[16]);
  for (UINT32 i = 0; i < 5; i++) {
    UINT32 X = i == 4 ? 128 : (i & 1) ? 188 : 68, Y = i == 4 ? 128 : (i & 2) ? 188 : 68;
    UINT32 P = GpuSpot (GPU_PIC)[Y * GPU_SIDE + X];

    WtLog (" %08x", P);
    Bad += (P & 0xFFFFFF) != (i == 4 ? 0x101820 : mGpuLogo[i]);
  }
  WtLog ("\r\n");
  return Bad == 0 ? NULL : "picture is wrong";
}

STATIC CONST CHAR8 *
GpuSpeed (VOID)
{
  UINT64 Start;

  for (UINT32 i = 0; i < 200; i++) {
    GpuFill (0, 0, GPU_SIDE, GPU_SIDE, i);
  }
  GpuEvent (BIT30 | 0x1D, 0xF00D0004);
  GpuPkt7 (0x26, 0);
  Start = WtUs ();
  if (!GpuGo ("200 fills")) {
    return "speed";
  }
  Start = WtUs () - Start;
  mGpuSpeed = (UINT32)(200 * GPU_SIDE * GPU_SIDE / (Start + 1));
  WtLog ("%d million pixels per second\r\n", mGpuSpeed);
  return NULL;
}
