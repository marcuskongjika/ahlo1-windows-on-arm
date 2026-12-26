APRIORI DXE {
  INF MdeModulePkg/Core/Dxe/DxeMain.inf
  INF MdeModulePkg/Universal/PCD/Dxe/Pcd.inf
  INF QcomPkg/Drivers/IortDtDxe/IortDtDxe.inf

  INF Binaries/cav/QcomPkg/Drivers/EnvDxe/EnvDxe.inf

  INF MdeModulePkg/Universal/ReportStatusCodeRouter/RuntimeDxe/ReportStatusCodeRouterRuntimeDxe.inf
  INF MdeModulePkg/Universal/StatusCodeHandler/RuntimeDxe/StatusCodeHandlerRuntimeDxe.inf
  INF MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf
  INF ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  INF ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf
  INF EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf
  INF ArmPkg/Drivers/TimerDxe/TimerDxe.inf

  INF Binaries/cav/QcomPkg/Drivers/SmemDxe/SmemDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/DALSYSDxe/DALSYSDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/HWIODxe/HWIODxe.inf
  INF Binaries/cav/QcomPkg/Drivers/ChipInfoDxe/ChipInfoDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/PlatformInfoDxe/PlatformInfoDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/HALIOMMUDxe/HALIOMMUDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/ULogDxe/ULogDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/IPCCDxe/IPCCDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/GLinkDxe/GLinkDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/CmdDbDxe/CmdDbDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/PwrUtilsDxe/PwrUtilsDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/NpaDxe/NpaDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/RpmhDxe/RpmhDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/VcsDxe/VcsDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/ClockDxe/ClockDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/ICBDxe/ICBDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/ShmBridgeDxe/ShmBridgeDxeLA.inf
  INF Binaries/cav/QcomPkg/Drivers/TzDxe/ScmDxeLA.inf
  INF Binaries/cav/QcomPkg/Drivers/TLMMDxe/TLMMDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/I2CDxe/I2CDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/SPMIDxe/SPMIDxe.inf

  INF MdeModulePkg/Universal/ResetSystemRuntimeDxe/ResetSystemRuntimeDxe.inf

  INF Binaries/cav/QcomPkg/Drivers/PmicDxe/PmicDxeLa.inf

  INF MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf
  INF MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf
  INF MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf

  INF Binaries/cav/QcomPkg/Drivers/SdccDxe/SdccDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/UFSDxe/UFSDxe.inf

  INF FatPkg/EnhancedFatDxe/Fat.inf

  INF Binaries/cav/QcomPkg/Drivers/TzDxe/TzDxeLA.inf

  INF MdeModulePkg/Universal/Variable/RuntimeDxe/VariableRuntimeDxe.inf

  INF Binaries/cav/QcomPkg/Drivers/DDRInfoDxe/DDRInfoDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/FeatureEnablerDxe/FeatureEnablerDxe.inf

!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1
  INF Binaries/cav/QcomPkg/Drivers/DisplayDxe/DisplayDxe.inf
!else
  INF SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf
!endif

  INF Binaries/cav/QcomPkg/Drivers/PILProxyDxe/PILProxyDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/PILDxe/PILDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/SPSSDxe/SPSSDxe.inf

  INF MdeModulePkg/Universal/WatchdogTimerDxe/WatchdogTimer.inf
  INF MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf
  INF EmbeddedPkg/EmbeddedMonotonicCounter/EmbeddedMonotonicCounter.inf
  INF EmbeddedPkg/RealTimeClockRuntimeDxe/RealTimeClockRuntimeDxe.inf
  INF MdeModulePkg/Universal/PrintDxe/PrintDxe.inf
  INF MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf
  INF MdeModulePkg/Universal/CapsuleRuntimeDxe/CapsuleRuntimeDxe.inf
  INF MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf
  INF MdeModulePkg/Universal/BdsDxe/BdsDxe.inf

  INF Binaries/cav/QcomPkg/Drivers/SPIDxe/SPIDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/PmicGlinkDxe/PmicGlinkDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/UsbPwrCtrlDxe/UsbPwrCtrlDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/QcomChargerDxe/QcomChargerDxeLA.inf
  INF Binaries/cav/QcomPkg/Drivers/ChargerExDxe/ChargerExDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/UsbfnDwc3Dxe/UsbfnDwc3Dxe.inf
  INF Binaries/cav/QcomPkg/Drivers/XhciPciEmulationDxe/XhciPciEmulationDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/XhciDxe/XhciDxe.inf

  INF MdeModulePkg/Bus/Usb/UsbBusDxe/UsbBusDxe.inf
  INF MdeModulePkg/Bus/Usb/UsbKbDxe/UsbKbDxe.inf
  INF MdeModulePkg/Bus/Usb/UsbMassStorageDxe/UsbMassStorageDxe.inf

  INF Binaries/cav/QcomPkg/Drivers/UsbMsdDxe/UsbMsdDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/UsbDeviceDxe/UsbDeviceDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/UsbConfigDxe/UsbConfigDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/UsbInitDxe/UsbInitDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/ButtonsDxe/ButtonsDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/TsensDxe/TsensDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/GpiDxe/GpiDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/UCDxe/UCDxe.inf
  INF Binaries/cav/QcomPkg/Drivers/RNGDxe/RngDxe.inf

  INF EmbeddedPkg/SimpleTextInOutSerial/SimpleTextInOutSerial.inf
  INF MdeModulePkg/Universal/Console/ConPlatformDxe/ConPlatformDxe.inf
  INF MdeModulePkg/Universal/Console/ConSplitterDxe/ConSplitterDxe.inf
  INF MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf
}
