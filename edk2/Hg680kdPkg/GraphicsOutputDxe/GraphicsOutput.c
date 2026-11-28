// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/FrameBufferBltLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/GraphicsOutput.h>

#include "../Include/PlatformMemory.h"
#include "Display.h"

#define NODE_LENGTH(Type)  { (UINT8)sizeof (Type), (UINT8)(sizeof (Type) >> 8) }

STATIC_ASSERT ((HG680KD_FB_BASE & EFI_PAGE_MASK) == 0, "G0 requires a page-aligned framebuffer");
STATIC_ASSERT ((DISPLAY_PITCH & 15) == 0, "G0 pitch is in units of 16 bytes");
STATIC_ASSERT (DISPLAY_BYTES <= HG680KD_FB_RESERVE, "G0 must fit the DDR reservation");

STATIC struct {
  VENDOR_DEVICE_PATH        Graphics;
  EFI_DEVICE_PATH_PROTOCOL  End;
} mDisplayPath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, NODE_LENGTH (VENDOR_DEVICE_PATH) },
    { 0xebeeb8a8, 0x601d, 0x4c0a, { 0xab, 0x20, 0x39, 0x61, 0x57, 0x1a, 0x06, 0xf2 } }
  },
  {
    END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE,
    NODE_LENGTH (EFI_DEVICE_PATH_PROTOCOL)
  }
};

STATIC EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  mInfo = {
  0, DISPLAY_WIDTH, DISPLAY_HEIGHT, PixelBlueGreenRedReserved8BitPerColor,
  { 0, 0, 0, 0 }, DISPLAY_WIDTH
};

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE  mMode = {
  1, MAX_UINT32, &mInfo, sizeof (mInfo), HG680KD_FB_BASE, DISPLAY_BYTES
};

STATIC FRAME_BUFFER_CONFIGURE  *mBltConfig;

STATIC
EFI_STATUS
EFIAPI
QueryMode (
  IN  EFI_GRAPHICS_OUTPUT_PROTOCOL          *This,
  IN  UINT32                                ModeNumber,
  OUT UINTN                                 *SizeOfInfo,
  OUT EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  **Info
  )
{
  if ((SizeOfInfo == NULL) || (Info == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  if (ModeNumber >= This->Mode->MaxMode) {
    return EFI_INVALID_PARAMETER;
  }

  *Info = AllocateCopyPool (sizeof (mInfo), &mInfo);
  if (*Info == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  *SizeOfInfo = sizeof (mInfo);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
SetMode (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL  *This,
  IN UINT32                        ModeNumber
  )
{
  EFI_STATUS  Status;
  VOID        *FrameBuffer;

  if (ModeNumber >= This->Mode->MaxMode) {
    return EFI_UNSUPPORTED;
  }

  FrameBuffer = (VOID *)(UINTN)HG680KD_FB_BASE;
  ZeroMem (FrameBuffer, DISPLAY_BYTES);
  WriteBackDataCacheRange (FrameBuffer, DISPLAY_BYTES);
  if (This->Mode->Mode != ModeNumber) {
    Status = Hg680kdStartDisplay ();
    if (EFI_ERROR (Status)) {
      Hg680kdMuteDisplay ();
      return Status;
    }

    This->Mode->Mode = ModeNumber;
  }

  return EFI_SUCCESS;
}

STATIC
BOOLEAN
VideoRectangleFits (
  IN UINTN  X,
  IN UINTN  Y,
  IN UINTN  Width,
  IN UINTN  Height
  )
{
  return (X < DISPLAY_WIDTH) && (Y < DISPLAY_HEIGHT) &&
         (Width <= DISPLAY_WIDTH - X) && (Height <= DISPLAY_HEIGHT - Y);
}

STATIC
BOOLEAN
BufferRectangleFits (
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Buffer,
  IN UINTN                          X,
  IN UINTN                          Y,
  IN UINTN                          Width,
  IN UINTN                          Height,
  IN UINTN                          Delta
  )
{
  UINTN  RowEnd;

  if ((Buffer == NULL) || (X > Delta / sizeof (*Buffer)) ||
      (Width > Delta / sizeof (*Buffer) - X)) {
    return FALSE;
  }

  RowEnd = (X + Width) * sizeof (*Buffer);
  if (RowEnd > MAX_UINTN - (UINTN)Buffer) {
    return FALSE;
  }

  return (Y <= MAX_UINTN - (Height - 1)) &&
         (Y + Height - 1 <= (MAX_UINTN - (UINTN)Buffer - RowEnd) / Delta);
}

STATIC
EFI_STATUS
EFIAPI
Blt (
  IN     EFI_GRAPHICS_OUTPUT_PROTOCOL       *This,
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL      *BltBuffer OPTIONAL,
  IN     EFI_GRAPHICS_OUTPUT_BLT_OPERATION  Operation,
  IN     UINTN                              SourceX,
  IN     UINTN                              SourceY,
  IN     UINTN                              DestinationX,
  IN     UINTN                              DestinationY,
  IN     UINTN                              Width,
  IN     UINTN                              Height,
  IN     UINTN                              Delta OPTIONAL
  )
{
  EFI_STATUS  Status;
  EFI_TPL     OldTpl;
  UINT8       *Destination;
  UINT8       *Source;
  UINTN       Row;
  UINTN       Index;
  UINTN       RowBytes;

  if ((Width == 0) || (Height == 0) || ((UINTN)Operation >= EfiGraphicsOutputBltOperationMax)) {
    return EFI_INVALID_PARAMETER;
  }

  if (((Operation != EfiBltVideoToBltBuffer) &&
       !VideoRectangleFits (DestinationX, DestinationY, Width, Height)) ||
      (((Operation == EfiBltVideoToBltBuffer) || (Operation == EfiBltVideoToVideo)) &&
       !VideoRectangleFits (SourceX, SourceY, Width, Height))) {
    return EFI_INVALID_PARAMETER;
  }

  RowBytes = Width * sizeof (*BltBuffer);
  if (Delta == 0) {
    Delta = RowBytes;
  }

  if (((Operation == EfiBltVideoFill) && (BltBuffer == NULL)) ||
      ((Operation == EfiBltBufferToVideo) &&
       !BufferRectangleFits (BltBuffer, SourceX, SourceY, Width, Height, Delta)) ||
      ((Operation == EfiBltVideoToBltBuffer) &&
       !BufferRectangleFits (BltBuffer, DestinationX, DestinationY, Width, Height, Delta))) {
    return EFI_INVALID_PARAMETER;
  }

  // FrameBufferBltLib uses scratch space in the configuration during a fill.
  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
  Destination = NULL;
  if (Operation != EfiBltVideoToBltBuffer) {
    Destination = (UINT8 *)(UINTN)HG680KD_FB_BASE + DestinationY * DISPLAY_PITCH +
                  DestinationX * sizeof (*BltBuffer);
  }

  if (Operation == EfiBltVideoToVideo) {
    // CopyMem handles horizontal overlap. For downward moves start at the
    // last row, including when the rectangle touches the bottom of the screen.
    Source = (UINT8 *)(UINTN)HG680KD_FB_BASE + SourceY * DISPLAY_PITCH + SourceX * sizeof (*BltBuffer);
    for (Index = 0; Index < Height; Index++) {
      Row = (DestinationY > SourceY) ? Height - 1 - Index : Index;
      CopyMem (Destination + Row * DISPLAY_PITCH, Source + Row * DISPLAY_PITCH, RowBytes);
    }

    Status = EFI_SUCCESS;
  } else {
    Status = FrameBufferBlt (mBltConfig, BltBuffer, Operation, SourceX, SourceY,
               DestinationX, DestinationY, Width, Height, Delta);
  }

  if (!EFI_ERROR (Status) && (Operation != EfiBltVideoToBltBuffer)) {
    if (RowBytes == DISPLAY_PITCH) {
      WriteBackDataCacheRange (Destination, RowBytes * Height);
    } else {
      while (Height-- != 0) {
        WriteBackDataCacheRange (Destination, RowBytes);
        Destination += DISPLAY_PITCH;
      }
    }
  }

  gBS->RestoreTPL (OldTpl);
  return Status;
}

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL  mGop = { QueryMode, SetMode, Blt, &mMode };

EFI_STATUS
EFIAPI
GraphicsOutputInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  Handle;
  UINTN       Size;
  VOID        *FrameBuffer;

  FrameBuffer = (VOID *)(UINTN)HG680KD_FB_BASE;
  Size = 0;
  Status = FrameBufferBltConfigure (FrameBuffer, &mInfo, NULL, &Size);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    return EFI_DEVICE_ERROR;
  }

  mBltConfig = AllocatePool (Size);
  if (mBltConfig == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = FrameBufferBltConfigure (FrameBuffer, &mInfo, mBltConfig, &Size);
  if (!EFI_ERROR (Status)) {
    Status = mGop.SetMode (&mGop, 0);
  }

  if (!EFI_ERROR (Status)) {
    Handle = NULL;
    Status = gBS->InstallMultipleProtocolInterfaces (
                    &Handle,
                    &gEfiDevicePathProtocolGuid, &mDisplayPath,
                    &gEfiGraphicsOutputProtocolGuid, &mGop,
                    NULL
                    );
    if (EFI_ERROR (Status)) {
      Hg680kdMuteDisplay ();
    }
  }

  if (EFI_ERROR (Status)) {
    FreePool (mBltConfig);
  }

  return Status;
}
