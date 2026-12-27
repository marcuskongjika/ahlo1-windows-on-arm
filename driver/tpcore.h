// SPDX-License-Identifier: MPL-2.0
// FocalTech FT8725 over hand-switched pins, plus the touch report for Windows.
// Shared by the driver and the test on the PC. Needs TP_RD, TP_WR, TP_STALL (us) and TP_SLEEP (ms, true = stop).
#define TP_MISO  0
#define TP_MOSI  1
#define TP_CLK   2
#define TP_CS    3
#define TP_RESET 12

#define TP_PRAM_LENGTH 53648
#define TP_DRAM_LENGTH 4868
#define TP_REPORT      62
#define TP_FINGERS     10
#define TP_MAX_X       1079
#define TP_MAX_Y       2407

static const unsigned char TpPins[] = { TP_MISO, TP_MOSI, TP_CLK, TP_CS, TP_RESET };

typedef struct {
  unsigned char  Tip;
  unsigned short X;
  unsigned short Y;
} TP_CONTACT;

typedef struct {
  unsigned int Stage;    // 1 pins ok, 2 chip answers, 3 program loaded, 4 running
  unsigned int BootId;
  unsigned int Sum1;
  unsigned int Sum2;
  unsigned int Start;
  unsigned int Reads;
  unsigned int Bad;
  unsigned int Points;
  unsigned int Reports;
  unsigned int Restarts;
  unsigned int Idle;     // "just started, no touch yet" answers
  unsigned int Lost;     // times the chip said its program is gone
  unsigned int Other;    // last answer type we do not know
  unsigned int Misses;   // bad readings in a row
} TP_STATUS;

static void TpSet (int Pin, int High)
{
  TP_WR (Pin, 4, High ? 2 : 0);
  (void)TP_RD (Pin, 4);
}

static int TpGet (int Pin)
{
  return TP_RD (Pin, 4) & 1;
}

static unsigned char TpByte (unsigned char Out)
{
  unsigned char In = 0;
  int           b;

  for (b = 0; b < 8; b++) {
    TpSet (TP_MOSI, (Out & 0x80) != 0);
    Out = (unsigned char)(Out << 1);
    TP_STALL (1);
    TpSet (TP_CLK, 1);
    In = (unsigned char)((In << 1) | TpGet (TP_MISO));
    TP_STALL (1);
    TpSet (TP_CLK, 0);
  }
  return In;
}

static unsigned short TpCrc (const unsigned char *Data, unsigned int Length)
{
  unsigned short Crc = 0xFFFF;
  unsigned int   i;
  int            b;

  for (i = 0; i < Length; i++) {
    Crc ^= Data[i];
    for (b = 0; b < 8; b++) {
      Crc = (unsigned short)((Crc & 1) ? (Crc >> 1) ^ 0x8408 : Crc >> 1);
    }
  }
  return Crc;
}

static void TpWrite (unsigned char Command, const unsigned char *Data, unsigned int Length)
{
  unsigned int i;

  TpSet (TP_CS, 0);
  TP_STALL (2);
  TpByte (Command);
  TpByte (0);
  TpByte ((unsigned char)(Length >> 8));
  TpByte ((unsigned char)Length);
  if (Length != 0) {
    TpByte (0);
    TpByte (0);
    TpByte (0);
    for (i = 0; i < Length; i++) {
      TpByte (Data[i]);
    }
  }
  TP_STALL (2);
  TpSet (TP_CS, 1);
  TP_STALL (50);
  TP_STALL (50);
  TP_STALL (50);
  TP_STALL (50);
}

static int TpRead (unsigned char Command, unsigned char *Data, unsigned int Length)
{
  unsigned int   Try, i;
  unsigned char  Status, Low, High;
  unsigned short Crc;

  for (Try = 0; Try < 3; Try++) {
    TpSet (TP_CS, 0);
    TP_STALL (2);
    TpByte (Command);
    TpByte (0xA0);
    TpByte ((unsigned char)(Length >> 8));
    Status = TpByte ((unsigned char)Length);
    TpByte (0);
    TpByte (0);
    TpByte (0);
    for (i = 0; i < Length; i++) {
      Data[i] = TpByte (0);
    }
    Low  = TpByte (0);
    High = TpByte (0);
    TP_STALL (2);
    TpSet (TP_CS, 1);
    TP_STALL (50);
    TP_STALL (50);
    TP_STALL (50);
    TP_STALL (50);
    Crc = TpCrc (Data, Length);
    if ((Status & 0xA0) == 0 && Low == (Crc & 0xFF) && High == (Crc >> 8)) {
      return 1;
    }
  }
  return 0;
}

static void TpLoad (unsigned int Address, const unsigned char *Data, unsigned int Length)
{
  while (Length != 0) {
    unsigned int  Part = Length < 32752 ? Length : 32752;
    unsigned char At[3];

    At[0] = (unsigned char)(Address >> 16);
    At[1] = (unsigned char)(Address >> 8);
    At[2] = (unsigned char)Address;
    TpWrite (0xAD, At, 3);
    TpWrite (0xAE, Data, Part);
    Address += Part;
    Data    += Part;
    Length  -= Part;
  }
}

static unsigned int TpChecksum (unsigned int Length)
{
  unsigned char Range[6] = { 0, 0, 0, 0, 0, 0 };
  unsigned char Value[2] = { 0, 0 };
  int           i;

  Range[3] = (unsigned char)(Length >> 16);
  Range[4] = (unsigned char)(Length >> 8);
  Range[5] = (unsigned char)Length;
  TpWrite (0xCC, Range, 6);
  for (i = 0; i < 100; i++) {
    if (TP_SLEEP (4)) {
      return 0x40000;
    }
    if (TpRead (0xCE, Value, 1) && Value[0] == 0xA5) {
      return TpRead (0xCD, Value, 2) ? (unsigned int)((Value[0] << 8) | Value[1]) : 0x10000;
    }
  }
  return 0x20000;
}

// Take the pins over. Levels first, then direction, so nothing jumps. Bits 10 and up stay as they are.
static int TpPinsOn (unsigned int *Saved)
{
  int i;

  for (i = 0; i < 5; i++) {
    Saved[i] = TP_RD (TpPins[i], 0);
    // Bit 11 without bit 12: the pin belongs to another processor. All ones: not readable
    if (Saved[i] == 0xFFFFFFFF || ((Saved[i] & 0x800) != 0 && (Saved[i] & 0x1000) == 0)) {
      return 0;
    }
  }
  for (i = 0; i < 5; i++) {
    int          Pin  = TpPins[i];
    unsigned int Keep = Saved[i] & ~0x3FFu;

    if (Pin == TP_MISO) {
      TP_WR (Pin, 0, Keep | 0x81);
    } else {
      TpSet (Pin, Pin == TP_CS || Pin == TP_RESET);
      TP_WR (Pin, 0, Keep | 0x280);
    }
  }
  return 1;
}

// Give pins 0-3 back. The reset pin stays high, so the chip stays on.
static void TpPinsOff (const unsigned int *Saved)
{
  int i;

  for (i = 0; i < 4; i++) {
    TP_WR (TpPins[i], 0, Saved[i]);
  }
}

// Reset the chip, load its program and start it. Returns 1 when it runs.
static int TpBringUp (const unsigned char *Fw, TP_STATUS *S)
{
  unsigned char B[2] = { 0, 0 };
  int           i;

  S->Stage  = 1;
  S->BootId = 0;
  for (i = 0; i < 3 && S->BootId != 0x8725; i++) {
    TpSet (TP_RESET, 0);
    if (TP_SLEEP (10)) return 0;
    TpSet (TP_RESET, 1);
    if (TP_SLEEP (8)) return 0;
    TpWrite (0x55, 0, 0);
    if (TP_SLEEP (12)) return 0;
    if (TpRead (0x90, B, 2)) {
      S->BootId = (unsigned int)((B[0] << 8) | B[1]);
    }
  }
  if (S->BootId != 0x8725) {
    return 0;
  }
  S->Stage = 2;

  TpLoad (0, Fw, TP_PRAM_LENGTH);
  S->Sum1 = TpChecksum (TP_PRAM_LENGTH);
  if (S->Sum1 != 0xCC8C) return 0;
  TpLoad (0xD00000, Fw + TP_PRAM_LENGTH, TP_DRAM_LENGTH);
  S->Sum2 = TpChecksum (TP_DRAM_LENGTH);
  if (S->Sum2 != 0x6398) return 0;
  S->Stage = 3;

  TpWrite (0x08, 0, 0);
  if (TP_SLEEP (10)) return 0;
  for (i = 0; i < 20; i++) {
    B[0] = 0;
    if (TpRead (0xA3, B, 1)) {
      S->Start = B[0];
      if (B[0] == 0x87) {
        S->Stage = 4;
        return 1;
      }
    }
    if (TP_SLEEP (50)) return 0;
  }
  return 0;
}

// One reading. 1 = Now is valid, 2 = the chip is fine but this is not about fingers,
// 0 = bad reading, -1 = the chip lost its program.
static int TpFingers (TP_CONTACT *Now, TP_STATUS *S)
{
  unsigned char B[TP_REPORT];
  int           i;

  for (i = 0; i < TP_FINGERS; i++) {
    Now[i].Tip = 0;
  }
  S->Reads++;
  if (!TpRead (0x01, B, TP_REPORT)) {
    S->Bad++;
    return 0;
  }
  if (B[1] == 0xEF && B[2] == 0xEF && B[3] == 0xEF) {
    S->Lost++;
    return -1;
  }
  // All FF with a good CRC: the program runs, but nobody has touched the screen since it started
  if (B[1] == 0xFF && B[2] == 0xFF && B[3] == 0xFF) {
    S->Idle++;
    return 1;
  }
  if ((B[1] >> 4) != 0) {
    S->Other = B[1];
    return 2;
  }
  if ((B[1] & 0xF) == 0) {
    return 1;
  }
  for (i = 0; i < TP_FINGERS; i++) {
    unsigned char *P     = &B[2 + 6 * i];
    unsigned int   Id    = P[2] >> 4;
    unsigned int   Event = P[0] >> 6;
    unsigned int   X     = ((unsigned int)(P[0] & 0xF) << 8) | P[1];
    unsigned int   Y     = ((unsigned int)(P[2] & 0xF) << 8) | P[3];

    if (Id >= TP_FINGERS) {
      break;
    }
    if ((Event == 0 || Event == 2) && X <= TP_MAX_X && Y <= TP_MAX_Y) {
      Now[Id].Tip = 1;
      Now[Id].X   = (unsigned short)X;
      Now[Id].Y   = (unsigned short)Y;
      S->Points++;
    }
  }
  return 1;
}

// One round of the driver's loop. 1 = report Now, 0 = nothing to report, -1 = start the chip again.
static int TpStep (TP_CONTACT *Now, TP_STATUS *S)
{
  int Result = TpFingers (Now, S);

  if (Result == 0) {
    // About a second of bad readings in a row
    return ++S->Misses >= 60 ? -1 : 0;
  }
  S->Misses = 0;
  return Result == 2 ? 0 : Result;
}

// ---- What Windows sees: a 10 finger touchscreen, 68 x 152 mm ----

#define TP_HID_INPUT   1
#define TP_HID_MAX     2
#define TP_HID_LENGTH  64

#define TP_HID_FINGER \
  0x09, 0x22, 0xA1, 0x02, \
  0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02, \
  0x95, 0x07, 0x81, 0x03, \
  0x09, 0x51, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, \
  0x05, 0x01, 0x55, 0x0E, 0x65, 0x11, 0x75, 0x10, 0x35, 0x00, \
  0x09, 0x30, 0x26, 0x37, 0x04, 0x46, 0xA8, 0x02, 0x81, 0x02, \
  0x09, 0x31, 0x26, 0x67, 0x09, 0x46, 0xF0, 0x05, 0x81, 0x02, \
  0x45, 0x00, 0x55, 0x00, 0x65, 0x00, 0x05, 0x0D, 0xC0

static unsigned char TpHidDescriptor[] = {
  0x05, 0x0D, 0x09, 0x04, 0xA1, 0x01,
  0x85, TP_HID_INPUT,
  TP_HID_FINGER, TP_HID_FINGER, TP_HID_FINGER, TP_HID_FINGER, TP_HID_FINGER,
  TP_HID_FINGER, TP_HID_FINGER, TP_HID_FINGER, TP_HID_FINGER, TP_HID_FINGER,
  // Scan time, 100 us steps
  0x09, 0x56, 0x55, 0x0C, 0x66, 0x01, 0x10, 0x47, 0xFF, 0xFF, 0x00, 0x00, 0x27, 0xFF, 0xFF, 0x00, 0x00, 0x75, 0x10, 0x95, 0x01, 0x81, 0x02,
  0x45, 0x00, 0x55, 0x00, 0x65, 0x00,
  // Number of fingers in this report
  0x09, 0x54, 0x25, 0x0A, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02,
  // Most fingers possible
  0x85, TP_HID_MAX, 0x09, 0x55, 0x25, 0x0A, 0x75, 0x08, 0x95, 0x01, 0xB1, 0x02,
  0xC0
};

// Builds a report from the fingers now and before. Every lifted finger gets one last entry with tip off.
// Returns 0 when there is nothing to tell.
static int TpMakeReport (const TP_CONTACT *Now, TP_CONTACT *Before, unsigned short Time, unsigned char *R)
{
  int Count = 0;
  int i;

  for (i = 0; i < TP_HID_LENGTH; i++) {
    R[i] = 0;
  }
  R[0] = TP_HID_INPUT;
  for (i = 0; i < TP_FINGERS; i++) {
    unsigned char *F = &R[1 + 6 * Count];

    if (!Now[i].Tip && !Before[i].Tip) {
      continue;
    }
    if (Now[i].Tip) {
      Before[i] = Now[i];
    }
    F[0]          = Now[i].Tip;
    F[1]          = (unsigned char)i;
    F[2]          = (unsigned char)Before[i].X;
    F[3]          = (unsigned char)(Before[i].X >> 8);
    F[4]          = (unsigned char)Before[i].Y;
    F[5]          = (unsigned char)(Before[i].Y >> 8);
    Before[i].Tip = Now[i].Tip;
    Count++;
  }
  R[61] = (unsigned char)Time;
  R[62] = (unsigned char)(Time >> 8);
  R[63] = (unsigned char)Count;
  return Count != 0;
}
