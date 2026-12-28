// SPDX-License-Identifier: MPL-2.0
// Turns the phone's three buttons into keyboard reports. Shared by the driver and the test on the PC.
#define KEY_POWER   0x01
#define KEY_DOWN    0x02
#define KEY_UP      0x04
#define KEY_REPORT  4        // report 1, the keyboard
#define VOL_REPORT  2        // report 2, the volume, right behind it
#define KEY_BOTH    (KEY_REPORT + VOL_REPORT)

// A small keyboard: report 1 = modifier keys, then two keys (not used). And media controls: report 2 = volume up, volume down
static const unsigned char KeyDescriptor[] = {
  0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,
  0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
  0x19, 0x00, 0x29, 0x65, 0x15, 0x00, 0x25, 0x65, 0x75, 0x08, 0x95, 0x02, 0x81, 0x00,
  0xC0,
  0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02,
  0x15, 0x00, 0x25, 0x01, 0x09, 0xE9, 0x09, 0xEA, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02,
  0x75, 0x06, 0x95, 0x01, 0x81, 0x03,
  0xC0
};

typedef struct {
  unsigned char Begun;
  unsigned char Ignore;    // held since before we started: not a press until it was let go
  unsigned char Before;    // last reading
  unsigned char Down;      // what Windows was told
  unsigned int  Presses;
} KEY_STATE;

static void KeyMakeReport (unsigned char Down, unsigned char *Report)
{
  Report[0] = 1;
  Report[1] = (Down & KEY_POWER) ? 0x08 : 0;   // Windows key
  Report[2] = 0;
  Report[3] = 0;
  Report[4] = 2;
  Report[5] = ((Down & KEY_UP) ? 1 : 0) | ((Down & KEY_DOWN) ? 2 : 0);
}

// Runs about every 20 ms with the buttons that are down. What has to be sent: 1 = the keyboard report, 2 = the volume report
static int KeyStep (KEY_STATE *S, unsigned char Now, unsigned char *Report)
{
  unsigned char Down;
  int           Send;

  if (!S->Begun) {
    S->Begun  = 1;
    S->Ignore = Now;
    S->Before = Now;
  }
  // Two equal readings in a row, so a bouncing contact is one press
  if (Now != S->Before) {
    S->Before = Now;
    return 0;
  }
  S->Ignore &= Now;
  Down = Now & (unsigned char)~S->Ignore;
  if (Down == S->Down) {
    return 0;
  }
  if ((Down & ~S->Down) != 0) {
    S->Presses++;
  }
  Send = (((Down ^ S->Down) & KEY_POWER) ? 1 : 0) | (((Down ^ S->Down) & (KEY_UP | KEY_DOWN)) ? 2 : 0);
  S->Down = Down;
  KeyMakeReport (Down, Report);
  return Send;
}
