// SPDX-License-Identifier: MPL-2.0
// Ahlo 1 GPU for programs (Mesa's Turnip): memory, command lists, waiting. Not a display driver, the desktop does not change.
// Interface: ahlogpu_ioctl.h. Only for administrators, as every program sees the memory of every other one on the GPU.
#include <ntifs.h>
#include <wdf.h>
#include <wdmsec.h>
#include "gpu.h"
#include "ahlogpu_ioctl.h"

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
} BO;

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
		Bytes -= (ULONG64)b->pages << PAGE_SHIFT;
		FreePages(b);
	}
}

/* Not under the lock, the handle is already gone */
static void Drop(BO *b)
{
	KAPC_STATE s;
	BOOLEAN other = b->process != PsGetCurrentProcess();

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

static NTSTATUS Alloc(WDFFILEOBJECT file, struct ahlogpu_alloc *r)
{
	PHYSICAL_ADDRESS lo = { 0 }, hi, skip = { 0 };
	ULONG64 size = (r->size + PAGE_SIZE - 1) & ~(ULONG64)(PAGE_SIZE - 1);
	uint32_t align, h;
	PPFN_NUMBER pfn;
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

	pfn = MmGetMdlPfnArray(b->mdl);
	ExAcquireFastMutex(&Lock);
	Reap();
	h = 0;
	if (G.dead) {
		st = STATUS_DEVICE_HARDWARE_ERROR;
	} else if (Bytes + size <= MAX_BYTES) {
		for (uint32_t i = 0; i < MAX_BO - 1 && !h; i++) {
			uint32_t t = 1 + (BoHint - 1 + i) % (MAX_BO - 1);

			if (!Bo[t])
				h = t;
		}
	}
	if (h && (b->iova = gp_va_alloc(&G, b->pages, align)) != 0) {
		uint32_t i;

		for (i = 0; i < b->pages; i++)
			if (gp_map(&G, b->iova + (i << PAGE_SHIFT), (uint64_t)pfn[i] << PAGE_SHIFT, (r->flags & AHLOGPU_BO_GPU_RO) != 0))
				break;
		os_dsb();
		if (i == b->pages) {
			b->handle = h;
			Bo[h] = b;
			BoHint = h;
			Bytes += size;
			st = STATUS_SUCCESS;
		} else {
			gp_unmap(&G, b->iova, i);
			if (!gp_flush(&G))
				gp_va_free(&G, b->iova, b->pages);
		}
	}
	ExReleaseFastMutex(&Lock);
	if (!NT_SUCCESS(st)) {
		MmUnmapLockedPages(b->user, b->mdl);
		FreePages(b);
		return st;
	}
	r->handle = h;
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
	if (!Bo)
		return;
	for (uint32_t h = 1; h < MAX_BO; h++)
		if (Bo[h] && Bo[h]->file == file)
			(void)Free(file, h);
	LogSave();
}

/* ---- work ---- */

static void Nap(void)
{
	LARGE_INTEGER t;

	t.QuadPart = -5000;		/* half a millisecond */
	(void)KeDelayExecutionThread(UserMode, FALSE, &t);
}

static NTSTATUS Submit(const struct ahlogpu_submit *r, ULONG inlen, uint32_t *seq)
{
	const struct ahlogpu_ib *in = (const struct ahlogpu_ib *)(r + 1);
	uint32_t at = 0, count = r->ib_count;
	int e = 0;

	C_ASSERT(sizeof(struct ahlogpu_ib) == sizeof(struct gp_ib));
	if (!count || count > 65536 || inlen < sizeof *r + (ULONG64)count * sizeof *in)
		return STATUS_INVALID_PARAMETER;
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
	case IOCTL_AHLOGPU_FREE:
		if (in < sizeof(struct ahlogpu_free)) { st = STATUS_BUFFER_TOO_SMALL; break; }
		st = Free(file, ((struct ahlogpu_free *)buf)->handle);
		break;
	case IOCTL_AHLOGPU_SUBMIT: {
		uint32_t seq = 0;

		if (in < sizeof(struct ahlogpu_submit) || out < sizeof(struct ahlogpu_submit)) { st = STATUS_BUFFER_TOO_SMALL; break; }
		st = Submit(buf, in, &seq);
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
}

NTSTATUS DeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
	DECLARE_CONST_UNICODE_STRING(name, L"\\Device\\AhloGpu");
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
	if (NT_SUCCESS(st))
		st = WdfDeviceInitAssignSDDLString(init, &SDDL_DEVOBJ_SYS_ALL_ADM_ALL);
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
