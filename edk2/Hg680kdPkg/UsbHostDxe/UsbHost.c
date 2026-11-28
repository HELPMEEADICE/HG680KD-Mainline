// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/NonDiscoverableDeviceRegistrationLib.h>
#include <Library/TimerLib.h>

#include "../Include/PlatformMmio.h"

#define USB2_OTG_CRG           (HG680KD_CRG_BASE + 0x0b8)
#define USB2_OTG_PHY_CRG       (HG680KD_CRG_BASE + 0x0bc)
#define USB2_OTG_CLOCKS        (BIT16 | BIT8 | BIT5 | BIT4)
#define USB2_PHY0_CRG          (HG680KD_CRG_BASE + 0x368)
#define USB2_PHY1_CRG          (HG680KD_CRG_BASE + 0x280)
#define USB2_PHY_RESET         BIT0
#define USB2_PORT_RESET        BIT1
#define USB2_PHY_CLOCKS        (BIT4 | BIT5)
#define USB3_HOST_CRG          (HG680KD_CRG_BASE + 0x2d0)
#define USB3_HOST_RESET        BIT0
#define USB3_HOST_CLOCK        BIT18
#define USB3_PERI_CTRL         (HG680KD_PERI_BASE + 0x210)
#define USB3_PERI_MUX          (HG680KD_PERI_BASE + 0x220)
#define USB3_PERI_STATUS       (HG680KD_PERI_BASE + 0x870)
#define USB3_USB2_ROUTE        BIT12
#define USB3_MUX_MASK          (BIT9 | BIT8)
#define USB3_MUX_COMBO         BIT8
#define USB3_USB2_ONLY         BIT2
#define DWC3_GTXTHRCFG         0xc108
#define DWC3_GRXTHRCFG         0xc10c
#define DWC3_GCTL              0xc110
#define DWC3_PRTCAPDIR_MASK    (BIT13 | BIT12)
#define DWC3_PRTCAP_HOST       BIT12
#define DWC3_GUSB3PIPECTL0     0xc2c0
#define DWC3_PIPE_SOFT_RESET   BIT31
#define DWC3_SUSPEND_USB3_PHY  BIT17
#define XHCI_CAP_HCSPARAMS1    0x04
#define XHCI_CAP_HCCPARAMS1    0x10

STATIC
VOID
StartUsb2Phy (
  IN UINTN    Crg,
  IN UINTN    Phy,
  IN BOOLEAN  SecondPhy
  )
{
  MmioOr32 (Crg, USB2_PHY_CLOCKS | USB2_PORT_RESET | USB2_PHY_RESET);
  MicroSecondDelay (30);
  MmioAnd32 (Crg, (UINT32)~USB2_PHY_RESET);
  MicroSecondDelay (30);

  if (SecondPhy) {
    MmioOr32 (Phy + 0x14, BIT1 | BIT0);
  }

  // Keep the reset/default trim in bits 12:8, as in the Linux USB final DTS.
  MmioAndThenOr32 (Phy + 0x08, (UINT32)~(BIT18 | BIT17 | BIT16), BIT18);
  MmioAndThenOr32 (Phy, (UINT32)~0xf2f, 0x82b);
  MicroSecondDelay (600);
  MmioAnd32 (Crg, (UINT32)~USB2_PORT_RESET);
  MicroSecondDelay (30);
}

STATIC
VOID
StartOtgHost (
  VOID
  )
{
  CONST UINTN  Base = HG680KD_OTG_XHCI_BASE;

  // Follow the stock USB0 host sequence, using the PHY's default trim.
  StartUsb2Phy (USB2_OTG_PHY_CRG, HG680KD_OTG_PHY_BASE, TRUE);
  MmioOr32 (USB2_OTG_CRG, USB2_OTG_CLOCKS | USB3_HOST_RESET);
  MicroSecondDelay (30);
  MmioAnd32 (USB2_OTG_CRG, (UINT32)~USB3_HOST_RESET);
  MicroSecondDelay (30);

  MmioOr32 (Base + DWC3_GUSB3PIPECTL0, DWC3_PIPE_SOFT_RESET);
  MicroSecondDelay (200);
  MmioAndThenOr32 (Base + DWC3_GCTL, (UINT32)~DWC3_PRTCAPDIR_MASK, DWC3_PRTCAP_HOST);
  MicroSecondDelay (200);
  MmioAnd32 (Base + DWC3_GUSB3PIPECTL0, (UINT32)~(DWC3_PIPE_SOFT_RESET | DWC3_SUSPEND_USB3_PHY));
  MicroSecondDelay (200);
  MmioWrite32 (Base + DWC3_GTXTHRCFG, 0x31100000);
  MmioWrite32 (Base + DWC3_GRXTHRCFG, 0x31100000);
  MicroSecondDelay (200);
}

STATIC
EFI_STATUS
StartDedicatedHost (
  VOID
  )
{
  if ((MmioRead32 (USB3_PERI_MUX) & USB3_MUX_MASK) == USB3_MUX_COMBO) {
    if ((MmioRead32 (USB3_PERI_STATUS) & USB3_USB2_ONLY) == 0) {
      DEBUG ((DEBUG_ERROR, "HG680KD xHCI: unsupported combo PHY route\n"));
      return EFI_UNSUPPORTED;
    }

    MmioAnd32 (USB3_PERI_MUX, (UINT32)~USB3_MUX_MASK);
  }

  StartUsb2Phy (USB2_PHY0_CRG, HG680KD_USB2_PHY0_BASE, FALSE);
  StartUsb2Phy (USB2_PHY1_CRG, HG680KD_USB2_PHY1_BASE, TRUE);
  MmioOr32 (USB3_PERI_CTRL, USB3_USB2_ROUTE);

  MmioAndThenOr32 (USB3_HOST_CRG, (UINT32)~USB3_HOST_CLOCK, USB3_HOST_RESET);
  MicroSecondDelay (30);
  MmioOr32 (USB3_HOST_CRG, USB3_HOST_CLOCK);
  MicroSecondDelay (30);
  MmioAnd32 (USB3_HOST_CRG, (UINT32)~USB3_HOST_RESET);
  MicroSecondDelay (30);
  MmioAnd32 (HG680KD_XHCI_BASE + DWC3_GUSB3PIPECTL0, (UINT32)~DWC3_SUSPEND_USB3_PHY);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
RegisterXhci (
  IN UINTN  Base
  )
{
  UINT32  Capability;
  UINT32  PortCount;

  Capability = MmioRead32 (Base);
  PortCount  = MmioRead32 (Base + XHCI_CAP_HCSPARAMS1) >> 24;
  if (((Capability & 0xff) < 0x20) || ((Capability >> 16) != 0x0110) || (PortCount == 0)) {
    DEBUG ((DEBUG_ERROR, "HG680KD xHCI at %08x: unexpected capability %08x, ports=%u\n",
      (UINT32)Base, Capability, PortCount));
    return EFI_DEVICE_ERROR;
  }

  DEBUG ((DEBUG_INFO, "HG680KD xHCI at %08x: version=%04x ports=%u HCCPARAMS1=%08x non-coherent DMA\n",
    (UINT32)Base, Capability >> 16, PortCount, MmioRead32 (Base + XHCI_CAP_HCCPARAMS1)));
  return RegisterNonDiscoverableMmioDevice (
           NonDiscoverableDeviceTypeXhci,
           NonDiscoverableDeviceDmaTypeNonCoherent,
           NULL,
           NULL,
           1,
           Base,
           (UINTN)HG680KD_XHCI_SIZE
           );
}

EFI_STATUS
EFIAPI
UsbHostEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  OtgStatus;
  EFI_STATUS  HostStatus;

  StartOtgHost ();
  OtgStatus = RegisterXhci (HG680KD_OTG_XHCI_BASE);
  HostStatus = StartDedicatedHost ();
  if (!EFI_ERROR (HostStatus)) {
    HostStatus = RegisterXhci (HG680KD_XHCI_BASE);
  }

  if (EFI_ERROR (OtgStatus) || EFI_ERROR (HostStatus)) {
    DEBUG ((DEBUG_ERROR, "HG680KD USB host registration: OTG=%r dedicated=%r\n", OtgStatus, HostStatus));
  }

  return EFI_ERROR (OtgStatus) ? HostStatus : EFI_SUCCESS;
}
