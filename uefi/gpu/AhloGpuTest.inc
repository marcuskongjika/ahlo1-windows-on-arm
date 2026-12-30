// SPDX-License-Identifier: MPL-2.0
// Wi-Fi, sound and GPU together, then the core of the Windows driver. Always restarts to Android
STATIC VOID
AhloAllTest (VOID)
{
  EFI_HANDLE *Handles = NULL;
  UINTN       Count;
  UINT32      Slave = 0;

  gST->ConOut->ClearScreen (gST->ConOut);
  Print (L"\n\n\n\nAHLO GPU TEST 2\n\nAbout 1 minute. Restarts to Android by itself.\n\n");
  gBS->SetWatchdogTimer (240, 0, 0, NULL);
  for (UINTN Pass = 0; Pass < 2; Pass++) {
    Count = 0;
    if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles))) {
      for (UINTN i = 0; i < Count; i++) {
        gBS->ConnectController (Handles[i], NULL, NULL, TRUE);
      }
      gBS->FreePool (Handles);
    }
  }
  if (!AhloForgetRecoveryNow ()) {
    Print (L"misc partition not found\n");
  }
  WtHandClear ();
  AhloSoundClear ();
  AhloGpuClear ();
  AhloWifiForWindows ();
  AhloSoundStart (AhloPartition (AHLO_BOOT_START, AHLO_BOOT_BLOCKS), AhloMemoryType);
  if (AhloGpuStart (AhloPartition (AHLO_BOOT_START, AHLO_BOOT_BLOCKS), AhloMemoryType)) {
    AhloGpuCheck ();
  }
  if (ipc_smp2p_get (&mWtIpc, "slave-kernel", &Slave) != 0) {
    Slave = 0xFFFF;
  }
  AhloGpuNote ("after the GPU test, Wi-Fi processor (6 = fine) and its page:", Slave, mWtHand[0] == HAND_MAGIC0);
  gBS->Stall (5000000);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
  CpuDeadLoop ();
}

