// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <Guid/Acpi.h>
#include <IndustryStandard/Acpi65.h>
#include <IndustryStandard/SmBios.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/Smbios.h>

#include "../Include/PlatformMemory.h"
#include "../Include/WoaRound1.h"

STATIC BOOLEAN
ValidAcpiTable (
  IN CONST EFI_ACPI_DESCRIPTION_HEADER  *Table
  )
{
  return (Table != NULL) && (Table->Length >= sizeof (*Table)) &&
         (Table->Length <= SIZE_4KB) && (CalculateSum8 ((CONST UINT8 *)Table, Table->Length) == 0);
}

STATIC EFI_STATUS
CheckAcpi (
  VOID
  )
{
  CONST EFI_ACPI_6_5_ROOT_SYSTEM_DESCRIPTION_POINTER   *Rsdp;
  CONST EFI_ACPI_DESCRIPTION_HEADER                   *Xsdt;
  CONST EFI_ACPI_DESCRIPTION_HEADER                   *Table;
  CONST EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE      *Fadt;
  CONST UINT8                                         *Entry;
  UINTN                                               Index;
  UINTN                                               Slot;
  UINT32                                              Seen;
  CONST UINT32                                        Signatures[] = {
    SIGNATURE_32 ('F', 'A', 'C', 'P'), SIGNATURE_32 ('A', 'P', 'I', 'C'),
    SIGNATURE_32 ('G', 'T', 'D', 'T'), SIGNATURE_32 ('S', 'P', 'C', 'R'),
    SIGNATURE_32 ('D', 'B', 'G', '2'),
  };

  if (EFI_ERROR (EfiGetSystemConfigurationTable (&gEfiAcpi20TableGuid, (VOID **)&Rsdp)) ||
      (Rsdp->Signature != EFI_ACPI_6_5_ROOT_SYSTEM_DESCRIPTION_POINTER_SIGNATURE) ||
      (Rsdp->Revision != 2) || (Rsdp->Length != sizeof (*Rsdp)) ||
      (CalculateSum8 ((CONST UINT8 *)Rsdp, 20) != 0) ||
      (CalculateSum8 ((CONST UINT8 *)Rsdp, sizeof (*Rsdp)) != 0)) {
    return EFI_COMPROMISED_DATA;
  }

  Xsdt = (CONST EFI_ACPI_DESCRIPTION_HEADER *)(UINTN)Rsdp->XsdtAddress;
  if (!ValidAcpiTable (Xsdt) || (Xsdt->Signature != SIGNATURE_32 ('X', 'S', 'D', 'T')) ||
      (Xsdt->Length != sizeof (*Xsdt) + ARRAY_SIZE (Signatures) * sizeof (UINT64))) {
    return EFI_COMPROMISED_DATA;
  }

  DEBUG ((DEBUG_INFO, "WOA1: RSDP=%p XSDT=%p length=%u\n", Rsdp, Xsdt, Xsdt->Length));
  Entry = (CONST UINT8 *)(Xsdt + 1);
  Fadt  = NULL;
  Seen  = 0;
  for (Index = 0; Index < ARRAY_SIZE (Signatures); Index++, Entry += sizeof (UINT64)) {
    Table = (CONST EFI_ACPI_DESCRIPTION_HEADER *)(UINTN)ReadUnaligned64 ((CONST UINT64 *)Entry);
    if (!ValidAcpiTable (Table)) {
      return EFI_COMPROMISED_DATA;
    }

    for (Slot = 0; Slot < ARRAY_SIZE (Signatures); Slot++) {
      if (Table->Signature == Signatures[Slot]) {
        break;
      }
    }

    if ((Slot == ARRAY_SIZE (Signatures)) || ((Seen & (1U << Slot)) != 0)) {
      return EFI_COMPROMISED_DATA;
    }

    Seen |= 1U << Slot;
    if (Slot == 0) {
      Fadt = (CONST EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE *)Table;
    }

    DEBUG ((DEBUG_INFO, "WOA1: ACPI %.4a PA=%p length=%u revision=%u checksum OK\n",
            (CONST CHAR8 *)&Table->Signature, Table, Table->Length, Table->Revision));
  }

  if ((Fadt == NULL) || (Fadt->Header.Length != sizeof (*Fadt)) ||
      ((Fadt->Flags & BIT20) == 0) || (Fadt->ArmBootArch != BIT0)) {
    return EFI_COMPROMISED_DATA;
  }

  Table = (CONST EFI_ACPI_DESCRIPTION_HEADER *)(UINTN)Fadt->XDsdt;
  if (!ValidAcpiTable (Table) || (Table->Signature != SIGNATURE_32 ('D', 'S', 'D', 'T'))) {
    return EFI_COMPROMISED_DATA;
  }

  DEBUG ((DEBUG_INFO, "WOA1: DSDT PA=%p length=%u checksum OK\n", Table, Table->Length));
  return EFI_SUCCESS;
}

STATIC VOID
SeedRuntime (
  VOID
  )
{
  EFI_TIME    Time;
  EFI_STATUS  Status;
  EFI_GUID    Guid = { 0x398251c1, 0x0236, 0x4650, { 0x97, 0x9c, 0x97, 0x1f, 0x5b, 0xa0, 0x29, 0xd4 } };
  UINT32      Marker = 0x45534257;

  Status = gRT->GetTime (&Time, NULL);
  DEBUG ((DEBUG_INFO, "WOA1: pre-EBS GetTime: %r\n", Status));
  if (!EFI_ERROR (Status)) {
    Status = gRT->SetTime (&Time);
    DEBUG ((DEBUG_INFO, "WOA1: pre-EBS SetTime: %r\n", Status));
  }

  Status = gRT->SetVariable (L"HG680KDWoaRt", &Guid,
                  EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                  sizeof (Marker), &Marker);
  DEBUG ((DEBUG_INFO, "WOA1: pre-EBS private variable seed: %r\n", Status));
}

STATIC VOID
ShowGopPattern (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL       *Gop;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL      Colors[] = {
    { 0, 0, 255, 0 }, { 0, 255, 0, 0 }, { 255, 0, 0, 0 },
    { 255, 255, 255, 0 }, { 0, 0, 0, 0 }, { 0, 255, 255, 0 },
  };
  UINTN                              Index;
  EFI_STATUS                         Status;

  Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (EFI_ERROR (Status) || (Gop->Mode->FrameBufferBase != HG680KD_FB_BASE) ||
      (Gop->Mode->FrameBufferSize != 8294400) ||
      (Gop->Mode->Info->HorizontalResolution != 1920) || (Gop->Mode->Info->VerticalResolution != 1080) ||
      (Gop->Mode->Info->PixelsPerScanLine != 1920) ||
      (Gop->Mode->Info->PixelFormat != PixelBlueGreenRedReserved8BitPerColor)) {
    DEBUG ((DEBUG_ERROR, "WOA1: expected physical GOP mode was not found\n"));
    return;
  }

  for (Index = 0; Index < ARRAY_SIZE (Colors); Index++) {
    Status = Gop->Blt (Gop, &Colors[Index], EfiBltVideoFill, 0, 0, Index * 320, 0, 320, 1080, 0);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "WOA1: GOP test pattern: %r\n", Status));
      return;
    }
  }

  DEBUG ((DEBUG_INFO, "WOA1: GOP PA=%Lx bytes=%Lu 1920x1080 BGRX pitch=7680\n",
          Gop->Mode->FrameBufferBase, (UINT64)Gop->Mode->FrameBufferSize));
}

STATIC EFI_STATUS
PublishSmbios (
  VOID
  )
{
  EFI_SMBIOS_PROTOCOL  *Smbios;
  EFI_SMBIOS_HANDLE    Handle;
  EFI_STATUS           Status;
  #pragma pack(1)
  struct {
    SMBIOS_TABLE_TYPE0  Record;
    CHAR8              Strings[sizeof ("HG680KD RAM EDK II\0WoA Round 1\0")];
  } Bios = {
    .Record = {
      .Hdr = { EFI_SMBIOS_TYPE_BIOS_INFORMATION, sizeof (SMBIOS_TABLE_TYPE0), 0 },
      .Vendor = 1, .BiosVersion = 2,
    },
    .Strings = "HG680KD RAM EDK II\0WoA Round 1\0",
  };
  struct {
    SMBIOS_TABLE_TYPE1  Record;
    CHAR8              Strings[sizeof ("FiberHome\0HG680KD\0")];
  } System = {
    .Record = {
      .Hdr = { EFI_SMBIOS_TYPE_SYSTEM_INFORMATION, sizeof (SMBIOS_TABLE_TYPE1), 0 },
      .Manufacturer = 1, .ProductName = 2,
    },
    .Strings = "FiberHome\0HG680KD\0",
  };
  #pragma pack()

  Status = gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Smbios);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Handle = SMBIOS_HANDLE_PI_RESERVED;
  Status = Smbios->Add (Smbios, NULL, &Handle, &Bios.Record.Hdr);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Handle = SMBIOS_HANDLE_PI_RESERVED;
  return Smbios->Add (Smbios, NULL, &Handle, &System.Record.Hdr);
}

EFI_STATUS
EFIAPI
WoaRound1 (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  STATIC CHAR16              CommandLine[] = L"acpi=force console=ttyAMA0,115200n8 "
    L"earlycon=pl011,mmio32,0xf8b00000 efi=debug nokaslr rdinit=/init";
  CONST HG_WOA_PAYLOAD       *Payload = (CONST HG_WOA_PAYLOAD *)(UINTN)HG_WOA_PAYLOAD_BASE;
  EFI_LOADED_IMAGE_PROTOCOL  *Loaded;
  EFI_HANDLE                 Linux;
  EFI_STATUS                 Status;
  UINT32                     Crc32;

  if ((Payload->Magic != HG_WOA_MAGIC) || (Payload->ImageSize == 0) ||
      (Payload->ImageSize > HG_WOA_PAYLOAD_MAX - sizeof (*Payload))) {
    return EFI_NOT_FOUND;
  }

  Status = gBS->CalculateCrc32 ((VOID *)(Payload + 1), Payload->ImageSize, &Crc32);
  if (EFI_ERROR (Status) || (Crc32 != Payload->ImageCrc32)) {
    return EFI_COMPROMISED_DATA;
  }

  Status = CheckAcpi ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "WOA1: incomplete or invalid ACPI table set: %r\n", Status));
    return Status;
  }

  Status = PublishSmbios ();
  DEBUG ((DEBUG_INFO, "WOA1: SMBIOS BIOS and system records: %r\n", Status));
  SeedRuntime ();
  Status = gBS->LoadImage (FALSE, ImageHandle, NULL, (VOID *)(Payload + 1), Payload->ImageSize, &Linux);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->HandleProtocol (Linux, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR (Status)) {
    gBS->UnloadImage (Linux);
    return Status;
  }

  Loaded->LoadOptions     = CommandLine;
  Loaded->LoadOptionsSize = sizeof (CommandLine);
  ShowGopPattern ();
  DEBUG ((DEBUG_INFO, "WOA1: EFI stub: %u bytes CRC32=%08x\n", Payload->ImageSize, Crc32));
  return gBS->StartImage (Linux, NULL, NULL);
}
