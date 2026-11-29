// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <PiDxe.h>
#include <Guid/Acpi.h>
#include <Guid/NonDiscoverableDevice.h>
#include <Library/ArmLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/HiiLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/SerialIo.h>
#include <Protocol/Timer.h>
#include <Protocol/Usb2HostController.h>
#include <Protocol/WatchdogTimer.h>

#include "../Include/Hg680kdSetup.h"
#include "../Include/PlatformMmio.h"
#include "Hardware.h"

#define TSENSOR_CONTROL     (HG680KD_PMC_BASE + 0x28)
#define TSENSOR_DATA        (HG680KD_PMC_BASE + 0x30)
#define TSENSOR_CONTINUOUS  0x72
#define TSENSOR_ADC_MASK    0x3ff

#define CRG_APLL_FRAC    (HG680KD_CRG_BASE + 0x00)
#define CRG_APLL_DIV     (HG680KD_CRG_BASE + 0x04)
#define CRG_CPU_CLK      (HG680KD_CRG_BASE + 0x48)
#define APLL_FRAC_SCALE  BIT24
#define REF_HZ           24000000U

STATIC UINT32   mSensorControl;
STATIC BOOLEAN  mSensorStarted;

VOID
SetupSensorStart (
  VOID
  )
{
  if (!mSensorStarted) {
    mSensorControl = MmioRead32 (TSENSOR_CONTROL);
    if (mSensorControl != TSENSOR_CONTINUOUS) {
      MmioWrite32 (TSENSOR_CONTROL, TSENSOR_CONTINUOUS);
    }

    mSensorStarted = TRUE;
  }
}

VOID
SetupSensorStop (
  VOID
  )
{
  if (mSensorStarted) {
    if (mSensorControl != TSENSOR_CONTINUOUS) {
      MmioWrite32 (TSENSOR_CONTROL, mSensorControl);
    }

    mSensorStarted = FALSE;
  }
}

STATIC
VOID
UpdateSensor (
  IN EFI_HII_HANDLE  HiiHandle,
  IN BOOLEAN         Raw
  )
{
  CHAR16   Value[48];
  UINT32   Data[4];
  UINT32   Sum;
  UINT32   Index;
  UINT32   Low;
  UINT32   High;
  INT32    Adc;
  INT32    Tenths;
  UINT32   Magnitude;
  BOOLEAN  Valid;

  Sum   = 0;
  Valid = TRUE;
  for (Index = 0; Index < ARRAY_SIZE (Data); Index++) {
    Data[Index] = MmioRead32 (TSENSOR_DATA + Index * sizeof (UINT32));
    Low         = Data[Index] & TSENSOR_ADC_MASK;
    High        = (Data[Index] >> 16) & TSENSOR_ADC_MASK;
    Valid       = Valid && (Low > 0) && (High > 0) &&
                  (Low < TSENSOR_ADC_MASK) && (High < TSENSOR_ADC_MASK);
    Sum += Low + High;
  }

  // Use the factory nominal curve on the averaged ADC code, retaining a decimal.
  // Neither the measurement nor the display path accesses the OTP trim area.
  Adc    = (INT32)(Sum / 8);
  Tenths = ((Adc - 132) * 1650) / 808 - 400;
  if (Valid && (Tenths >= -450) && (Tenths <= 1300)) {
    Magnitude = (UINT32)(Tenths < 0 ? -Tenths : Tenths);
    UnicodeSPrint (
      Value, sizeof (Value), L"%s%u.%u %cC  (uncal.)",
      Tenths < 0 ? L"-" : L"", Magnitude / 10, Magnitude % 10, 0x00b0
      );
  } else {
    StrCpyS (Value, ARRAY_SIZE (Value), L"Sample unavailable");
  }

  HiiSetString (HiiHandle, STRING_TOKEN (STR_TEMP_VALUE), Value, NULL);
  if (Raw) {
    UnicodeSPrint (Value, sizeof (Value), L"%u / 1023", Adc);
    HiiSetString (HiiHandle, STRING_TOKEN (STR_ADC_VALUE), Value, NULL);
    UnicodeSPrint (Value, sizeof (Value), L"0x%08X / 0x%08X", Data[0], Data[1]);
    HiiSetString (HiiHandle, STRING_TOKEN (STR_RAW01_VALUE), Value, NULL);
    UnicodeSPrint (Value, sizeof (Value), L"0x%08X / 0x%08X", Data[2], Data[3]);
    HiiSetString (HiiHandle, STRING_TOKEN (STR_RAW23_VALUE), Value, NULL);
  }
}

STATIC
VOID
UpdateClockRate (
  IN EFI_HII_HANDLE  HiiHandle,
  IN BOOLEAN         Raw
  )
{
  CHAR16        Value[48];
  CONST CHAR16  *Source;
  UINT32        Mux;
  UINT32        Frac;
  UINT32        Div;
  UINT32        Divisor;
  UINT64        Multiplier;
  UINT64        Hertz;

  Mux     = MmioRead32 (CRG_CPU_CLK);
  Frac    = MmioRead32 (CRG_APLL_FRAC);
  Div     = MmioRead32 (CRG_APLL_DIV);
  Divisor = ((Frac >> 24) & 7) * ((Frac >> 28) & 7) * ((Div >> 12) & 0x3f);
  Hertz   = 0;
  Source  = L"APLL";
  if (((Mux & 0x1f) == 0) && (Divisor != 0) && ((Div & 0xfff) != 0)) {
    Multiplier = LShiftU64 (Div & 0xfff, 24);
    if ((Div & BIT25) == 0) {
      Multiplier += Frac & (APLL_FRAC_SCALE - 1);
    }

    Hertz = DivU64x64Remainder (
              MultU64x32 (Multiplier, REF_HZ),
              LShiftU64 (Divisor, 24),
              NULL
              );
  } else if ((Mux & 0x1f) == (BIT2 | BIT3)) {
    // The board's independently verified 200 MHz DVFS parking clock.
    Hertz  = 200000000;
    Source = L"safe clock";
  }

  if (Hertz != 0) {
    UnicodeSPrint (Value, sizeof (Value), L"%Lu MHz (%s)", DivU64x32 (Hertz + 500000, 1000000), Source);
  } else {
    UnicodeSPrint (Value, sizeof (Value), L"Unavailable (mux 0x%02X)", Mux & 0x1f);
  }

  HiiSetString (HiiHandle, STRING_TOKEN (STR_RATE_VALUE), Value, NULL);
  if (Raw) {
    UnicodeSPrint (Value, sizeof (Value), L"0x%08X / 0x%08X", Frac, Div);
    HiiSetString (HiiHandle, STRING_TOKEN (STR_APLL_VALUE), Value, NULL);
    UnicodeSPrint (Value, sizeof (Value), L"0x%08X", Mux);
    HiiSetString (HiiHandle, STRING_TOKEN (STR_MUX_VALUE), Value, NULL);
    Div = ArmReadCntFrq () / 1000;
    UnicodeSPrint (Value, sizeof (Value), L"%u.%03u MHz", Div / 1000, Div % 1000);
    HiiSetString (HiiHandle, STRING_TOKEN (STR_COUNTER_VALUE), Value, NULL);
  }
}

EFI_STATUS
SetupRestoreCom4 (
  VOID
  )
{
  EFI_SERIAL_IO_PROTOCOL  *Serial;
  EFI_STATUS              Status;

  Status = gBS->LocateProtocol (&gEfiSerialIoProtocolGuid, NULL, (VOID **)&Serial);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return Serial->SetAttributes (
                   Serial, 115200, Serial->Mode->ReceiveFifoDepth,
                   Serial->Mode->Timeout, NoParity, 8, OneStopBit
                   );
}

STATIC
VOID
UpdateAdvanced (
  IN EFI_HII_HANDLE  HiiHandle
  )
{
  EFI_SERIAL_IO_PROTOCOL             *Serial;
  EFI_WATCHDOG_TIMER_ARCH_PROTOCOL   *Watchdog;
  EFI_TIMER_ARCH_PROTOCOL            *Timer;
  VOID                               *Rsdp;
  CHAR16                             Value[48];
  UINT64                             Period;

  StrCpyS (Value, ARRAY_SIZE (Value), L"Unavailable");
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiSerialIoProtocolGuid, NULL, (VOID **)&Serial))) {
    UnicodeSPrint (
      Value, sizeof (Value), L"COM4 %Lu %u%c%s",
      Serial->Mode->BaudRate, Serial->Mode->DataBits,
      Serial->Mode->Parity == NoParity ? L'N' :
      Serial->Mode->Parity == EvenParity ? L'E' :
      Serial->Mode->Parity == OddParity ? L'O' :
      Serial->Mode->Parity == MarkParity ? L'M' :
      Serial->Mode->Parity == SpaceParity ? L'S' : L'?',
      Serial->Mode->StopBits == OneStopBit ? L"1" :
      Serial->Mode->StopBits == OneFiveStopBits ? L"1.5" :
      Serial->Mode->StopBits == TwoStopBits ? L"2" : L"?"
      );
  }

  HiiSetString (HiiHandle, STRING_TOKEN (STR_SERIAL_VALUE), Value, NULL);
  HiiSetString (
    HiiHandle, STRING_TOKEN (STR_ACPI_VALUE),
    EFI_ERROR (EfiGetSystemConfigurationTable (&gEfiAcpi20TableGuid, &Rsdp)) ?
    L"Unavailable" : L"Enabled - WoA Ready", NULL
    );

  StrCpyS (Value, ARRAY_SIZE (Value), L"Unavailable");
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiWatchdogTimerArchProtocolGuid, NULL, (VOID **)&Watchdog)) &&
      !EFI_ERROR (Watchdog->GetTimerPeriod (Watchdog, &Period)))
  {
    if (Period == 0) {
      StrCpyS (Value, ARRAY_SIZE (Value), L"Disarmed");
    } else {
      UnicodeSPrint (Value, sizeof (Value), L"Armed / %Lu ms", DivU64x32 (Period, 10000));
    }
  }

  HiiSetString (HiiHandle, STRING_TOKEN (STR_WATCHDOG_VALUE), Value, NULL);
  StrCpyS (Value, ARRAY_SIZE (Value), L"Unavailable");
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiTimerArchProtocolGuid, NULL, (VOID **)&Timer)) &&
      !EFI_ERROR (Timer->GetTimerPeriod (Timer, &Period)))
  {
    UnicodeSPrint (Value, sizeof (Value), L"%Lu us", DivU64x32 (Period, 10));
  }

  HiiSetString (HiiHandle, STRING_TOKEN (STR_TICK_VALUE), Value, NULL);
}

STATIC
VOID
UpdateChipset (
  IN EFI_HII_HANDLE  HiiHandle
  )
{
  NON_DISCOVERABLE_DEVICE      *Device;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  EFI_HANDLE                   *Handles;
  VOID                         *UsbHc;
  UINTN                        Count;
  UINTN                        Index;
  UINT64                       Address;
  EFI_STRING                   State;
  CHAR16                       Value[48];
  EFI_STRING_ID                Token;

  HiiSetString (HiiHandle, STRING_TOKEN (STR_OTG_VALUE), L"Not enumerated", NULL);
  HiiSetString (HiiHandle, STRING_TOKEN (STR_USB_VALUE), L"Not enumerated", NULL);
  if (!EFI_ERROR (gBS->LocateHandleBuffer (
                         ByProtocol, &gEdkiiNonDiscoverableDeviceProtocolGuid, NULL, &Count, &Handles
                         )))
  {
    for (Index = 0; Index < Count; Index++) {
      if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEdkiiNonDiscoverableDeviceProtocolGuid, (VOID **)&Device)) ||
          !CompareGuid (Device->Type, &gEdkiiNonDiscoverableXhciDeviceGuid))
      {
        continue;
      }

      Address = Device->Resources->AddrRangeMin;
      if ((Address == HG680KD_OTG_XHCI_BASE) || (Address == HG680KD_XHCI_BASE)) {
        Token = Address == HG680KD_OTG_XHCI_BASE ? STRING_TOKEN (STR_OTG_VALUE) : STRING_TOKEN (STR_USB_VALUE);
        State = EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiUsb2HcProtocolGuid, &UsbHc)) ?
                L"Detected / host driver inactive" : L"Enumerated / host ready";
        HiiSetString (HiiHandle, Token, State, NULL);
      }
    }

    FreePool (Handles);
  }

  HiiSetString (HiiHandle, STRING_TOKEN (STR_GOP_VALUE), L"Unavailable", NULL);
  HiiSetString (HiiHandle, STRING_TOKEN (STR_FB_VALUE), L"Unavailable", NULL);
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiGraphicsOutputProtocolGuid, NULL, &Count, &Handles))) {
    for (Index = 0; Index < Count; Index++) {
      if ((DevicePathFromHandle (Handles[Index]) != NULL) &&
          !EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) &&
          (Gop->Mode != NULL) && (Gop->Mode->Info != NULL))
      {
        UnicodeSPrint (
          Value, sizeof (Value), L"%ux%u @ 60 Hz",
          Gop->Mode->Info->HorizontalResolution, Gop->Mode->Info->VerticalResolution
          );
        HiiSetString (HiiHandle, STRING_TOKEN (STR_GOP_VALUE), Value, NULL);
        UnicodeSPrint (Value, sizeof (Value), L"0x%08LX", Gop->Mode->FrameBufferBase);
        HiiSetString (HiiHandle, STRING_TOKEN (STR_FB_VALUE), Value, NULL);
        break;
      }
    }

    FreePool (Handles);
  }
}

VOID
SetupUpdateHardware (
  IN EFI_HII_HANDLE  HiiHandle,
  IN UINT16          Form
  )
{
  UINTN   Stack;
  CHAR16  Value[24];

  switch (Form) {
    case SETUP_FORM_MAIN:
      __asm__ volatile ("mrs %0, SPSel" : "=r" (Stack));
      UnicodeSPrint (Value, sizeof (Value), L"EL%u%c", (UINT32)(ArmReadCurrentEL () >> 2), Stack & 1 ? L'h' : L't');
      HiiSetString (HiiHandle, STRING_TOKEN (STR_EL_VALUE), Value, NULL);
      // Also show the two live readings on Main.
      // fall through
    case SETUP_FORM_MONITOR:
      UpdateSensor (HiiHandle, Form == SETUP_FORM_MONITOR);
      UpdateClockRate (HiiHandle, Form == SETUP_FORM_MONITOR);
      break;
    case SETUP_FORM_ADVANCED:
      UpdateAdvanced (HiiHandle);
      break;
    case SETUP_FORM_CHIPSET:
      UpdateChipset (HiiHandle);
      break;
    default:
      break;
  }
}
