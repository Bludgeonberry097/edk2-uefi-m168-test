/** @file
  SC9863A (SharkL3), DPU r2p0: переводим layer0, оставленный U-Boot'ом,
  на наш фреймбуфер в ARGB8888. Регистры из dpu_r2p0.c ядра m168.

  SPDX-License-Identifier: GPL-2.0-only
**/
#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>

extern EFI_GUID gSprdDisplayReadyProtocolGuid;

#define DPU_BASE     0x63000000UL
#define DPU_CTRL     (DPU_BASE + 0x004)
#define L(i, off)    (DPU_BASE + 0x030 + (i) * 0x30 + (off))
#define L_ADDR       0x00
#define L_CTRL       0x10
#define L_SIZE       0x14
#define L_PITCH      0x18
#define L_POS        0x1C
#define L_ALPHA      0x20
#define L_CROP       0x2C
// enable | layer alpha | format ARGB8888
#define LAYER_ARGB8888  0x35

EFI_STATUS
EFIAPI
SprdDisplayDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  UINT32      Fb     = FixedPcdGet32 (PcdMipiFrameBufferAddress);
  UINT32      Width  = FixedPcdGet32 (PcdMipiFrameBufferWidth);
  UINT32      Height = FixedPcdGet32 (PcdMipiFrameBufferHeight);
  EFI_HANDLE  Handle = NULL;
  UINTN       i;

  DEBUG ((DEBUG_WARN, "DPU: U-Boot layer0 addr=0x%08x ctrl=0x%08x pitch=%u\n",
          MmioRead32 (L (0, L_ADDR)), MmioRead32 (L (0, L_CTRL)),
          MmioRead32 (L (0, L_PITCH))));

  ZeroMem ((VOID *)(UINTN)Fb, (UINTN)Width * Height * 4);
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)Fb, (UINTN)Width * Height * 4);

  for (i = 1; i < 8; i++) {
    MmioWrite32 (L (i, L_CTRL), 0);
  }
  MmioWrite32 (L (0, L_ADDR), Fb);
  MmioWrite32 (L (0, L_SIZE), (Height << 16) | Width);
  MmioWrite32 (L (0, L_PITCH), Width);
  MmioWrite32 (L (0, L_POS), 0);
  MmioWrite32 (L (0, L_CROP), 0);
  MmioWrite32 (L (0, L_ALPHA), 0xFF);
  MmioWrite32 (L (0, L_CTRL), LAYER_ARGB8888);
  MmioOr32 (DPU_CTRL, BIT2);    // register update (video mode)
  gBS->Stall (50000);

  return gBS->InstallProtocolInterface (&Handle, &gSprdDisplayReadyProtocolGuid,
                                        EFI_NATIVE_INTERFACE, NULL);
}
