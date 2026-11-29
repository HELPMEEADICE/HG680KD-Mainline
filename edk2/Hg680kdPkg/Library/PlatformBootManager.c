// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Guid/SerialPortLibVendor.h>
#include <Library/BaseLib.h>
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
#include <Protocol/SimpleFileSystem.h>

#include "../Include/Hg680kdSetup.h"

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
#ifdef HG680KD_AMI_UI
    DEVICE_PATH_MESSAGING_VT_UTF8
#else
    DEVICE_PATH_MESSAGING_VT_100
#endif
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

#ifdef HG680KD_LINUX_EFISTUB
#define LINUX_IMAGE  L"\\EFI\\Linux\\Image.efi"
#define LINUX_DTB    L"\\EFI\\Linux\\hi3798mv320-fiberhome-hg680kd-arm64.dtb"

STATIC CHAR16  mLinuxOptions[] = L"dtb=" LINUX_DTB
  L" acpi=off console=tty0 console=ttyAMA0,115200n8"
  L" earlycon=pl011,mmio32,0xf8b00000 clk_ignore_unused cma=384M ro";

STATIC BOOLEAN
IsKingstonPartition (
  IN EFI_DEVICE_PATH_PROTOCOL  *Path
  )
{
  HARDDRIVE_DEVICE_PATH  *Partition;

  for (; (Path != NULL) && !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
    if ((DevicePathType (Path) == MEDIA_DEVICE_PATH) &&
        (DevicePathSubType (Path) == MEDIA_HARDDRIVE_DP) &&
        (DevicePathNodeLength (Path) == sizeof (*Partition))) {
      Partition = (HARDDRIVE_DEVICE_PATH *)Path;
      return (Partition->MBRType == MBR_TYPE_PCAT) &&
             (Partition->SignatureType == SIGNATURE_TYPE_MBR) &&
             (ReadUnaligned32 ((CONST UINT32 *)Partition->Signature) == 0x5845bfeb) &&
             (Partition->PartitionNumber == 1) && (Partition->PartitionStart == 0x800) &&
             (Partition->PartitionSize == 0x7385800);
    }
  }

  return FALSE;
}

STATIC EFI_STATUS
RegisterKingstonBootOption (
  IN CHAR16  *Description,
  IN CHAR16  *Image,
  IN CHAR16  *Companion OPTIONAL,
  IN UINT8   *Options OPTIONAL,
  IN UINT32  OptionsSize,
  IN UINTN   Order
  )
{
  EFI_STATUS                       Status;
  EFI_HANDLE                       *Handles;
  EFI_HANDLE                       Volume;
  UINTN                            Count;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *FileSystem;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  EFI_DEVICE_PATH_PROTOCOL         *Path;
  EFI_BOOT_MANAGER_LOAD_OPTION     Option;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid,
                  NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Volume = NULL;
  for (Index = 0; Index < Count; Index++) {
    if (IsKingstonPartition (DevicePathFromHandle (Handles[Index]))) {
      if (Volume != NULL) {
        FreePool (Handles);
        return EFI_NO_MAPPING;
      }

      Volume = Handles[Index];
    }
  }

  FreePool (Handles);
  if (Volume == NULL) {
    return EFI_NOT_FOUND;
  }

  Status = gBS->HandleProtocol (Volume, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&FileSystem);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = FileSystem->OpenVolume (FileSystem, &Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = Root->Open (Root, &File, Image, EFI_FILE_MODE_READ, 0);
  if (!EFI_ERROR (Status)) {
    File->Close (File);
    if (Companion != NULL) {
      Status = Root->Open (Root, &File, Companion, EFI_FILE_MODE_READ, 0);
      if (!EFI_ERROR (Status)) {
        File->Close (File);
      }
    }
  }

  Root->Close (Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Path = FileDevicePath (Volume, Image);
  if (Path == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = EfiBootManagerInitializeLoadOption (&Option, LoadOptionNumberUnassigned,
             LoadOptionTypeBoot, LOAD_OPTION_ACTIVE | LOAD_OPTION_CATEGORY_APP,
             Description, Path, Options, OptionsSize);
  FreePool (Path);
  if (!EFI_ERROR (Status)) {
    Status = EfiBootManagerAddLoadOptionVariable (&Option, Order);
    EfiBootManagerFreeLoadOption (&Option);
  }

  return Status;
}
#endif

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
#if defined (HG680KD_LINUX_EFISTUB)
  // Enter FrontPage before BDS can try the Kingston's removable-media fallback.
  PlatformBootManagerUnableToBoot ();
#elif defined (HG680KD_WOA_ROUND1)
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

STATIC VOID
BootFrontPage (
  VOID
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  FrontPage;

  if (!EFI_ERROR (EfiBootManagerGetBootManagerMenu (&FrontPage))) {
    gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_WHITE, EFI_BLUE));
    EfiBootManagerBoot (&FrontPage);
    EfiBootManagerFreeLoadOption (&FrontPage);
    gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  }
}

VOID
EFIAPI
PlatformBootManagerUnableToBoot (
  VOID
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  Shell;
  EFI_DEVICE_PATH_PROTOCOL      *ShellPath;
  EFI_STATUS                    Status;

  Status = GetFileDevicePathFromAnyFv (&mShellFile, EFI_SECTION_PE32, 0, &ShellPath);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "HG680KD BDS could not locate the built-in Shell: %r\n", Status));
    return;
  }

  Status = EfiBootManagerInitializeLoadOption (&Shell, LoadOptionNumberUnassigned,
             LoadOptionTypeBoot, LOAD_OPTION_ACTIVE,
#ifdef HG680KD_AMI_UI
             HG680KD_SHELL_BOOT_NAME,
#else
             L"UEFI Shell",
#endif
             ShellPath, NULL, 0);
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

#ifdef HG680KD_LINUX_EFISTUB
  Status = RegisterKingstonBootOption (
             HG680KD_LINUX_BOOT_NAME, LINUX_IMAGE, LINUX_DTB,
             (UINT8 *)mLinuxOptions, sizeof (mLinuxOptions), 0
             );
  DEBUG ((DEBUG_ERROR, "HG680KD Linux EFI Stub boot option: %r\n", Status));
#ifdef HG680KD_AMI_UI
  Status = RegisterKingstonBootOption (
             HG680KD_WINPE_BOOT_NAME, L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi",
             L"\\sources\\boot.wim", NULL, 0, 1
             );
  DEBUG ((DEBUG_ERROR, "HG680KD Windows ARM64 WinPE boot option: %r\n", Status));
#endif
  for (;;) {
    BootFrontPage ();
    EfiBootManagerBoot (&Shell);
  }
#else
  BootFrontPage ();
  EfiBootManagerBoot (&Shell);
  DEBUG ((DEBUG_INFO, "HG680KD Shell returned to BDS: %r. Resetting.\n", Shell.Status));
  EfiBootManagerFreeLoadOption (&Shell);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
#endif
}
