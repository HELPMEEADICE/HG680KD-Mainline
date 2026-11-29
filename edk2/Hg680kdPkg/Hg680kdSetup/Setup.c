// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/HiiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/TimeBaseLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/FormBrowser2.h>

#include "../Include/Hg680kdSetup.h"
#include "Hardware.h"

extern UINT8  Hg680kdSetupVfrBin[];

STATIC EFI_GUID  mSetupFormset = HG680KD_SETUP_FORMSET_GUID;
STATIC EFI_GUID  mSessionGuid  = HG680KD_SETUP_SESSION_GUID;
STATIC EFI_GUID  mBootManagerFormset = {
  0x847bc3fe, 0xb974, 0x446d, { 0x94, 0x49, 0x5a, 0xd5, 0x41, 0x2e, 0x99, 0x3b }
};

STATIC HG680KD_SETUP_SESSION  mSession;
STATIC INT64                  mClockOffset;

STATIC
EFI_STATUS
ReadClock (
  OUT EFI_TIME  *Time,
  OUT INT64     *ActualEpoch OPTIONAL
  )
{
  EFI_STATUS  Status;
  INT64       Epoch;
  INT16       TimeZone;
  UINT8       Daylight;

  Status = gRT->GetTime (Time, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (!IsTimeValid (Time) || (Time->Year < 1970)) {
    return EFI_DEVICE_ERROR;
  }

  Epoch = (INT64)EfiTimeToEpoch (Time);
  if (ActualEpoch != NULL) {
    *ActualEpoch = Epoch;
  }

  if (mClockOffset != 0) {
    TimeZone = Time->TimeZone;
    Daylight = Time->Daylight;
    EpochToEfiTime ((UINTN)MAX (0, Epoch + mClockOffset), Time);
    Time->TimeZone = TimeZone;
    Time->Daylight = Daylight;
  }

  return EFI_SUCCESS;
}

STATIC
UINTN
WrapField (
  IN UINTN  Value,
  IN INTN   Step,
  IN UINTN  Minimum,
  IN UINTN  Maximum
  )
{
  if ((Step < 0) && (Value <= Minimum)) {
    return Maximum;
  }

  if ((Step > 0) && (Value >= Maximum)) {
    return Minimum;
  }

  return Value + Step;
}

STATIC
EFI_STATUS
EFIAPI
AdjustClock (
  IN BOOLEAN  Date,
  IN INTN     Step
  )
{
  EFI_TIME    Time;
  INT64       ActualEpoch;
  EFI_STATUS  Status;

  Status = ReadClock (&Time, &ActualEpoch);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Date) {
    if (mSession.ClockField == 0) {
      Time.Year = (UINT16)WrapField (Time.Year, Step, 1970, 9999);
    } else if (mSession.ClockField == 1) {
      Time.Month = (UINT8)WrapField (Time.Month, Step, 1, 12);
    } else {
      Time.Day = (UINT8)WrapField (Time.Day, Step, 1, 31);
      if (!IsTimeValid (&Time)) {
        Time.Day = Step > 0 ? 1 : 31;
      }
    }

    // Clamp changes such as March 31 -> April and February 29 -> non-leap year.
    while ((Time.Day > 28) && !IsTimeValid (&Time)) {
      Time.Day--;
    }
  } else if (mSession.ClockField == 0) {
    Time.Hour = (UINT8)WrapField (Time.Hour, Step, 0, 23);
  } else if (mSession.ClockField == 1) {
    Time.Minute = (UINT8)WrapField (Time.Minute, Step, 0, 59);
  } else {
    Time.Second = (UINT8)WrapField (Time.Second, Step, 0, 59);
  }

  if (!IsTimeValid (&Time)) {
    return EFI_INVALID_PARAMETER;
  }

  mClockOffset          = (INT64)EfiTimeToEpoch (&Time) - ActualEpoch;
  mSession.ClockChanged = mClockOffset != 0;
  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
Refresh (
  IN UINT16  Form
  )
{
  EFI_TIME  Time;
  CHAR16    Date[16];
  CHAR16    Clock[16];

  SetupUpdateHardware (mSession.HiiHandle, Form);
  if ((Form != SETUP_FORM_MAIN) && (Form != SETUP_FORM_MONITOR)) {
    return;
  }

  if (EFI_ERROR (ReadClock (&Time, NULL))) {
    StrCpyS (Date, ARRAY_SIZE (Date), L"Unavailable");
    StrCpyS (Clock, ARRAY_SIZE (Clock), L"Unavailable");
  } else {
    UnicodeSPrint (Date, sizeof (Date), L"%04u-%02u-%02u", Time.Year, Time.Month, Time.Day);
    UnicodeSPrint (Clock, sizeof (Clock), L"%02u:%02u:%02u", Time.Hour, Time.Minute, Time.Second);
  }

  HiiSetString (mSession.HiiHandle, mSession.DateToken, Date, NULL);
  HiiSetString (mSession.HiiHandle, mSession.TimeToken, Clock, NULL);
}

STATIC
VOID
SetSetupConsoleMode (
  IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *Out
  )
{
  UINTN  Mode;
  UINTN  Columns;
  UINTN  Rows;

  for (Mode = 0; Mode < (UINTN)Out->Mode->MaxMode; Mode++) {
    if (!EFI_ERROR (Out->QueryMode (Out, Mode, &Columns, &Rows)) &&
        (Columns == PcdGet32 (PcdSetupConOutColumn)) &&
        (Rows == PcdGet32 (PcdSetupConOutRow)))
    {
      if (Out->Mode->Mode != (INT32)Mode) {
        Out->SetMode (Out, Mode);
      }

      return;
    }
  }
}

STATIC
EFI_STATUS
BootNamedOption (
  IN CONST CHAR16  *Name
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Option;
  UINTN                         Count;
  UINTN                         Index;
  EFI_STATUS                    Status;

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  Option  = NULL;
  Status  = EFI_NOT_FOUND;
  for (Index = 0; Index < Count; Index++) {
    if (StrCmp (Options[Index].Description, Name) == 0) {
      if (Option != NULL) {
        Status = EFI_NO_MAPPING;
        break;
      }

      Option = &Options[Index];
    }
  }

  if ((Option != NULL) && (Status != EFI_NO_MAPPING)) {
    EfiBootManagerBoot (Option);
    Status = Option->Status;
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
  return Status;
}

STATIC
EFI_STATUS
OpenBootManager (
  IN EFI_FORM_BROWSER2_PROTOCOL  *Browser
  )
{
  EFI_HII_HANDLE  *Handles;
  EFI_STATUS      Status;

  Handles = HiiGetHiiHandles (&mBootManagerFormset);
  if (Handles == NULL) {
    return EFI_NOT_FOUND;
  }

  Status = Browser->SendForm (Browser, Handles, 1, &mBootManagerFormset, 0, NULL, NULL);
  FreePool (Handles);
  return Status;
}

STATIC
EFI_STATUS
Launch (
  IN EFI_FORM_BROWSER2_PROTOCOL  *Browser
  )
{
  switch (mSession.Action) {
    case SETUP_BOOT_MANAGER:
      return OpenBootManager (Browser);
    case SETUP_BOOT_LINUX:
      return BootNamedOption (HG680KD_LINUX_BOOT_NAME);
    case SETUP_BOOT_WINPE:
      return BootNamedOption (HG680KD_WINPE_BOOT_NAME);
    default:
      return BootNamedOption (HG680KD_SHELL_BOOT_NAME);
  }
}

STATIC
EFI_STATUS
SaveClock (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_TIME    Time;

  if (!mSession.ClockChanged) {
    return EFI_SUCCESS;
  }

  Status = ReadClock (&Time, NULL);
  if (!EFI_ERROR (Status)) {
    Status = gRT->SetTime (&Time);
    DEBUG ((DEBUG_INFO, "HG680KD Setup: SetTime returned %r\n", Status));
  }

  return Status;
}

EFI_STATUS
EFIAPI
SetupEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_FORM_BROWSER2_PROTOCOL       *Browser;
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *Out;
  EFI_STATUS                       Status;
  INT32                            OriginalMode;
  INT32                            OriginalAttribute;
  BOOLEAN                          OriginalCursor;

  Status = gBS->LocateProtocol (&gEfiFormBrowser2ProtocolGuid, NULL, (VOID **)&Browser);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mSession.HiiHandle = HiiAddPackages (&mSetupFormset, NULL, Hg680kdSetupVfrBin, Hg680kdSetupStrings, NULL);
  if (mSession.HiiHandle == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = gBS->InstallProtocolInterface (&ImageHandle, &mSessionGuid, EFI_NATIVE_INTERFACE, &mSession);
  if (EFI_ERROR (Status)) {
    HiiRemovePackages (mSession.HiiHandle);
    return Status;
  }

  Out                        = gST->ConOut;
  OriginalMode               = Out->Mode->Mode;
  OriginalAttribute          = Out->Mode->Attribute;
  OriginalCursor             = Out->Mode->CursorVisible;
  mClockOffset               = 0;
  mSession.ClockChanged      = FALSE;
  mSession.ClockField        = 0;
  mSession.Status[0]          = L'\0';
  mSession.Form               = SETUP_FORM_MAIN;
  mSession.DateToken          = STRING_TOKEN (STR_DATE_VALUE);
  mSession.TimeToken          = STRING_TOKEN (STR_TIME_VALUE);
  mSession.Refresh            = Refresh;
  mSession.AdjustClock        = AdjustClock;

  // BDS arms a watchdog for ordinary boot images. Setup may remain open indefinitely.
  Status = gBS->SetWatchdogTimer (0, 0, 0, NULL);
  if (!EFI_ERROR (Status)) {
    for (;;) {
      SetupSensorStart ();
      SetSetupConsoleMode (Out);
      mSession.Action = 0;
      Status = Browser->SendForm (Browser, &mSession.HiiHandle, 1, &mSetupFormset, mSession.Form, NULL, NULL);
      SetupSensorStop ();
      if (EFI_ERROR (Status) || (mSession.Action == 0) || (mSession.Action == SETUP_DISCARD_EXIT)) {
        break;
      }

      if (mSession.Action == SETUP_SAVE_RESET) {
        Status = SaveClock ();
        if (!EFI_ERROR (Status)) {
          mClockOffset          = 0;
          mSession.ClockChanged = FALSE;
          gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
          Status = EFI_DEVICE_ERROR;
        }
      } else if (mSession.Action == SETUP_SERIAL_DEFAULT) {
        Status = SetupRestoreCom4 ();
      } else {
        Out->SetAttribute (Out, EFI_LIGHTGRAY);
        if ((OriginalMode >= 0) && (Out->Mode->Mode != OriginalMode)) {
          Out->SetMode (Out, (UINTN)OriginalMode);
        }

        Out->EnableCursor (Out, TRUE);
        Out->ClearScreen (Out);
        Status = Launch (Browser);
      }

      if (EFI_ERROR (Status)) {
        UnicodeSPrint (mSession.Status, sizeof (mSession.Status), L"Operation returned %r", Status);
      } else if (mSession.Action == SETUP_SERIAL_DEFAULT) {
        StrCpyS (mSession.Status, ARRAY_SIZE (mSession.Status), L"COM4 defaults restored.");
      }
    }
  }

  Out->SetAttribute (Out, (UINTN)OriginalAttribute);
  if ((OriginalMode >= 0) && (Out->Mode->Mode != OriginalMode)) {
    Out->SetMode (Out, (UINTN)OriginalMode);
  }

  Out->ClearScreen (Out);
  Out->EnableCursor (Out, OriginalCursor);
  gBS->UninstallProtocolInterface (ImageHandle, &mSessionGuid, &mSession);
  HiiRemovePackages (mSession.HiiHandle);
  return Status;
}
