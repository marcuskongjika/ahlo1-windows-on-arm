// SPDX-License-Identifier: MPL-2.0
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#define SIDE 512
static FILE *Out; static const char *Step = "start"; static int Test; static HWND Win;
static void say(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); fflush(stdout); if (Out) { va_start(a, f); vfprintf(Out, f, a); va_end(a); fflush(Out); } }
static LONG WINAPI crash(EXCEPTION_POINTERS *e)
{
	HMODULE m = NULL; char n[MAX_PATH] = "?"; void *at = e->ExceptionRecord->ExceptionAddress;
	GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, at, &m); if (m) GetModuleFileNameA(m, n, sizeof n);
	say("CRASH in step \"%s\": code %08lx in %s at +%llx", Step, e->ExceptionRecord->ExceptionCode, n, (unsigned long long)((char *)at - (char *)m));
	for (DWORD i = 0; i < e->ExceptionRecord->NumberParameters && i < 4; i++) say(" %llx", (unsigned long long)e->ExceptionRecord->ExceptionInformation[i]);
#if defined(__aarch64__)
	at = (void *)e->ContextRecord->Lr;
#else
	at = e->ExceptionRecord->ExceptionAddress ? NULL : *(void **)e->ContextRecord->Rsp;
#endif
	if (at) { m = NULL; strcpy(n, "?"); GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, at, &m); if (m) GetModuleFileNameA(m, n, sizeof n); say(", called from %s +%llx", n, (unsigned long long)((char *)at - (char *)m)); }
	say("\n"); TerminateProcess(GetCurrentProcess(), 9); return EXCEPTION_EXECUTE_HANDLER;
}
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return 1000.0 * c.QuadPart / f.QuadPart; }
static void bmp(const char *name, const uint32_t *p, int w, int h, int up)
{
	BITMAPFILEHEADER f = { 0x4D42, 54 + 4 * w * h, 0, 0, 54 }; BITMAPINFOHEADER i = { 40, w, up ? h : -h, 1, 32 }; FILE *o = fopen(name, "wb");
	if (o) { fwrite(&f, 14, 1, o); fwrite(&i, 40, 1, o); fwrite(p, 4, w * h, o); fclose(o); }
}
/* column-major, y up, depth 0 to 1 */
static void turn(float a, float o[16])
{
	float ca = cosf(a), sa = sinf(a), cb = cosf(0.6f), sb = sinf(0.6f), r[3][3] = { { ca, 0, sa }, { sb * sa, cb, -sb * ca }, { -cb * sa, sb, cb * ca } }, f = 2.1f, n = 1, z = 10;
	for (int c = 0; c < 3; c++) { float d = r[2][c]; o[4 * c] = f * r[0][c]; o[4 * c + 1] = f * r[1][c]; o[4 * c + 2] = -d * z / (z - n); o[4 * c + 3] = -d; }
	o[12] = o[13] = 0; o[14] = 5 * z / (z - n) - n * z / (z - n); o[15] = 5;
}
static int check(const uint32_t *p, const char *name, int up)
{
	uint32_t corner = p[5 * SIDE + 5] & 0xFFFFFF, in = 0; for (int i = 0; i < SIDE * SIDE; i++) in += (p[i] & 0xFFFFFF) != corner;
	bmp(name, p, SIDE, SIDE, up); say("corner %06x, %u cube pixels (81000 is right)\n", corner, in); return corner != 0x101820 || in < 70000 || in > 92000;
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) { if (m == WM_DESTROY) { PostQuitMessage(0); return 0; } return DefWindowProcA(w, m, a, b); }
static int window(const char *t)
{
	WNDCLASSA wc = { .style = CS_OWNDC, .lpfnWndProc = proc, .hInstance = GetModuleHandle(NULL), .lpszClassName = "ahlocube", .hCursor = LoadCursor(NULL, IDC_ARROW) }; RegisterClassA(&wc);
	RECT q = { 0, 0, SIDE, SIDE }; AdjustWindowRect(&q, WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME, 0); Win = CreateWindowA("ahlocube", t, (WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME) | WS_VISIBLE, 60, 80, q.right - q.left, q.bottom - q.top, NULL, NULL, wc.hInstance, NULL); return !Win;
}
static int pump(void) { MSG m; while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { if (m.message == WM_QUIT) return 1; TranslateMessage(&m); DispatchMessageA(&m); } return 0; }
static void begin(int c, char **v, const char *log) { Test = c > 1 && !strcmp(v[1], "test"); Out = fopen(log, "w"); SetProcessDPIAware(); SetUnhandledExceptionFilter(crash); SetErrorMode(SEM_NOGPFAULTERRORBOX); }
/* frames until the window closes, or for 5 seconds in a test */
static int loop(const char *name, int (*frame)(float))
{
	double start = ms(), last = start; int n = 0, all = 0;
	for (;;) {
		if (pump()) return 0;
		double a = ms(); if (frame((float)fmod(a / 1200, 6.2831853))) return 1;
		n++; all++; a = ms(); if (a - last > 1000) { char s[99]; sprintf(s, "%s: %.0f fps", name, n * 1000 / (a - last)); SetWindowTextA(Win, s); if (!Test) say("%s\n", s); n = 0; last = a; }
		if (Test && a - start > 5000) { say("%d frames in the window, %.0f per second\n", all, all * 1000 / (a - start)); return 0; }
	}
}
