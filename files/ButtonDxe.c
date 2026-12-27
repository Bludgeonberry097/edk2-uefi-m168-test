/** @file
  Кнопки A03 Core (из DTB):
    Vol+   AON EIC debounce 0x40210000, линия 3, активный 0
    Power  PMIC SC2721 EIC (ADI, +0x280), линия 1, активный 0
    Vol-   PMIC SC2721 EIC, линия 10, активный 1
  SPDX-License-Identifier: GPL-2.0-only
**/
#include <Uefi.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/DevicePath.h>
#include <Guid/ConsoleInDevice.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include "M168Log.h"

#define AON_EIC      0x40210000UL
#define ADI          0x41800000UL
#define ADI_RD_CMD   (ADI + 0x28)
#define ADI_RD_DATA  (ADI + 0x2C)
#define ADI_FIFO_STS (ADI + 0x30)
#define PMIC_EIC     0x41808280U
#define EIC_DATA     0x0
#define EIC_DMSK     0x4

STATIC EFI_INPUT_KEY  mKey;
STATIC BOOLEAN        mHasKey;
STATIC UINT32         mLast = 0xFFFFFFFF;   // до первого отпускания ничего не шлём
STATIC EFI_EVENT      mTimer;

STATIC UINT16 PmicRead (UINT32 Reg)
{
  UINT32 Val, i;
  MmioWrite32 (ADI_RD_CMD, Reg);
  for (i = 0; i < 2000; i++) {
    Val = MmioRead32 (ADI_RD_DATA);
    if ((Val & BIT31) == 0) {
      return (UINT16)Val;
    }
    MicroSecondDelay (1);
  }
  return 0xFFFF;
}

STATIC VOID PmicWrite (UINT32 Reg, UINT16 Val)
{
  UINT32 i;
  for (i = 0; i < 2000 && (MmioRead32 (ADI_FIFO_STS) & BIT11); i++) {
    MicroSecondDelay (1);
  }
  MmioWrite32 (Reg, Val);
}

// Сброс через watchdog PMIC, как в ядре (drivers/spi/spi-sprd-adi.c).
// Смещения из мейнлайна для SC2731, на SC2721 не проверены.
#define PMIC_BASE      0x41808000U
#define PMIC_WDG_LOAD  (PMIC_BASE + 0x80)
#define PMIC_WDG_LOADH (PMIC_BASE + 0x84)
#define PMIC_WDG_CTRL  (PMIC_BASE + 0x88)
#define PMIC_WDG_LOCK  (PMIC_BASE + 0xA0)
#define PMIC_MODULE_EN (PMIC_BASE + 0xC08)
#define PMIC_CLK_EN    (PMIC_BASE + 0xC18)
#define PMIC_RST_STS   (PMIC_BASE + 0xEE8)

STATIC EFI_RESET_SYSTEM  mOldReset;

STATIC VOID PmicSet (UINT32 Reg, UINT16 Bits)
{
  UINT16 Val = PmicRead (Reg);

  if (Val != 0xFFFF) {          // таймаут чтения: не пишем мусор в PMIC
    PmicWrite (Reg, Val | Bits);
  }
}

STATIC VOID EFIAPI M168Reset (EFI_RESET_TYPE Type, EFI_STATUS Status, UINTN Size, VOID *Data)
{
  if (Type != EfiResetShutdown) {
    DEBUG ((DEBUG_WARN, "[M168] reset via PMIC watchdog\n"));
    gBS->RaiseTPL (TPL_HIGH_LEVEL);
    PmicSet (PMIC_RST_STS, 0x40);                 // обычная перезагрузка
    PmicSet (PMIC_MODULE_EN, BIT2);
    PmicSet (PMIC_CLK_EN, BIT2);
    PmicWrite (PMIC_WDG_LOCK, 0xE551);
    PmicSet (PMIC_WDG_CTRL, BIT2);                // разрешить новую загрузку таймера
    PmicWrite (PMIC_WDG_LOAD, (50 * 32768) / 1000);
    PmicWrite (PMIC_WDG_LOADH, 0);
    PmicSet (PMIC_WDG_CTRL, BIT1 | BIT3);         // пуск + сброс
    MicroSecondDelay (1000000);
  }
  mOldReset (Type, Status, Size, Data);           // выключение или watchdog не сработал
}

STATIC VOID SetReset (EFI_RESET_SYSTEM Fn)
{
  gRT->ResetSystem = Fn;
  gRT->Hdr.CRC32 = 0;
  gBS->CalculateCrc32 (&gRT->Hdr, gRT->Hdr.HeaderSize, &gRT->Hdr.CRC32);
}

// наш код живёт только до ExitBootServices: возвращаем старый указатель
STATIC VOID EFIAPI RestoreReset (EFI_EVENT Event, VOID *Context)
{
  if (mOldReset != NULL) {
    gRT->ResetSystem = mOldReset;
  }
}

STATIC VOID EFIAPI Scan (EFI_EVENT Event, VOID *Context)
{
  // ставим из таймера: к этому моменту штатный reset-драйвер уже загружен
  if (mOldReset == NULL && gRT->ResetSystem != NULL) {
    mOldReset = gRT->ResetSystem;
    SetReset (M168Reset);
  }

  UINT32 Aon  = MmioRead32 (AON_EIC + EIC_DATA) & 0xFF;
  UINT32 Pmic = PmicRead (PMIC_EIC + EIC_DATA);
  UINT32 Now  = 0, New;

  if ((Aon & BIT3) == 0)   Now |= 1;   // Vol+
  if ((Pmic & BIT10) != 0) Now |= 2;   // Vol-
  if ((Pmic & BIT1) == 0)  Now |= 4;   // Power

  // индикаторы кнопок: зелёный Vol+, жёлтый Vol-, голубой Power
  if (mLast != MAX_UINT32) {
    M168Square (2, (Now & 1) ? 0x0000FF00 : 0);
    M168Square (3, (Now & 2) ? 0x00FFFF00 : 0);
    M168Square (4, (Now & 4) ? 0x0000FFFF : 0);
  }

  New = Now & ~mLast;
  mLast = Now;
  if (New == 0 || Pmic == 0xFFFF) {
    return;
  }
  mKey.UnicodeChar = (New & 4) ? CHAR_CARRIAGE_RETURN : 0;
  mKey.ScanCode    = (New & 4) ? SCAN_NULL : ((New & 1) ? SCAN_UP : SCAN_DOWN);
  mHasKey = TRUE;
}

STATIC EFI_STATUS EFIAPI Reset (EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, BOOLEAN Ext)
{
  mHasKey = FALSE;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI ReadKey (EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, EFI_INPUT_KEY *Key)
{
  if (!mHasKey) {
    return EFI_NOT_READY;
  }
  *Key = mKey;
  mHasKey = FALSE;
  return EFI_SUCCESS;
}

STATIC VOID EFIAPI Wait (EFI_EVENT Event, VOID *Context)
{
  if (mHasKey) {
    gBS->SignalEvent (Event);
  }
}

STATIC EFI_SIMPLE_TEXT_INPUT_PROTOCOL mIn = { Reset, ReadKey, NULL };

STATIC struct {
  VENDOR_DEVICE_PATH       Vendor;
  EFI_DEVICE_PATH_PROTOCOL End;
} mPath = {
  { { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x2b7d0a31, 0x9c4e, 0x4f60, { 0xa0, 0x3c, 0x0d, 0xe0, 0x16, 0x80, 0x00, 0x01 } } },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

EFI_STATUS EFIAPI ButtonDxeEntry (EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *St)
{
  EFI_HANDLE Handle = NULL;
  EFI_STATUS Status;

  MmioOr32 (AON_EIC + EIC_DMSK, BIT3);
  PmicWrite (PMIC_EIC + EIC_DMSK, PmicRead (PMIC_EIC + EIC_DMSK) | BIT1 | BIT10);

  Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, Wait, NULL, &mIn.WaitForKey);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = gBS->InstallMultipleProtocolInterfaces (&Handle,
             &gEfiSimpleTextInProtocolGuid, &mIn,
             &gEfiDevicePathProtocolGuid, &mPath,
             &gEfiConsoleInDeviceGuid, NULL, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  EFI_EVENT Exit;
  gBS->CreateEvent (EVT_SIGNAL_EXIT_BOOT_SERVICES, TPL_CALLBACK, RestoreReset, NULL, &Exit);
  gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, Scan, NULL, &mTimer);
  return gBS->SetTimer (mTimer, TimerPeriodic, 500000);   // 50 мс
}
