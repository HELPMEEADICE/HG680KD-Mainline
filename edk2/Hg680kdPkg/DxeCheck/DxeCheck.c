// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <PiDxe.h>
#include <IndustryStandard/ArmStdSmc.h>
#include <Library/ArmLib.h>
#include <Library/ArmMonitorLib.h>
#include <Library/BaseLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/CpuIo2.h>
#include <Protocol/ShellDynamicCommand.h>
#include <Protocol/Timer.h>
#include <Protocol/WatchdogTimer.h>

#include "../Include/PlatformWatchdog.h"

#define US_PER_SECOND  1000000U
#define PERIOD_COUNT   20

STATIC CONST CHAR16 mUsage[] =
  L"dxecheck [watchdog|watchdog-irq-off|cold|warm|shutdown]\r\n";

STATIC
UINT64
ElapsedUs (
  IN UINT64  Start
  )
{
  return GetTimeInNanoSecond (GetPerformanceCounter () - Start) / 1000;
}

STATIC
EFI_STATUS
CheckProtocols (
  VOID
  )
{
  STATIC CONST struct {
    EFI_GUID      *Guid;
    CONST CHAR16  *Name;
  } Protocols[] = {
    { &gEfiSecurityArchProtocolGuid,         L"Security" },
    { &gEfiSecurity2ArchProtocolGuid,        L"Security2" },
    { &gEfiCpuArchProtocolGuid,              L"CPU" },
    { &gEfiMetronomeArchProtocolGuid,        L"Metronome" },
    { &gEfiTimerArchProtocolGuid,            L"Timer" },
    { &gEfiBdsArchProtocolGuid,              L"BDS" },
    { &gEfiWatchdogTimerArchProtocolGuid,    L"WatchdogTimer" },
    { &gEfiRuntimeArchProtocolGuid,          L"Runtime" },
    { &gEfiVariableArchProtocolGuid,         L"Variable" },
    { &gEfiVariableWriteArchProtocolGuid,    L"VariableWrite" },
    { &gEfiCapsuleArchProtocolGuid,          L"Capsule" },
    { &gEfiMonotonicCounterArchProtocolGuid, L"MonotonicCounter" },
    { &gEfiResetArchProtocolGuid,            L"Reset" },
    { &gEfiRealTimeClockArchProtocolGuid,    L"RealTimeClock" },
    { &gEfiCpuIo2ProtocolGuid,               L"CpuIo2" },
    { &gEfiDevicePathUtilitiesProtocolGuid,  L"DevicePathUtilities" },
    { &gEfiDevicePathToTextProtocolGuid,     L"DevicePathToText" },
    { &gEfiDevicePathFromTextProtocolGuid,   L"DevicePathFromText" },
    { &gEfiSerialIoProtocolGuid,             L"SerialIo" },
    { &gHardwareInterruptProtocolGuid,      L"HardwareInterrupt" }
  };
  EFI_HANDLE  *Handles;
  UINTN       Count;
  UINTN       Index;
  EFI_STATUS  Status;

  for (Index = 0; Index < ARRAY_SIZE (Protocols); Index++) {
    Status = gBS->LocateHandleBuffer (ByProtocol, Protocols[Index].Guid, NULL, &Count, &Handles);
    if (EFI_ERROR (Status)) {
      Print (L"protocol %s %r\n", Protocols[Index].Name, Status);
      return Status;
    }

    FreePool (Handles);
    Print (L"protocol %s handles=%u\n", Protocols[Index].Name, Count);
    if (Count != 1) {
      return EFI_DEVICE_ERROR;
    }
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
CheckIo (
  IN EFI_CPU_IO2_PROTOCOL  *Io
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  Descriptor;
  EFI_STATUS                       Status;
  UINT32                           UartFlags;
  UINT32                           Input;
  UINT32                           Output;
  UINT32                           Scratch;
  UINT32                           FdCrc;

  Status = gDS->GetMemorySpaceDescriptor (WDOG_REG (0), &Descriptor);
  if (EFI_ERROR (Status) || (Descriptor.GcdMemoryType != EfiGcdMemoryTypeMemoryMappedIo)) {
    return EFI_DEVICE_ERROR;
  }

  Input = 0x680d0202;
  if (EFI_ERROR (Io->Mem.Write (Io, EfiCpuIoWidthUint32, (UINTN)&Scratch, 1, &Input)) ||
      EFI_ERROR (Io->Mem.Read (Io, EfiCpuIoWidthUint32, (UINTN)&Scratch, 1, &Output)) ||
      (Input != Output) ||
      EFI_ERROR (Io->Mem.Read (Io, EfiCpuIoWidthUint32, FixedPcdGet64 (PcdSerialRegisterBase) + 0x18, 1, &UartFlags)) ||
      (Io->Io.Read (Io, EfiCpuIoWidthUint32, 0, 1, &Output) != EFI_UNSUPPORTED) ||
      (Io->Mem.Read (Io, EfiCpuIoWidthUint32, 0, 1, &Output) != EFI_UNSUPPORTED)) {
    return EFI_DEVICE_ERROR;
  }

  Print (L"CpuIo2 RAM round-trip, UART FR=%x, GCD watchdog MMIO, unsupported accesses rejected\n", UartFlags);
  Status = gBS->CalculateCrc32 (
                  (VOID *)(UINTN)FixedPcdGet64 (PcdFdBaseAddress),
                  FixedPcdGet32 (PcdFdSize),
                  &FdCrc
                  );
  if (!EFI_ERROR (Status)) {
    Print (L"RAM FD CRC32=%08x\n", FdCrc);
  }

  return Status;
}

STATIC
EFI_STATUS
CheckEvents (
  VOID
  )
{
  EFI_STATUS   Status;
  EFI_EVENT    Events[2];
  UINTN        Index;
  UINTN        Sample;
  UINT64       Start;
  UINT64       Elapsed;
  UINT64       Previous;
  UINT64       Min;
  UINT64       Max;

  Status = gBS->CreateEvent (EVT_TIMER, TPL_APPLICATION, NULL, NULL, &Events[0]);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->CreateEvent (EVT_TIMER, TPL_APPLICATION, NULL, NULL, &Events[1]);
  if (EFI_ERROR (Status)) {
    gBS->CloseEvent (Events[0]);
    return Status;
  }

  // The sentinel bounds each WaitForEvent when the interrupt path is alive.
  Status = gBS->SetTimer (Events[1], TimerRelative, 20000000);
  Start  = GetPerformanceCounter ();
  if (EFI_ERROR (Status) ||
      EFI_ERROR (gBS->SetTimer (Events[0], TimerRelative, 1200000)) ||
      EFI_ERROR (gBS->WaitForEvent (ARRAY_SIZE (Events), Events, &Index)) || (Index != 0)) {
    Status = EFI_TIMEOUT;
    goto Done;
  }

  Elapsed = ElapsedUs (Start);
  Print (L"SetTimer one-shot 120000 us measured=%Lu us\n", Elapsed);
  gBS->Stall (130000);
  if ((Elapsed < 118000) || (Elapsed > 125000) || (gBS->CheckEvent (Events[0]) != EFI_NOT_READY)) {
    Status = EFI_DEVICE_ERROR;
    goto Done;
  }

  Start    = GetPerformanceCounter ();
  Previous = 0;
  Min      = MAX_UINT64;
  Max      = 0;
  Status   = gBS->SetTimer (Events[0], TimerPeriodic, 250000);
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  for (Sample = 0; Sample < PERIOD_COUNT; Sample++) {
    Status = gBS->WaitForEvent (ARRAY_SIZE (Events), Events, &Index);
    if (EFI_ERROR (Status) || (Index != 0)) {
      Status = EFI_TIMEOUT;
      goto Done;
    }

    Elapsed = ElapsedUs (Start);
    Min = MIN (Min, Elapsed - Previous);
    Max = MAX (Max, Elapsed - Previous);
    Previous = Elapsed;
  }

  gBS->SetTimer (Events[0], TimerCancel, 0);
  Print (L"SetTimer periodic 20 x 25000 us total=%Lu us min=%Lu us max=%Lu us\n", Previous, Min, Max);
  if ((Min < 23000) || (Max > 28000) || (Previous < 497000) || (Previous > 503000)) {
    Status = EFI_DEVICE_ERROR;
  }

Done:
  gBS->CloseEvent (Events[1]);
  gBS->CloseEvent (Events[0]);
  return Status;
}

STATIC
EFI_STATUS
CheckTime (
  VOID
  )
{
  EFI_TIMER_ARCH_PROTOCOL  *Timer;
  EFI_TIME                 Before;
  EFI_TIME                 After;
  EFI_STATUS               Status;
  UINT64                   Period;
  UINT64                   Start;
  UINT64                   Elapsed;
  INT64                    RtcElapsedNs;

  Status = gBS->LocateProtocol (&gEfiTimerArchProtocolGuid, NULL, (VOID **)&Timer);
  if (EFI_ERROR (Status) || EFI_ERROR (Timer->GetTimerPeriod (Timer, &Period)) ||
      (Period != 10000) || (GetPerformanceCounterProperties (NULL, NULL) != 24000000)) {
    return EFI_DEVICE_ERROR;
  }

  Print (L"Generic Timer 24000000 Hz, DXE tick=%Lu x 100 ns\n", Period);
  Status = gRT->GetTime (&Before, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Print (L"Stall start 1000000 us\n");
  Start = GetPerformanceCounter ();
  Status = gBS->Stall (US_PER_SECOND);
  Elapsed = ElapsedUs (Start);
  Print (L"Stall end measured=%Lu us\n", Elapsed);
  if (EFI_ERROR (Status) || (Elapsed < US_PER_SECOND) || (Elapsed > US_PER_SECOND + 2000)) {
    return EFI_DEVICE_ERROR;
  }

  Status = gRT->GetTime (&After, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  RtcElapsedNs = ((INT64)(After.Second + 60 - Before.Second) % 60) * 1000000000 +
                 After.Nanosecond - Before.Nanosecond;
  if ((Before.Year < 2025) || (RtcElapsedNs < 1000000000) || (RtcElapsedNs > 1020000000)) {
    return EFI_DEVICE_ERROR;
  }

  Print (L"RTC %04u-%02u-%02u %02u:%02u:%02u -> %02u:%02u:%02u delta=%Ld ns\n",
         Before.Year, Before.Month, Before.Day, Before.Hour, Before.Minute, Before.Second,
         After.Hour, After.Minute, After.Second, RtcElapsedNs);
  return CheckEvents ();
}

STATIC
EFI_STATUS
CheckWatchdog (
  IN EFI_CPU_IO2_PROTOCOL  *Io
  )
{
  EFI_WATCHDOG_TIMER_ARCH_PROTOCOL  *Watchdog;
  EFI_STATUS                        Status;
  UINT64                            Period;
  UINT32                            Before;
  UINT32                            After;
  UINT32                            Fed;
  UINT32                            Control;

  Status = gBS->LocateProtocol (&gEfiWatchdogTimerArchProtocolGuid, NULL, (VOID **)&Watchdog);
  if (EFI_ERROR (Status) || EFI_ERROR (gBS->SetWatchdogTimer (1, 0, 0, NULL))) {
    return EFI_DEVICE_ERROR;
  }

  Status = EFI_DEVICE_ERROR;
  if (!EFI_ERROR (Watchdog->GetTimerPeriod (Watchdog, &Period)) && (Period == 10000000) &&
      !EFI_ERROR (Io->Mem.Read (Io, EfiCpuIoWidthUint32, WDOG_REG (WDOG_VALUE), 1, &Before))) {
    gBS->Stall (100000);
    if (!EFI_ERROR (Io->Mem.Read (Io, EfiCpuIoWidthUint32, WDOG_REG (WDOG_VALUE), 1, &After)) &&
        (Before > After) && (Before - After >= 2350000) && (Before - After <= 2450000) &&
        !EFI_ERROR (gBS->SetWatchdogTimer (1, 0, 0, NULL)) &&
        !EFI_ERROR (Io->Mem.Read (Io, EfiCpuIoWidthUint32, WDOG_REG (WDOG_VALUE), 1, &Fed)) &&
        (Fed > After)) {
      Print (L"SP805 counter delta=%u ticks/100 ms reloaded=%u\n", Before - After, Fed);
      Status = EFI_SUCCESS;
    }
  }

  if (EFI_ERROR (gBS->SetWatchdogTimer (0, 0, 0, NULL)) ||
      EFI_ERROR (Watchdog->GetTimerPeriod (Watchdog, &Period)) || (Period != 0) ||
      EFI_ERROR (Io->Mem.Read (Io, EfiCpuIoWidthUint32, WDOG_REG (WDOG_CONTROL), 1, &Control)) ||
      (Control != 0)) {
    return EFI_DEVICE_ERROR;
  }

  gBS->Stall (2200000);
  if (!EFI_ERROR (Status)) {
    Print (L"Watchdog arm/feed/cancel passed, survived 2200000 us after cancel\n");
  }

  return Status;
}

STATIC
VOID
EFIAPI
ReportWatchdog (
  IN UINT64  Elapsed
  )
{
  Print (L"UEFI watchdog callback elapsed=%Lu x 100 ns\n", Elapsed);
}

STATIC
EFI_STATUS
ExpireWatchdog (
  IN BOOLEAN  MaskIrq
  )
{
  EFI_WATCHDOG_TIMER_ARCH_PROTOCOL  *Watchdog;
  EFI_STATUS                        Status;
  EFI_TPL                           OldTpl;
  UINT64                            Start;

  Status = gBS->LocateProtocol (&gEfiWatchdogTimerArchProtocolGuid, NULL, (VOID **)&Watchdog);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = Watchdog->RegisterHandler (Watchdog, ReportWatchdog);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Print (L"DXECHECK watchdog arm 2 s IRQ=%s\n", MaskIrq ? L"masked" : L"enabled");
  Status = gBS->SetWatchdogTimer (2, 0, 0, NULL);
  if (!EFI_ERROR (Status)) {
    OldTpl = MaskIrq ? gBS->RaiseTPL (TPL_HIGH_LEVEL) : TPL_APPLICATION;
    Start = GetPerformanceCounter ();
    while (ElapsedUs (Start) < 4500000) {
      CpuPause ();
    }

    // Reaching this point means the requested reset did not happen.
    if (MaskIrq) {
      gBS->RestoreTPL (OldTpl);
    }

    gBS->SetWatchdogTimer (0, 0, 0, NULL);
    Print (L"DXECHECK watchdog reset missing\n");
    Status = EFI_TIMEOUT;
  }

  Watchdog->RegisterHandler (Watchdog, NULL);
  return Status;
}

STATIC
SHELL_STATUS
EFIAPI
RunDxeCheck (
  IN EFI_SHELL_DYNAMIC_COMMAND_PROTOCOL  *This,
  IN EFI_SYSTEM_TABLE                    *SystemTable,
  IN EFI_SHELL_PARAMETERS_PROTOCOL       *Parameters,
  IN EFI_SHELL_PROTOCOL                  *Shell
  )
{
  ARM_MONITOR_ARGS      Psci = { 0 };
  EFI_CPU_IO2_PROTOCOL  *Io;
  EFI_STATUS            Status;
  CHAR16                *Action;
  EFI_RESET_TYPE        ResetType;

  if (Parameters->Argc == 2) {
    Action = Parameters->Argv[1];
    if ((StrCmp (Action, L"watchdog") == 0) || (StrCmp (Action, L"watchdog-irq-off") == 0)) {
      Status = ExpireWatchdog (StrCmp (Action, L"watchdog-irq-off") == 0);
    } else {
      if (StrCmp (Action, L"cold") == 0) {
        ResetType = EfiResetCold;
      } else if (StrCmp (Action, L"warm") == 0) {
        ResetType = EfiResetWarm;
      } else if (StrCmp (Action, L"shutdown") == 0) {
        ResetType = EfiResetShutdown;
      } else {
        Print (L"%s", mUsage);
        return SHELL_INVALID_PARAMETER;
      }

      Print (L"DXECHECK gRT->ResetSystem %s\n", Action);
      gRT->ResetSystem (ResetType, EFI_SUCCESS, 0, NULL);
      Status = EFI_DEVICE_ERROR;
    }
  } else if (Parameters->Argc == 1) {
    Psci.Arg0 = ARM_SMC_ID_PSCI_FEATURES;
    Psci.Arg1 = ARM_SMC_ID_PSCI_SYSTEM_RESET2_AARCH64;
    ArmMonitorCall (&Psci);
    Print (L"PSCI SYSTEM_RESET2 features=%d\n", (INT32)Psci.Arg0);
    Psci.Arg0 = ARM_SMC_ID_PSCI_FEATURES;
    Psci.Arg1 = ARM_SMC_ID_PSCI_SYSTEM_OFF;
    ArmMonitorCall (&Psci);
    Print (L"PSCI SYSTEM_OFF features=%d\n", (INT32)Psci.Arg0);
    Status = CheckProtocols ();
    if (!EFI_ERROR (Status)) {
      Status = gBS->LocateProtocol (&gEfiCpuIo2ProtocolGuid, NULL, (VOID **)&Io);
    }
    if (!EFI_ERROR (Status)) {
      Status = CheckIo (Io);
    }
    if (!EFI_ERROR (Status)) {
      Status = CheckTime ();
    }
    if (!EFI_ERROR (Status)) {
      Status = CheckWatchdog (Io);
    }
  } else {
    Print (L"%s", mUsage);
    return SHELL_INVALID_PARAMETER;
  }

  Print (L"DXECHECK %r\n", Status);
  return EFI_ERROR (Status) ? SHELL_DEVICE_ERROR : SHELL_SUCCESS;
}

STATIC
CHAR16 *
EFIAPI
DxeCheckHelp (
  IN EFI_SHELL_DYNAMIC_COMMAND_PROTOCOL  *This,
  IN CONST CHAR8                         *Language
  )
{
  return AllocateCopyPool (sizeof (mUsage), mUsage);
}

STATIC EFI_SHELL_DYNAMIC_COMMAND_PROTOCOL  mDxeCheck = {
  L"dxecheck", RunDxeCheck, DxeCheckHelp
};

EFI_STATUS
EFIAPI
DxeCheckInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  return gBS->InstallMultipleProtocolInterfaces (
                &ImageHandle, &gEfiShellDynamicCommandProtocolGuid, &mDxeCheck, NULL
                );
}
