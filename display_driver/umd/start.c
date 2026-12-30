// SPDX-License-Identifier: MPL-2.0
// The small part of the C runtime the user-mode driver needs: entry point and thread-local storage
#include <windows.h>
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID);
int _fltused = 0x9875;
ULONG _tls_index;
#pragma section(".tls", read, write)
#pragma section(".tls$ZZZ", read, write)
#pragma section(".CRT$XLA", read)
#pragma section(".CRT$XLZ", read)
__declspec(allocate(".tls")) char _tls_start = 0;
__declspec(allocate(".tls$ZZZ")) char _tls_end = 0;
__declspec(allocate(".CRT$XLA")) PIMAGE_TLS_CALLBACK __xl_a = 0;
__declspec(allocate(".CRT$XLZ")) PIMAGE_TLS_CALLBACK __xl_z = 0;
#pragma section(".rdata$T", read)
__declspec(allocate(".rdata$T")) const IMAGE_TLS_DIRECTORY64 _tls_used = {
    (ULONGLONG)&_tls_start, (ULONGLONG)&_tls_end, (ULONGLONG)&_tls_index, (ULONGLONG)(&__xl_a + 1), 0, 0 };
BOOL WINAPI AhloEntry(HINSTANCE h, DWORD reason, LPVOID p) { return DllMain(h, reason, p); }
