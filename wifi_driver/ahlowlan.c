/* SPDX-License-Identifier: MPL-2.0
 * Ahlo 1 Wi-Fi driver, Windows part: card, queues, thread. KMDF 1.33, NetAdapterCx 2.5; the talk with Windows' Wi-Fi service is in cx.cpp.
 * It only does something after "wifi" asked for exactly one start (Go = 1), and only with a page from UEFI. */
#include <ntddk.h>
#include <wdf.h>
#include <netadaptercx.h>
#include <net/virtualaddress.h>
#include <bcrypt.h>
#include "drv.h"
#include "glue.h"
NTSYSAPI ULONG NTAPI RtlRandomEx(PULONG Seed);	/* in ntoskrnl.lib, declared only in ntifs.h */

#define TAG 'ifiW'
#define MAXF 1518			/* as Ethernet */
#define MAXW 1600			/* as a Wi-Fi frame: up to 36 byte header + 8 */
#define NQ 1024				/* power of 2 */
#define SAY(...) DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_ERROR_LEVEL, __VA_ARGS__)
typedef struct { USHORT len; UCHAR d[MAXW]; } FRAME;
/* one writer, one reader */
typedef struct { volatile ULONG head, tail; FRAME *f; } FIFO;

static struct {
	WDFDEVICE dev; NETADAPTER ad;
	KSPIN_LOCK ql; NETPACKETQUEUE rxq, txq; BOOLEAN rxNotify, txNotify;	/* under ql */
	volatile BOOLEAN txFull;	/* frames were left in the ring. Only EvtTxAdvance writes it */
	NET_EXTENSION rxVa, txVa;
	FIFO in, out;			/* in: radio to Windows, out: Windows to radio */
	KEVENT wake, off; PVOID thread; PEX_TIMER timer; volatile LONG stopping, quit, up;
	UCHAR mac[6], bssid[6];
	LONG64 inDrop; ULONG64 t0; ULONG badOut, badIn, shown, seq;
} N;
typedef struct { BOOLEAN rx; } QCTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(QCTX, QCtx)
typedef struct { PVOID triage; } DCTX;		/* first field: Windows looks for it in crash dumps */
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DCTX, DCtx)
typedef struct { ULONG none; } ACTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(ACTX, ACtx)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD EvtAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE EvtPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE EvtRelease;
EVT_WDF_DEVICE_D0_EXIT EvtD0Exit;
EVT_NET_ADAPTER_CREATE_TXQUEUE EvtCreateTx;
EVT_NET_ADAPTER_CREATE_RXQUEUE EvtCreateRx;
EVT_PACKET_QUEUE_ADVANCE EvtTxAdvance, EvtRxAdvance;
EVT_PACKET_QUEUE_SET_NOTIFICATION_ENABLED EvtNotify;
EVT_PACKET_QUEUE_CANCEL EvtTxCancel, EvtRxCancel;
EVT_NET_ADAPTER_SET_RECEIVE_FILTER EvtRxFilter;
EVT_WDF_OBJECT_CONTEXT_CLEANUP EvtQueueGone, EvtDeviceGone, EvtAdapterGone;
KSTART_ROUTINE Thread;

/* ---- registry: HKLM\SOFTWARE\AhloWifi, for administrators only ---- */
static HANDLE RegOpen(void)
{
	UNICODE_STRING u; OBJECT_ATTRIBUTES a; HANDLE h;

	RtlInitUnicodeString(&u, L"\\Registry\\Machine\\SOFTWARE\\AhloWifi");
	InitializeObjectAttributes(&a, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	return NT_SUCCESS(ZwOpenKey(&h, KEY_READ | KEY_WRITE, &a)) ? h : NULL;
}
static ULONG RegRead(HANDLE h, PCWSTR name, void *to, ULONG cap)
{
	UNICODE_STRING u; ULONG n = 0; union { KEY_VALUE_PARTIAL_INFORMATION v; UCHAR b[160]; } x;

	RtlInitUnicodeString(&u, name);
	if (!NT_SUCCESS(ZwQueryValueKey(h, &u, KeyValuePartialInformation, &x, sizeof x, &n)) || x.v.DataLength > cap)
		return 0;
	RtlCopyMemory(to, x.v.Data, x.v.DataLength);
	n = x.v.DataLength;
	RtlSecureZeroMemory(&x, sizeof x);
	return n;
}
static void RegWrite(HANDLE h, PCWSTR name, ULONG type, void *p, ULONG n)
{
	UNICODE_STRING u;

	RtlInitUnicodeString(&u, name);
	(void)ZwSetValueKey(h, &u, 0, type, p, n);
}

/* the kernel exports these itself; the header would send us to the user-mode library */
__declspec(dllimport) int __cdecl _vsnprintf(char *, size_t, const char *, va_list);

/* ---- log: always the same size on disk, written through, so it survives a blue screen ---- */
#define LOGSZ (256 * 1024)
static CHAR Log[LOGSZ]; static ULONG LogLen, LogSaved; static HANDLE LogFile;

void GlueNotes(void);
static void LogFlush(void)
{
	IO_STATUS_BLOCK io; LARGE_INTEGER at;

	if (!LogFile || LogSaved == LogLen)
		return;
	at.QuadPart = LogSaved;
	if (NT_SUCCESS(ZwWriteFile(LogFile, NULL, NULL, NULL, &io, Log + LogSaved, LogLen - LogSaved, &at, NULL)))
		LogSaved = LogLen;
}
static void LogOpen(void)
{
	UNICODE_STRING u; OBJECT_ATTRIBUTES a; IO_STATUS_BLOCK io; LARGE_INTEGER at;

	RtlFillMemory(Log, sizeof Log, ' ');
	LogLen = LogSaved = 0;
	RtlInitUnicodeString(&u, L"\\??\\C:\\ahlo_log\\wifi_driver.txt");
	InitializeObjectAttributes(&a, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	if (!NT_SUCCESS(ZwCreateFile(&LogFile, GENERIC_WRITE | SYNCHRONIZE, &a, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OVERWRITE_IF,
			FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH | FILE_NON_DIRECTORY_FILE, NULL, 0))) {
		LogFile = NULL;
		return;
	}
	at.QuadPart = 0;
	(void)ZwWriteFile(LogFile, NULL, NULL, NULL, &io, Log, sizeof Log, &at, NULL);
}
void os_log(const char *f, ...)
{
	va_list a; int n;

	if (LogLen > LOGSZ - 2000)
		return;
	__builtin_va_start(a, f);
	n = _vsnprintf(Log + LogLen, 1000, f, a);
	__builtin_va_end(a);
	LogLen += n < 0 || n > 1000 ? 1000 : (ULONG)n;
	Log[LogLen] = ' ';
}
void os_step(const char *next) { os_log("[%I64u ms] NEXT: %s\r\n", os_us() / 1000, next); SAY("AhloWifi: %s\n", next); LogFlush(); }
/* "wifi slow" and "wifi fast" */
int os_speed(void)
{
	HANDLE h = RegOpen(); ULONG v = 3;

	if (h) {
		if (RegRead(h, L"Speed", &v, sizeof v) != sizeof v || v > 3)
			v = 3;
		ZwClose(h);
	}
	return (int)v;
}
void os_state(const char *text)
{
	WCHAR w[100]; ULONG i = 0; HANDLE h = RegOpen();

	for (; text[i] && i < 99; i++)
		w[i] = (WCHAR)(UCHAR)text[i];
	w[i] = 0;
	if (h) {
		RegWrite(h, L"State", REG_SZ, w, (i + 1) * sizeof(WCHAR));
		ZwClose(h);
	}
}

NTSTATUS Failed(const char *where, NTSTATUS s)
{
	static const char hex[] = "0123456789ABCDEF"; CHAR t[80] = "STOPPED: Windows refused: "; ULONG k = 26;

	while (*where && k < 60)
		t[k++] = *where++;
	t[k++] = ' ';
	for (int i = 28; i >= 0; i -= 4)
		t[k++] = hex[((ULONG)s >> i) & 15];
	t[k] = 0;
	os_state(t);
	return s;
}

/* The start permission lives in a volatile key: it is gone after every restart. Windows may add a new network card more than
 * once while it sets it up, so a few adds are allowed, and the thread takes the permission away before it touches the radio */
static ULONG Permission(BOOLEAN take)
{
	UNICODE_STRING u; OBJECT_ATTRIBUTES a; HANDLE h; ULONG go = 0, left;

	RtlInitUnicodeString(&u, L"\\Registry\\Machine\\SOFTWARE\\AhloWifi\\Run");
	InitializeObjectAttributes(&a, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	if (!NT_SUCCESS(ZwOpenKey(&h, KEY_READ | KEY_WRITE, &a)))
		return 0;
	if (RegRead(h, L"Go", &go, sizeof go) != sizeof go || go > 4)
		go = 0;
	left = take || !go ? 0 : go - 1;
	RegWrite(h, L"Go", REG_DWORD, &left, sizeof left);
	ZwClose(h);
	return go;
}

/* ---- memory: every window by its physical address, nothing outside ---- */
static struct { ULONG64 pa; ULONG len; ULONG protect; UCHAR attr; volatile UCHAR *va; } Win[] = {
	{ 0x83A00000, 0x01000000, PAGE_READWRITE | PAGE_WRITECOMBINE, 0x44, NULL },	/* the radio's memory */
	{ 0x84A00000, 0x00040000, PAGE_READWRITE | PAGE_WRITECOMBINE, 0x44, NULL },	/* page from UEFI */
	{ 0x80900000, 0x00200000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* memory shared with the other processors */
	{ 0x22830000, 0x00003000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* radio: always reachable registers */
	{ 0x22A40000, 0x0000D000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* radio: channels */
	{ 0x15000000, 0x00002000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* wall */
	{ 0x150C6000, 0x00001000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* wall, bank 70 */
	{ 0x0ED18000, 0x00001000, PAGE_READWRITE | PAGE_NOCACHE, 0x00, NULL },		/* doorbells */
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
uint8_t *os_mem(uint64_t pa) { return (uint8_t *)At(pa, 1); }

static void Unmap(void)
{
	for (ULONG i = 0; i < ARRAYSIZE(Win); i++)
		if (Win[i].va) {
			MmUnmapIoSpace((PVOID)Win[i].va, Win[i].len);
			Win[i].va = NULL;
		}
}
/* how the processor really sees an address: physical page and memory kind */
static ULONG64 Seen(volatile UCHAR *va)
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
	/* if Windows uses this memory itself, the phone was started with another UEFI image */
	for (ULONG i = 0; r[i].BaseAddress.QuadPart || r[i].NumberOfBytes.QuadPart; i++)
		for (ULONG k = 0; k < 3; k++)
			if ((ULONG64)r[i].BaseAddress.QuadPart < Win[k].pa + Win[k].len && Win[k].pa < (ULONG64)(r[i].BaseAddress.QuadPart + r[i].NumberOfBytes.QuadPart)) {
				ExFreePool(r);
				return "started with a UEFI image without Wi-Fi";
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

/* ---- the other things the core needs ---- */
uint64_t os_us(void)
{
	ULONG64 c, f;

	__asm__ volatile ("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r" (c), "=r" (f));
	return f ? (c / f) * 1000000 + (c % f) * 1000000 / f : 0;
}
int os_stop(void) { return N.stopping != 0; }
void os_random(uint8_t *p, uint32_t n)
{
	if (NT_SUCCESS(BCryptGenRandom(NULL, p, n, BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
		return;
	ULONG seed = (ULONG)os_us() ^ (ULONG)KeQueryInterruptTime();
	os_log("system random numbers not available\r\n");
	while (n--) {
		seed ^= (ULONG)os_us();
		*p++ = (uint8_t)(RtlRandomEx(&seed) >> 13);
	}
}
void os_idle(int moved)
{
	static ULONG calm; static ULONG64 flushed; PVOID w[2] = { N.timer, &N.wake };

	CxPump();
	if (moved)
		calm = 0;
	if (++calm < 60) {
		KeStallExecutionProcessor(15);
		return;
	}
	if (LogSaved != LogLen && os_us() - flushed > (os_us() - N.t0 < 180000000 ? 2000000u : 20000000u)) {
		flushed = os_us();
		GlueNotes();
		LogFlush();
	}
	ExSetTimer(N.timer, -10000, 0, NULL);
	(void)KeWaitForMultipleObjects(2, w, WaitAny, Executive, KernelMode, FALSE, NULL, NULL);
}

/* ---- frames ---- */
/* wakes the framework once per request. Its two calls are allowed at any level, so they are safe under our lock, and the
 * queue cannot disappear in between (EvtQueueGone takes the same lock) */
static void Tell(BOOLEAN rx)
{
	KIRQL q;

	KeAcquireSpinLock(&N.ql, &q);
	if (rx && N.rxq && N.rxNotify) {
		N.rxNotify = FALSE;
		NetRxQueueNotifyMoreReceivedPacketsAvailable(N.rxq);
	}
	if (!rx && N.txq && N.txNotify) {
		N.txNotify = FALSE;
		NetTxQueueNotifyMoreCompletedPacketsAvailable(N.txq);
	}
	KeReleaseSpinLock(&N.ql, q);
}
void os_rx(const uint8_t *d, uint32_t len)
{
	FRAME *e = &N.in.f[N.in.head & (NQ - 1)];

	if (len < 14 || len > MAXF)
		return;
	if (N.in.head - N.in.tail >= NQ) {
		N.inDrop++;
		return;
	}
	KeMemoryBarrier();
	RtlCopyMemory(e->d, d, len);
	e->len = (USHORT)len;
	KeMemoryBarrier();
	N.in.head++;
	KeMemoryBarrier();
	Tell(TRUE);
}
int os_tx(const uint8_t **f, uint32_t *len)
{
	FRAME *e = &N.out.f[N.out.tail & (NQ - 1)];

	if (N.out.head == N.out.tail)
		return 0;
	KeMemoryBarrier();
	*f = e->d;
	*len = e->len;
	return 1;
}
void os_tx_done(void)
{
	KeMemoryBarrier();
	N.out.tail++;
	KeMemoryBarrier();
	if (N.txFull && N.out.head - N.out.tail <= NQ / 2)
		Tell(FALSE);
}
void GlueWake(void) { KeSetEvent(&N.wake, 0, FALSE); }
const UCHAR *GlueMac(void) { return N.mac; }
int GlueStopping(void) { return N.stopping != 0; }
/* never after EvtD0Exit came back: Windows deletes the adapter soon after that */
void GlueLink(int up, const UCHAR bssid[6], ULONG kbps)
{
	NET_ADAPTER_LINK_STATE s;

	if (up) {
		RtlCopyMemory(N.bssid, bssid, 6);
		NET_ADAPTER_LINK_STATE_INIT(&s, (ULONG64)kbps * 1000, MediaConnectStateConnected, MediaDuplexStateFull, NetAdapterPauseFunctionTypeUnsupported, NetAdapterAutoNegotiationFlagNone);
	} else
		NET_ADAPTER_LINK_STATE_INIT_DISCONNECTED(&s);
	InterlockedExchange(&N.up, up);
	if (N.ad && !N.stopping)
		NetAdapterSetLinkState(N.ad, &s);
}

/* ---- Windows' Wi-Fi layer wants Wi-Fi frames, the radio makes and takes Ethernet frames ---- */
static const UCHAR Snap[5] = { 0xAA, 0xAA, 3, 0, 0 };
/* in place, always gets shorter. 0 = not a data frame */
static ULONG ToEth(UCHAR *d, ULONG n)
{
	ULONG h = 24, at = 12; UCHAR a[14];

	if (n < 24 || (d[0] & 0x0F) != 8 || (d[0] & 0x40))	/* data, with something in it */
		return 0;
	if ((d[1] & 3) == 3)
		h += 6;
	if (d[0] & 0x80)
		h += (d[1] & 0x80) ? 6 : 2;
	if (n < h + 8)
		return 0;
	RtlCopyMemory(a, d + ((d[1] & 1) ? 16 : 4), 6);
	RtlCopyMemory(a + 6, d + ((d[1] & 3) == 3 ? 24 : (d[1] & 2) ? 16 : 10), 6);
	n -= h;
	if (RtlCompareMemory(d + h, Snap, 5) == 5 && (d[h + 5] == 0 || d[h + 5] == 0xF8)) {
		h += 6;
		n -= 6;
	} else {				/* old kind with a length instead of a type */
		if (n > 1500)
			return 0;
		a[12] = (UCHAR)(n >> 8);
		a[13] = (UCHAR)n;
		at = 14;
	}
	if (at + n > MAXF)
		return 0;
	RtlMoveMemory(d + at, d + h, n);
	RtlCopyMemory(d, a, at);
	return at + n;
}
static ULONG ToWifi(UCHAR *to, ULONG64 room, const UCHAR *e, ULONG n)
{
	ULONG type = (ULONG)e[12] << 8 | e[13], h = type >= 0x600 ? 32 : 24;

	if (n < 14 || n - 14 + h > room)
		return 0;
	to[0] = 8; to[1] = 2; to[2] = to[3] = 0;		/* data, from the access point, already unlocked */
	RtlCopyMemory(to + 4, e, 6);
	RtlCopyMemory(to + 10, N.bssid, 6);
	RtlCopyMemory(to + 16, e + 6, 6);
	to[22] = (UCHAR)(N.seq << 4);
	to[23] = (UCHAR)(N.seq++ >> 4);
	if (h == 32) {
		RtlCopyMemory(to + 24, Snap, 5);
		to[29] = type == 0x8137 || type == 0x80F3 ? 0xF8 : 0;
		to[30] = e[12]; to[31] = e[13];
	}
	RtlCopyMemory(to + h, e + 14, n - 14);
	return n - 14 + h;
}

void Thread(PVOID c)
{
	const char *r; HANDLE h; CHAR t[100] = "STOPPED: "; ULONG k = 9;

	UNREFERENCED_PARAMETER(c);
	KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);
	N.t0 = os_us();
	LogOpen();
	os_log("AHLO WIFI DRIVER " WIFI_BUILD "\r\n");
	/* six quiet seconds: Windows may still restart a card it has just set up, and the radio can be taken over only once */
	while (!N.stopping && os_us() - N.t0 < 6000000)
		os_idle(0);
	if (N.stopping) {
		os_log("stopped by Windows before the radio was touched\r\n");
		r = "Windows restarts the card";
	} else {
		(void)Permission(TRUE);
		r = Map();
	}
	if (!r)
		r = drv_run(N.mac);
	os_log("[%I64u ms] END: %s, connected %u times, lost %u, not sent %u, not taken by Windows %I64d, strange out %u in %u, outside %d\r\n", os_us() / 1000, r ? r : "stopped", drv_count.connects, drv_count.lost, drv_count.tx_drop, N.inDrop, N.badOut, N.badIn, Outside);
	CxEnd(0);
	if (N.up)
		GlueLink(0, N.bssid, 0);
	for (const char *p = r ? r : "switched off"; *p && k < sizeof t - 1; p++)
		t[k++] = *p;
	t[k] = 0;
	os_state(t);
	Unmap();
	LogFlush();
	KeSetEvent(&N.off, 0, FALSE);
	/* Windows still asks things while it takes the card down, and it waits for the answers */
	while (!N.quit) {
		LARGE_INTEGER d; d.QuadPart = -500000;
		CxPump();
		LogFlush();
		(void)KeWaitForSingleObject(&N.wake, Executive, KernelMode, FALSE, &d);
	}
	CxEnd(1);
	LogFlush();
	h = LogFile;
	LogFile = NULL;
	if (h)
		ZwClose(h);
	PsTerminateSystemThread(STATUS_SUCCESS);
}
static void RadioOff(void)
{
	if (!N.thread)
		return;
	InterlockedExchange(&N.stopping, 1);
	KeSetEvent(&N.wake, 0, FALSE);
	KeWaitForSingleObject(&N.off, Executive, KernelMode, FALSE, NULL);
}
static void EndThread(void)
{
	if (!N.thread)
		return;
	RadioOff();
	InterlockedExchange(&N.quit, 1);
	KeSetEvent(&N.wake, 0, FALSE);
	KeWaitForSingleObject(N.thread, Executive, KernelMode, FALSE, NULL);
	ObDereferenceObject(N.thread);
	N.thread = NULL;
}

/* ---- queues ---- */
/* the log belongs to the thread, which prints these later: kind of frame and sizes only */
static struct { ULONG kind, len, type, head; } Note[6]; static volatile ULONG Notes;
static void os_note(ULONG kind, ULONG len, ULONG type, ULONG head) { if (Notes < 6) { Note[Notes].kind = kind; Note[Notes].len = len; Note[Notes].type = type; Note[Notes].head = head; KeMemoryBarrier(); Notes++; } }
void GlueNotes(void)
{
	static ULONG said;

	if (Notes < said)
		said = 0;
	for (; said < Notes; said++)
		os_log("frame from Windows: kind %x, %u bytes, layout %u/%u\r\n", Note[said].kind, Note[said].len, Note[said].type, Note[said].head);
}
void EvtNotify(NETPACKETQUEUE p, BOOLEAN on)
{
	KIRQL q; BOOLEAN rx = QCtx(p)->rx;

	KeAcquireSpinLock(&N.ql, &q);
	if (rx) N.rxNotify = on; else N.txNotify = on;
	KeReleaseSpinLock(&N.ql, q);
	KeMemoryBarrier();
	/* something came in between the last look and this call */
	if (on && (rx ? N.in.head != N.in.tail : (N.txFull && N.out.head - N.out.tail <= NQ / 2)))
		Tell(rx);
}
void EvtTxAdvance(NETPACKETQUEUE p)
{
	NET_RING_COLLECTION const *rc = NetTxQueueGetRingCollection(p);
	NET_RING *pr = NetRingCollectionGetPacketRing(rc), *fr = NetRingCollectionGetFragmentRing(rc);
	BOOLEAN any = FALSE;

	N.txFull = FALSE;
	while (pr->BeginIndex != pr->EndIndex) {
		NET_PACKET *k = NetRingGetPacketAtIndex(pr, pr->BeginIndex);

		if (!k->Ignore && N.up) {
			FRAME *e = &N.out.f[N.out.head & (NQ - 1)]; ULONG off = 0; UINT32 idx = k->FragmentIndex; BOOLEAN bad = FALSE;

			if (N.out.head - N.out.tail >= NQ) {
				N.txFull = TRUE;	/* leave it in the ring, we call when there is room */
				KeMemoryBarrier();
				if (N.out.head - N.out.tail >= NQ)
					break;
				N.txFull = FALSE;
			}
			KeMemoryBarrier();
			for (UINT32 i = 0; i < k->FragmentCount; i++, idx = NetRingIncrementIndex(fr, idx)) {
				NET_FRAGMENT *f = NetRingGetFragmentAtIndex(fr, idx);
				UCHAR *va = (UCHAR *)NetExtensionGetFragmentVirtualAddress(&N.txVa, idx)->VirtualAddress;

				if (f->ValidLength > MAXW - off) {
					bad = TRUE;
					break;
				}
				RtlCopyMemory(e->d + off, va + f->Offset, (SIZE_T)f->ValidLength);
				off += (ULONG)f->ValidLength;
			}
			if (N.shown < 6) {
				N.shown++;
				os_note(off >= 2 ? (ULONG)e->d[0] << 8 | e->d[1] : 0, off, k->Layout.Layer2Type, k->Layout.Layer2HeaderLength);
			}
			off = bad ? 0 : ToEth(e->d, off);
			if (!off)
				N.badOut++;
			else {
				e->len = (USHORT)off;
				KeMemoryBarrier();
				N.out.head++;
				any = TRUE;
			}
		}
		fr->BeginIndex = NetRingAdvanceIndex(fr, k->FragmentIndex, k->FragmentCount);
		pr->BeginIndex = NetRingIncrementIndex(pr, pr->BeginIndex);
	}
	if (any)
		KeSetEvent(&N.wake, 0, FALSE);
}
void EvtTxCancel(NETPACKETQUEUE p)
{
	NET_RING_COLLECTION const *rc = NetTxQueueGetRingCollection(p);
	NET_RING *pr = NetRingCollectionGetPacketRing(rc), *fr = NetRingCollectionGetFragmentRing(rc);

	pr->BeginIndex = pr->EndIndex;
	fr->BeginIndex = fr->EndIndex;
}
void EvtRxAdvance(NETPACKETQUEUE p)
{
	NET_RING_COLLECTION const *rc = NetRxQueueGetRingCollection(p);
	NET_RING *pr = NetRingCollectionGetPacketRing(rc), *fr = NetRingCollectionGetFragmentRing(rc);

	while (pr->BeginIndex != pr->EndIndex && fr->BeginIndex != fr->EndIndex && N.in.tail != N.in.head) {
		FRAME *e = &N.in.f[N.in.tail & (NQ - 1)]; UINT32 idx = fr->BeginIndex;
		NET_FRAGMENT *f = NetRingGetFragmentAtIndex(fr, idx);
		NET_PACKET *k = NetRingGetPacketAtIndex(pr, pr->BeginIndex);
		UCHAR *va = (UCHAR *)NetExtensionGetFragmentVirtualAddress(&N.rxVa, idx)->VirtualAddress;

		KeMemoryBarrier();
		f->Offset = 0;
		f->ValidLength = ToWifi(va, f->Capacity, e->d, e->len);
		KeMemoryBarrier();
		N.in.tail++;
		RtlZeroMemory(&k->Layout, sizeof k->Layout);
		k->Layout.Layer2Type = NetPacketLayer2TypeIeee80211;
		k->Layout.Layer2HeaderLength = 24;
		k->FragmentIndex = idx;
		k->FragmentCount = 1;
		k->Ignore = f->ValidLength ? 0 : 1;
		if (!f->ValidLength)
			N.badIn++;
		fr->BeginIndex = NetRingIncrementIndex(fr, idx);
		pr->BeginIndex = NetRingIncrementIndex(pr, pr->BeginIndex);
	}
}
void EvtRxCancel(NETPACKETQUEUE p)
{
	NET_RING_COLLECTION const *rc = NetRxQueueGetRingCollection(p);
	NET_RING *pr = NetRingCollectionGetPacketRing(rc), *fr = NetRingCollectionGetFragmentRing(rc);

	for (UINT32 i = pr->BeginIndex; i != pr->EndIndex; i = NetRingIncrementIndex(pr, i))
		NetRingGetPacketAtIndex(pr, i)->Ignore = 1;
	pr->BeginIndex = pr->EndIndex;
	fr->BeginIndex = fr->EndIndex;
}
void EvtQueueGone(WDFOBJECT o)
{
	KIRQL q;

	KeAcquireSpinLock(&N.ql, &q);
	if (o == (WDFOBJECT)N.rxq) { N.rxq = NULL; N.rxNotify = FALSE; }
	if (o == (WDFOBJECT)N.txq) { N.txq = NULL; N.txNotify = FALSE; }
	KeReleaseSpinLock(&N.ql, q);
}
static void Attr(WDF_OBJECT_ATTRIBUTES *a, NET_EXTENSION_QUERY *x)
{
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(a, QCTX);
	a->EvtCleanupCallback = EvtQueueGone;
	NET_EXTENSION_QUERY_INIT(x, NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_NAME, NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_VERSION_1, NetExtensionTypeFragment);
}
static void Ready(NETPACKETQUEUE p, BOOLEAN rx)
{
	KIRQL q;

	QCtx(p)->rx = rx;
	KeAcquireSpinLock(&N.ql, &q);
	if (rx) { N.rxq = p; N.rxNotify = FALSE; } else { N.txq = p; N.txNotify = FALSE; }
	KeReleaseSpinLock(&N.ql, q);
}
NTSTATUS EvtCreateTx(NETADAPTER ad, NETTXQUEUE_INIT *init)
{
	NET_PACKET_QUEUE_CONFIG c; WDF_OBJECT_ATTRIBUTES a; NET_EXTENSION_QUERY x; NETPACKETQUEUE p; NTSTATUS s;

	UNREFERENCED_PARAMETER(ad);
	NET_PACKET_QUEUE_CONFIG_INIT(&c, EvtTxAdvance, EvtNotify, EvtTxCancel);
	Attr(&a, &x);
	s = NetTxQueueCreate(init, &a, &c, &p);
	if (!NT_SUCCESS(s))
		return s;
	NetTxQueueGetExtension(p, &x, &N.txVa);
	Ready(p, FALSE);
	return s;
}
NTSTATUS EvtCreateRx(NETADAPTER ad, NETRXQUEUE_INIT *init)
{
	NET_PACKET_QUEUE_CONFIG c; WDF_OBJECT_ATTRIBUTES a; NET_EXTENSION_QUERY x; NETPACKETQUEUE p; NTSTATUS s;

	UNREFERENCED_PARAMETER(ad);
	NET_PACKET_QUEUE_CONFIG_INIT(&c, EvtRxAdvance, EvtNotify, EvtRxCancel);
	Attr(&a, &x);
	s = NetRxQueueCreate(init, &a, &c, &p);
	if (!NT_SUCCESS(s))
		return s;
	NetRxQueueGetExtension(p, &x, &N.rxVa);
	Ready(p, TRUE);
	return s;
}
void EvtRxFilter(NETADAPTER ad, NETRECEIVEFILTER f) { UNREFERENCED_PARAMETER(ad); UNREFERENCED_PARAMETER(f); }

/* ---- adapter: cx.cpp calls these when Windows' Wi-Fi service wants its card ---- */
void EvtAdapterGone(WDFOBJECT o) { if (o == (WDFOBJECT)N.ad) N.ad = NULL; }	/* Windows deletes it, before EvtRelease */
NTSTATUS GlueAdapter(NETADAPTER_INIT *ai, NETADAPTER *ad)
{
	NET_ADAPTER_DATAPATH_CALLBACKS dp; WDF_OBJECT_ATTRIBUTES a; NTSTATUS s;

	NET_ADAPTER_DATAPATH_CALLBACKS_INIT(&dp, EvtCreateTx, EvtCreateRx);
	NetAdapterInitSetDatapathCallbacks(ai, &dp);
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, ACTX);
	a.EvtCleanupCallback = EvtAdapterGone;
	s = NetAdapterCreate(ai, &a, &N.ad);
	*ad = N.ad;
	return s;
}
NTSTATUS GlueStart(NETADAPTER ad)
{
	NET_ADAPTER_LINK_LAYER_ADDRESS la; NET_ADAPTER_LINK_LAYER_CAPABILITIES ll; NET_ADAPTER_LINK_STATE ls;
	NET_ADAPTER_TX_CAPABILITIES tx; NET_ADAPTER_RX_CAPABILITIES rx; NET_ADAPTER_RECEIVE_FILTER_CAPABILITIES rf;

	NET_ADAPTER_LINK_LAYER_ADDRESS_INIT(&la, 6, N.mac);
	NetAdapterSetPermanentLinkLayerAddress(ad, &la);
	NetAdapterSetCurrentLinkLayerAddress(ad, &la);
	NET_ADAPTER_LINK_LAYER_CAPABILITIES_INIT(&ll, 866700000, 866700000);
	NetAdapterSetLinkLayerCapabilities(ad, &ll);
	NetAdapterSetLinkLayerMtuSize(ad, 1500);
	NET_ADAPTER_TX_CAPABILITIES_INIT(&tx, 1);
	tx.FragmentRingNumberOfElementsHint = 1024;
	NET_ADAPTER_RX_CAPABILITIES_INIT_SYSTEM_MANAGED(&rx, 2048, 1);	/* a Wi-Fi frame is 18 bytes longer than the same one on a cable */
	rx.FragmentRingNumberOfElementsHint = 1024;
	NetAdapterSetDataPathCapabilities(ad, &tx, &rx);
	NET_ADAPTER_RECEIVE_FILTER_CAPABILITIES_INIT(&rf, EvtRxFilter);
	rf.SupportedPacketFilters = NetPacketFilterFlagDirected | NetPacketFilterFlagMulticast | NetPacketFilterFlagAllMulticast | NetPacketFilterFlagBroadcast | NetPacketFilterFlagPromiscuous;
	rf.MaximumMulticastAddresses = 32;
	NetAdapterSetReceiveFilterCapabilities(ad, &rf);
	NET_ADAPTER_LINK_STATE_INIT_DISCONNECTED(&ls);
	NetAdapterSetLinkState(ad, &ls);
	return NetAdapterStart(ad);
}

/* ---- device ---- */
NTSTATUS EvtPrepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST tr)
{
	HANDLE t; NTSTATUS s;

	UNREFERENCED_PARAMETER(raw); UNREFERENCED_PARAMETER(tr);
	if (N.thread)
		return STATUS_INVALID_DEVICE_STATE;
	s = CxCapabilities(dev);
	if (!NT_SUCCESS(s))
		return s;
	N.stopping = N.quit = N.up = 0;
	KeClearEvent(&N.off);
	N.timer = ExAllocateTimer(NULL, NULL, EX_TIMER_HIGH_RESOLUTION);
	s = N.timer ? PsCreateSystemThread(&t, THREAD_ALL_ACCESS, NULL, NULL, NULL, Thread, NULL) : STATUS_INSUFFICIENT_RESOURCES;
	if (!NT_SUCCESS(s))
		return Failed("thread", s);
	(void)ObReferenceObjectByHandle(t, THREAD_ALL_ACCESS, NULL, KernelMode, &N.thread, NULL);
	ZwClose(t);
	return s;
}
NTSTATUS EvtD0Exit(WDFDEVICE dev, WDF_POWER_DEVICE_STATE to) { UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(to); RadioOff(); return STATUS_SUCCESS; }
/* no NetAdapterStop here: the adapter belongs to Windows' Wi-Fi layer and is already gone */
NTSTATUS EvtRelease(WDFDEVICE dev, WDFCMRESLIST tr)
{
	UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(tr);
	EndThread();
	if (N.timer) {
		ExDeleteTimer(N.timer, TRUE, TRUE, NULL);
		N.timer = NULL;
	}
	return STATUS_SUCCESS;
}
static void FreeFrames(void)
{
	if (N.in.f)
		ExFreePoolWithTag(N.in.f, TAG);
	if (N.out.f)
		ExFreePoolWithTag(N.out.f, TAG);
	N.in.f = N.out.f = NULL;
}
void EvtDeviceGone(WDFOBJECT o) { UNREFERENCED_PARAMETER(o); FreeFrames(); N.dev = NULL; }
NTSTATUS EvtAdd(WDFDRIVER drv, PWDFDEVICE_INIT di)
{
	WDF_PNPPOWER_EVENT_CALLBACKS p; WDF_OBJECT_ATTRIBUTES a; NTSTATUS s; HANDLE h;

	UNREFERENCED_PARAMETER(drv);
	if (N.dev || !Permission(FALSE))
		return STATUS_DEVICE_NOT_READY;
	/* everything that can fail comes first: a device that is taken down again before CxInitialize makes WifiCx.sys crash */
	h = RegOpen();
	if (!h)
		return STATUS_DEVICE_CONFIGURATION_ERROR;
	RtlZeroMemory(&N, sizeof N);
	Notes = 0;
	if (RegRead(h, L"Mac", N.mac, 6) != 6 || (N.mac[0] & 3) != 2) {
		os_random(N.mac, 6);
		N.mac[0] = 2;
		RegWrite(h, L"Mac", REG_BINARY, N.mac, 6);
	}
	ZwClose(h);
	N.in.f = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(FRAME) * NQ, TAG);
	N.out.f = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(FRAME) * NQ, TAG);
	if (!N.in.f || !N.out.f) {
		FreeFrames();
		return STATUS_INSUFFICIENT_RESOURCES;
	}
	KeInitializeSpinLock(&N.ql);
	KeInitializeEvent(&N.wake, SynchronizationEvent, FALSE);
	KeInitializeEvent(&N.off, NotificationEvent, FALSE);
	s = NetDeviceInitConfig(di);
	if (NT_SUCCESS(s))
		s = CxInitConfig(di);
	if (!NT_SUCCESS(s)) {
		FreeFrames();
		return Failed("setup", s);
	}
	WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&p);
	p.EvtDevicePrepareHardware = EvtPrepare;
	p.EvtDeviceReleaseHardware = EvtRelease;
	p.EvtDeviceD0Exit = EvtD0Exit;
	WdfDeviceInitSetPnpPowerEventCallbacks(di, &p);
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, DCTX);
	a.EvtCleanupCallback = EvtDeviceGone;
	s = WdfDeviceCreate(&di, &a, &N.dev);
	if (!NT_SUCCESS(s)) {
		FreeFrames();
		N.dev = NULL;
		return Failed("device", s);
	}
	DCtx(N.dev)->triage = WdfGetTriageInfo();
	return CxInitialize(N.dev);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING r)
{
	WDF_DRIVER_CONFIG c;

	WDF_DRIVER_CONFIG_INIT(&c, EvtAdd);
	c.DriverPoolTag = TAG;
	return WdfDriverCreate(d, r, WDF_NO_OBJECT_ATTRIBUTES, &c, WDF_NO_HANDLE);
}

/* the core's own string functions, never the kernel's, which may use instructions that uncached memory refuses.
 * The radio's memory is mapped as normal uncached memory: any address may be read in pieces of 16, and one piece costs as much as one byte */
typedef UCHAR V16 __attribute__((vector_size(16), aligned(1), may_alias));
void *wl_cpy(void *D, const void *S, size_t n)
{
	UCHAR *d = D; const UCHAR *s = S;

	for (; n >= 64; n -= 64, d += 64, s += 64) {
		V16 a = *(const V16 *)s, b = *(const V16 *)(s + 16), c = *(const V16 *)(s + 32), e = *(const V16 *)(s + 48);

		*(V16 *)d = a; *(V16 *)(d + 16) = b; *(V16 *)(d + 32) = c; *(V16 *)(d + 48) = e;
	}
	for (; n >= 16; n -= 16, d += 16, s += 16)
		*(V16 *)d = *(const V16 *)s;
	while (n--)
		*d++ = *s++;
	return D;
}
void *wl_set(void *D, int v, size_t n) { UCHAR *d = D; while (n--) *d++ = (UCHAR)v; return D; }
int wl_cmp(const void *A, const void *B, size_t n) { const UCHAR *a = A, *b = B; for (; n; n--, a++, b++) if (*a != *b) return *a - *b; return 0; }
size_t wl_len(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
void *wl_move(void *D, const void *S, size_t n) { UCHAR *d = D; const UCHAR *s = S; if (d + n <= s || s + n <= d) return wl_cpy(D, S, n); if (d <= s) { while (n--) *d++ = *s++; return D; } while (n--) d[n] = s[n]; return D; }
