// SPDX-License-Identifier: MPL-2.0
#ifndef AHLO_GPU_CARD_H
#define AHLO_GPU_CARD_H
#include "AhloGpuBuild.h"
BOOLEAN AhloGpuStart (IN VOID *Boot, IN UINT32 (*MemoryType)(UINT64));
VOID    AhloGpuClear (VOID);
VOID    AhloGpuAfterExit (VOID);
VOID    AhloGpuCheck (VOID);
VOID    AhloGpuNote (IN CONST CHAR8 *Text, IN UINT32 A, IN UINT32 B);
#endif
