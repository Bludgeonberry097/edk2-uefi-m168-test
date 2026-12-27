[Defines]
  VENDOR_NAME                    = Samsung
  PLATFORM_NAME                  = m168
  PLATFORM_GUID                  = 6c1e9b52-3f0a-4d8b-9a57-a03c0de0168a
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010019
  OUTPUT_DIRECTORY               = Build/$(PLATFORM_NAME)
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = Platform/Spreadtrum/sc9863a/sc9863a.fdf
  DEVICE_DXE_FV_COMPONENTS       = Platform/Samsung/sc9863a/m168/m168.fdf.inc

!include Platform/Spreadtrum/sc9863a/sc9863a.dsc

[BuildOptions.common]
  GCC:*_*_AARCH64_CC_FLAGS = -DENABLE_SIMPLE_INIT -DLOW_RAM

[PcdsFixedAtBuild.common]
  gSprdTokenSpaceGuid.PcdMipiFrameBufferWidth|720
  gSprdTokenSpaceGuid.PcdMipiFrameBufferHeight|1600

  gRenegadePkgTokenSpaceGuid.PcdDeviceVendor|"Samsung"
  gRenegadePkgTokenSpaceGuid.PcdDeviceProduct|"Galaxy A03 Core"
  gRenegadePkgTokenSpaceGuid.PcdDeviceCodeName|"m168"

  gSprdTokenSpaceGuid.PcdMipiDisplayInitialized|TRUE
