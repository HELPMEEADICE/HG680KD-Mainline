// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <PiDxe.h>
#include <IndustryStandard/ArmStdSmc.h>
#include <Library/ArmLib.h>
#include <Library/ArmMonitorLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/CpuIo2.h>
#include <Protocol/BlockIo.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/ShellDynamicCommand.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/Timer.h>
#include <Protocol/Usb2HostController.h>
#include <Protocol/UsbIo.h>
#include <Protocol/WatchdogTimer.h>

#include "../Include/PlatformMemory.h"
#include "../Include/PlatformMmio.h"
#include "../Include/PlatformWatchdog.h"
#include "../GraphicsOutputDxe/Display.h"

#define US_PER_SECOND  1000000U
#define PERIOD_COUNT   20

STATIC CONST CHAR16 mUsage[] =
  L"dxecheck [gop|usb|watchdog|watchdog-irq-off|cold|warm|shutdown]\r\n"
  L"dxecheck filecrc <path>\r\n";

STATIC
EFI_STATUS
CheckUsbHost (
  IN EFI_HANDLE  Handle
  )
{
  NON_DISCOVERABLE_DEVICE  *Device;
  EFI_USB2_HC_PROTOCOL     *Host;
  EFI_USB_PORT_STATUS      Port;
  EFI_USB_HC_STATE         State;
  EFI_STATUS               Status;
  UINT8                    MaxSpeed;
  UINT8                    PortCount;
  UINT8                    Dma64;
  UINTN                    Index;

  Status = gBS->HandleProtocol (Handle, &gEdkiiNonDiscoverableDeviceProtocolGuid, (VOID **)&Device);
  if (!EFI_ERROR (Status)) {
    Status = gBS->HandleProtocol (Handle, &gEfiUsb2HcProtocolGuid, (VOID **)&Host);
  }
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = Host->GetCapability (Host, &MaxSpeed, &PortCount, &Dma64);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = Host->GetState (Host, &State);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Print (L"USB host %08Lx state=%u ports=%u max-speed=%u DMA64=%u\n",
    Device->Resources[0].AddrRangeMin, State, PortCount, MaxSpeed, Dma64);
  for (Index = 0; Index < PortCount; Index++) {
    Status = Host->GetRootHubPortStatus (Host, Index, &Port);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    Print (L"USB root port %08Lx:%u status=%04x change=%04x\n",
      Device->Resources[0].AddrRangeMin, Index + 1, Port.PortStatus, Port.PortChangeStatus);
  }

  return State == EfiUsbHcStateOperational ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

STATIC
EFI_STATUS
CheckUsb (
  VOID
  )
{
  EFI_STATUS             Status;
  EFI_HANDLE             *Handles;
  UINTN                  Count;
  UINTN                  Index;
  UINTN                  Keyboards;
  EFI_BLOCK_IO_PROTOCOL  *Block;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiUsb2HcProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (Index = 0; Index < Count; Index++) {
    Status = CheckUsbHost (Handles[Index]);
    if (EFI_ERROR (Status)) {
      break;
    }
  }

  FreePool (Handles);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Keyboards = 0;
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiUsbIoProtocolGuid, NULL, &Count, &Handles);
  if (!EFI_ERROR (Status)) {
    for (Index = 0; Index < Count; Index++) {
      if (!EFI_ERROR (gBS->OpenProtocol (Handles[Index], &gEfiSimpleTextInProtocolGuid,
                             NULL, NULL, NULL, EFI_OPEN_PROTOCOL_TEST_PROTOCOL)) &&
          !EFI_ERROR (gBS->OpenProtocol (Handles[Index], &gEfiSimpleTextInputExProtocolGuid,
                             NULL, NULL, NULL, EFI_OPEN_PROTOCOL_TEST_PROTOCOL))) {
        Keyboards++;
      }

      if (!EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiBlockIoProtocolGuid, (VOID **)&Block))) {
        Print (L"USB storage read-only=%u block-size=%u last-LBA=%Lu\n",
          Block->Media->ReadOnly, Block->Media->BlockSize, Block->Media->LastBlock);
      }
    }

    FreePool (Handles);
  }

  Print (L"USB keyboards with SimpleTextIn and SimpleTextInEx: %u\n", Keyboards);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
CheckFileCrc (
  IN EFI_SHELL_PROTOCOL  *Shell,
  IN CHAR16              *Path
  )
{
  SHELL_FILE_HANDLE  File;
  EFI_STATUS         Status;
  EFI_STATUS         CloseStatus;
  UINT64             Size;
  UINT8              *Buffer;
  UINTN              Offset;
  UINTN              ReadSize;
  UINT32             Crc;

  Status = Shell->OpenFileByName (Path, &File, EFI_FILE_MODE_READ);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Buffer = NULL;
  Status = Shell->GetFileSize (File, &Size);
  if (!EFI_ERROR (Status)) {
    if ((Size == 0) || (Size > MAX_UINTN)) {
      Status = EFI_UNSUPPORTED;
    } else {
      Buffer = AllocatePool ((UINTN)Size);
      if (Buffer == NULL) {
        Status = EFI_OUT_OF_RESOURCES;
      }
    }
  }

  if (!EFI_ERROR (Status)) {
    for (Offset = 0; Offset < (UINTN)Size; Offset += ReadSize) {
      ReadSize = (UINTN)Size - Offset;
      Status   = Shell->ReadFile (File, &ReadSize, Buffer + Offset);
      if (EFI_ERROR (Status)) {
        break;
      }

      if (ReadSize == 0) {
        Status = EFI_END_OF_FILE;
        break;
      }
    }
  }

  if (!EFI_ERROR (Status)) {
    Status = gBS->CalculateCrc32 (Buffer, (UINTN)Size, &Crc);
  }

  if (Buffer != NULL) {
    FreePool (Buffer);
  }

  CloseStatus = Shell->CloseFile (File);
  if (!EFI_ERROR (Status)) {
    Status = CloseStatus;
  }

  if (!EFI_ERROR (Status)) {
    Print (L"File %s size=%Lu CRC32=%08x\n", Path, Size, Crc);
  }

  return Status;
}

STATIC
EFI_STATUS
CheckGop (
  VOID
  )
{
  STATIC EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Pattern[2][3] = {
    { { 0, 0, 0, 0 }, { 0, 0, 255, 0 }, { 0, 255, 0, 0 } },
    { { 0, 0, 0, 0 }, { 255, 0, 0, 0 }, { 0, 255, 255, 0 } }
  };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL         Background = { 40, 20, 10, 0 };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL         Saved[3][3];
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL         Readback[2][3];
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  EFI_GRAPHICS_OUTPUT_PROTOCOL          *Gop;
  EFI_HANDLE                            *Handles;
  EFI_STATUS                            Status;
  EFI_STATUS                            RestoreStatus;
  UINTN                                 Count;
  UINTN                                 Index;
  UINTN                                 Size;
  UINTN                                 Y;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiGraphicsOutputProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Gop = NULL;
  for (Index = 0; Index < Count; Index++) {
    if ((Handles[Index] != gST->ConsoleOutHandle) &&
        !EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) &&
        (Gop->Mode->FrameBufferBase == HG680KD_FB_BASE)) {
      break;
    }
  }

  FreePool (Handles);
  if (Index == Count) {
    return EFI_NOT_FOUND;
  }

  Status = Gop->QueryMode (Gop, 0, &Size, &Info);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if ((Size != sizeof (*Info)) || (Gop->Mode->Mode != 0) || (Gop->Mode->MaxMode != 1) ||
      (Gop->Mode->FrameBufferSize != DISPLAY_BYTES) ||
      (Info->HorizontalResolution != DISPLAY_WIDTH) || (Info->VerticalResolution != DISPLAY_HEIGHT) ||
      (Info->PixelsPerScanLine != DISPLAY_WIDTH) || (Info->PixelFormat != PixelBlueGreenRedReserved8BitPerColor)) {
    FreePool (Info);
    return EFI_DEVICE_ERROR;
  }

  FreePool (Info);
  Print (L"GOP mode 0: 1920x1080 BGRX8888 pitch=%u FB=%08Lx bytes=%u\n",
    DISPLAY_PITCH, Gop->Mode->FrameBufferBase, DISPLAY_BYTES);
  Print (L"GOP HPLL=%08x PHY=%08x G0=%08x fetch=%08x VDP IRQ=%08x\n",
    MmioRead32 (HG680KD_CRG_BASE + 0x150), MmioRead32 (HG680KD_HDMI_PHY_BASE + 0x98),
    MmioRead32 (HG680KD_VDP_BASE + 0x8b38), MmioRead32 (HG680KD_VDP_BASE + 0x50),
    MmioRead32 (HG680KD_VDP_BASE + 0x04));
  Print (L"GOP TX video=%08x/%08x route=%08x packets=%08x/%08x encoder=%08x\n",
    MmioRead32 (HG680KD_TX_VIDEO_BASE + 0x180), MmioRead32 (HG680KD_TX_VIDEO_BASE + 0x18c),
    MmioRead32 (HG680KD_TX_VIDEO_BASE + 0x1a8), MmioRead32 (HG680KD_TX_PACKET_BASE + 0x1a4),
    MmioRead32 (HG680KD_TX_PACKET_BASE + 0x1b4), MmioRead32 (HG680KD_TX_PACKET_BASE + 0x260));

  Y = DISPLAY_HEIGHT - 3;
  Status = Gop->Blt (Gop, &Saved[0][0], EfiBltVideoToBltBuffer, 0, Y, 0, 0, 3, 3, 0);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = Gop->Blt (Gop, &Background, EfiBltVideoFill, 0, 0, 0, Y, 3, 3, 0);
  if (!EFI_ERROR (Status)) {
    Status = Gop->Blt (Gop, &Readback[0][0], EfiBltVideoToBltBuffer, 2, Y + 2, 0, 0, 1, 1, 0);
    if (!EFI_ERROR (Status) && (CompareMem (&Readback[0][0], &Background, 3) != 0)) {
      Status = EFI_DEVICE_ERROR;
    }
  }

  if (!EFI_ERROR (Status)) {
    Status = Gop->Blt (Gop, &Pattern[0][0], EfiBltBufferToVideo, 1, 0, 0, Y, 2, 2, sizeof (Pattern[0]));
  }

  if (!EFI_ERROR (Status)) {
    Status = Gop->Blt (Gop, NULL, EfiBltVideoToVideo, 0, Y, 1, Y + 1, 2, 2, 0);
  }

  if (!EFI_ERROR (Status)) {
    ZeroMem (Readback, sizeof (Readback));
    Status = Gop->Blt (Gop, &Readback[0][0], EfiBltVideoToBltBuffer, 1, Y + 1, 1, 0, 2, 2, sizeof (Readback[0]));
    if (!EFI_ERROR (Status) && (CompareMem (Readback, Pattern, sizeof (Readback)) != 0)) {
      Status = EFI_DEVICE_ERROR;
    }
  }

  RestoreStatus = Gop->Blt (Gop, &Saved[0][0], EfiBltBufferToVideo, 0, 0, 0, Y, 3, 3, 0);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return RestoreStatus;
}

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
  EFI_STATUS               RtcStatus;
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
  // Keep both timestamp samples outside the cost of rendering console output.
  Print (L"Stall start 1000000 us\n");
  Status = gRT->GetTime (&Before, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Start = GetPerformanceCounter ();
  Status = gBS->Stall (US_PER_SECOND);
  Elapsed = ElapsedUs (Start);
  RtcStatus = gRT->GetTime (&After, NULL);
  Print (L"Stall end measured=%Lu us\n", Elapsed);
  if (EFI_ERROR (Status) || (Elapsed < US_PER_SECOND) || (Elapsed > US_PER_SECOND + 2000)) {
    return EFI_DEVICE_ERROR;
  }

  if (EFI_ERROR (RtcStatus)) {
    return RtcStatus;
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

  if ((Parameters->Argc == 3) && (StrCmp (Parameters->Argv[1], L"filecrc") == 0)) {
    Status = CheckFileCrc (Shell, Parameters->Argv[2]);
  } else if (Parameters->Argc == 2) {
    Action = Parameters->Argv[1];
    if (StrCmp (Action, L"gop") == 0) {
      Status = CheckGop ();
    } else if (StrCmp (Action, L"usb") == 0) {
      Status = CheckUsb ();
    } else if ((StrCmp (Action, L"watchdog") == 0) || (StrCmp (Action, L"watchdog-irq-off") == 0)) {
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
