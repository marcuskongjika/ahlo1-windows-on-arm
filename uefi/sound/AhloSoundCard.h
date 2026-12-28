// SPDX-License-Identifier: MPL-2.0
#ifndef AHLO_SOUND_CARD_H
#define AHLO_SOUND_CARD_H
#include "AhloSoundBuild.h"
BOOLEAN AhloSoundUsbRails (VOID);
BOOLEAN      AhloSoundStart (IN VOID *Boot, IN UINT32 (*MemoryType)(UINT64));
VOID         AhloSoundClear (VOID);
VOID         AhloSoundAfterExit (VOID);
VOID         AhloSoundNote (IN CONST CHAR8 *Text, IN UINT32 A, IN UINT32 B, IN UINT32 C);
VOID         AhloSoundSave (IN CONST CHAR8 *Next);
CONST CHAR8 *AhloSoundCheck (VOID);
#endif
