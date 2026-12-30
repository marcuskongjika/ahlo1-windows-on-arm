// SPDX-License-Identifier: MPL-2.0
// Log and boot guard of the Ahlo 1 display driver.
// The log goes to C:\ahlo_log\disp_N.txt, N = 0 to 9, a new one for every start.
#include "bdd.hxx"
#include "copy.h"
extern "C" NTSYSAPI int __cdecl _vsnprintf(char *to, size_t size, const char *format, va_list list);

static KSPIN_LOCK Lock;
static KEVENT Stop;
static PVOID Thread;
static char Text[512 * 1024];
static ULONG Length;
static WCHAR KeyPath[260];
static UNICODE_STRING Key;
static ULONG Boot, Guarding;
static volatile LONG Drawn, Failed;
static volatile LONG64 First, TotalBytes, TotalTime, Longest;

ULONG64 AhloMicroseconds(void)
{
    LARGE_INTEGER f, c = KeQueryPerformanceCounter(&f);
    return (ULONG64)(c.QuadPart / f.QuadPart) * 1000000 + (ULONG64)(c.QuadPart % f.QuadPart) * 1000000 / f.QuadPart;
}

void AhloLog(const char *Format, ...)
{
    char line[400];
    va_list a;
    KIRQL irql;

    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return;    // blue screen code uses the same functions
    ULONG64 t = AhloMicroseconds() / 1000;
    int n = _snprintf(line, 24, "%6llu.%03llu ", t / 1000, t % 1000);
    if (n < 0) n = 0;
    va_start(a, Format);
    int m = _vsnprintf(line + n, sizeof line - n - 1, Format, a);
    va_end(a);
    n = m < 0 ? (int)sizeof line - 1 : n + m;
    line[n++] = '\n';
    KeAcquireSpinLock(&Lock, &irql);
    if (Length + n <= sizeof Text) {
        RtlCopyMemory(Text + Length, line, n);
        Length += n;
    }
    KeReleaseSpinLock(&Lock, irql);
}

static NTSTATUS Open(HANDLE *h)
{
    OBJECT_ATTRIBUTES a;
    InitializeObjectAttributes(&a, &Key, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    return ZwCreateKey(h, KEY_READ | KEY_WRITE, &a, 0, NULL, REG_OPTION_NON_VOLATILE, NULL);
}

static ULONG Read(PCWSTR Name)
{
    UCHAR b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    KEY_VALUE_PARTIAL_INFORMATION *v = (KEY_VALUE_PARTIAL_INFORMATION *)b;
    UNICODE_STRING u;
    HANDLE h;
    ULONG n, r = 0;

    RtlInitUnicodeString(&u, Name);
    if (!NT_SUCCESS(Open(&h))) return 0;
    if (NT_SUCCESS(ZwQueryValueKey(h, &u, KeyValuePartialInformation, v, sizeof b, &n)) && v->Type == REG_DWORD && v->DataLength == 4)
        RtlCopyMemory(&r, v->Data, 4);
    ZwClose(h);
    return r;
}

static NTSTATUS Write(PCWSTR Name, ULONG Value)
{
    UNICODE_STRING u;
    HANDLE h;

    RtlInitUnicodeString(&u, Name);
    NTSTATUS s = Open(&h);
    if (!NT_SUCCESS(s)) return s;
    s = ZwSetValueKey(h, &u, 0, REG_DWORD, &Value, sizeof Value);
    if (NT_SUCCESS(s)) s = ZwFlushKey(h);               // must survive a crash
    ZwClose(h);
    return s;
}

BOOLEAN AhloGuardFull(void)
{
    ULONG want = Read(L"Full"), tries = Read(L"FullTries");

    AhloLog("guard: full driver wanted %lu, starts without a confirmed picture %lu", want, tries);
    return want && AhloMayStartFull(tries);
}

void AhloGuardWorks(void)
{
    AhloLog("guard: THE PICTURE WORKS, count cleared (0x%08lx)", Write(L"FullTries", 0));
}

BOOLEAN AhloGuardStart(void)
{
    if (AhloFull) {
        NTSTATUS f = Write(L"FullTries", Read(L"FullTries") + 1);
        if (!NT_SUCCESS(f)) AhloLog("guard: cannot count (0x%08lx), NOT STARTING", f);
        return NT_SUCCESS(f);
    }
    ULONG tries = Read(L"Tries");

    AhloLog("guard: %lu starts without a confirmed picture", tries);
    if (!AhloMayStart(tries)) {
        AhloLog("guard: NOT STARTING. Run disp.cmd again to allow new tries");
        return FALSE;
    }
    NTSTATUS s = Write(L"Tries", tries + 1);
    if (!NT_SUCCESS(s)) {
        AhloLog("guard: cannot count (0x%08lx), NOT STARTING", s);
        return FALSE;
    }
    InterlockedExchange((volatile LONG *)&Guarding, 1);
    return TRUE;
}

void AhloDrawn(ULONG Bytes, ULONG64 Microseconds, NTSTATUS Status)
{
    if (!NT_SUCCESS(Status)) {
        if (InterlockedIncrement(&Failed) <= 20) AhloLog("draw failed: 0x%08lx", Status);
        return;
    }
    InterlockedAdd64(&TotalBytes, Bytes);
    InterlockedAdd64(&TotalTime, (LONG64)Microseconds);
    if ((LONG64)Microseconds > Longest) Longest = (LONG64)Microseconds;
    LONG n = InterlockedIncrement(&Drawn);
    if (n == 1) InterlockedExchange64(&First, (LONG64)AhloMicroseconds());
    if (n <= 5) AhloLog("draw %ld: %lu bytes in %llu us", n, Bytes, Microseconds);
}

static BOOLEAN Save(void)
{
    static ULONG saved;
    WCHAR name[] = L"\\??\\C:\\ahlo_log\\disp_0.txt";
    UNICODE_STRING u;
    OBJECT_ATTRIBUTES a;
    IO_STATUS_BLOCK io;
    HANDLE h;
    LARGE_INTEGER at;
    ULONG n = Length;                                   // text before this point never changes
    KeMemoryBarrier();

    if (n == saved) return TRUE;
    name[ARRAYSIZE(name) - 6] = (WCHAR)(L'0' + Boot % 10);
    RtlInitUnicodeString(&u, name);
    InitializeObjectAttributes(&a, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateFile(&h, GENERIC_WRITE | SYNCHRONIZE, &a, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OVERWRITE_IF,
            FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH | FILE_NON_DIRECTORY_FILE, NULL, 0)))
        return FALSE;                                   // C: is not there yet this early, try again later
    at.QuadPart = 0;
    if (NT_SUCCESS(ZwWriteFile(h, NULL, NULL, NULL, &io, Text, n, &at, NULL))) saved = n;
    ZwClose(h);
    return TRUE;
}

static void Worker(PVOID)
{
    LARGE_INTEGER wait;
    LONG last = 0;

    for (ULONG second = 1;; second++) {
        wait.QuadPart = -10000000ll;
        BOOLEAN end = KeWaitForSingleObject(&Stop, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS;
        LONG n = Drawn;
        LONG64 first = First;
        if (Guarding && first && AhloWorks((unsigned)n, (AhloMicroseconds() - (ULONG64)first) / 1000)) {
            InterlockedExchange((volatile LONG *)&Guarding, 0);
            AhloLog("guard: THE PICTURE WORKS, count cleared (0x%08lx)", Write(L"Tries", 0));
        }
        if (n != last && (end || (second <= 60 && second % 10 == 0) || second % 60 == 0)) {
            AhloLog("drawn %ld, failed %ld, %lld KB, average %lld us, longest %lld us", n, Failed, TotalBytes / 1024, TotalTime / n, Longest);
            last = n;
        }
        if (end) AhloLog("driver ends");
        Save();
        if (end) break;
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NTSTATUS AhloInit(PUNICODE_STRING RegistryPath)
{
    OBJECT_ATTRIBUTES a;
    HANDLE h;

    KeInitializeSpinLock(&Lock);
    KeInitializeEvent(&Stop, NotificationEvent, FALSE);
    Key.Buffer = KeyPath;
    Key.MaximumLength = sizeof KeyPath;
    RtlCopyUnicodeString(&Key, RegistryPath);
    NTSTATUS s = RtlAppendUnicodeToString(&Key, L"\\Ahlo");
    if (!NT_SUCCESS(s)) return s;
    Boot = Read(L"Boots") + 1;
    Write(L"Boots", Boot);
    AhloLog("Ahlo 1 display driver " DISP_BUILD ", start %lu", Boot);
    InitializeObjectAttributes(&a, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    s = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, &a, NULL, NULL, Worker, NULL);
    if (!NT_SUCCESS(s)) return s;
    s = ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, NULL, KernelMode, &Thread, NULL);
    ZwClose(h);
    return s;
}

void AhloExit(void)
{
    if (!Thread) return;
    KeSetEvent(&Stop, 0, FALSE);
    KeWaitForSingleObject(Thread, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(Thread);
    Thread = NULL;
}
