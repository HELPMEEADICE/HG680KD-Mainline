// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <Guid/SerialPortLibVendor.h>
#include <Library/DebugLib.h>
#include <Library/PcdLib.h>
#include <Library/PlatformBootManagerLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/DevicePath.h>

#define NODE_LENGTH(Type)  { (UINT8)sizeof (Type), (UINT8)(sizeof (Type) >> 8) }

#pragma pack (1)
STATIC struct {
  VENDOR_DEVICE_PATH        Serial;
  UART_DEVICE_PATH          Uart;
  VENDOR_DEVICE_PATH        Terminal;
  EFI_DEVICE_PATH_PROTOCOL  End;
} mSerialConsole = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, NODE_LENGTH (VENDOR_DEVICE_PATH) },
    EDKII_SERIAL_PORT_LIB_VENDOR_GUID
  },
  {
    { MESSAGING_DEVICE_PATH, MSG_UART_DP, NODE_LENGTH (UART_DEVICE_PATH) },
    0,
    FixedPcdGet64 (PcdUartDefaultBaudRate),
    FixedPcdGet8 (PcdUartDefaultDataBits),
    FixedPcdGet8 (PcdUartDefaultParity),
    FixedPcdGet8 (PcdUartDefaultStopBits)
  },
  {
    { MESSAGING_DEVICE_PATH, MSG_VENDOR_DP, NODE_LENGTH (VENDOR_DEVICE_PATH) },
    DEVICE_PATH_MESSAGING_VT_100
  },
  {
    END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE,
    NODE_LENGTH (EFI_DEVICE_PATH_PROTOCOL)
  }
};
#pragma pack ()

VOID
EFIAPI
PlatformBootManagerBeforeConsole (
  VOID
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Path;

  Path = (EFI_DEVICE_PATH_PROTOCOL *)&mSerialConsole;
  EfiBootManagerUpdateConsoleVariable (ConIn, Path, NULL);
  EfiBootManagerUpdateConsoleVariable (ConOut, Path, NULL);
  EfiBootManagerUpdateConsoleVariable (ErrOut, Path, NULL);
}

VOID
EFIAPI
PlatformBootManagerAfterConsole (
  VOID
  )
{
}

VOID
EFIAPI
PlatformBootManagerWaitCallback (
  UINT16  TimeoutRemain
  )
{
}

VOID
EFIAPI
PlatformBootManagerUnableToBoot (
  VOID
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  Shell;
  EFI_STATUS                    Status;

  Status = EfiBootManagerGetBootManagerMenu (&Shell);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "HG680KD BDS could not load the built-in Shell: %r\n", Status));
    return;
  }

  EfiBootManagerBoot (&Shell);
  DEBUG ((DEBUG_INFO, "HG680KD Shell returned to BDS: %r. Resetting.\n", Shell.Status));
  EfiBootManagerFreeLoadOption (&Shell);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}
