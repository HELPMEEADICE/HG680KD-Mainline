// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <IndustryStandard/ArmStdSmc.h>
#include <Library/ArmMonitorLib.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/ResetSystemLib.h>

STATIC
INT32
PsciCall (
  IN UINT32  Function,
  IN UINT32  Parameter
  )
{
  ARM_MONITOR_ARGS  Args = { 0 };

  Args.Arg0 = Function;
  Args.Arg1 = Parameter;
  ArmMonitorCall (&Args);
  return (INT32)Args.Arg0;
}

VOID
EFIAPI
ResetCold (
  VOID
  )
{
  PsciCall (ARM_SMC_ID_PSCI_SYSTEM_RESET, 0);
  // SYSTEM_RESET is mandatory on the board's PSCI 1.1 boot paths.
  CpuDeadLoop ();
}

VOID
EFIAPI
ResetWarm (
  VOID
  )
{
  if (PsciCall (ARM_SMC_ID_PSCI_FEATURES, ARM_SMC_ID_PSCI_SYSTEM_RESET2_AARCH64) >= 0) {
    PsciCall (ARM_SMC_ID_PSCI_SYSTEM_RESET2_AARCH64, 0);
  }

  ResetCold ();
}

VOID
EFIAPI
ResetShutdown (
  VOID
  )
{
  // Vendor BL31's SYSTEM_OFF enters a terminal loop without cutting board power.
  // There is no board power-off controller in this RAM platform. Use a cold reset.
  ResetCold ();
}

VOID
EFIAPI
ResetPlatformSpecific (
  IN UINTN  DataSize,
  IN VOID   *ResetData
  )
{
  ResetCold ();
}

VOID
EFIAPI
ResetSystem (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  switch (ResetType) {
    case EfiResetWarm:
      ResetWarm ();
      break;
    case EfiResetShutdown:
      ResetShutdown ();
      break;
    case EfiResetPlatformSpecific:
      ResetPlatformSpecific (DataSize, ResetData);
      break;
    default:
      ResetCold ();
      break;
  }
}
