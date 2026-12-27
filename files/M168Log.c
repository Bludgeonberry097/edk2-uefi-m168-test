/** @file
  Лог UEFI на eMMC. Пишет ТОЛЬКО в GPT-раздел, первый сектор которого
  начинается с "M168LOG1" (метку ставит tools/m168log.sh из Android).

  Формат раздела:
    сектор 0      метка (UEFI не трогает)
    1 MiB         кольцо DEBUG (сектор 0 кольца: заголовок M168_RING)
    2 MiB         копия ramoops (лог ядра Linux с прошлой загрузки)
  SPDX-License-Identifier: GPL-2.0-only
**/
#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include "M168Log.h"

EFI_STATUS EmmcDoTransfer (EFI_LBA Lba, UINTN Size, VOID *Buf, BOOLEAN IsRead);

#define SEC_PER_MIB    2048
#define NEED_SECTORS   (3 * SEC_PER_MIB)
#define RAMOOPS_BASE   0xFFF80000UL
#define RAMOOPS_SIZE   0x40000U

STATIC EFI_LBA  mStart;                 // 0 = раздела нет
STATIC UINT32   mLastCursor = MAX_UINT32;
STATIC BOOLEAN  mBeat;
STATIC UINT32   mState = 0x000000FF;     // цвет статуса лога

STATIC EFI_STATUS LogWrite (UINT32 Sector, VOID *Buf, UINTN Size)
{
  // единственное место, где UEFI пишет на eMMC: строго внутри окна
  if (mStart == 0 || Sector == 0 || Sector + Size / 512 > NEED_SECTORS) {
    return EFI_ACCESS_DENIED;
  }
  return EmmcDoTransfer (mStart + Sector, Size, Buf, FALSE);
}

STATIC VOID Flush (BOOLEAN Full)
{
  M168_RING   *R = (M168_RING *)M168_RING_BASE;
  UINT8       *Ring = (UINT8 *)M168_RING_BASE;
  UINT32      Cur, From, To;
  EFI_STATUS  St = EFI_SUCCESS;
  EFI_TPL     Old;

  Old = gBS->RaiseTPL (TPL_CALLBACK);
  mBeat = !mBeat;
  M168Square (1, mBeat ? 0x00FFFFFF : 0x00404040);      // пульс: UEFI жив
  Cur = R->Cursor;
  if (mStart != 0 && (Full || Cur != mLastCursor)) {
    if (Full || Cur < mLastCursor) {
      St = LogWrite (SEC_PER_MIB, Ring, M168_RING_SIZE);
    } else {
      From = (512 + mLastCursor) / 512;
      To   = (512 + Cur + 511) / 512;
      St = LogWrite (SEC_PER_MIB, Ring, 512);
      if (!EFI_ERROR (St)) {
        St = LogWrite (SEC_PER_MIB + From, Ring + From * 512, (To - From) * 512);
      }
    }
    mLastCursor = Cur;
    mState = EFI_ERROR (St) ? 0x00FF0000 : 0x0000FF00;
  }
  M168Square (0, mStart != 0 ? mState : 0x00FF0000);
  gBS->RestoreTPL (Old);
}

STATIC VOID EFIAPI OnTimer (EFI_EVENT E, VOID *C) { Flush (FALSE); }
STATIC VOID EFIAPI OnReadyToBoot (EFI_EVENT E, VOID *C)
{
  DEBUG ((DEBUG_WARN, "[M168] ReadyToBoot\n"));
  Flush (FALSE);
}

STATIC EFI_LBA FindLogPartition (VOID)
{
  UINT8    *Buf = AllocatePages (8);   // 32 KiB
  UINT8    *Sec;
  EFI_LBA  Found = 0, EntLba, First, Last;
  UINT32   Num, Size, i;

  if (Buf == NULL) {
    return 0;
  }
  Sec = Buf + SIZE_16KB;
  if (EFI_ERROR (EmmcDoTransfer (1, 512, Sec, TRUE)) || CompareMem (Sec, "EFI PART", 8) != 0) {
    DEBUG ((DEBUG_ERROR, "[M168] GPT not readable\n"));
    goto Done;
  }
  EntLba = *(UINT64 *)(Sec + 72);
  Num    = *(UINT32 *)(Sec + 80);
  Size   = *(UINT32 *)(Sec + 84);
  if (Size != 128 || Num > 128 || EFI_ERROR (EmmcDoTransfer (EntLba, SIZE_16KB, Buf, TRUE))) {
    goto Done;
  }
  for (i = 0; i < Num; i++) {
    First = *(UINT64 *)(Buf + i * 128 + 32);
    Last  = *(UINT64 *)(Buf + i * 128 + 40);
    if (First < 34 || Last < First || Last - First + 1 < NEED_SECTORS) {
      continue;
    }
    if (!EFI_ERROR (EmmcDoTransfer (First, 512, Sec, TRUE)) && CompareMem (Sec, "M168LOG1", 8) == 0) {
      Found = First;
      break;
    }
  }
Done:
  FreePages (Buf, 8);
  return Found;
}

// быстрый неразрушающий тест: только свободные страницы, до 256 МБ
STATIC VOID RamTest (VOID)
{
  VOID    *Block[16];
  UINT32  n, k, Bad = 0;
  UINTN   i, Words = SIZE_16MB / 8;

  for (n = 0; n < 16; n++) {
    Block[n] = AllocatePages (EFI_SIZE_TO_PAGES (SIZE_16MB));
    if (Block[n] == NULL) {
      break;
    }
    for (i = 0; i < Words; i++) {
      ((UINT64 *)Block[n])[i] = (UINT64)(UINTN)&((UINT64 *)Block[n])[i] ^ 0xA5A5A5A5A5A5A5A5ULL;
    }
    WriteBackInvalidateDataCacheRange (Block[n], SIZE_16MB);
  }
  for (k = 0; k < n; k++) {
    for (i = 0; i < Words; i++) {
      if (((UINT64 *)Block[k])[i] != ((UINT64)(UINTN)&((UINT64 *)Block[k])[i] ^ 0xA5A5A5A5A5A5A5A5ULL)) {
        if (Bad++ < 8) {
          DEBUG ((DEBUG_ERROR, "[RAM] BAD at %p\n", &((UINT64 *)Block[k])[i]));
        }
      }
    }
    DEBUG ((DEBUG_WARN, "[RAM] block %p ok-check done\n", Block[k]));
    FreePages (Block[k], EFI_SIZE_TO_PAGES (SIZE_16MB));
  }
  DEBUG ((DEBUG_WARN, "[RAM] tested %u MiB, errors: %u\n", n * 16, Bad));
}

STATIC VOID DumpMemoryMap (VOID)
{
  UINTN                  Size = SIZE_16KB, Key, Desc;
  UINT32                 Ver;
  UINT8                  *Map = AllocatePool (Size), *p;
  EFI_MEMORY_DESCRIPTOR  *D;

  if (Map == NULL || EFI_ERROR (gBS->GetMemoryMap (&Size, (VOID *)Map, &Key, &Desc, &Ver))) {
    return;
  }
  for (p = Map; p < Map + Size; p += Desc) {
    D = (EFI_MEMORY_DESCRIPTOR *)p;
    DEBUG ((DEBUG_WARN, "[MAP] %lx +%lx type %u\n", D->PhysicalStart, D->NumberOfPages * 4096, D->Type));
  }
  FreePool (Map);
}

VOID M168LogStart (VOID)
{
  EFI_EVENT  Timer, Rtb;
  VOID       *Ramoops;

  mStart = FindLogPartition ();
  DEBUG ((DEBUG_WARN, "[M168] log partition LBA %lx, boot #%u\n", mStart, ((M168_RING *)M168_RING_BASE)->Boots));
  M168Square (0, mStart != 0 ? 0x000000FF : 0x00FF0000);   // синий: найден, красный: нет
  if (mStart != 0) {
    // ramoops от прошлого запуска ядра
    Ramoops = AllocatePages (EFI_SIZE_TO_PAGES (RAMOOPS_SIZE));
    if (Ramoops != NULL) {
      CopyMem (Ramoops, (VOID *)RAMOOPS_BASE, RAMOOPS_SIZE);
      LogWrite (2 * SEC_PER_MIB, Ramoops, RAMOOPS_SIZE);
      FreePages (Ramoops, EFI_SIZE_TO_PAGES (RAMOOPS_SIZE));
    }
  }
  DumpMemoryMap ();
  Flush (TRUE);
  RamTest ();
  Flush (FALSE);

  if (!EFI_ERROR (gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnTimer, NULL, &Timer))) {
    gBS->SetTimer (Timer, TimerPeriodic, 20000000);   // 2 с
  }
  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnReadyToBoot, NULL, &gEfiEventReadyToBootGuid, &Rtb);
}
