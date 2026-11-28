// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/PcdLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/WatchdogTimer.h>

#include "../Include/PlatformWatchdog.h"

#define UNITS_PER_SECOND  10000000U

STATIC EFI_EVENT                  mExpiry;
STATIC EFI_WATCHDOG_TIMER_NOTIFY  mNotify;
STATIC UINT64                     mPeriod;
STATIC UINT64                     mArmedAt;

STATIC
EFI_STATUS
ProgramWatchdog (
  IN UINT32  Reload
  )
{
  UINT32  Control;

  Control = Reload == 0 ? 0 : WDOG_ENABLE;
  MmioWrite32 (WDOG_REG (WDOG_LOCK), WDOG_UNLOCK_KEY);
  MmioWrite32 (WDOG_REG (WDOG_CONTROL), 0);
  if (Reload != 0) {
    MmioWrite32 (WDOG_REG (WDOG_LOAD), Reload);
  }

  // HiSilicon's SP805 derivative reloads on INTCLR or enable. Locking it
  // while enabled would also stop the countdown.
  MmioWrite32 (WDOG_REG (WDOG_INTCLR), 0);
  if (Reload != 0) {
    MmioWrite32 (WDOG_REG (WDOG_CONTROL), Control);
  } else {
    MmioWrite32 (WDOG_REG (WDOG_LOCK), 1);
  }

  if ((MmioRead32 (WDOG_REG (WDOG_CONTROL)) != Control) ||
      ((Reload != 0) && (MmioRead32 (WDOG_REG (WDOG_LOAD)) != Reload))) {
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
WatchdogExpired (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINT64  Elapsed;

  if (mPeriod == 0) {
    return;
  }

  Elapsed = GetTimeInNanoSecond (GetPerformanceCounter () - mArmedAt) / 100;
  if (Elapsed < mPeriod) {
    // DXE timer events can be signaled one tick early. Honor the minimum.
    gBS->SetTimer (Event, TimerRelative, mPeriod - Elapsed);
    return;
  }

  if (mNotify != NULL) {
    mNotify (Elapsed);
  }

  DEBUG ((DEBUG_ERROR, "HG680KD watchdog expired: requesting PSCI reset\n"));
  gRT->ResetSystem (EfiResetCold, EFI_TIMEOUT, 0, NULL);
}

STATIC
VOID
EFIAPI
WatchdogExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  mPeriod = 0;
  if (EFI_ERROR (ProgramWatchdog (0))) {
    DEBUG ((DEBUG_ERROR, "HG680KD watchdog could not be disabled at ExitBootServices\n"));
  }
}

STATIC
EFI_STATUS
EFIAPI
WatchdogRegisterHandler (
  IN EFI_WATCHDOG_TIMER_ARCH_PROTOCOL  *This,
  IN EFI_WATCHDOG_TIMER_NOTIFY         Notify
  )
{
  EFI_TPL     OldTpl;
  EFI_STATUS  Status;

  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
  if ((mNotify == NULL) && (Notify == NULL)) {
    Status = EFI_INVALID_PARAMETER;
  } else if ((mNotify != NULL) && (Notify != NULL)) {
    Status = EFI_ALREADY_STARTED;
  } else {
    mNotify = Notify;
    Status = EFI_SUCCESS;
  }

  gBS->RestoreTPL (OldTpl);
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
WatchdogSetPeriod (
  IN EFI_WATCHDOG_TIMER_ARCH_PROTOCOL  *This,
  IN UINT64                            Period
  )
{
  CONST UINT32  Clock = FixedPcdGet32 (PcdSP805WatchdogClockFrequencyInHz);
  UINT64        StageTicks;
  UINT32        Reload;
  EFI_STATUS    Status;
  EFI_TPL       OldTpl;

  // SP805 resets on the second terminal count. Leave a second for the UEFI
  // callback and PSCI, while keeping the hardware reset independent of IRQs.
  if (Period > DivU64x32 ((MAX_UINT32 + 1ULL) * 2 * UNITS_PER_SECOND, Clock) -
               UNITS_PER_SECOND) {
    return EFI_DEVICE_ERROR;
  }

  Reload = 0;
  if (Period != 0) {
    StageTicks = DivU64x32 ((Period + UNITS_PER_SECOND) * Clock +
                            2 * UNITS_PER_SECOND - 1, 2 * UNITS_PER_SECOND);
    Reload = (UINT32)(StageTicks - 1);
  }

  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
  Status = ProgramWatchdog (Reload);
  if (!EFI_ERROR (Status)) {
    mArmedAt = GetPerformanceCounter ();
    Status   = gBS->SetTimer (mExpiry, Period == 0 ? TimerCancel : TimerRelative, Period);
  }

  if (EFI_ERROR (Status)) {
    ProgramWatchdog (0);
    gBS->SetTimer (mExpiry, TimerCancel, 0);
    Period = 0;
  }

  mPeriod = Period;
  gBS->RestoreTPL (OldTpl);
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
WatchdogGetPeriod (
  IN  EFI_WATCHDOG_TIMER_ARCH_PROTOCOL  *This,
  OUT UINT64                            *Period
  )
{
  if (Period == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *Period = mPeriod;
  return EFI_SUCCESS;
}

STATIC EFI_WATCHDOG_TIMER_ARCH_PROTOCOL  mWatchdog = {
  WatchdogRegisterHandler,
  WatchdogSetPeriod,
  WatchdogGetPeriod
};

EFI_STATUS
EFIAPI
WatchdogInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   ExitEvent;

  Status = ProgramWatchdog (0);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_NOTIFY, WatchdogExpired, NULL, &mExpiry);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->CreateEvent (
                  EVT_SIGNAL_EXIT_BOOT_SERVICES, TPL_NOTIFY, WatchdogExitBootServices, NULL, &ExitEvent
                  );
  if (!EFI_ERROR (Status)) {
    Status = gBS->InstallMultipleProtocolInterfaces (&ImageHandle, &gEfiWatchdogTimerArchProtocolGuid, &mWatchdog, NULL);
    if (EFI_ERROR (Status)) {
      gBS->CloseEvent (ExitEvent);
    }
  }

  if (EFI_ERROR (Status)) {
    gBS->CloseEvent (mExpiry);
  }

  return Status;
}
