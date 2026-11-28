// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <PiPei.h>
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
#include <Library/BaseLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/HobLib.h>
#include <Library/PcdLib.h>
#include <Library/PrePiHobListPointerLib.h>
#include <Library/PrePiLib.h>
#include <Library/PrintLib.h>
#include <Library/SerialPortLib.h>

#include "../Include/PlatformMemory.h"
#include "../Include/PlatformMmio.h"
#ifdef HG680KD_WOA_ROUND1
#include "../Include/WoaRound1.h"
#endif

STATIC
VOID
WriteLine (
  IN CONST CHAR8  *Message
  )
{
  SerialPortWrite ((UINT8 *)Message, AsciiStrLen (Message));
}

VOID
EFIAPI
Hg680kdSecException (
  IN UINT64  Vector,
  IN UINT64  Esr,
  IN UINT64  Elr,
  IN UINT64  Far
  )
{
  CHAR8  Line[144];

  AsciiSPrint (Line, sizeof (Line),
    "HG680KD SEC exception: vector=%Lx ESR=%Lx ELR=%Lx FAR=%Lx\r\n",
    Vector, Esr, Elr, Far);
  WriteLine (Line);
  CpuDeadLoop ();
}

STATIC
VOID
RequireSuccess (
  IN EFI_STATUS   Status,
  IN CONST CHAR8  *Stage
  )
{
  CHAR8  Line[100];

  if (EFI_ERROR (Status)) {
    AsciiSPrint (Line, sizeof (Line), "HG680KD SEC %a failed: %r\r\n", Stage, Status);
    WriteLine (Line);
    CpuDeadLoop ();
  }
}

VOID
EFIAPI
Hg680kdSecMain (
  IN UINT64  CurrentEl,
  IN UINT64  IncomingSp,
  IN UINT64  Daif,
  IN UINT64  Sctlr
  )
{
  CONST UINT64 RamBase = FixedPcdGet64 (PcdSystemMemoryBase);
  CONST UINT64 RamSize = FixedPcdGet64 (PcdSystemMemorySize);
  CONST UINT64 FdBase = FixedPcdGet64 (PcdFdBaseAddress);
  CONST UINT64 FdSize = FixedPcdGet32 (PcdFdSize);
  CONST UINT64 FdEnd = FdBase + FdSize;
  CONST UINT64 StackSize = FixedPcdGet32 (PcdCPUCorePrimaryStackSize);
  CONST UINT64 StackBase = RamBase + RamSize - StackSize;
  #define RAM_MAP(Base, End) { Base, Base, (End) - (Base), ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK },
  #define DEVICE_MAP(Base, Size) { Base, Base, Size, ARM_MEMORY_REGION_ATTRIBUTE_DEVICE },
  ARM_MEMORY_REGION_DESCRIPTOR Map[] = {
    HG680KD_SYSTEM_MEMORY (RAM_MAP)
    RAM_MAP (FdBase, FdEnd)
    { HG680KD_FB_BASE, HG680KD_FB_BASE, HG680KD_FB_RESERVE, ARM_MEMORY_REGION_ATTRIBUTE_UNCACHED_UNBUFFERED },
    HG680KD_DEVICE_WINDOWS (DEVICE_MAP)
    { 0, 0, 0, 0 }
  };
  #undef DEVICE_MAP
  #undef RAM_MAP
  EFI_HOB_HANDOFF_INFO_TABLE  *HobList;
  CHAR8                      Line[192];

  SerialPortInitialize ();
  AsciiSPrint (Line, sizeof (Line),
    "HG680KD EDK II SEC: EL%Lu SP_in=%016Lx DAIF=%04Lx SCTLR=%016Lx CNTFRQ=%Lu\r\n",
    CurrentEl >> 2, IncomingSp, Daif, Sctlr, (UINT64)ArmReadCntFrq ());
  WriteLine (Line);
  if ((Sctlr & (BIT0 | BIT2)) != 0) {
    WriteLine ("HG680KD SEC expected MMU and data cache off at BL33 entry\r\n");
    CpuDeadLoop ();
  }

  if (CurrentEl == AARCH64_EL2) {
    ArmWriteHcr (ArmReadHcr () | ARM_HCR_TGE);
    ArmInstructionSynchronizationBarrier ();
  }

  ArmInvalidateInstructionCache ();
  ArmEnableInstructionCache ();
  InvalidateDataCacheRange ((VOID *)(UINTN)FdBase, FdSize);

  // Preserve the XIP firmware and put the HOB list just beyond it.
  HobList = HobConstructor (
              (VOID *)(UINTN)FdEnd, RamBase + RamSize - FdEnd,
              (VOID *)(UINTN)FdEnd, (VOID *)(UINTN)StackBase
              );
  PrePeiSetHobList (HobList);
  ProcessLibraryConstructorList ();

  // EFI_MEMORY_WC is Normal Non-cacheable on AArch64. EFI_MEMORY_UC would
  // make the PCI bridge's common buffers Device memory, which faults on
  // unaligned accesses to packed xHCI contexts.
  #define RAM_HOB(Base, End)                                                \
    BuildResourceDescriptorHob (                                           \
      EFI_RESOURCE_SYSTEM_MEMORY,                                          \
      EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED | \
      EFI_RESOURCE_ATTRIBUTE_TESTED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE | \
      EFI_RESOURCE_ATTRIBUTE_WRITE_COMBINEABLE,                            \
      Base, (End) - (Base)                                                  \
      );
  HG680KD_SYSTEM_MEMORY (RAM_HOB)
  #undef RAM_HOB
  #define RESERVED_HOB(Base, End)                                          \
    BuildResourceDescriptorHob (                                           \
      EFI_RESOURCE_MEMORY_RESERVED, EFI_RESOURCE_ATTRIBUTE_PRESENT, Base, (End) - (Base) \
      );
  HG680KD_UNMAPPED_DDR (RESERVED_HOB)
  #undef RESERVED_HOB
  BuildResourceDescriptorHob (
    EFI_RESOURCE_MEMORY_RESERVED,
    EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE,
    FdBase, FdSize
    );
  BuildResourceDescriptorHob (
    EFI_RESOURCE_MEMORY_RESERVED,
    EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_UNCACHEABLE,
    HG680KD_FB_BASE, HG680KD_FB_RESERVE
    );
  #define DEVICE_HOB(Base, Size)                                           \
    BuildResourceDescriptorHob (                                           \
      EFI_RESOURCE_MEMORY_MAPPED_IO,                                       \
      EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED | \
      EFI_RESOURCE_ATTRIBUTE_UNCACHEABLE, Base, Size                       \
      );
  HG680KD_DEVICE_WINDOWS (DEVICE_HOB)
  #undef DEVICE_HOB

  BuildStackHob (StackBase, StackSize);
  BuildCpuHob (ArmGetPhysicalAddressBits (), 16);
  BuildFvHob (FixedPcdGet64 (PcdFvBaseAddress), FixedPcdGet32 (PcdFvSize));

  RequireSuccess (ArmConfigureMmu (Map, NULL, NULL), "MMU");
#ifdef HG680KD_WOA_ROUND1
  CONST HG_WOA_PAYLOAD  *Payload = (CONST HG_WOA_PAYLOAD *)(UINTN)HG_WOA_PAYLOAD_BASE;
  InvalidateDataCacheRange ((VOID *)(UINTN)HG_WOA_PAYLOAD_BASE, sizeof (*Payload));
  if ((Payload->Magic == HG_WOA_MAGIC) && (Payload->ImageSize != 0) &&
      (Payload->ImageSize <= HG_WOA_PAYLOAD_MAX - sizeof (*Payload))) {
    UINTN  Length = ALIGN_VALUE (sizeof (*Payload) + Payload->ImageSize, SIZE_4KB);
    InvalidateDataCacheRange ((VOID *)(UINTN)HG_WOA_PAYLOAD_BASE, Length);
    BuildMemoryAllocationHob (HG_WOA_PAYLOAD_BASE, Length, EfiLoaderData);
    WriteLine ("HG680KD WoA Round 1: tracked EFI payload as LoaderData\r\n");
  }
#endif
  WriteLine ("HG680KD PrePi: MMU on, loading DXE firmware volume\r\n");
  RequireSuccess (DecompressFirstFv (), "decompress DXE FV");
  RequireSuccess (LoadDxeCoreFromFv (NULL, SIZE_128KB), "load DXE core");
  CpuDeadLoop ();
}
