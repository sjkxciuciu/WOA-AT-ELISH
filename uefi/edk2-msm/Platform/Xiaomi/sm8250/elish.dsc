[Defines]
  VENDOR_NAME                    = Xiaomi
  PLATFORM_NAME                  = elish
  PLATFORM_GUID                  = 28f1a3bf-193a-47e3-a7b9-5a435eaab2ee
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010019
  OUTPUT_DIRECTORY               = Build/$(PLATFORM_NAME)
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = Platform/Qualcomm/sm8250/sm8250.fdf
  DEVICE_DXE_FV_COMPONENTS       = Platform/Xiaomi/sm8250/elish.fdf.inc

!include Platform/Qualcomm/sm8250/sm8250.dsc

[BuildOptions.common]
  GCC:*_*_AARCH64_CC_FLAGS = -DENABLE_SIMPLE_INIT
!if $(ELISH_READONLY_DIAGNOSTICS) == TRUE
  GCC:*_*_AARCH64_CC_FLAGS = -DELISH_READONLY_DIAGNOSTICS
!endif
!if $(ELISH_USB_EXPLICIT_START_TEST) == TRUE
!if $(ELISH_READONLY_DIAGNOSTICS) != TRUE
!error Explicit USB start test requires diagnostics
!endif
!if $(ELISH_USB_NORMAL_BOOT_TEST) != TRUE
!error Explicit USB start test requires normal boot mode adapter
!endif
  GCC:*_*_AARCH64_CC_FLAGS = -DELISH_USB_EXPLICIT_START_TEST
!endif
!if $(ELISH_USBFN_ENUM_TEST) == TRUE
!if $(ELISH_USB_EXPLICIT_START_TEST) != TRUE
!error USB Function enumeration test requires explicit USB start test
!endif
  GCC:*_*_AARCH64_CC_FLAGS = -DELISH_USBFN_ENUM_TEST
!endif
!if $(ELISH_STANDARD_BDS_TEST) == TRUE
!if $(ELISH_USBFN_ENUM_TEST) != TRUE
!error Standard BDS test requires USB Function enumeration test
!endif
  GCC:*_*_AARCH64_CC_FLAGS = -DELISH_STANDARD_BDS_TEST
!endif

[PcdsFixedAtBuild.common]
  # Stock DT RAM banks extend from 0x80000000 through physical 0x280000000.
  # Override the sm8250 common span so PEI/MMU construction covers the whole
  # discontiguous 8 GiB address space rather than stopping near 0x1FCC00000.
  gArmTokenSpaceGuid.PcdSystemMemorySize|0x200000000

  gQcomTokenSpaceGuid.PcdMipiFrameBufferWidth|1600
  gQcomTokenSpaceGuid.PcdMipiFrameBufferHeight|2560

  # Simple Init
  gSimpleInitTokenSpaceGuid.PcdGuiDefaultDPI|320

  gRenegadePkgTokenSpaceGuid.PcdDeviceVendor|"Xiaomi"
  gRenegadePkgTokenSpaceGuid.PcdDeviceProduct|"Mi Pad 5 Pro"
  gRenegadePkgTokenSpaceGuid.PcdDeviceCodeName|"elish"

!if $(ELISH_USB_NORMAL_BOOT_TEST) == TRUE
!if $(ELISH_READONLY_DIAGNOSTICS) != TRUE
!error Normal boot mode adapter requires diagnostics
!endif
[Components.common]
  Platform/RenegadePkg/Drivers/ElishBootModeTest/ElishBootModeTest.inf
  Platform/RenegadePkg/Application/ElishPayloadTest/ElishPayloadTest.inf
  MdeModulePkg/Universal/Disk/RamDiskDxe/RamDiskDxe.inf
!endif
