// SPDX-License-Identifier: MPL-2.0
// Ahlo 1 USB-C port driver for Windows on ARM.
// Turns the port's 5 V output off when the hub is unplugged, so a charger can be plugged in, and on again for a hub.
// Everything else about charging is left to the charging chip.
#include <ntddk.h>
#include <wdf.h>

NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject (HANDLE Handle, BOOLEAN Alertable, PLARGE_INTEGER Timeout);

#define FIRST_CHANNEL 338

typedef struct {
  volatile UCHAR *Core;    // Bus map
  volatile UCHAR *Read;    // Read channels
  volatile UCHAR *Write;   // Write channels, from FIRST_CHANNEL on
  KEVENT          Stop;
  PKTHREAD        Thread;
  ULONG           Run;
  ULONG           Events;
} AHLO;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME (AHLO, AhloGet)

static AHLO *mAhlo;

// Our channels of PMI632 blocks 10-13, 15 and 16. Checked against the bus map before use
static ULONG
AhloChannel (ULONG Block)
{
  switch (Block) {
    case 0x10: return 337;
    case 0x11: return 338;
    case 0x12: return 339;
    case 0x13: return 340;
    case 0x15: return 341;
    case 0x16: return 342;
    default:   return 0;
  }
}

static BOOLEAN
AhloWait (volatile UCHAR *Base)
{
  for (ULONG i = 0; i < 100; i++) {
    ULONG Status = READ_REGISTER_ULONG ((volatile ULONG *)(Base + 8));

    if ((Status & 1) != 0) {
      return (Status & 0xE) == 0;
    }
    KeStallExecutionProcessor (10);
  }
  return FALSE;
}

static int
AhloBusRead (ULONG Block, ULONG Register, UCHAR *Value)
{
  volatile UCHAR *Base = mAhlo->Read + 0x20 * AhloChannel (Block);

  WRITE_REGISTER_ULONG ((volatile ULONG *)Base, 0x08000000 | (Register << 4));
  if (!AhloWait (Base)) {
    return 0;
  }
  *Value = (UCHAR)READ_REGISTER_ULONG ((volatile ULONG *)(Base + 0x18));
  return 1;
}

// The only thing this driver ever writes on the bus: register 1140, the 5 V output
static int
AhloSetOutput (UCHAR On)
{
  volatile UCHAR *Base = mAhlo->Write + 0x1000 * (AhloChannel (0x11) - FIRST_CHANNEL);

  WRITE_REGISTER_ULONG ((volatile ULONG *)(Base + 0x10), On);
  WRITE_REGISTER_ULONG ((volatile ULONG *)Base, 0x40 << 4);
  return AhloWait (Base);
}

#define PT_RD(Block, Register, Value)  AhloBusRead ((Block), (Register), (Value))
#define PT_WR(Value)                   AhloSetOutput (Value)
#include "portcore.h"

DRIVER_INITIALIZE                       DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD               AhloDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE         AhloPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE         AhloRelease;
EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT     AhloStart;
EVT_WDF_DEVICE_SELF_MANAGED_IO_SUSPEND  AhloSuspend;
EVT_WDF_DEVICE_SELF_MANAGED_IO_RESTART  AhloStart;
KSTART_ROUTINE                          AhloThread;

static BOOLEAN
AhloSleep (ULONG Ms)
{
  LARGE_INTEGER Time;

  Time.QuadPart = -10000LL * Ms;
  return KeWaitForSingleObject (&mAhlo->Stop, Executive, KernelMode, FALSE, &Time) == STATUS_SUCCESS;
}

static VOID
AhloSave (PCWSTR Name, const VOID *Data, ULONG Length, ULONG Type)
{
  WDFKEY         Key;
  UNICODE_STRING Text;

  RtlInitUnicodeString (&Text, Name);
  if (NT_SUCCESS (WdfDriverOpenParametersRegistryKey (WdfGetDriver (), KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &Key))) {
    (VOID)WdfRegistryAssignValue (Key, &Text, Type, Length, (PVOID)Data);
    WdfRegistryClose (Key);
  }
}

static VOID
AhloSaveNumber (PCWSTR Name, ULONG Value)
{
  AhloSave (Name, &Value, sizeof (Value), REG_DWORD);
}

// One line per change, kept for the last 10 starts: seconds since the driver started (2 bytes), then registers
// 150B 1140 1310 1006 1007 110B 1107 1307 1308 1370 1340 1042 1506 1508 1509
static VOID
AhloEvent (AHLO *A, const PT_STATE *S, ULONG Seconds)
{
  static const USHORT More[] = { 0x1006, 0x1007, 0x110B, 0x1107, 0x1307, 0x1308, 0x1370, 0x1340, 0x1042, 0x1506, 0x1508, 0x1509 };
  WCHAR Name[] = L"R0E00";
  UCHAR Data[5 + ARRAYSIZE (More)];

  if (A->Events >= 60) {
    return;
  }
  Name[1] = (WCHAR)(L'0' + A->Run % 10);
  Name[3] = (WCHAR)(L'0' + A->Events / 10);
  Name[4] = (WCHAR)(L'0' + A->Events % 10);
  A->Events++;
  Data[0] = (UCHAR)(Seconds >> 8);
  Data[1] = (UCHAR)Seconds;
  Data[2] = S->Port;
  Data[3] = S->Out;
  Data[4] = S->In;
  for (ULONG i = 0; i < ARRAYSIZE (More); i++) {
    Data[5 + i] = 0xEE;
    AhloBusRead (More[i] >> 8, More[i] & 0xFF, &Data[5 + i]);
  }
  AhloSave (Name, Data, sizeof (Data), REG_BINARY);
}

VOID
AhloThread (_In_ PVOID Context)
{
  AHLO     *A     = Context;
  PT_STATE  S     = { 0 };
  ULONG     Last  = MAXULONG;
  ULONG     Later = 0;
  ULONGLONG Begin = KeQueryInterruptTime ();

  while (!AhloSleep (100)) {
    ULONG Now;

    PtStep (&S);
    // Bit 0 and 7 of 150B, the 5 V switch, outside power, and our counters
    Now = (S.Port & 0x81) | ((S.Out & 1) << 1) | ((S.In & PT_OUTSIDE) << 1) | (S.Offs << 8) | (S.Ons << 16) | ((S.Failed & 0xFF) << 24);
    if (Now != Last) {
      Last  = Now;
      Later = 50;
    } else if (Later == 0 || --Later != 0) {
      continue;
    }
    // On every change, and once more 5 seconds later when things have settled
    AhloEvent (A, &S, (ULONG)((KeQueryInterruptTime () - Begin) / 10000000));
    AhloSaveNumber (L"Offs", S.Offs);
    AhloSaveNumber (L"Ons", S.Ons);
    AhloSaveNumber (L"Failed", S.Failed);
    AhloSaveNumber (L"Errors", S.Errors);
  }
  AhloSaveNumber (L"Errors", S.Errors);
  PsTerminateSystemThread (STATUS_SUCCESS);
}

static VOID
AhloHalt (AHLO *A)
{
  if (A->Thread != NULL) {
    KeSetEvent (&A->Stop, IO_NO_INCREMENT, FALSE);
    KeWaitForSingleObject (A->Thread, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject (A->Thread);
    A->Thread = NULL;
  }
}

NTSTATUS
AhloRelease (_In_ WDFDEVICE Device, _In_ WDFCMRESLIST Translated)
{
  AHLO *A = AhloGet (Device);

  UNREFERENCED_PARAMETER (Translated);
  AhloHalt (A);
  if (A->Core != NULL)  MmUnmapIoSpace ((PVOID)A->Core, 0x3000);
  if (A->Read != NULL)  MmUnmapIoSpace ((PVOID)A->Read, 0x8000);
  if (A->Write != NULL) MmUnmapIoSpace ((PVOID)A->Write, 0x4000);
  A->Core = A->Read = A->Write = NULL;
  return STATUS_SUCCESS;
}

NTSTATUS
AhloPrepare (_In_ WDFDEVICE Device, _In_ WDFCMRESLIST Raw, _In_ WDFCMRESLIST Translated)
{
  AHLO *A = AhloGet (Device);
  ULONG Good = 0;

  UNREFERENCED_PARAMETER (Raw);
  for (ULONG i = 0; i < WdfCmResourceListGetCount (Translated); i++) {
    PCM_PARTIAL_RESOURCE_DESCRIPTOR D = WdfCmResourceListGetDescriptor (Translated, i);
    PVOID                           Map;

    if (D->Type != CmResourceTypeMemory) {
      continue;
    }
    Map = MmMapIoSpaceEx (D->u.Memory.Start, D->u.Memory.Length, PAGE_READWRITE | PAGE_NOCACHE);
    if (D->u.Memory.Start.QuadPart == 0x0C400000 && D->u.Memory.Length == 0x3000) {
      A->Core = Map;
    } else if (D->u.Memory.Start.QuadPart == 0x0C440000 && D->u.Memory.Length == 0x8000) {
      A->Read = Map;
    } else if (D->u.Memory.Start.QuadPart == 0x0C652000 && D->u.Memory.Length == 0x4000) {
      A->Write = Map;
    } else if (Map != NULL) {
      MmUnmapIoSpace (Map, D->u.Memory.Length);
    }
  }
  if (A->Core == NULL || A->Read == NULL || A->Write == NULL) {
    return STATUS_DEVICE_CONFIGURATION_ERROR;
  }

  // Every channel we use must really belong to slave 2 and the block we think it does
  if ((READ_REGISTER_ULONG ((volatile ULONG *)A->Core) >> 28) == 7) {
    static const UCHAR Blocks[] = { 0x10, 0x11, 0x12, 0x13, 0x15, 0x16 };

    for (ULONG i = 0; i < ARRAYSIZE (Blocks); i++) {
      ULONG Entry = READ_REGISTER_ULONG ((volatile ULONG *)(A->Core + 0x2000 + 4 * AhloChannel (Blocks[i])));

      Good += ((Entry >> 8) & 0xFFF) == (0x200u | Blocks[i]);
    }
  }
  AhloSaveNumber (L"Channels", Good);
  return Good == 6 ? STATUS_SUCCESS : STATUS_DEVICE_CONFIGURATION_ERROR;
}

NTSTATUS
AhloStart (_In_ WDFDEVICE Device)
{
  AHLO             *A = AhloGet (Device);
  OBJECT_ATTRIBUTES Attributes;
  HANDLE            Handle;
  NTSTATUS          Status;

  KeClearEvent (&A->Stop);
  InitializeObjectAttributes (&Attributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
  Status = PsCreateSystemThread (&Handle, THREAD_ALL_ACCESS, &Attributes, NULL, NULL, AhloThread, A);
  if (NT_SUCCESS (Status)) {
    Status = ObReferenceObjectByHandle (Handle, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&A->Thread, NULL);
    if (!NT_SUCCESS (Status)) {
      A->Thread = NULL;
      KeSetEvent (&A->Stop, IO_NO_INCREMENT, FALSE);
      ZwWaitForSingleObject (Handle, FALSE, NULL);
    }
    ZwClose (Handle);
  }
  return Status;
}

NTSTATUS
AhloSuspend (_In_ WDFDEVICE Device)
{
  AhloHalt (AhloGet (Device));
  return STATUS_SUCCESS;
}

NTSTATUS
AhloDeviceAdd (_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
  WDF_PNPPOWER_EVENT_CALLBACKS Pnp;
  WDF_OBJECT_ATTRIBUTES        Attributes;
  WDFDEVICE                    Device;
  WDFKEY                       Key;
  AHLO                        *A;
  NTSTATUS                     Status;
  DECLARE_CONST_UNICODE_STRING (RunName, L"Run");

  UNREFERENCED_PARAMETER (Driver);
  WDF_PNPPOWER_EVENT_CALLBACKS_INIT (&Pnp);
  Pnp.EvtDevicePrepareHardware      = AhloPrepare;
  Pnp.EvtDeviceReleaseHardware      = AhloRelease;
  Pnp.EvtDeviceSelfManagedIoInit    = AhloStart;
  Pnp.EvtDeviceSelfManagedIoSuspend = AhloSuspend;
  Pnp.EvtDeviceSelfManagedIoRestart = AhloStart;
  WdfDeviceInitSetPnpPowerEventCallbacks (DeviceInit, &Pnp);

  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE (&Attributes, AHLO);
  Attributes.ExecutionLevel = WdfExecutionLevelPassive;
  Status = WdfDeviceCreate (&DeviceInit, &Attributes, &Device);
  if (!NT_SUCCESS (Status)) {
    return Status;
  }
  A     = AhloGet (Device);
  mAhlo = A;
  KeInitializeEvent (&A->Stop, NotificationEvent, FALSE);
  if (NT_SUCCESS (WdfDriverOpenParametersRegistryKey (WdfGetDriver (), KEY_QUERY_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &Key))) {
    (VOID)WdfRegistryQueryULong (Key, &RunName, &A->Run);
    WdfRegistryClose (Key);
  }
  A->Run++;
  AhloSaveNumber (L"Run", A->Run);
  return STATUS_SUCCESS;
}

NTSTATUS
DriverEntry (_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
  WDF_DRIVER_CONFIG Config;

  WDF_DRIVER_CONFIG_INIT (&Config, AhloDeviceAdd);
  return WdfDriverCreate (DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &Config, WDF_NO_HANDLE);
}
