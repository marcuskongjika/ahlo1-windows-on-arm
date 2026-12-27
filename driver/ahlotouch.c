// SPDX-License-Identifier: MPL-2.0
// Ahlo 1 touchscreen driver for Windows on ARM.
// Mode 1: a pretend finger draws three squares, to test Windows' side. Mode 2: the real touch chip.
#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>

#define PIN_BYTES 0xE000

// Declared in ntifs.h, which cannot be mixed with ntddk.h
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject (HANDLE Handle, BOOLEAN Alertable, PLARGE_INTEGER Timeout);

typedef struct {
  WDFDEVICE     Device;
  VHFHANDLE     Vhf;
  volatile UCHAR *Pins;
  KEVENT        Stop;
  PKTHREAD      Thread;
  ULONG         Mode;
} AHLO;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME (AHLO, AhloGet)

// One device only, and the chip code has no room for a context in its macros
static AHLO *mAhlo;

static BOOLEAN
AhloSleep (ULONG Ms)
{
  LARGE_INTEGER Time;

  Time.QuadPart = -10000LL * Ms;
  return KeWaitForSingleObject (&mAhlo->Stop, Executive, KernelMode, FALSE, &Time) == STATUS_SUCCESS;
}

#define TP_RD(Pin, Off)     READ_REGISTER_ULONG ((volatile ULONG *)(mAhlo->Pins + (Pin) * 0x1000 + (Off)))
#define TP_WR(Pin, Off, V)  WRITE_REGISTER_ULONG ((volatile ULONG *)(mAhlo->Pins + (Pin) * 0x1000 + (Off)), (V))
#define TP_STALL(Us)        KeStallExecutionProcessor (Us)
#define TP_SLEEP(Ms)        AhloSleep (Ms)
#include "tpcore.h"

#define STATIC static
#define CONST  const
#define UINT8  unsigned char
#include "AhloTouchFw.h"

DRIVER_INITIALIZE                       DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD               AhloDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE         AhloPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE         AhloRelease;
EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT     AhloStart;
EVT_WDF_DEVICE_SELF_MANAGED_IO_SUSPEND  AhloSuspend;
EVT_WDF_DEVICE_SELF_MANAGED_IO_RESTART  AhloRestart;
EVT_WDF_OBJECT_CONTEXT_CLEANUP          AhloCleanup;
EVT_VHF_ASYNC_OPERATION                 AhloGetFeature;
KSTART_ROUTINE                          AhloThread;

static VOID
AhloSave (PCWSTR Name, ULONG Value)
{
  WDFKEY         Key;
  UNICODE_STRING Text;

  RtlInitUnicodeString (&Text, Name);
  if (NT_SUCCESS (WdfDriverOpenParametersRegistryKey (WdfGetDriver (), KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &Key))) {
    (VOID)WdfRegistryAssignULong (Key, &Text, Value);
    WdfRegistryClose (Key);
  }
}

static VOID
AhloSaveStatus (const TP_STATUS *S)
{
  AhloSave (L"Stage", S->Stage);
  AhloSave (L"BootId", S->BootId);
  AhloSave (L"Sum1", S->Sum1);
  AhloSave (L"Sum2", S->Sum2);
  AhloSave (L"Start", S->Start);
  AhloSave (L"Reads", S->Reads);
  AhloSave (L"Bad", S->Bad);
  AhloSave (L"Points", S->Points);
  AhloSave (L"Reports", S->Reports);
  AhloSave (L"Restarts", S->Restarts);
  AhloSave (L"Idle", S->Idle);
  AhloSave (L"Lost", S->Lost);
  AhloSave (L"Other", S->Other);
}

// Tells Windows where the fingers are, if anything is down or was just lifted
static VOID
AhloSend (AHLO *A, const TP_CONTACT *Now, TP_CONTACT *Before, TP_STATUS *S)
{
  UCHAR           Report[TP_HID_LENGTH];
  HID_XFER_PACKET Packet;

  if (TpMakeReport (Now, Before, (USHORT)(KeQueryInterruptTime () / 1000), Report)) {
    Packet.reportBuffer    = Report;
    Packet.reportBufferLen = sizeof (Report);
    Packet.reportId        = TP_HID_INPUT;
    if (NT_SUCCESS (VhfReadReportSubmit (A->Vhf, &Packet))) {
      S->Reports++;
    }
  }
}

static VOID
AhloFakeFinger (AHLO *A, TP_STATUS *S)
{
  static const SHORT Way[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
  TP_CONTACT Now[TP_FINGERS]    = { 0 };
  TP_CONTACT Before[TP_FINGERS] = { 0 };

  // Time to open Paint
  if (AhloSleep (15000)) {
    return;
  }
  for (ULONG Lap = 0; Lap < 3; Lap++) {
    BOOLEAN Stop = FALSE;

    Now[0].Tip = 1;
    Now[0].X   = 300;
    Now[0].Y   = 1000;
    AhloSend (A, Now, Before, S);
    for (ULONG Side = 0; Side < 4 && !Stop; Side++) {
      for (ULONG Step = 0; Step < 40 && !Stop; Step++) {
        Now[0].X = (USHORT)(Now[0].X + Way[Side][0] * 12);
        Now[0].Y = (USHORT)(Now[0].Y + Way[Side][1] * 12);
        AhloSend (A, Now, Before, S);
        Stop = AhloSleep (16);
      }
    }
    Now[0].Tip = 0;
    AhloSend (A, Now, Before, S);
    if (Stop || AhloSleep (1500)) {
      return;
    }
  }
}

// Starts the chip, and keeps trying with longer and longer breaks. FALSE = the driver has to stop.
static BOOLEAN
AhloBringUp (TP_STATUS *S)
{
  ULONG Wait = 500;

  S->Misses = 0;
  while (!TpBringUp (mTpFw, S)) {
    AhloSaveStatus (S);
    if (AhloSleep (Wait)) {
      return FALSE;
    }
    Wait = min (Wait * 2, 30000);
  }
  AhloSaveStatus (S);
  return TRUE;
}

static VOID
AhloRealTouch (AHLO *A, TP_STATUS *S)
{
  TP_CONTACT Now[TP_FINGERS]    = { 0 };
  TP_CONTACT Before[TP_FINGERS] = { 0 };
  ULONG      Saved[5];
  ULONG      Told = 0;
  ULONGLONG  Next = 0;

  if (!TpPinsOn ((unsigned int *)Saved)) {
    return;
  }
  if (AhloBringUp (S)) {
    while (!AhloSleep (8)) {
      int Result = TpStep (Now, S);

      if (Result == 1) {
        AhloSend (A, Now, Before, S);
      } else if (Result == -1) {
        // Lift all fingers and start the chip again
        RtlZeroMemory (Now, sizeof (Now));
        AhloSend (A, Now, Before, S);
        S->Restarts++;
        if (AhloSleep (500) || !AhloBringUp (S)) {
          break;
        }
      }
      if (S->Points != Told && KeQueryInterruptTime () > Next) {
        Told = S->Points;
        Next = KeQueryInterruptTime () + 10 * 10000000ULL;
        AhloSaveStatus (S);
      }
    }
    RtlZeroMemory (Now, sizeof (Now));
    AhloSend (A, Now, Before, S);
  }
  TpPinsOff ((unsigned int *)Saved);
}

VOID
AhloThread (_In_ PVOID Context)
{
  AHLO     *A = Context;
  TP_STATUS S = { 0 };

  AhloSaveStatus (&S);
  if (A->Mode == 1) {
    AhloFakeFinger (A, &S);
  } else {
    AhloRealTouch (A, &S);
  }
  AhloSaveStatus (&S);
  PsTerminateSystemThread (STATUS_SUCCESS);
}

static NTSTATUS
AhloRun (AHLO *A)
{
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
AhloPrepare (_In_ WDFDEVICE Device, _In_ WDFCMRESLIST Raw, _In_ WDFCMRESLIST Translated)
{
  AHLO *A = AhloGet (Device);

  UNREFERENCED_PARAMETER (Raw);
  for (ULONG i = 0; i < WdfCmResourceListGetCount (Translated); i++) {
    PCM_PARTIAL_RESOURCE_DESCRIPTOR D = WdfCmResourceListGetDescriptor (Translated, i);

    if (D->Type == CmResourceTypeMemory && D->u.Memory.Length >= PIN_BYTES && A->Pins == NULL) {
      A->Pins = MmMapIoSpaceEx (D->u.Memory.Start, PIN_BYTES, PAGE_READWRITE | PAGE_NOCACHE);
    }
  }
  return A->Pins != NULL ? STATUS_SUCCESS : STATUS_DEVICE_CONFIGURATION_ERROR;
}

NTSTATUS
AhloRelease (_In_ WDFDEVICE Device, _In_ WDFCMRESLIST Translated)
{
  AHLO *A = AhloGet (Device);

  UNREFERENCED_PARAMETER (Translated);
  AhloHalt (A);
  if (A->Pins != NULL) {
    MmUnmapIoSpace ((PVOID)A->Pins, PIN_BYTES);
    A->Pins = NULL;
  }
  return STATUS_SUCCESS;
}

NTSTATUS
AhloStart (_In_ WDFDEVICE Device)
{
  AHLO    *A = AhloGet (Device);
  NTSTATUS Status;

  Status = VhfStart (A->Vhf);
  AhloSave (L"VhfStart", (ULONG)Status);
  return NT_SUCCESS (Status) ? AhloRun (A) : Status;
}

NTSTATUS
AhloSuspend (_In_ WDFDEVICE Device)
{
  AhloHalt (AhloGet (Device));
  return STATUS_SUCCESS;
}

NTSTATUS
AhloRestart (_In_ WDFDEVICE Device)
{
  return AhloRun (AhloGet (Device));
}

VOID
AhloCleanup (_In_ WDFOBJECT Object)
{
  AHLO *A = AhloGet (Object);

  AhloHalt (A);
  if (A->Vhf != NULL) {
    VhfDelete (A->Vhf, TRUE);
    A->Vhf = NULL;
  }
}

// Windows asks how many fingers are possible
VOID
AhloGetFeature (_In_ PVOID Context, _In_ VHFOPERATIONHANDLE Operation, _In_opt_ PVOID OperationContext, _In_ PHID_XFER_PACKET Packet)
{
  NTSTATUS Status = STATUS_INVALID_PARAMETER;

  UNREFERENCED_PARAMETER (Context);
  UNREFERENCED_PARAMETER (OperationContext);
  if (Packet->reportId == TP_HID_MAX && Packet->reportBufferLen >= 2) {
    Packet->reportBuffer[0] = TP_HID_MAX;
    Packet->reportBuffer[1] = TP_FINGERS;
    Packet->reportBufferLen = 2;
    Status                  = STATUS_SUCCESS;
  }
  (VOID)VhfAsyncOperationComplete (Operation, Status);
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
  DECLARE_CONST_UNICODE_STRING (ModeName, L"Mode");

  UNREFERENCED_PARAMETER (Driver);
  WDF_PNPPOWER_EVENT_CALLBACKS_INIT (&Pnp);
  Pnp.EvtDevicePrepareHardware       = AhloPrepare;
  Pnp.EvtDeviceReleaseHardware       = AhloRelease;
  Pnp.EvtDeviceSelfManagedIoInit     = AhloStart;
  Pnp.EvtDeviceSelfManagedIoSuspend  = AhloSuspend;
  Pnp.EvtDeviceSelfManagedIoRestart  = AhloRestart;
  WdfDeviceInitSetPnpPowerEventCallbacks (DeviceInit, &Pnp);

  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE (&Attributes, AHLO);
  Attributes.EvtCleanupCallback = AhloCleanup;
  Attributes.ExecutionLevel     = WdfExecutionLevelPassive;
  Status = WdfDeviceCreate (&DeviceInit, &Attributes, &Device);
  if (!NT_SUCCESS (Status)) {
    return Status;
  }
  A         = AhloGet (Device);
  A->Device = Device;
  A->Mode   = 2;
  mAhlo     = A;
  KeInitializeEvent (&A->Stop, NotificationEvent, FALSE);

  if (NT_SUCCESS (WdfDriverOpenParametersRegistryKey (WdfGetDriver (), KEY_QUERY_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &Key))) {
    (VOID)WdfRegistryQueryULong (Key, &ModeName, &A->Mode);
    WdfRegistryClose (Key);
  }

  VHF_CONFIG_INIT (&Config, WdfDeviceWdmGetDeviceObject (Device), sizeof (TpHidDescriptor), TpHidDescriptor);
  Config.VhfClientContext               = A;
  Config.VendorID                       = 0x2808;
  Config.ProductID                      = 0x8725;
  Config.VersionNumber                  = 1;
  Config.EvtVhfAsyncOperationGetFeature = AhloGetFeature;
  Status = VhfCreate (&Config, &A->Vhf);
  AhloSave (L"VhfCreate", (ULONG)Status);
  if (!NT_SUCCESS (Status)) {
    A->Vhf = NULL;
  }
  return Status;
}

NTSTATUS
DriverEntry (_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
  WDF_DRIVER_CONFIG Config;

  WDF_DRIVER_CONFIG_INIT (&Config, AhloDeviceAdd);
  return WdfDriverCreate (DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &Config, WDF_NO_HANDLE);
}
