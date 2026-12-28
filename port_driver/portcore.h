// SPDX-License-Identifier: MPL-2.0
// When to switch the USB-C port's 5 V output. Shared by the driver and the test on the PC.
// Needs PT_RD (block, register, value*) = 1 when it worked, and PT_WR (value) for the 5 V switch.
#define PT_ATTACHED 0x01   // 150B: something is plugged in
#define PT_WE_FEED  0x80   // 150B: and it wants power from the phone
#define PT_OUTSIDE  0x10   // 1310: a charger or PC feeds the port

typedef struct {
  unsigned int  Offs;      // times 5 V was turned off
  unsigned int  Ons;       // times it was turned on again
  unsigned int  Failed;    // writes that did not stick
  unsigned int  Errors;    // failed readings
  unsigned int  Gone;
  unsigned int  Here;
  unsigned char Port;      // 150B
  unsigned char Out;       // 1140
  unsigned char In;        // 1310
} PT_STATE;

static void PtSwitch (PT_STATE *S, unsigned char On)
{
  unsigned char Now = 0xFF;

  if (PT_WR (On) && PT_RD (0x11, 0x40, &Now) && (Now & 1) == On) {
    S->Out = Now;
    if (On) {
      S->Ons++;
    } else {
      S->Offs++;
    }
  } else {
    S->Failed++;
  }
}

// Runs every 100 ms
static void PtStep (PT_STATE *S)
{
  int Hub;

  if (!PT_RD (0x15, 0x0B, &S->Port) || !PT_RD (0x11, 0x40, &S->Out) || !PT_RD (0x13, 0x10, &S->In)) {
    S->Errors++;
    S->Here = 0;
    return;
  }
  Hub = (S->Port & (PT_ATTACHED | PT_WE_FEED)) == (PT_ATTACHED | PT_WE_FEED);

  // Hub unplugged, or something else is there: stop feeding the port
  if ((S->Out & 1) != 0 && (!Hub || (S->In & PT_OUTSIDE) != 0)) {
    S->Here = 0;
    if (++S->Gone >= 2) {
      S->Gone = 0;
      PtSwitch (S, 0);
    }
    return;
  }
  S->Gone = 0;

  // Hub plugged in again. Never while outside power is there, and not endlessly
  if ((S->Out & 1) == 0 && Hub && (S->In & PT_OUTSIDE) == 0 && S->Ons < 20) {
    if (++S->Here >= 3) {
      S->Here = 0;
      PtSwitch (S, 1);
    }
  } else {
    S->Here = 0;
  }
}
