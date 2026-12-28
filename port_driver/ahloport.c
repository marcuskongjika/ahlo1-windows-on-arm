// SPDX-License-Identifier: MPL-2.0
// Ahlo 1 USB-C port driver for Windows on ARM.
// Turns the port's 5 V output off when the hub is unplugged, so a charger can be plugged in, and on again for a hub.
// Everything else about charging is left to the charging chip.
// It also reads the power and volume buttons and passes them on as a small keyboard.
#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>

NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject (HANDLE Handle, BOOLEAN Alertable, PLARGE_INTEGER Timeout);

#define FIRST_CHANNEL 338
#define PIN_VOLUME_UP 0x0F135000   // Pin 53: settings, then state. Only ever read

typedef struct {
  volatile UCHAR *Core;    // Bus map
  volatile UCHAR *Read;    // Read channels
  volatile UCHAR *Write;   // Write channels, from FIRST_CHANNEL on
  volatile UCHAR *Pin;     // Volume up
  ULONG           Keys;    // Read channel of the power button block, 0 = not found
  VHFHANDLE       Vhf;
  BOOLEAN         VhfOn;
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
AhloChannelRead (ULONG Channel, ULONG Register, UCHAR *Value)
{
  volatile UCHAR *Base = mAhlo->Read + 0x20 * Channel;

  WRITE_REGISTER_ULONG ((volatile ULONG *)Base, 0x08000000 | (Register << 4));
  if (!AhloWait (Base)) {
    return 0;
  }
  *Value = (UCHAR)READ_REGISTER_ULONG ((volatile ULONG *)(Base + 0x18));
  return 1;
}

static int
AhloBusRead (ULONG Block, ULONG Register, UCHAR *Value)
{
  return AhloChannelRead (AhloChannel (Block), Register, Value);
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
#include "keycore.h"

DRIVER_INITIALIZE                       DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD               AhloDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE         AhloPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE         AhloRelease;
EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT     AhloInit;
EVT_WDF_OBJECT_CONTEXT_CLEANUP          AhloCleanup;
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

static VOID
AhloSendKeys (AHLO *A, UCHAR *Report, int Send)
{
  HID_XFER_PACKET Packet;

  if ((Send & 1) != 0) {
    Packet.reportBuffer    = Report;
    Packet.reportBufferLen = KEY_REPORT;
    Packet.reportId        = Report[0];
    (VOID)VhfReadReportSubmit (A->Vhf, &Packet);
  }
  if ((Send & 2) != 0) {
    Packet.reportBuffer    = Report + KEY_REPORT;
    Packet.reportBufferLen = VOL_REPORT;
    Packet.reportId        = Report[KEY_REPORT];
    (VOID)VhfReadReportSubmit (A->Vhf, &Packet);
  }
}

static VOID
AhloButtons (AHLO *A, KEY_STATE *K)
{
  UCHAR Report[KEY_BOTH];
  UCHAR Status;
  UCHAR Now = 0;
  int   Send;

  if (!A->VhfOn) {
    return;
  }
  if (A->Keys != 0 && AhloChannelRead (A->Keys, 0x10, &Status)) {
    Now |= (Status & 0x80) ? KEY_POWER : 0;
    Now |= (Status & 0x40) ? KEY_DOWN : 0;
  }
  if (A->Pin != NULL && (READ_REGISTER_ULONG ((volatile ULONG *)(A->Pin + 4)) & 1) == 0) {
    Now |= KEY_UP;
  }
  Send = KeyStep (K, Now, Report);
  if (Send != 0) {
    AhloSendKeys (A, Report, Send);
    AhloSaveNumber (L"Presses", K->Presses);
    if (K->Down != 0) {
      AhloSaveNumber (L"LastButton", K->Down);
    }
  }
}

VOID
AhloThread (_In_ PVOID Context)
{
  AHLO     *A     = Context;
  PT_STATE  S     = { 0 };
  KEY_STATE K     = { 0 };
  ULONG     Last  = MAXULONG;
  ULONG     Later = 0;
  ULONGLONG Begin = KeQueryInterruptTime ();
  ULONGLONG Next  = Begin;

  while (!AhloSleep (20)) {
    ULONG Now;

    AhloButtons (A, &K);
    // The port itself is looked at every 100 ms
    if (KeQueryInterruptTime () < Next) {
      continue;
    }
    Next = KeQueryInterruptTime () + 1000000;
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
  if (K.Down != 0) {
    UCHAR Report[KEY_BOTH];

    KeyMakeReport (0, Report);
    AhloSendKeys (A, Report, 3);
  }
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
  if (A->Pin != NULL)   MmUnmapIoSpace ((PVOID)A->Pin, 0x1000);
  A->Core = A->Read = A->Write = A->Pin = NULL;
  return STATUS_SUCCESS;
}

// The buttons are an extra: when one is not where we expect it, it is left out and the port still works
static VOID
AhloFindButtons (AHLO *A)
{
  PHYSICAL_ADDRESS Address;
  ULONG            Settings = MAXULONG;

  // Power and volume down: slave 0, block 13
  A->Keys = 0;
  for (ULONG i = 1; i < 1024; i++) {
    if (((READ_REGISTER_ULONG ((volatile ULONG *)(A->Core + 0x2000 + 4 * i)) >> 8) & 0xFFF) == 0x013) {
      A->Keys = i;
      break;
    }
  }
  AhloSaveNumber (L"KeyChannel", A->Keys);

  // Volume up: has to be a plain input
  Address.QuadPart = PIN_VOLUME_UP;
  A->Pin           = MmMapIoSpaceEx (Address, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
  if (A->Pin != NULL) {
    Settings = READ_REGISTER_ULONG ((volatile ULONG *)A->Pin);
    if ((Settings & 0x23C) != 0) {
      MmUnmapIoSpace ((PVOID)A->Pin, 0x1000);
      A->Pin = NULL;
    }
  }
  AhloSaveNumber (L"KeyPin", Settings);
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
  if (Good != 6) {
    return STATUS_DEVICE_CONFIGURATION_ERROR;
  }
  AhloFindButtons (A);
  return STATUS_SUCCESS;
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
AhloInit (_In_ WDFDEVICE Device)
{
  AHLO *A = AhloGet (Device);

  if (A->Vhf != NULL) {
    NTSTATUS Status = VhfStart (A->Vhf);

    AhloSaveNumber (L"VhfStart", (ULONG)Status);
    A->VhfOn = NT_SUCCESS (Status);
  }
  return AhloStart (Device);
}

VOID
AhloCleanup (_In_ WDFOBJECT Object)
{
  AHLO *A = AhloGet (Object);

  AhloHalt (A);
  A->VhfOn = FALSE;
  if (A->Vhf != NULL) {
    VhfDelete (A->Vhf, TRUE);
    A->Vhf = NULL;
  }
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
  VHF_CONFIG                   Config;
  WDFDEVICE                    Device;
  WDFKEY                       Key;
  AHLO                        *A;
  NTSTATUS                     Status;
  DECLARE_CONST_UNICODE_STRING (RunName, L"Run");

  UNREFERENCED_PARAMETER (Driver);
  WDF_PNPPOWER_EVENT_CALLBACKS_INIT (&Pnp);
  Pnp.EvtDevicePrepareHardware      = AhloPrepare;
  Pnp.EvtDeviceReleaseHardware      = AhloRelease;
  Pnp.EvtDeviceSelfManagedIoInit    = AhloInit;
  Pnp.EvtDeviceSelfManagedIoSuspend = AhloSuspend;
  Pnp.EvtDeviceSelfManagedIoRestart = AhloStart;
  WdfDeviceInitSetPnpPowerEventCallbacks (DeviceInit, &Pnp);

  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE (&Attributes, AHLO);
  Attributes.ExecutionLevel     = WdfExecutionLevelPassive;
  Attributes.EvtCleanupCallback = AhloCleanup;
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

  VHF_CONFIG_INIT (&Config, WdfDeviceWdmGetDeviceObject (Device), sizeof (KeyDescriptor), (PUCHAR)KeyDescriptor);
  Config.VendorID      = 0x2808;
  Config.ProductID     = 0x0002;
  Config.VersionNumber = 1;
  Status = VhfCreate (&Config, &A->Vhf);
  AhloSaveNumber (L"VhfCreate", (ULONG)Status);
  if (!NT_SUCCESS (Status)) {
    A->Vhf = NULL;
  }
  return STATUS_SUCCESS;
}

NTSTATUS
DriverEntry (_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
  WDF_DRIVER_CONFIG Config;

  WDF_DRIVER_CONFIG_INIT (&Config, AhloDeviceAdd);
  return WdfDriverCreate (DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &Config, WDF_NO_HANDLE);
}
