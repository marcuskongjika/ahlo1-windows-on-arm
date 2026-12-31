// SPDX-License-Identifier: MPL-2.0
// Ahlo 1 GPU for programs (Mesa's Turnip): memory, command lists, waiting. Not a display driver, the desktop does not change.
// Interface: ahlogpu_ioctl.h. Only for administrators and the window manager, as every program sees the memory of every other one on the GPU.
#include <ntifs.h>
#include <wdf.h>
#include <wdmsec.h>
#include "gpu.h"
#include "ahlogpu_ioctl.h"
#include "ahlogpu_kernel.h"

NTSYSAPI int __cdecl _vsnprintf(char *to, size_t size, const char *format, va_list list);

#define IOCTL_AHLOGPU_LOG AHLOGPU_CTL(6)	/* out: text */
#define TAG 'GlhA'
#define MAX_BO 65536u
#define MAX_BYTES (1024ull * 1024 * 1024)

typedef struct BO {
	struct BO *next;		/* waiting for the GPU before it goes */
	WDFFILEOBJECT file;
	PEPROCESS process;
	PMDL mdl;
	PVOID user;
	uint32_t iova, pages, seq, handle;
	BOOLEAN import;			/* pages of the program itself, only locked */
	BOOLEAN video;			/* part of the video memory: nothing to give back */
	uint64_t cpu;			/* video: the address in the program, it stays the same */
	uint32_t place;			/* video: page in the video memory. Windows may move it at any time */
} BO;
#define NOWHERE (~0u)			/* the GPU sees the spare page instead */
#define UNMAPPED (~1u)			/* the GPU sees nothing */
#define SCREENS 32u

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD DeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
EVT_WDF_OBJECT_CONTEXT_CLEANUP Cleanup;
EVT_WDF_IO_IN_CALLER_CONTEXT Call;
EVT_WDF_FILE_CLEANUP FileCleanup;

static struct gp G;
static FAST_MUTEX Lock;
static volatile UCHAR *Gpu, *Gcc, *Pool;
static BOOLEAN Up;
static BO **Bo, *Late;
static uint32_t BoHint = 1;
static PVOID Table[1024 + 2]; static ULONG Tables;
static ULONG64 Bytes;
static CHAR Log[32 * 1024]; static ULONG LogLen;
static volatile LONG Sleepers;
static struct ahlogpu_k_video Vid;	/* from the display driver, under the lock */
static uint32_t VidVa, ScreenVa;	/* where the GPU sees both */
static BO *Screen[SCREENS];		/* everything in the video memory */
static uint64_t Nowhere;		/* a page for pictures that are not in the video memory at the moment */
static uint32_t Moves, Lost;

/* ---- for the core ---- */
uint32_t os_rd(uint32_t o)             { return READ_REGISTER_ULONG((volatile ULONG *)(Gpu + o)); }
void     os_wr(uint32_t o, uint32_t v) { WRITE_REGISTER_ULONG((volatile ULONG *)(Gpu + o), v); }
uint32_t os_gcc(uint32_t o)            { return READ_REGISTER_ULONG((volatile ULONG *)(Gcc + o)); }
volatile uint32_t *os_pool(uint32_t a) { return (volatile uint32_t *)(Pool + (a - GP_POOL)); }
void     os_dsb(void)                  { __dsb(_ARM64_BARRIER_SY); }
void     os_delay(uint32_t us)         { KeStallExecutionProcessor(us); }
uint64_t os_us(void)
{
	LARGE_INTEGER f, c = KeQueryPerformanceCounter(&f);

	return (uint64_t)(c.QuadPart / f.QuadPart) * 1000000 + (uint64_t)(c.QuadPart % f.QuadPart) * 1000000 / f.QuadPart;
}
uint64_t *os_table(uint64_t *phys)
{
	PHYSICAL_ADDRESS lo = { 0 }, hi, none = { 0 };
	PVOID p;

	if (Tables >= ARRAYSIZE(Table))
		return NULL;
	hi.QuadPart = 0xFFFFFFFFFll;
	p = MmAllocateContiguousNodeMemory(PAGE_SIZE, lo, hi, none, PAGE_READWRITE | PAGE_NOCACHE, MM_ANY_NODE_OK);
	if (!p)
		return NULL;
	for (ULONG i = 0; i < 512; i++)
		((volatile uint64_t *)p)[i] = 0;
	*phys = (uint64_t)MmGetPhysicalAddress(p).QuadPart;
	Table[Tables++] = p;
	return p;
}
void os_log(const char *f, ...)
{
	va_list a; int n;

	if (LogLen > sizeof Log - 1000)
		return;
	__builtin_va_start(a, f);
	n = _vsnprintf(Log + LogLen, 999, f, a);
	__builtin_va_end(a);
	LogLen += n < 0 ? 999 : (ULONG)n;
}
static void LogSave(void)
{
	UNICODE_STRING u; OBJECT_ATTRIBUTES a; IO_STATUS_BLOCK io; HANDLE h; LARGE_INTEGER at;

	RtlInitUnicodeString(&u, L"\\??\\C:\\ahlo_log\\gpu_driver.txt");
	InitializeObjectAttributes(&a, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	if (!NT_SUCCESS(ZwCreateFile(&h, GENERIC_WRITE | SYNCHRONIZE, &a, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OVERWRITE_IF,
			FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH | FILE_NON_DIRECTORY_FILE, NULL, 0)))
		return;
	at.QuadPart = 0;
	(void)ZwWriteFile(h, NULL, NULL, NULL, &io, Log, LogLen, &at, NULL);
	ZwClose(h);
}

/* ---- memory ---- */

static void FreePages(BO *b)
{
	if (b->mdl) {
		MmFreePagesFromMdlEx(b->mdl, 0);
		ExFreePool(b->mdl);
	}
	if (b->process)
		ObDereferenceObject(b->process);
	ExFreePoolWithTag(b, TAG);
}

/* Under the lock: gives memory back that the GPU has finished with */
static void Reap(void)
{
	BO **at = &Late, *gone = NULL, *b;

	if (G.dead)
		return;			/* nobody knows what the GPU still does */
	while ((b = *at) != NULL) {
		if (!gp_done(b->seq)) {
			at = &b->next;
			continue;
		}
		*at = b->next;
		gp_unmap(&G, b->iova, b->pages);
		b->next = gone;
		gone = b;
	}
	if (!gone)
		return;
	if (gp_flush(&G)) {
		while ((b = gone) != NULL) {	/* the GPU may still see it: keep it */
			gone = b->next;
			b->next = Late;
			Late = b;
		}
		return;
	}
	while ((b = gone) != NULL) {
		gone = b->next;
		gp_va_free(&G, b->iova, b->pages);
		if (!b->video)
			Bytes -= (ULONG64)b->pages << PAGE_SHIFT;
		FreePages(b);
	}
}

/* Pages of the program must be unlocked before it ends, so this does not wait for later. Once the memory wall has forgotten them the GPU
 * cannot reach them, even if it hangs */
static void DropImport(BO *b)
{
	LARGE_INTEGER t;
	uint64_t start = os_us();
	BOOLEAN done, gone;

	ExAcquireFastMutex(&Lock);
	b->seq = G.seq;
	ExReleaseFastMutex(&Lock);
	t.QuadPart = -5000;
	while (!(done = (BOOLEAN)gp_done(b->seq)) && !G.dead && os_us() - start < 2000000)
		(void)KeDelayExecutionThread(KernelMode, FALSE, &t);
	ExAcquireFastMutex(&Lock);
	gp_unmap(&G, b->iova, b->pages);
	gone = !gp_flush(&G);
	if (gone && done)
		gp_va_free(&G, b->iova, b->pages);
	Bytes -= (ULONG64)b->pages << PAGE_SHIFT;
	if (!gone)
		os_log("the memory wall does not forget %u pages\r\n", b->pages);
	ExReleaseFastMutex(&Lock);
	if (!gone)
		return;			/* rather lose it than let the GPU write into memory of somebody else */
	MmUnlockPages(b->mdl);
	IoFreeMdl(b->mdl);
	b->mdl = NULL;
	FreePages(b);
}

/* Not under the lock, the handle is already gone */
static void Drop(BO *b)
{
	KAPC_STATE s;
	BOOLEAN other = b->process != PsGetCurrentProcess();

	if (b->import) {
		DropImport(b);
		return;
	}
	if (b->user) {
		if (other)
			KeStackAttachProcess(b->process, &s);
		MmUnmapLockedPages(b->user, b->mdl);
		if (other)
			KeUnstackDetachProcess(&s);
		b->user = NULL;
	}
	ExAcquireFastMutex(&Lock);
	b->seq = G.seq;
	b->next = Late;
	Late = b;
	Reap();
	ExReleaseFastMutex(&Lock);
}

/* ---- the display driver ---- */

static BOOLEAN IdleFor(uint32_t seq, uint32_t us)
{
	uint64_t start = os_us();
	LARGE_INTEGER t;

	t.QuadPart = -5000;
	while (!gp_done(seq)) {
		uint64_t now = os_us() - start;

		if (G.dead || now > us)
			return FALSE;
		if (now < 60) {
			YieldProcessor();
			continue;
		}
		ExAcquireFastMutex(&Lock);
		(void)gp_health(&G);
		ExReleaseFastMutex(&Lock);
		(void)KeDelayExecutionThread(KernelMode, FALSE, &t);
	}
	return TRUE;
}

/* Under the lock */
static uint32_t MapRange(uint64_t phys, uint64_t size)
{
	uint32_t pages = (uint32_t)(size >> PAGE_SHIFT), va = gp_va_alloc(&G, pages, 1);

	for (uint32_t i = 0; va && i < pages; i++)
		if (gp_map(&G, va + (i << PAGE_SHIFT), phys + ((uint64_t)i << PAGE_SHIFT), 0)) {
			gp_unmap(&G, va, i);
			if (!gp_flush(&G))
				gp_va_free(&G, va, pages);
			va = 0;
		}
	os_dsb();
	return va;
}

static NTSTATUS Video(const struct ahlogpu_k_video *v)
{
	NTSTATUS st = STATUS_SUCCESS;
	uint32_t seq;

	if ((v->video | v->video_size | v->screen | v->screen_size) & (PAGE_SIZE - 1) || v->video_size > MAX_BYTES / 2 || v->screen_size > MAX_BYTES / 8)
		return STATUS_INVALID_PARAMETER;
	ExAcquireFastMutex(&Lock);
	seq = G.seq;
	ExReleaseFastMutex(&Lock);
	(void)IdleFor(seq, 2000000);
	ExAcquireFastMutex(&Lock);
	if (Vid.video_size) {
		gp_unmap(&G, VidVa, (uint32_t)(Vid.video_size >> PAGE_SHIFT));
		gp_unmap(&G, ScreenVa, (uint32_t)(Vid.screen_size >> PAGE_SHIFT));
		for (uint32_t i = 0; i < SCREENS; i++)
			if (Screen[i]) {
				gp_unmap(&G, Screen[i]->iova, Screen[i]->pages);
				Screen[i]->place = UNMAPPED;
			}
		for (BO *b = Late; b; b = b->next)
			if (b->video)
				gp_unmap(&G, b->iova, b->pages);
		if (!gp_flush(&G)) {
			gp_va_free(&G, VidVa, (uint32_t)(Vid.video_size >> PAGE_SHIFT));
			gp_va_free(&G, ScreenVa, (uint32_t)(Vid.screen_size >> PAGE_SHIFT));
		}
		RtlZeroMemory(&Vid, sizeof Vid);
	}
	if (v->video_size && v->screen_size) {
		VidVa = MapRange(v->video, v->video_size);
		ScreenVa = VidVa ? MapRange(v->screen, v->screen_size) : 0;
		if (ScreenVa) {
			Vid = *v;
		} else {
			if (VidVa) {
				gp_unmap(&G, VidVa, (uint32_t)(v->video_size >> PAGE_SHIFT));
				if (!gp_flush(&G))
					gp_va_free(&G, VidVa, (uint32_t)(v->video_size >> PAGE_SHIFT));
			}
			st = STATUS_INSUFFICIENT_RESOURCES;
		}
	}
	os_log("display driver: %u MB video memory, %u KB screen, result %08x\r\n", (uint32_t)(v->video_size >> 20), (uint32_t)(v->screen_size >> 10), st);
	ExReleaseFastMutex(&Lock);
	return st;
}

static NTSTATUS Show(struct ahlogpu_k_show *r)
{
	uint64_t start = os_us();
	uint32_t seq = 0, faults;
	int e;

	for (;;) {
		ExAcquireFastMutex(&Lock);
		faults = G.faults;
		if (!Vid.video_size)
			e = 2;
		else if (!r->bytes || (r->from | r->bytes) & 3 || r->bytes > Vid.screen_size || r->from > Vid.video_size || r->bytes > Vid.video_size - r->from)
			e = -1;
		else
			e = gp_copy(&G, ScreenVa, VidVa + (uint32_t)r->from, r->bytes / 4, &seq);
		ExReleaseFastMutex(&Lock);
		if (e != 1 || os_us() - start > 1000000)
			break;
		(void)IdleFor(gp_retired() + 1, 2000);	/* the ring is full */
	}
	if (e)
		return e == 2 ? STATUS_DEVICE_NOT_READY : e == -1 ? STATUS_INVALID_PARAMETER : STATUS_DEVICE_HARDWARE_ERROR;
	if (!IdleFor(seq, 1000000))
		return STATUS_IO_TIMEOUT;
	ExAcquireFastMutex(&Lock);
	(void)gp_health(&G);
	e = G.faults != faults;
	ExReleaseFastMutex(&Lock);
	r->us = (uint32_t)(os_us() - start);
	return e ? STATUS_ACCESS_VIOLATION : STATUS_SUCCESS;
}

/* 1: all pages are one piece of the video memory, 0: none is, -1: neither. Only looks, so that Windows can still move the picture */
static int Where(uint64_t cpu, uint32_t pages, uint64_t *offset)
{
	uint32_t in = 0;

	*offset = 0;
	for (uint32_t i = 0; i < pages; i++) {
		uint64_t pa;

		__try {
			ProbeForRead((PVOID)(ULONG_PTR)(cpu + ((uint64_t)i << PAGE_SHIFT)), 4, 4);
			(void)*(volatile ULONG *)(ULONG_PTR)(cpu + ((uint64_t)i << PAGE_SHIFT));
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -1;
		}
		pa = (uint64_t)MmGetPhysicalAddress((PVOID)(ULONG_PTR)(cpu + ((uint64_t)i << PAGE_SHIFT))).QuadPart;
		if (pa < Vid.video || pa - Vid.video >= Vid.video_size)
			continue;
		if (!in++)
			*offset = pa - Vid.video - ((uint64_t)i << PAGE_SHIFT);
		else if (pa - Vid.video != *offset + ((uint64_t)i << PAGE_SHIFT))
			return -1;
	}
	return !in ? 0 : in == pages ? 1 : -1;
}

/* Handle and GPU address for the pages of b. Fails: nothing has changed */
static NTSTATUS Enter(BO *b, uint32_t align, int ro)
{
	NTSTATUS st = STATUS_INSUFFICIENT_RESOURCES;
	ULONG64 size = (ULONG64)b->pages << PAGE_SHIFT;
	PPFN_NUMBER pfn = b->video ? NULL : MmGetMdlPfnArray(b->mdl);
	uint32_t h = 0, slot = 0;

	if (b->video)
		size = 0;
	ExAcquireFastMutex(&Lock);
	Reap();
	if (G.dead) {
		st = STATUS_DEVICE_HARDWARE_ERROR;
	} else if (Bytes + size <= MAX_BYTES) {
		for (uint32_t i = 0; i < MAX_BO - 1 && !h; i++) {
			uint32_t t = 1 + (BoHint - 1 + i) % (MAX_BO - 1);

			if (!Bo[t])
				h = t;
		}
	}
	if (b->video) {
		while (slot < SCREENS && Screen[slot])
			slot++;
		if (slot == SCREENS || !Vid.video_size)
			h = 0;
	}
	if (h && (b->iova = gp_va_alloc(&G, b->pages, align)) != 0) {
		uint32_t i;

		for (i = 0; i < b->pages; i++)
			if (gp_map(&G, b->iova + (i << PAGE_SHIFT), pfn ? (uint64_t)pfn[i] << PAGE_SHIFT : Vid.video + ((uint64_t)(b->place + i) << PAGE_SHIFT), ro))
				break;
		os_dsb();
		if (i == b->pages) {
			b->handle = h;
			Bo[h] = b;
			BoHint = h;
			Bytes += size;
			if (b->video)
				Screen[slot] = b;
			st = STATUS_SUCCESS;
		} else {
			gp_unmap(&G, b->iova, i);
			if (!gp_flush(&G))
				gp_va_free(&G, b->iova, b->pages);
		}
	}
	ExReleaseFastMutex(&Lock);
	return st;
}

static NTSTATUS Import(WDFFILEOBJECT file, struct ahlogpu_import *r)
{
	ULONG64 size = (r->size + PAGE_SIZE - 1) & ~(ULONG64)(PAGE_SIZE - 1);
	NTSTATUS st = STATUS_SUCCESS;
	PPFN_NUMBER pfn;
	uint64_t offset;
	int where;
	BO *b;

	if (!r->size || r->size > MAX_BYTES / 4 || !r->cpu || (r->cpu & (PAGE_SIZE - 1)) || r->flags & ~AHLOGPU_IMPORT_VIDEO)
		return STATUS_INVALID_PARAMETER;
	/* Locked pages of the video memory stop the display driver for good */
	if (!Vid.video_size)
		return STATUS_DEVICE_NOT_READY;
	where = Where(r->cpu, (uint32_t)(size >> PAGE_SHIFT), &offset);
	if (where != (r->flags & AHLOGPU_IMPORT_VIDEO ? 1 : 0))
		return STATUS_NOT_SUPPORTED;
	b = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof *b, TAG);
	if (!b)
		return STATUS_INSUFFICIENT_RESOURCES;
	b->import = !where;
	b->video = (BOOLEAN)where;
	b->pages = (uint32_t)(size >> PAGE_SHIFT);
	b->file = file;
	b->process = PsGetCurrentProcess();
	ObReferenceObject(b->process);
	if (where) {
		b->cpu = r->cpu;
		b->place = (uint32_t)(offset >> PAGE_SHIFT);
		st = Enter(b, 1, 0);
		if (!NT_SUCCESS(st)) {
			FreePages(b);
			return st;
		}
		r->handle = b->handle;
		r->iova = b->iova;
		return st;
	}
	b->mdl = IoAllocateMdl((PVOID)(ULONG_PTR)r->cpu, (ULONG)size, FALSE, FALSE, NULL);
	if (!b->mdl) {
		FreePages(b);
		return STATUS_INSUFFICIENT_RESOURCES;
	}
	__try {
		MmProbeAndLockPages(b->mdl, UserMode, IoModifyAccess);
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		st = GetExceptionCode();
	}
	if (NT_SUCCESS(st)) {
		pfn = MmGetMdlPfnArray(b->mdl);
		for (uint32_t i = 0; i < b->pages; i++)
			if ((uint64_t)pfn[i] >> (36 - PAGE_SHIFT))
				st = STATUS_NOT_SUPPORTED;
		if (NT_SUCCESS(st)) {
			KeFlushIoBuffers(b->mdl, FALSE, TRUE);
			st = Enter(b, 1, 0);
		}
		if (!NT_SUCCESS(st))
			MmUnlockPages(b->mdl);
	}
	if (!NT_SUCCESS(st)) {
		IoFreeMdl(b->mdl);
		b->mdl = NULL;
		FreePages(b);
		return st;
	}
	r->handle = b->handle;
	r->iova = b->iova;
	return st;
}

static NTSTATUS Alloc(WDFFILEOBJECT file, struct ahlogpu_alloc *r)
{
	PHYSICAL_ADDRESS lo = { 0 }, hi, skip = { 0 };
	ULONG64 size = (r->size + PAGE_SIZE - 1) & ~(ULONG64)(PAGE_SIZE - 1);
	uint32_t align;
	NTSTATUS st = STATUS_INSUFFICIENT_RESOURCES;
	BO *b;

	if (!r->size || r->size > MAX_BYTES || r->align > (1ull << 30) || (r->align & (r->align - 1)))
		return STATUS_INVALID_PARAMETER;
	align = r->align > PAGE_SIZE ? (uint32_t)(r->align >> PAGE_SHIFT) : 1;
	b = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof *b, TAG);
	if (!b)
		return st;
	b->pages = (uint32_t)(size >> PAGE_SHIFT);
	b->file = file;
	b->process = PsGetCurrentProcess();
	ObReferenceObject(b->process);
	hi.QuadPart = 0xFFFFFFFFFll;
	b->mdl = MmAllocatePagesForMdlEx(lo, hi, skip, size, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
	if (!b->mdl || MmGetMdlByteCount(b->mdl) != size) {
		FreePages(b);
		return st;
	}
	KeFlushIoBuffers(b->mdl, FALSE, TRUE);
	__try {
		b->user = MmMapLockedPagesSpecifyCache(b->mdl, UserMode, MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		b->user = NULL;
	}
	if (!b->user) {
		FreePages(b);
		return st;
	}

	st = Enter(b, align, (r->flags & AHLOGPU_BO_GPU_RO) != 0);
	if (!NT_SUCCESS(st)) {
		MmUnmapLockedPages(b->user, b->mdl);
		FreePages(b);
		return st;
	}
	r->handle = b->handle;
	r->iova = b->iova;
	r->cpu = (uint64_t)(ULONG_PTR)b->user;
	return st;
}

static NTSTATUS Free(WDFFILEOBJECT file, uint32_t h)
{
	BO *b = NULL;

	ExAcquireFastMutex(&Lock);
	if (h && h < MAX_BO && Bo[h] && Bo[h]->file == file) {
		b = Bo[h];
		Bo[h] = NULL;
		for (uint32_t i = 0; b->video && i < SCREENS; i++)
			if (Screen[i] == b)
				Screen[i] = NULL;
		if (h < BoHint)
			BoHint = h;
	}
	ExReleaseFastMutex(&Lock);
	if (!b)
		return STATUS_INVALID_HANDLE;
	Drop(b);
	return STATUS_SUCCESS;
}

VOID FileCleanup(WDFFILEOBJECT file)
{
	BOOLEAN used = FALSE;

	if (!Bo)
		return;
	for (uint32_t h = 1; h < MAX_BO; h++)
		if (Bo[h] && Bo[h]->file == file) {
			(void)Free(file, h);
			used = TRUE;
		}
	if (used)
		LogSave();
}

/* ---- work ---- */

static void Nap(void)
{
	LARGE_INTEGER t;

	t.QuadPart = -5000;		/* half a millisecond */
	(void)KeDelayExecutionThread(UserMode, FALSE, &t);
}

/* Is this page of the program still at this page of the video memory? */
static BOOLEAN StillAt(uint64_t cpu, uint32_t page, uint32_t place)
{
	uint64_t offset;

	return Where(cpu + ((uint64_t)page << PAGE_SHIFT), 1, &offset) == 1 && offset >> PAGE_SHIFT == (uint64_t)place + page;
}

/* Windows moves pictures inside the video memory, or out of it, and only changes the address translation of the processor. Before every
 * job this does the same for the GPU. Without it the GPU draws into the old place and the screen shows whatever is in the new one.
 * Runs in the program, so its addresses are valid here. Not under the lock */
static NTSTATUS Follow(WDFFILEOBJECT file)
{
	struct { BO *b; uint64_t cpu; uint32_t pages, place, handle; } s[SCREENS];
	uint32_t n = 0, seq;

	ExAcquireFastMutex(&Lock);
	for (uint32_t i = 0; i < SCREENS; i++)
		if (Screen[i] && Screen[i]->file == file) {
			s[n].b = Screen[i];
			s[n].cpu = Screen[i]->cpu;
			s[n].pages = Screen[i]->pages;
			s[n].place = Screen[i]->place;
			s[n++].handle = Screen[i]->handle;
		}
	seq = G.seq;
	ExReleaseFastMutex(&Lock);
	for (uint32_t i = 0; i < n; i++) {
		uint32_t place = NOWHERE;
		uint64_t offset;

		if (s[i].place < UNMAPPED && StillAt(s[i].cpu, 0, s[i].place) && StillAt(s[i].cpu, s[i].pages - 1, s[i].place))
			continue;
		if (Where(s[i].cpu, s[i].pages, &offset) == 1)
			place = (uint32_t)(offset >> PAGE_SHIFT);
		if (place == s[i].place)
			continue;
		if (!IdleFor(seq, 2000000))
			return STATUS_DEVICE_HARDWARE_ERROR;
		ExAcquireFastMutex(&Lock);
		/* the handle may be gone or belong to something else by now */
		if (Bo[s[i].handle] == s[i].b && s[i].b->video && s[i].b->file == file && s[i].b->cpu == s[i].cpu && s[i].b->pages == s[i].pages) {
			BO *b = s[i].b;
			int e = place == NOWHERE || !Vid.video_size ? gp_move(&G, b->iova, b->pages, Nowhere, 0) : gp_move(&G, b->iova, b->pages, Vid.video + ((uint64_t)place << PAGE_SHIFT), PAGE_SIZE);

			if (place == NOWHERE)
				Lost++;
			else
				Moves++;
			if (Moves + Lost <= 60 || e)
				os_log("%u ms: picture %u, %u pages, page %d -> %d, result %d (moved %u, not there %u)\r\n", (uint32_t)(os_us() / 1000), b->handle, b->pages,
					(int)b->place, (int)place, e, Moves, Lost);
			b->place = e ? UNMAPPED : place;
		}
		ExReleaseFastMutex(&Lock);
	}
	return STATUS_SUCCESS;
}

static NTSTATUS Submit(WDFFILEOBJECT file, const struct ahlogpu_submit *r, ULONG inlen, uint32_t *seq)
{
	const struct ahlogpu_ib *in = (const struct ahlogpu_ib *)(r + 1);
	uint32_t at = 0, count = r->ib_count;
	int e = 0;

	C_ASSERT(sizeof(struct ahlogpu_ib) == sizeof(struct gp_ib));
	if (!count || count > 65536 || inlen < sizeof *r + (ULONG64)count * sizeof *in)
		return STATUS_INVALID_PARAMETER;
	if (!NT_SUCCESS(Follow(file)))
		return STATUS_DEVICE_HARDWARE_ERROR;
	while (at < count) {
		uint32_t n = min(count - at, GP_MAX_IBS);

		ExAcquireFastMutex(&Lock);
		e = gp_submit(&G, (const struct gp_ib *)in + at, n, seq);
		if (e == 1 && gp_health(&G))
			e = -2;
		ExReleaseFastMutex(&Lock);
		if (e == 1) {
			if (PsIsThreadTerminating(PsGetCurrentThread()))
				return STATUS_CANCELLED;
			Nap();
			continue;
		}
		if (e)
			return e == -1 ? STATUS_INVALID_PARAMETER : STATUS_DEVICE_HARDWARE_ERROR;
		at += n;
	}
	return STATUS_SUCCESS;
}

static NTSTATUS Wait(uint32_t seq, uint32_t ms)
{
	uint64_t start = os_us(), now;
	BOOLEAN fine = FALSE;
	NTSTATUS st;

	for (;;) {
		if (gp_done(seq)) {
			st = STATUS_SUCCESS;
			break;
		}
		if ((int32_t)(seq - G.seq) > 0) {
			st = STATUS_INVALID_PARAMETER;
			break;
		}
		now = os_us() - start;
		if (ms != ~0u && now >= (uint64_t)ms * 1000) {
			st = STATUS_IO_TIMEOUT;
			break;
		}
		if (now < 60) {
			YieldProcessor();
			continue;
		}
		ExAcquireFastMutex(&Lock);
		(void)gp_health(&G);
		ExReleaseFastMutex(&Lock);
		if (G.dead) {
			st = STATUS_DEVICE_HARDWARE_ERROR;
			break;
		}
		if (PsIsThreadTerminating(PsGetCurrentThread())) {
			st = STATUS_CANCELLED;
			break;
		}
		if (!fine) {
			fine = TRUE;
			if (InterlockedIncrement(&Sleepers) == 1)
				(void)ExSetTimerResolution(5000, TRUE);
		}
		Nap();
	}
	if (fine && InterlockedDecrement(&Sleepers) == 0)
		(void)ExSetTimerResolution(0, FALSE);
	return st;
}

VOID Call(WDFDEVICE dev, WDFREQUEST req)
{
	PIRP irp = WdfRequestWdmGetIrp(req);
	PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
	WDFFILEOBJECT file = WdfRequestGetFileObject(req);
	PVOID buf = irp->AssociatedIrp.SystemBuffer;
	ULONG in, out, code;
	ULONG_PTR done = 0;
	NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;

	UNREFERENCED_PARAMETER(dev);
	if (s->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL && irp->RequestorMode == KernelMode && KeGetCurrentIrql() == PASSIVE_LEVEL) {
		in = s->Parameters.DeviceIoControl.InputBufferLength;
		code = s->Parameters.DeviceIoControl.IoControlCode;
		if (!Up)
			st = STATUS_DEVICE_NOT_READY;
		else if (code == IOCTL_AHLOGPU_K_VIDEO && in == sizeof(struct ahlogpu_k_video))
			st = Video(buf);
		else if (code == IOCTL_AHLOGPU_K_SHOW && in == sizeof(struct ahlogpu_k_show) && s->Parameters.DeviceIoControl.OutputBufferLength >= in)
			st = Show(buf), done = in;
		if (code == IOCTL_AHLOGPU_K_VIDEO)
			LogSave();
		WdfRequestCompleteWithInformation(req, st, NT_SUCCESS(st) ? done : 0);
		return;
	}
	if (s->MajorFunction != IRP_MJ_DEVICE_CONTROL) {
		WdfRequestComplete(req, st);
		return;
	}
	in = s->Parameters.DeviceIoControl.InputBufferLength;
	out = s->Parameters.DeviceIoControl.OutputBufferLength;
	code = s->Parameters.DeviceIoControl.IoControlCode;
	if (!Up) {
		WdfRequestComplete(req, STATUS_DEVICE_NOT_READY);
		return;
	}
	switch (code) {
	case IOCTL_AHLOGPU_INFO:
		if (out < sizeof(struct ahlogpu_info)) { st = STATUS_BUFFER_TOO_SMALL; break; }
		*(struct ahlogpu_info *)buf = (struct ahlogpu_info) {
			.abi_version = AHLOGPU_ABI_VERSION, .chip_id = 0x06010300, .gmem_size = 0x21000,
			/* what UEFI has set in the GPU: bank bit 14, UBWC 2.0 */
			.highest_bank_bit = 14, .ubwc_swizzle = 6, .macrotile_mode = 0,
			.gmem_base = 0x100000, .uche_trap_base = 0x1FFFFFFFFF000ull,
			.va_start = GP_VA_START, .va_size = GP_VA_END - GP_VA_START, .io_coherent = 0,
		};
		done = sizeof(struct ahlogpu_info);
		st = STATUS_SUCCESS;
		break;
	case IOCTL_AHLOGPU_ALLOC:
		if (in < sizeof(struct ahlogpu_alloc) || out < sizeof(struct ahlogpu_alloc)) { st = STATUS_BUFFER_TOO_SMALL; break; }
		st = Alloc(file, buf);
		done = NT_SUCCESS(st) ? sizeof(struct ahlogpu_alloc) : 0;
		break;
	case IOCTL_AHLOGPU_IMPORT:
		if (in < sizeof(struct ahlogpu_import) || out < sizeof(struct ahlogpu_import)) { st = STATUS_BUFFER_TOO_SMALL; break; }
		st = Import(file, buf);
		done = NT_SUCCESS(st) ? sizeof(struct ahlogpu_import) : 0;
		break;
	case IOCTL_AHLOGPU_FREE:
		if (in < sizeof(struct ahlogpu_free)) { st = STATUS_BUFFER_TOO_SMALL; break; }
		st = Free(file, ((struct ahlogpu_free *)buf)->handle);
		break;
	case IOCTL_AHLOGPU_SUBMIT: {
		uint32_t seq = 0;

		if (in < sizeof(struct ahlogpu_submit) || out < sizeof(struct ahlogpu_submit)) { st = STATUS_BUFFER_TOO_SMALL; break; }
		st = Submit(file, buf, in, &seq);
		if (NT_SUCCESS(st)) {
			((struct ahlogpu_submit *)buf)->seqno = seq;
			done = sizeof(struct ahlogpu_submit);
		}
		break;
	}
	case IOCTL_AHLOGPU_WAIT:
		if (in < sizeof(struct ahlogpu_wait)) { st = STATUS_BUFFER_TOO_SMALL; break; }
		st = Wait(((struct ahlogpu_wait *)buf)->seqno, ((struct ahlogpu_wait *)buf)->timeout_ms);
		break;
	case IOCTL_AHLOGPU_STATUS: {
		struct ahlogpu_status *r = buf;
		uint32_t hi, lo;

		if (out < sizeof *r) { st = STATUS_BUFFER_TOO_SMALL; break; }
		ExAcquireFastMutex(&Lock);
		(void)gp_health(&G);
		r->fault_count = G.faults;
		do {
			hi = os_rd(GP_REG(0x981));
			lo = os_rd(GP_REG(0x980));
		} while (hi != os_rd(GP_REG(0x981)));
		ExReleaseFastMutex(&Lock);
		r->retired_seqno = gp_retired();
		r->gpu_ticks = (uint64_t)hi << 32 | lo;
		done = sizeof *r;
		st = STATUS_SUCCESS;
		break;
	}
	case IOCTL_AHLOGPU_LOG:
		done = min(out, LogLen);
		RtlCopyMemory(buf, Log, done);
		st = STATUS_SUCCESS;
		break;
	}
	WdfRequestCompleteWithInformation(req, st, done);
}

/* ---- start and end ---- */

static PVOID Map(ULONG64 at, SIZE_T size)
{
	PHYSICAL_ADDRESS p;

	p.QuadPart = (LONGLONG)at;
	return MmMapIoSpaceEx(p, size, PAGE_READWRITE | PAGE_NOCACHE);
}

/* The pool must be memory that Windows does not use itself */
static BOOLEAN IsRam(ULONG64 at, ULONG64 size)
{
	PPHYSICAL_MEMORY_RANGE r = MmGetPhysicalMemoryRanges();
	BOOLEAN hit = FALSE;

	if (!r)
		return TRUE;
	for (ULONG i = 0; r[i].NumberOfBytes.QuadPart; i++)
		if ((ULONG64)r[i].BaseAddress.QuadPart < at + size && at < (ULONG64)(r[i].BaseAddress.QuadPart + r[i].NumberOfBytes.QuadPart))
			hit = TRUE;
	ExFreePool(r);
	return hit;
}

NTSTATUS Prepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST res)
{
	const char *sorry;

	UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(raw); UNREFERENCED_PARAMETER(res);
	os_log("AHLO GPU DRIVER " GPU_BUILD "\r\n");
	if (IsRam(GP_POOL, GP_POOL_SIZE)) {
		sorry = "UEFI did not reserve the GPU memory";
	} else if ((Pool = Map(GP_POOL, GP_POOL_SIZE)) == NULL || (Gcc = Map(GP_GCC, PAGE_SIZE)) == NULL || (Gpu = Map(GP_GPU, GP_GPU_SIZE)) == NULL) {
		sorry = "memory could not be mapped";
	} else if ((Bo = ExAllocatePool2(POOL_FLAG_NON_PAGED, MAX_BO * sizeof *Bo, TAG)) == NULL) {
		sorry = "no memory";
	} else {
		sorry = gp_take(&G);
	}
	os_log("%s%s\r\n", sorry ? "NOT STARTED: " : "THE GPU IS READY", sorry ? sorry : "");
	if (!sorry && !os_table(&Nowhere))
		sorry = "no memory for the spare page";
	Up = sorry == NULL;
	LogSave();
	return Up ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

NTSTATUS Release(WDFDEVICE dev, WDFCMRESLIST res)
{
	UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(res);
	Up = FALSE;
	return STATUS_SUCCESS;
}

/* All files are closed by now */
VOID Cleanup(WDFOBJECT dev)
{
	UNREFERENCED_PARAMETER(dev);
	if (Gpu && Gcc && Pool && Tables && !G.dead) {
		uint64_t start = os_us();

		while (!gp_done(G.seq) && os_us() - start < 3000000)
			Nap();
		ExAcquireFastMutex(&Lock);
		Reap();
		if (!Late)
			gp_leave(&G);
		ExReleaseFastMutex(&Lock);
		if (!Late && !G.dead)
			while (Tables)
				MmFreeContiguousMemory(Table[--Tables]);
	}
	if (Gpu) MmUnmapIoSpace((PVOID)Gpu, GP_GPU_SIZE);
	if (Gcc) MmUnmapIoSpace((PVOID)Gcc, PAGE_SIZE);
	if (Pool) MmUnmapIoSpace((PVOID)Pool, GP_POOL_SIZE);
	if (Bo) ExFreePoolWithTag(Bo, TAG);
	Gpu = Gcc = Pool = NULL;
	Bo = NULL;
	RtlZeroMemory(&Vid, sizeof Vid);
}

NTSTATUS DeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
	DECLARE_CONST_UNICODE_STRING(name, L"\\Device\\AhloGpu");
	/* SYSTEM, administrators, and the group of all window managers */
	DECLARE_CONST_UNICODE_STRING(who, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;S-1-5-90-0)");
	DECLARE_CONST_UNICODE_STRING(link, L"\\DosDevices\\Global\\AhloGpu");
	WDF_PNPPOWER_EVENT_CALLBACKS pnp;
	WDF_FILEOBJECT_CONFIG f;
	WDF_OBJECT_ATTRIBUTES a;
	WDFDEVICE dev;
	NTSTATUS st;

	UNREFERENCED_PARAMETER(drv);
	if (Tables || Gpu)
		return STATUS_DEVICE_BUSY;
	WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
	pnp.EvtDevicePrepareHardware = Prepare;
	pnp.EvtDeviceReleaseHardware = Release;
	WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
	WDF_FILEOBJECT_CONFIG_INIT(&f, WDF_NO_EVENT_CALLBACK, WDF_NO_EVENT_CALLBACK, FileCleanup);
	WdfDeviceInitSetFileObjectConfig(init, &f, WDF_NO_OBJECT_ATTRIBUTES);
	WdfDeviceInitSetIoInCallerContextCallback(init, Call);
	WdfDeviceInitSetDeviceType(init, 0x8613);
	st = WdfDeviceInitAssignName(init, &name);
	if (NT_SUCCESS(st)) {
		st = WdfDeviceInitAssignSDDLString(init, &who);
		if (!NT_SUCCESS(st)) {
			os_log("not open for the window manager: %08x\r\n", st);
			st = WdfDeviceInitAssignSDDLString(init, &SDDL_DEVOBJ_SYS_ALL_ADM_ALL);
		}
	}
	if (!NT_SUCCESS(st))
		return st;
	WDF_OBJECT_ATTRIBUTES_INIT(&a);
	a.EvtCleanupCallback = Cleanup;
	st = WdfDeviceCreate(&init, &a, &dev);
	return NT_SUCCESS(st) ? WdfDeviceCreateSymbolicLink(dev, &link) : st;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING reg)
{
	WDF_DRIVER_CONFIG c;

	ExInitializeFastMutex(&Lock);
	WDF_DRIVER_CONFIG_INIT(&c, DeviceAdd);
	return WdfDriverCreate(drv, reg, WDF_NO_OBJECT_ATTRIBUTES, &c, WDF_NO_HANDLE);
}
