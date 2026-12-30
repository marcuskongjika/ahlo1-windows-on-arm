// SPDX-License-Identifier: MPL-2.0
// Moves a window over the desktop as fast as the window manager can follow, 6 seconds: pictures per second
#include <windows.h>
#include <dwmapi.h>
#include <stdio.h>
int main(int c, char **v)
{
	static double ms[4000]; FILE *f = fopen(v[1], "w"); LARGE_INTEGER q, t0, t, l; MSG m; int n = 0;
	SetProcessDPIAware();
	WNDCLASSA w = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(0), .hbrBackground = CreateSolidBrush(RGB(70, 130, 180)), .lpszClassName = "ahlobench" }; RegisterClassA(&w);
	int W = GetSystemMetrics(SM_CXSCREEN), H = GetSystemMetrics(SM_CYSCREEN);
	HWND h = CreateWindowExA(WS_EX_TOPMOST | WS_EX_NOACTIVATE, "ahlobench", "GPU test, closes itself", WS_OVERLAPPEDWINDOW, 0, 0, W / 2, H / 2, 0, 0, w.hInstance, 0); ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h);
	Sleep(700); QueryPerformanceFrequency(&q); QueryPerformanceCounter(&t0); l = t0;
	for (;;) {
		while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
		SetWindowPos(h, 0, (n * 12) % (W / 2), (n * 7) % (H / 2), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
		if (DwmFlush() != S_OK) { fprintf(f, "DwmFlush failed\n"); break; }
		QueryPerformanceCounter(&t); if (n < 4000) ms[n++] = 1e3 * (t.QuadPart - l.QuadPart) / q.QuadPart; l = t;
		if (t.QuadPart - t0.QuadPart > 6 * q.QuadPart) break;
	}
	double sec = (double)(l.QuadPart - t0.QuadPart) / q.QuadPart;
	for (int i = 1; i < n; i++) for (int j = i; j && ms[j - 1] > ms[j]; j--) { double x = ms[j]; ms[j] = ms[j - 1]; ms[j - 1] = x; }
	fprintf(f, "%dx%d, %.1f pictures per second, middle %.1f ms, slowest 5%% %.1f ms, longest %.0f ms\n", W, H, n / sec, ms[n / 2], ms[n * 95 / 100], ms[n - 1]);
	fclose(f); DestroyWindow(h); return 0;
}
