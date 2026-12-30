// SPDX-License-Identifier: MPL-2.0
// Log and boot guard of the Ahlo 1 display driver
#pragma once
extern "C" {
void AhloLog(const char *Format, ...);
NTSTATUS AhloInit(PUNICODE_STRING RegistryPath);
void AhloExit(void);
BOOLEAN AhloGuardStart(void);       // FALSE: earlier starts never showed a picture, leave the screen alone
void AhloDrawn(ULONG Bytes, ULONG64 Microseconds, NTSTATUS Status);
ULONG64 AhloMicroseconds(void);
}
