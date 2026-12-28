/* SPDX-License-Identifier: MPL-2.0
 * Ahlo 1 speaker driver, Windows part: memory, thread, waiting sound, log. The speaker itself is in snd.c. */
#include <ntddk.h>
#include "snd.h"
#include "ahlosound.h"
__declspec(dllimport) int __cdecl _vsnprintf(char *, size_t, const char *, va_list);
#ifndef SND_BUILD
#define SND_BUILD "?"
#endif

#define FIFO 16384u				/* frames, power of 2 */
#define FULL 7200u				/* 150 ms waiting: skip down to CUSHION */
#define CUSHION 1440u				/* 30 ms */
#define MIDDLE 1920				/* where the clock of the stream keeps it, on average */
static struct {
	KSPIN_LOCK lock; ULONG head, tail; ULONG frame[FIFO]; BOOLEAN filling;	/* under lock */
	volatile LONG playing, awake, stop; ULONG skipped; volatile LONG level;	/* level = average * 64 */
	KEVENT wake, calm; PEX_TIMER timer; PVOID thread; BOOLEAN once;
} N;

/* ---- log: always the same size on disk ---- */
#define LOGSZ (128 * 1024)
static CHAR Log[LOGSZ]; static ULONG LogLen, LogSaved; static HANDLE LogFile;
uint64_t os_us(void);
static void LogFind(void)
{
	static ULONG64 tried; ULONG64 now = os_us(); UNICODE_STRING u; OBJECT_ATTRIBUTES a; IO_STATUS_BLOCK io; LARGE_INTEGER at;

	if (tried && now - tried < 5000000)
		return;
	tried = now ? now : 1;
	RtlInitUnicodeString(&u, L"\\??\\C:\\ahlo_log\\sound_driver.txt");
	InitializeObjectAttributes(&a, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	if (!NT_SUCCESS(ZwCreateFile(&LogFile, GENERIC_WRITE | SYNCHRONIZE, &a, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OVERWRITE_IF,
			FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH | FILE_NON_DIRECTORY_FILE, NULL, 0))) {
		LogFile = NULL;
		return;
	}
	at.QuadPart = 0;
	(void)ZwWriteFile(LogFile, NULL, NULL, NULL, &io, Log, sizeof Log, &at, NULL);
}
static void LogFlush(void)
{
	IO_STATUS_BLOCK io; LARGE_INTEGER at;

	if (!LogFile)
		LogFind();
	if (!LogFile || LogSaved == LogLen)
		return;
	at.QuadPart = LogSaved;
	if (NT_SUCCESS(ZwWriteFile(LogFile, NULL, NULL, NULL, &io, Log + LogSaved, LogLen - LogSaved, &at, NULL)))
		LogSaved = LogLen;
}
void os_log(const char *f, ...)
{
	va_list a; int n;

	if (LogLen > LOGSZ - 1200)
		return;
	__builtin_va_start(a, f);
	n = _vsnprintf(Log + LogLen, 1000, f, a);
	__builtin_va_end(a);
	LogLen += n < 0 || n > 1000 ? 1000 : (ULONG)n;
	Log[LogLen] = ' ';
}
void os_step(const char *next) { os_log("[%I64u ms] NEXT: %s\r\n", os_us() / 1000, next); LogFlush(); }

/* ---- memory: every window by its physical address, nothing outside ---- */
static struct { ULONG64 pa; ULONG len; ULONG protect; UCHAR attr; volatile UCHAR *va; } Win[] = {
	{ SND_BASE,   SND_SIZE,   PAGE_READWRITE | PAGE_WRITECOMBINE, 0x44, NULL },	/* page from UEFI and the sound */
	{ 0x80900000, 0x00200000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* memory shared with the other processors */
	{ 0x0ED18000, 0x00001000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* doorbells */
	{ 0x15080000 + 0x1000 * SND_BANK, 0x00001000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },	/* the bank of the wall */
	{ 0x0344A000, 0x00003000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* sound pins 10-12 */
	{ 0x0F118000, 0x00002000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* pins 24 and 25: the amplifier's bus */
};
static volatile LONG Outside;
static volatile UCHAR *At(ULONG64 pa, ULONG len)
{
	for (ULONG i = 0; i < ARRAYSIZE(Win); i++)
		if (pa >= Win[i].pa && pa - Win[i].pa <= Win[i].len - len)
			return Win[i].va + (pa - Win[i].pa);
	if (InterlockedIncrement(&Outside) < 5)
		os_log("ADDRESS OUTSIDE: %I64x\r\n", pa);
	return NULL;
}
uint32_t os_rd(uint64_t pa) { volatile UCHAR *p = (pa & 3) ? NULL : At(pa, 4); return p ? *(volatile ULONG *)p : 0; }
void os_wr(uint64_t pa, uint32_t v) { volatile UCHAR *p = (pa & 3) ? NULL : At(pa, 4); if (p) *(volatile ULONG *)p = v; }
void os_dsb(void) { __asm__ volatile ("dsb sy" : : : "memory"); }
static void Unmap(void)
{
	for (ULONG i = 0; i < ARRAYSIZE(Win); i++)
		if (Win[i].va) {
			MmUnmapIoSpace((PVOID)Win[i].va, Win[i].len);
			Win[i].va = NULL;
		}
}
static ULONG64 Seen(volatile UCHAR *va)		/* how the processor really sees an address */
{
	ULONG64 par; KIRQL q;

	KeRaiseIrql(HIGH_LEVEL, &q);
	__asm__ volatile ("at s1e1r, %1; isb; mrs %0, par_el1" : "=r" (par) : "r" (va));
	KeLowerIrql(q);
	return par;
}
static const char *Map(void)
{
	PPHYSICAL_MEMORY_RANGE r = MmGetPhysicalMemoryRanges();

	if (!r)
		return "no memory list";
	for (ULONG i = 0; r[i].BaseAddress.QuadPart || r[i].NumberOfBytes.QuadPart; i++)
		for (ULONG k = 0; k < 2; k++)
			if ((ULONG64)r[i].BaseAddress.QuadPart < Win[k].pa + Win[k].len && Win[k].pa < (ULONG64)(r[i].BaseAddress.QuadPart + r[i].NumberOfBytes.QuadPart)) {
				ExFreePool(r);
				return "started with a UEFI image without sound";
			}
	ExFreePool(r);
	for (ULONG i = 0; i < ARRAYSIZE(Win); i++) {
		PHYSICAL_ADDRESS pa; ULONG64 a, b;

		pa.QuadPart = (LONGLONG)Win[i].pa;
		Win[i].va = MmMapIoSpaceEx(pa, Win[i].len, Win[i].protect);
		if (!Win[i].va)
			return "memory could not be mapped";
		a = Seen(Win[i].va); b = Seen(Win[i].va + Win[i].len - PAGE_SIZE);
		os_log("window %I64x: %I64x %I64x\r\n", Win[i].pa, a, b);
		if ((a & 1) || (b & 1) || (a & 0x0000FFFFFFFFF000ull) != Win[i].pa || (b & 0x0000FFFFFFFFF000ull) != Win[i].pa + Win[i].len - PAGE_SIZE ||
		    (Win[i].attr ? (a >> 56) != Win[i].attr || (b >> 56) != Win[i].attr : ((a >> 56) & 0xF0) != 0 || ((b >> 56) & 0xF0) != 0))
			return "memory is mapped in the wrong way";
	}
	return NULL;
}
static ULONG Hand(ULONG i) { return os_rd(SND_PAGE + 4 * i); }
/* the page from UEFI is good for one take-over */
static const char *Page(void)
{
	ULONG sum = 0x811C9DC5;

	for (ULONG i = 0; i < S_SUM; i++)
		sum = (sum ^ Hand(i)) * 0x01000193;
	os_log("page %x %x v%u slave %x used %x exit %x votes %x slave %x wall %x %x %x fault %x\r\n", Hand(0), Hand(1), Hand(2), Hand(S_SLAVE), Hand(S_USED), Hand(S_EXIT), Hand(S_EXIT_VOTES),
		Hand(S_EXIT_SLAVE), Hand(S_EXIT_SMR), Hand(S_EXIT_S2CR), Hand(S_EXIT_SCTLR), Hand(S_EXIT_FSR));
	if (Hand(S_MAGIC0) != SND_MAGIC0 || Hand(S_MAGIC1) != SND_MAGIC1 || Hand(S_VERSION) != SND_VERSION || Hand(S_SUM) != sum)
		return "started with a UEFI image without sound";
	if (Hand(S_USED))
		return "already taken over once, restart the phone";
	if (Hand(S_EXIT) != SND_EXITED || (Hand(S_EXIT_VOTES) & 0xFFFF) || Hand(S_EXIT_SMR) != (0x80000000u | SND_STREAM) || Hand(S_EXIT_S2CR) != SND_BANK || Hand(S_EXIT_SCTLR) != 0x127)
		return "the exit from UEFI did not go as planned";
	return NULL;
}

/* ---- guard: a start that ended in a crash is not repeated by itself ----
 * "Trying" is 1 on disk while something is done for the first time since Windows started. Found at the next start, it means that Windows died there */
static ULONG64 Began, FirstPlay; static BOOLEAN Trying;
static ULONG Guard(ULONG set)			/* 2 = only read */
{
	UNICODE_STRING u, v; OBJECT_ATTRIBUTES a; HANDLE h; ULONG got = 0, n; UCHAR b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8]; KEY_VALUE_PARTIAL_INFORMATION *p = (void *)b;

	RtlInitUnicodeString(&u, L"\\Registry\\Machine\\SOFTWARE\\AhloSound");
	RtlInitUnicodeString(&v, L"Trying");
	InitializeObjectAttributes(&a, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	if (!NT_SUCCESS(ZwCreateKey(&h, KEY_READ | KEY_WRITE, &a, 0, NULL, REG_OPTION_NON_VOLATILE, NULL)))
		return 1;
	if (NT_SUCCESS(ZwQueryValueKey(h, &v, KeyValuePartialInformation, p, sizeof b, &n)) && p->Type == REG_DWORD && p->DataLength == 4)
		got = *(ULONG UNALIGNED *)p->Data;
	if (set != 2) {
		(void)ZwSetValueKey(h, &v, 0, REG_DWORD, &set, sizeof set);
		(void)ZwFlushKey(h);
		Trying = set != 0;
	}
	ZwClose(h);
	return got;
}
/* Windows starts this driver before it has loaded the SOFTWARE part of its registry: is it there yet? */
static BOOLEAN Awake(void)
{
	UNICODE_STRING u; OBJECT_ATTRIBUTES a; HANDLE h;

	RtlInitUnicodeString(&u, L"\\Registry\\Machine\\SOFTWARE\\Microsoft");
	InitializeObjectAttributes(&a, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	if (!NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &a)))
		return FALSE;
	ZwClose(h);
	return TRUE;
}
static void GuardLook(void)
{
	ULONG64 now = os_us();

	if (N.playing > 0 && !FirstPlay) {
		FirstPlay = now;
		if (!Trying)
			(void)Guard(1);
	} else if (Trying && now - (FirstPlay ? FirstPlay : Began) > 20000000)
		(void)Guard(0);
}

/* ---- the other things the core needs ---- */
uint64_t os_us(void)
{
	ULONG64 c, f;

	__asm__ volatile ("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r" (c), "=r" (f));
	return f ? (c / f) * 1000000 + (c % f) * 1000000 / f : 0;
}
void os_delay(uint32_t us) { KeStallExecutionProcessor(us); }
void os_pause(uint32_t us)
{
	if (us < 1000) {
		while (us) {
			ULONG n = us > 50 ? 50 : us;

			KeStallExecutionProcessor(n);
			us -= n;
		}
		return;
	}
	ExSetTimer(N.timer, -10ll * us, 0, NULL);
	(void)KeWaitForSingleObject(N.timer, Executive, KernelMode, FALSE, NULL);
}
int os_stop(void) { return N.stop != 0; }
int os_want(void) { GuardLook(); return !N.awake || N.stop ? -1 : N.playing > 0; }	/* -1 = off, right now */
void os_idle(int moved, int playing)
{
	static ULONG64 flushed; PVOID w[2] = { N.timer, &N.wake };

	if (!playing) {
		(void)KeSetEvent(&N.calm, 0, FALSE);
		LogFlush();
	} else if (LogSaved != LogLen && os_us() - flushed > 5000000) {
		flushed = os_us();
		LogFlush();
	}
	if (moved)
		return;
	ExSetTimer(N.timer, playing || N.playing > 0 ? -10000 : -500000, 0, NULL);	/* 1 ms, or 50 ms when it is quiet */
	(void)KeWaitForMultipleObjects(2, w, WaitAny, Executive, KernelMode, FALSE, NULL, NULL);
}

/* ---- sound that waits: Windows writes, the thread reads ---- */
void SndPush(const UCHAR *pcm, ULONG bytes)
{
	KIRQL q; ULONG n = bytes / 4;

	KeAcquireSpinLock(&N.lock, &q);
	while (n-- && N.head - N.tail < FIFO) {
		N.frame[N.head++ & (FIFO - 1)] = pcm[0] | (ULONG)pcm[1] << 8 | (ULONG)pcm[2] << 16 | (ULONG)pcm[3] << 24;
		pcm += 4;
	}
	KeReleaseSpinLock(&N.lock, q);
}
uint32_t os_pull(int16_t *lr, uint32_t frames)
{
	KIRQL q; ULONG have, n;

	KeAcquireSpinLock(&N.lock, &q);
	have = N.head - N.tail;
	if (!lr) {				/* the speaker is broken: throw it away */
		N.tail = N.head;
		KeReleaseSpinLock(&N.lock, q);
		return 0;
	}
	if (have > FULL) {
		N.tail = N.head - CUSHION;
		N.skipped++;
		have = CUSHION;
	}
	if (N.filling && have < CUSHION)
		have = 0;
	else {
		if (N.filling)
			N.level = MIDDLE * 64;
		N.filling = have < frames;	/* ran dry: collect a little before it goes on */
		N.level += (LONG)have - N.level / 64;	/* over about 0.6 s */
	}
	n = have < frames ? have : frames;
	for (ULONG i = 0; i < n; i++) {
		ULONG f = N.frame[N.tail++ & (FIFO - 1)];

		lr[2 * i] = (int16_t)(f & 0xFFFF);
		lr[2 * i + 1] = (int16_t)(f >> 16);
	}
	KeReleaseSpinLock(&N.lock, q);
	return n;
}
/* Windows' clock and the speaker's are not the same one: the stream runs a little slower or faster, in millionths */
int SndSlew(void)
{
	LONG e = (MIDDLE - N.level / 64) * 2;

	return N.playing <= 0 || N.filling ? 0 : e > 2000 ? 2000 : e < -2000 ? -2000 : e;
}
void SndPlay(int on)
{
	KIRQL q;

	KeAcquireSpinLock(&N.lock, &q);
	if (on && InterlockedIncrement(&N.playing) == 1) {
		N.tail = N.head;
		N.filling = TRUE;
		N.level = MIDDLE * 64;
	}
	if (!on && N.playing > 0)
		InterlockedDecrement(&N.playing);
	KeReleaseSpinLock(&N.lock, q);
	if (N.once)
		KeSetEvent(&N.wake, 0, FALSE);
}

/* from here on this driver owns the processor's link. NULL = go */
static const char *Begin(void)
{
	ULONG n;

	for (n = 0; !Awake(); n++) {
		LARGE_INTEGER t;

		if (N.stop)
			return "stopped before the start";
		if (n >= 1200)
			return "Windows' registry never came";
		t.QuadPart = -2500000;
		(void)os_pull(NULL, 0);
		(void)KeSetEvent(&N.calm, 0, FALSE);
		(void)KeDelayExecutionThread(KernelMode, FALSE, &t);
	}
	os_log("waited %u ms for Windows\r\n", n * 250);
	if (Guard(2)) {
		(void)Guard(0);
		return "Windows died the last time, so not this time. The next start is normal again";
	}
	Began = os_us();
	(void)Guard(1);
	if (!Trying)
		return "no registry";
	os_wr(SND_PAGE + 4 * S_USED, 1);
	os_dsb();
	return NULL;
}
static KSTART_ROUTINE Thread;
static void Thread(PVOID c)
{
	const char *r;

	UNREFERENCED_PARAMETER(c);
	(void)KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY + 2);
	r = Begin();
	if (r)
		os_log("NOT STARTED: %s\r\n", r);
	else
		r = snd_run();
	os_log("RESULT: %s, starts %u faults %u sent %u played %u bad %u dry %u skipped %u\r\n", r ? r : "stopped", snd.starts, snd.faults, snd.sent, snd.done, snd.bad, snd.dry, N.skipped);
	LogFlush();
	(void)KeSetEvent(&N.calm, 0, FALSE);
	while (!N.stop) {			/* dead, but Windows must still get rid of its sound */
		LARGE_INTEGER t;

		t.QuadPart = -1000000;
		(void)KeDelayExecutionThread(KernelMode, FALSE, &t);
		(void)os_pull(NULL, 0);
		GuardLook();
		(void)KeSetEvent(&N.calm, 0, FALSE);
	}
	PsTerminateSystemThread(STATUS_SUCCESS);
}
void SndPower(int on)
{
	LARGE_INTEGER t;

	if (!N.once)
		return;
	InterlockedExchange(&N.awake, on ? 1 : 0);
	if (!on)
		KeClearEvent(&N.calm);
	KeSetEvent(&N.wake, 0, FALSE);
	if (!on && N.thread && KeGetCurrentIrql() == PASSIVE_LEVEL) {	/* the amplifier goes off before the phone does */
		t.QuadPart = -10000000;
		(void)KeWaitForSingleObject(&N.calm, Executive, KernelMode, FALSE, &t);
		if (Trying)			/* a normal shutdown is no crash */
			(void)Guard(0);
	}
}
NTSTATUS SndStart(void)
{
	const char *why; HANDLE t; NTSTATUS s;

	if (N.thread)
		return STATUS_INVALID_DEVICE_STATE;
	if (!N.once) {
		KeInitializeSpinLock(&N.lock);
		KeInitializeEvent(&N.wake, SynchronizationEvent, FALSE);
		KeInitializeEvent(&N.calm, NotificationEvent, FALSE);
		N.once = TRUE;
	}
	N.stop = 0; N.awake = 1; N.playing = 0;
	RtlFillMemory(Log, sizeof Log, ' ');
	LogLen = LogSaved = 0;
	os_log("AHLO SOUND DRIVER " SND_BUILD "\r\n");
	Began = os_us(); FirstPlay = 0;
	why = NULL;
	why = Map();
	if (!why)
		why = Page();
	if (!why && (N.timer = ExAllocateTimer(NULL, NULL, EX_TIMER_HIGH_RESOLUTION)) == NULL)
		why = "no timer";
	if (!why) {
		s = PsCreateSystemThread(&t, THREAD_ALL_ACCESS, NULL, NULL, NULL, Thread, NULL);
		if (NT_SUCCESS(s)) {
			(void)ObReferenceObjectByHandle(t, THREAD_ALL_ACCESS, NULL, KernelMode, &N.thread, NULL);
			ZwClose(t);
			return STATUS_SUCCESS;
		}
		why = "no thread";
	}
	os_log("NOT STARTED: %s\r\n", why);
	SndStop();
	return STATUS_DEVICE_NOT_READY;
}
void SndStop(void)
{
	if (N.thread) {
		InterlockedExchange(&N.stop, 1);
		KeSetEvent(&N.wake, 0, FALSE);
		KeWaitForSingleObject(N.thread, Executive, KernelMode, FALSE, NULL);
		ObDereferenceObject(N.thread);
		N.thread = NULL;
	}
	if (N.timer) {
		ExDeleteTimer(N.timer, TRUE, TRUE, NULL);
		N.timer = NULL;
	}
	if (Trying)
		(void)Guard(0);
	Unmap();
	LogFlush();
	if (LogFile)
		ZwClose(LogFile);
	LogFile = NULL;
}
