// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <PiDxe.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/CpuIo2.h>

#include "../Include/PlatformMemory.h"
#include "../Include/PlatformMmio.h"

#define IO_REGION(Base, Size) { Base, Size },
#define RAM_REGION(Base, End) { Base, (End) - (Base) },
STATIC CONST struct {
  UINT64  Base;
  UINT64  Size;
} mWindows[] = {
  HG680KD_SYSTEM_MEMORY (RAM_REGION)
  IO_REGION (FixedPcdGet64 (PcdFdBaseAddress), FixedPcdGet32 (PcdFdSize))
  HG680KD_DEVICE_WINDOWS (IO_REGION)
};
#undef RAM_REGION
#undef IO_REGION

STATIC
EFI_STATUS
Transfer (
  IN     EFI_CPU_IO_PROTOCOL_WIDTH  Width,
  IN     UINT64                     Address,
  IN     UINTN                      Count,
  IN OUT VOID                       *Buffer,
  IN     BOOLEAN                    Write
  )
{
  UINTN   Size;
  UINTN   AddressStride;
  UINTN   BufferStride;
  UINTN   AddressCount;
  UINTN   BufferCount;
  UINTN   Index;
  UINT64  Offset;
  UINT8   *Bytes;
  UINT64  Value;

  if (((UINT32)Width >= EfiCpuIoWidthMaximum) || (Buffer == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  if (Count == 0) {
    return EFI_SUCCESS;
  }

  Size          = 1U << (Width & 3);
  AddressStride = (Width >= EfiCpuIoWidthFifoUint8 && Width <= EfiCpuIoWidthFifoUint64) ? 0 : Size;
  BufferStride  = (Width >= EfiCpuIoWidthFillUint8) ? 0 : Size;
  AddressCount  = (AddressStride == 0) ? 1 : Count;
  BufferCount   = (BufferStride == 0) ? 1 : Count;
  if (((Address & (Size - 1)) != 0) || (BufferCount > (MAX_UINTN - (UINTN)Buffer) / Size)) {
    return EFI_UNSUPPORTED;
  }

  for (Index = 0; Index < ARRAY_SIZE (mWindows); Index++) {
    if (Address >= mWindows[Index].Base) {
      Offset = Address - mWindows[Index].Base;
      if ((Offset < mWindows[Index].Size) && (AddressCount <= (mWindows[Index].Size - Offset) / Size)) {
        break;
      }
    }
  }

  if (Index == ARRAY_SIZE (mWindows)) {
    return EFI_UNSUPPORTED;
  }

  // Keep the XIP FD read-only through this protocol, including spanning writes.
  if (Write && (Address < FixedPcdGet64 (PcdFdBaseAddress) + FixedPcdGet32 (PcdFdSize)) &&
      (Address + AddressCount * Size > FixedPcdGet64 (PcdFdBaseAddress))) {
    return EFI_WRITE_PROTECTED;
  }

  for (Bytes = Buffer; Count > 0; Count--, Address += AddressStride, Bytes += BufferStride) {
    if (Write) {
      Value = 0;
      CopyMem (&Value, Bytes, Size);
      switch (Size) {
        case 1: MmioWrite8 (Address, (UINT8)Value); break;
        case 2: MmioWrite16 (Address, (UINT16)Value); break;
        case 4: MmioWrite32 (Address, (UINT32)Value); break;
        case 8: MmioWrite64 (Address, Value); break;
      }
    } else {
      switch (Size) {
        case 1: Value = MmioRead8 (Address); break;
        case 2: Value = MmioRead16 (Address); break;
        case 4: Value = MmioRead32 (Address); break;
        default: Value = MmioRead64 (Address); break;
      }

      CopyMem (Bytes, &Value, Size);
    }
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
MemoryRead (
  IN  EFI_CPU_IO2_PROTOCOL       *This,
  IN  EFI_CPU_IO_PROTOCOL_WIDTH  Width,
  IN  UINT64                     Address,
  IN  UINTN                      Count,
  OUT VOID                       *Buffer
  )
{
  return Transfer (Width, Address, Count, Buffer, FALSE);
}

STATIC
EFI_STATUS
EFIAPI
MemoryWrite (
  IN EFI_CPU_IO2_PROTOCOL       *This,
  IN EFI_CPU_IO_PROTOCOL_WIDTH  Width,
  IN UINT64                     Address,
  IN UINTN                      Count,
  IN VOID                       *Buffer
  )
{
  return Transfer (Width, Address, Count, Buffer, TRUE);
}

STATIC
EFI_STATUS
EFIAPI
LegacyPortAccess (
  IN     EFI_CPU_IO2_PROTOCOL       *This,
  IN     EFI_CPU_IO_PROTOCOL_WIDTH  Width,
  IN     UINT64                     Address,
  IN     UINTN                      Count,
  IN OUT VOID                       *Buffer
  )
{
  return EFI_UNSUPPORTED;
}

STATIC EFI_CPU_IO2_PROTOCOL  mCpuIo = {
  { MemoryRead, MemoryWrite },
  { LegacyPortAccess, LegacyPortAccess }
};

EFI_STATUS
EFIAPI
PlatformIoInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  return gBS->InstallMultipleProtocolInterfaces (&ImageHandle, &gEfiCpuIo2ProtocolGuid, &mCpuIo, NULL);
}
