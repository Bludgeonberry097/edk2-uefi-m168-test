/** @file
  Грузит Android boot.img (header v2) из раздела "boot" так же, как U-Boot:
  ядро без EFI stub, ramdisk, и FDT, который U-Boot передал самому UEFI.
  SPDX-License-Identifier: GPL-2.0-only
**/
#include <Uefi.h>
#include <Protocol/BlockIo.h>
#include <Protocol/PartitionInfo.h>
#include <Library/ArmLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <libfdt.h>
#include <Library/DebugLib.h>
typedef struct { VOID *Fdt; UINTN FdtSize; } KERNEL_FDT_PROTOCOL;
extern EFI_GUID gKernelFdtProtocolGuid;

typedef VOID (*KERNEL_ENTRY) (UINT64 Fdt, UINT64, UINT64, UINT64);

STATIC EFI_BLOCK_IO_PROTOCOL *FindPart (CONST CHAR16 *Name)
{
  EFI_HANDLE  *H;
  UINTN       N, i;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPartitionInfoProtocolGuid, NULL, &N, &H))) {
    return NULL;
  }
  for (i = 0; i < N; i++) {
    EFI_PARTITION_INFO_PROTOCOL  *Info;
    EFI_BLOCK_IO_PROTOCOL        *Blk;
    if (!EFI_ERROR (gBS->HandleProtocol (H[i], &gEfiPartitionInfoProtocolGuid, (VOID **)&Info)) &&
        Info->Type == PARTITION_TYPE_GPT &&
        StrCmp (Info->Info.Gpt.PartitionName, Name) == 0 &&
        !EFI_ERROR (gBS->HandleProtocol (H[i], &gEfiBlockIoProtocolGuid, (VOID **)&Blk))) {
      return Blk;
    }
  }
  return NULL;
}

STATIC VOID Die (CONST CHAR16 *Why)
{
  Print (L"BootAndroid: %s\n", Why);
  DEBUG ((DEBUG_ERROR, "[BOOT] %s\n", Why));
  gBS->Stall (10 * 1000 * 1000);
}

EFI_STATUS EFIAPI BootAndroidEntry (EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *St)
{
  EFI_BLOCK_IO_PROTOCOL  *Blk = NULL;
  KERNEL_FDT_PROTOCOL    *Kfdt;
  UINT8                  *Img, *Kernel, *Ramdisk, *Fdt, *Map = NULL;
  UINT32                 *H, Page, Ksz, Rsz;
  UINT64                 ImageSize, TextOffset, Base;
  UINTN                  Total, MapSize = 0, Key, DescSize;
  UINT32                 DescVer;
  CONST CHAR8            *Args;
  CHAR8                  *New, *Mode;
  INTN                   Node;
  EFI_STATUS             Status;

  // порядок поиска: cache, userdata, boot
  STATIC CONST CHAR16 *Slots[] = { L"cache", L"userdata", L"boot" };
  Img = AllocatePages (1);
  for (Node = 0; Node < 3 && Img != NULL; Node++) {
    Blk = FindPart (Slots[Node]);
    if (Blk != NULL && !EFI_ERROR (Blk->ReadBlocks (Blk, Blk->Media->MediaId, 0, 4096, Img)) &&
        CompareMem (Img, "ANDROID!", 8) == 0) {
      break;
    }
    Blk = NULL;
  }
  if (Blk == NULL) {
    Die (L"no boot image in cache/userdata/boot");
    return EFI_NOT_FOUND;
  }
  Print (L"image from %s\n", Slots[Node]);
  DEBUG ((DEBUG_WARN, "[BOOT] image from %s\n", Slots[Node]));

  H = (UINT32 *)Img;
  Ksz = H[2]; Rsz = H[4]; Page = H[9];
  if (H[10] != 2 || Page < 2048 || Page > SIZE_16KB) {
    Die (L"not a v2 boot image");
    return EFI_UNSUPPORTED;
  }
  Total = Page + ALIGN_VALUE ((UINTN)Ksz, Page) + ALIGN_VALUE ((UINTN)Rsz, Page);
  Total = ALIGN_VALUE (Total, Blk->Media->BlockSize);
  if (Ksz < 64 || Total > (UINTN)(Blk->Media->LastBlock + 1) * Blk->Media->BlockSize) {
    Die (L"bad image size");
    return EFI_UNSUPPORTED;
  }
  Img = AllocatePages (EFI_SIZE_TO_PAGES (Total));
  if (Img == NULL || EFI_ERROR (Blk->ReadBlocks (Blk, Blk->Media->MediaId, 0, Total, Img))) {
    Die (L"read failed");
    return EFI_DEVICE_ERROR;
  }
  Kernel = Img + Page;
  if (*(UINT32 *)(Kernel + 56) != 0x644D5241) {   // "ARM\x64"
    Die (L"kernel is not an uncompressed arm64 Image");
    return EFI_UNSUPPORTED;
  }
  TextOffset = *(UINT64 *)(Kernel + 8);
  ImageSize  = *(UINT64 *)(Kernel + 16);

  // ядро: база кратна 2 МБ + text_offset
  Base = (UINT64)(UINTN)AllocatePages (EFI_SIZE_TO_PAGES (ImageSize + TextOffset + SIZE_2MB));
  Ramdisk = AllocatePages (EFI_SIZE_TO_PAGES (Rsz));
  Fdt = AllocatePages (EFI_SIZE_TO_PAGES (SIZE_1MB));
  if (Base == 0 || Ramdisk == NULL || Fdt == NULL) {
    Die (L"out of memory");
    return EFI_OUT_OF_RESOURCES;
  }
  Base = ALIGN_VALUE (Base, SIZE_2MB) + TextOffset;
  ZeroMem ((VOID *)(UINTN)Base, ImageSize);
  CopyMem ((VOID *)(UINTN)Base, Kernel, Ksz);
  CopyMem (Ramdisk, Img + Page + ALIGN_VALUE (Ksz, Page), Rsz);

  if (EFI_ERROR (gBS->LocateProtocol (&gKernelFdtProtocolGuid, NULL, (VOID **)&Kfdt)) ||
      fdt_open_into (Kfdt->Fdt, Fdt, SIZE_1MB) != 0) {
    Die (L"no FDT from U-Boot");
    return EFI_NOT_FOUND;
  }
  Node = fdt_path_offset (Fdt, "/chosen");
  if (Node < 0) {
    Die (L"no /chosen");
    return EFI_NOT_FOUND;
  }
  fdt_setprop_u64 (Fdt, Node, "linux,initrd-start", (UINT64)(UINTN)Ramdisk);
  fdt_setprop_u64 (Fdt, Node, "linux,initrd-end", (UINT64)(UINTN)Ramdisk + Rsz);

  // мы стартуем из recovery: убираем это из cmdline
  Args = fdt_getprop (Fdt, Node, "bootargs", NULL);
  if (Args != NULL) {
    // к cmdline от U-Boot дописываем cmdline из заголовка boot.img:
    // последние root=/init=/console= побеждают
    UINTN  Cap = AsciiStrSize (Args) + 514;
    CHAR8  Extra[513];
    CopyMem (Extra, Img + 64, 512);
    Extra[512] = '\0';
    New = AllocatePool (Cap);
    if (New != NULL) {
      AsciiStrCpyS (New, Cap, Args);
    }
    while (New != NULL && (Mode = AsciiStrStr (New, "androidboot.mode=")) != NULL) {
      while (*Mode != '\0' && *Mode != ' ') {
        *Mode++ = ' ';
      }
    }
    if (New != NULL) {
      Print (L"cmdline: %a\n", New);
      AsciiStrCatS (New, Cap, " ");
      AsciiStrCatS (New, Cap, Extra);
      fdt_setprop_string (Fdt, Node, "bootargs", New);
    }
  }

  Print (L"kernel %lx (%u), ramdisk %p (%u), fdt %p\nJumping in 5s...\n", Base, Ksz, Ramdisk, Rsz, Fdt);
  DEBUG ((DEBUG_WARN, "[BOOT] kernel %lx ramdisk %p fdt %p, jumping\n", Base, Ramdisk, Fdt));
  gBS->Stall (5 * 1000 * 1000);
  WriteBackDataCacheRange ((VOID *)(UINTN)Base, ImageSize);
  WriteBackDataCacheRange (Ramdisk, Rsz);
  WriteBackDataCacheRange (Fdt, SIZE_1MB);

  // ExitBootServices: две попытки, карта памяти могла измениться
  Status = gBS->GetMemoryMap (&MapSize, NULL, &Key, &DescSize, &DescVer);
  MapSize += SIZE_16KB;
  Map = AllocatePool (MapSize);
  for (Node = 0; Node < 2; Node++) {
    UINTN Size = MapSize;
    gBS->GetMemoryMap (&Size, (EFI_MEMORY_DESCRIPTOR *)Map, &Key, &DescSize, &DescVer);
    Status = gBS->ExitBootServices (ImageHandle, Key);
    if (!EFI_ERROR (Status)) {
      break;
    }
  }
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ArmDisableInterrupts ();
  ArmDisableDataCache ();
  ArmCleanInvalidateDataCache ();
  ArmDisableMmu ();
  ArmDisableInstructionCache ();
  ArmInvalidateInstructionCache ();
  ((KERNEL_ENTRY)(UINTN)Base) ((UINT64)(UINTN)Fdt, 0, 0, 0);
  CpuDeadLoop ();
  return EFI_SUCCESS;
}
