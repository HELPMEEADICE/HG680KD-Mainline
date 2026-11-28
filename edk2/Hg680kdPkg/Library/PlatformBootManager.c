// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Guid/SerialPortLibVendor.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/DxeServicesLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PlatformBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/NonDiscoverableDevice.h>

#ifdef HG680KD_WOA_ROUND1
#include "../Include/WoaRound1.h"
#endif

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

STATIC struct {
  USB_CLASS_DEVICE_PATH      Class;
  EFI_DEVICE_PATH_PROTOCOL  End;
} mUsbKeyboardConsole = {
  {
    { MESSAGING_DEVICE_PATH, MSG_USB_CLASS_DP, NODE_LENGTH (USB_CLASS_DEVICE_PATH) },
    0xffff, 0xffff, 3, 1, 1 // HID boot keyboard, any vendor and product.
  },
  {
    END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE,
    NODE_LENGTH (EFI_DEVICE_PATH_PROTOCOL)
  }
};
#pragma pack ()

STATIC CONST EFI_GUID  mShellFile = {
  0x7c04a583, 0x9e3e, 0x4f1c, { 0xad, 0x65, 0xe0, 0x52, 0x68, 0xd0, 0xb4, 0xd1 }
};

VOID
EFIAPI
PlatformBootManagerBeforeConsole (
  VOID
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Path;
  EFI_HANDLE                *Handles;
  UINTN                     Count;
  UINTN                     Index;

  Path = (EFI_DEVICE_PATH_PROTOCOL *)&mSerialConsole;
  EfiBootManagerUpdateConsoleVariable (ConIn, Path, NULL);
  EfiBootManagerUpdateConsoleVariable (ConOut, Path, NULL);
  EfiBootManagerUpdateConsoleVariable (ErrOut, Path, NULL);

  Path = (EFI_DEVICE_PATH_PROTOCOL *)&mUsbKeyboardConsole;
  EfiBootManagerUpdateConsoleVariable (ConIn, Path, NULL);

  // Connect the MMIO bus before console selection so UsbKb and storage can bind.
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEdkiiNonDiscoverableDeviceProtocolGuid,
                       NULL, &Count, &Handles))) {
    gBS->SetWatchdogTimer (30, 0, 0, NULL);
    for (Index = 0; Index < Count; Index++) {
      gBS->ConnectController (Handles[Index], NULL, NULL, TRUE);
    }

    gBS->SetWatchdogTimer (0, 0, 0, NULL);
    FreePool (Handles);
  }

  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiGraphicsOutputProtocolGuid,
                       NULL, &Count, &Handles))) {
    for (Index = 0; Index < Count; Index++) {
      Path = DevicePathFromHandle (Handles[Index]);
      if (Path != NULL) {
        gBS->ConnectController (Handles[Index], NULL, NULL, TRUE);
        EfiBootManagerUpdateConsoleVariable (ConOut, Path, NULL);
      }
    }

    FreePool (Handles);
  }

  // Finish DXE before BDS launches boot options from removable media.
  EfiEventGroupSignal (&gEfiEndOfDxeEventGroupGuid);
}

VOID
EFIAPI
PlatformBootManagerAfterConsole (
  VOID
  )
{
#ifdef HG680KD_WOA_ROUND1
  CONST HG_WOA_PAYLOAD       *Payload = (CONST HG_WOA_PAYLOAD *)(UINTN)HG_WOA_PAYLOAD_BASE;
  STATIC CONST EFI_GUID      FileGuid = HG_WOA_FILE_GUID;
  EFI_DEVICE_PATH_PROTOCOL   *Path;
  EFI_HANDLE                 Image;
  EFI_STATUS                 Status;

  if (Payload->Magic != HG_WOA_MAGIC) {
    return;
  }

  Status = GetFileDevicePathFromAnyFv (&FileGuid, EFI_SECTION_PE32, 0, &Path);
  if (!EFI_ERROR (Status)) {
    Status = gBS->LoadImage (FALSE, gImageHandle, Path, NULL, 0, &Image);
    FreePool (Path);
    if (!EFI_ERROR (Status)) {
      Status = gBS->StartImage (Image, NULL, NULL);
    }
  }

  DEBUG ((DEBUG_ERROR, "HG680KD WoA Round 1 returned: %r\n", Status));
#endif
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
  EFI_BOOT_MANAGER_LOAD_OPTION  FrontPage;
  EFI_BOOT_MANAGER_LOAD_OPTION  Shell;
  EFI_DEVICE_PATH_PROTOCOL      *ShellPath;
  EFI_STATUS                    Status;

  Status = GetFileDevicePathFromAnyFv (&mShellFile, EFI_SECTION_PE32, 0, &ShellPath);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "HG680KD BDS could not locate the built-in Shell: %r\n", Status));
    return;
  }

  Status = EfiBootManagerInitializeLoadOption (&Shell, LoadOptionNumberUnassigned,
             LoadOptionTypeBoot, LOAD_OPTION_ACTIVE, L"UEFI Shell", ShellPath, NULL, 0);
  FreePool (ShellPath);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "HG680KD BDS could not initialize the Shell option: %r\n", Status));
    return;
  }

  // UiApp's Boot Manager lists the Shell. Continue from FrontPage also reaches it.
  Status = EfiBootManagerAddLoadOptionVariable (&Shell, MAX_UINTN);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "HG680KD BDS could not register the Shell option: %r\n", Status));
  }

  Status = EfiBootManagerGetBootManagerMenu (&FrontPage);
  if (!EFI_ERROR (Status)) {
    gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_WHITE, EFI_BLUE));
    EfiBootManagerBoot (&FrontPage);
    EfiBootManagerFreeLoadOption (&FrontPage);
    gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  }

  EfiBootManagerBoot (&Shell);
  DEBUG ((DEBUG_INFO, "HG680KD Shell returned to BDS: %r. Resetting.\n", Shell.Status));
  EfiBootManagerFreeLoadOption (&Shell);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}
