// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <Uefi.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>

#include "../Include/PlatformMemory.h"
#include "../Include/PlatformMmio.h"
#include "Display.h"

#define CRG(Reg)    (HG680KD_CRG_BASE + (Reg))
#define PHY(Reg)    (HG680KD_HDMI_PHY_BASE + (Reg))
#define VDP(Reg)    (HG680KD_VDP_BASE + (Reg))
#define VIDEO(Reg)  (HG680KD_TX_VIDEO_BASE + (Reg))
#define AUDIO(Reg)  (HG680KD_TX_AUDIO_BASE + (Reg))
#define PACKET(Reg) (HG680KD_TX_PACKET_BASE + (Reg))

#define BITS(High, Low)  ((MAX_UINT32 >> (31 - (High))) & (MAX_UINT32 << (Low)))

#define HPLL_PD      BIT20
#define HPLL_LOCK    BIT3
#define PHY_PLL_PD   BIT20
#define PHY_PLL_LOCK BIT20
#define PHY_DRIVERS  BITS (8, 5)
#define PHY_OUTPUT   (BITS (3, 0) | PHY_DRIVERS | BITS (18, 11))
#define DHD_CONTROL  VDP (0xc200)
#define DHD_ENABLE   BIT31
#define DHD_UPDATE   BIT0
#define LAYER_ENABLE BIT31
#define RASTER_SIZE  (((DISPLAY_HEIGHT - 1) << 16) | (DISPLAY_WIDTH - 1))

#define H_TOTAL  2200U
#define V_TOTAL  1125U
#define H_FRONT  88U
#define V_FRONT  4U
#define H_SYNC   44U
#define V_SYNC   5U
#define PIXEL_KHZ 148500U

STATIC
VOID
Update (
  IN UINTN   Address,
  IN UINT32  Mask,
  IN UINT32  Value
  )
{
  MmioAndThenOr32 (Address, ~Mask, Value);
}

STATIC
EFI_STATUS
WaitFor (
  IN UINTN        Address,
  IN UINT32       Mask,
  IN UINT32       Value,
  IN UINTN        PollUs,
  IN UINTN        TimeoutUs,
  IN CONST CHAR8  *Stage
  )
{
  UINT32  Current;
  UINTN   Waited;

  for (Waited = 0; ; Waited += PollUs) {
    Current = MmioRead32 (Address);
    if ((Current & Mask) == Value) {
      return EFI_SUCCESS;
    }

    if (Waited >= TimeoutUs) {
      DEBUG ((DEBUG_ERROR, "HG680KD GOP %a timeout: %08x (expected %08x/%08x)\n",
        Stage, Current, Value, Mask));
      return EFI_TIMEOUT;
    }

    MicroSecondDelay (PollUs);
  }
}

VOID
Hg680kdMuteDisplay (
  VOID
  )
{
  Update (AUDIO (0x00), BIT1, BIT1);
  Update (PACKET (0x20c), BIT1 | BIT0, BIT0); // AVMUTE
  Update (PACKET (0x1b8), BIT1 | BIT0, BIT1 | BIT0);
  MicroSecondDelay (40000);
  Update (PACKET (0x1a4), BIT1 | BIT0, 0); // AVI
  Update (PACKET (0x1ac), BIT1 | BIT0, 0); // Audio InfoFrame
  Update (PACKET (0x1b4), BIT1 | BIT0, 0); // DRM InfoFrame
  Update (AUDIO (0x40), BIT0, 0);         // Audio clock regeneration
  Update (PHY (0x64), PHY_OUTPUT, PHY_OUTPUT);
}

STATIC
EFI_STATUS
ConfigureClocks (
  VOID
  )
{
  EFI_STATUS  Status;

  Update (PHY (0x64), PHY_PLL_PD, PHY_PLL_PD);
  Status = WaitFor (PHY (0x98), PHY_PLL_LOCK, 0, 10, 3000, "PHY unlock");
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Update (CRG (0x110), BITS (5, 4) | BIT0, BITS (5, 4));
  Update (CRG (0x10c), BIT16, 0);
  Update (CRG (0x0d8), BIT16 | BITS (19, 18), BIT16);
  Update (CRG (0x2c), HPLL_PD, HPLL_PD);
  Status = WaitFor (CRG (0x150), HPLL_LOCK, 0, 10, 3000, "HPLL unlock");
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Update (CRG (0x28), BITS (30, 0), 0x11800000);
  Update (CRG (0x2c), BITS (27, 0), 0x00001031);
  Status = WaitFor (CRG (0x150), HPLL_LOCK, HPLL_LOCK, 10, 20000, "HPLL lock");
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Update (CRG (0x34c), BITS (28, 24), BIT24);
  Update (CRG (0x10c), BITS (13, 10) | BIT16, (9U << 10) | BIT16);
  Update (CRG (0x110), BITS (8, 6) | BITS (5, 4) | BIT0, BIT6 | BIT0);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
ConfigurePhy (
  VOID
  )
{
  Update (PHY (0x64), BITS (10, 9) | BITS (22, 19) | PHY_OUTPUT, BIT21 | PHY_OUTPUT);
  Update (PHY (0x10), BIT0, BIT0);
  Update (PHY (0x10), BIT0, 0);
  MicroSecondDelay (1000);

  // 1/10 TMDS clock pattern and the validated MV320 EC 148.5 MHz drive row.
  Update (PHY (0x50), BITS (18, 9), 0x3e00);
  Update (PHY (0x54), BITS (29, 0), 0x01f07c1f);
  Update (PHY (0xb0), BIT27 | BIT24 | BITS (23, 0), 0x00640000);
  Update (PHY (0xb8), BITS (23, 0), 0);
  Update (PHY (0x90), BITS (19, 0), 0);
  Update (PHY (0x8c), BIT19 | BITS (17, 14) | BITS (11, 5), (9U << 14) | (0x35U << 5));
  Update (PHY (0xb0), BIT24, BIT24);
  Update (PHY (0x68), BITS (23, 0), 0x0075d75d);
  Update (PHY (0x6c), BITS (17, 0), 0);
  Update (PHY (0x70), BITS (11, 0), 0);
  Update (PHY (0x74), BITS (17, 6), 0x0002da00);
  MmioWrite32 (PHY (0x78), 0x20202060);
  return WaitFor (PHY (0x98), PHY_PLL_LOCK, PHY_PLL_LOCK, 10, 20000, "PHY lock");
}

STATIC
VOID
ConfigureScanout (
  VOID
  )
{
  // DHD0 back-porch count includes the sync pulse. Counters are zero based.
  MmioWrite32 (VDP (0xc208), ((V_TOTAL - DISPLAY_HEIGHT - V_FRONT - 1) << 16) | (DISPLAY_HEIGHT - 1));
  Update (VDP (0xc20c), BITS (15, 0), V_FRONT - 1);
  MmioWrite32 (VDP (0xc210), ((H_TOTAL - DISPLAY_WIDTH - H_FRONT - 1) << 16) | (DISPLAY_WIDTH - 1));
  Update (VDP (0xc214), BITS (15, 0), H_FRONT - 1);
  Update (VDP (0xc220), BITS (23, 0), ((V_SYNC - 1) << 16) | (H_SYNC - 1));
  Update (VDP (0xc228), BITS (12, 0), 12);
  Update (VDP (0xc004), BITS (14, 13), BIT13);
  Update (VDP (0xc600), BIT6, BIT6);
  Update (VDP (0xd500), BIT0, 0); // GDM RGB to YUV bypass.

  // Disable inherited video layers and route only GP0 to the HD0 mixer.
  Update (VDP (0x2000), LAYER_ENABLE, 0);
  MmioWrite32 (VDP (0x2004), 1);
  Update (VDP (0x4000), LAYER_ENABLE, 0);
  MmioWrite32 (VDP (0x4004), 1);
  MmioWrite32 (VDP (0x0200), 0x04010040);
  Update (VDP (0x0208), BITS (7, 0), 2);

  // GP0 unity scaling, G0 linear DMA and opaque XRGB8888.
  MmioWrite32 (VDP (0x680c), RASTER_SIZE);
  MmioWrite32 (VDP (0x6810), RASTER_SIZE);
  MmioWrite32 (VDP (0x6824), (DISPLAY_HEIGHT << 16) | DISPLAY_WIDTH);
  MmioWrite32 (VDP (0x6880), 0);
  MmioWrite32 (VDP (0x6884), RASTER_SIZE);
  MmioWrite32 (VDP (0x6888), 0);
  MmioWrite32 (VDP (0x688c), RASTER_SIZE);
  MmioWrite32 (VDP (0x689c), RASTER_SIZE);
  Update (VDP (0x6908), BITS (7, 0), 1);
  MmioWrite32 (VDP (0x6a00), BIT16 | (DISPLAY_WIDTH - 1));
  MmioWrite32 (VDP (0x6a04), BIT20);
  MmioWrite32 (VDP (0x6a10), DISPLAY_HEIGHT - 1);
  MmioWrite32 (VDP (0x6a14), BIT12);
  MmioWrite32 (VDP (0x6a18), 0);
  MmioWrite32 (VDP (0x6804), 1);

  Update (VDP (0xe000), BIT0, BIT0); // VDP global SMMU bypass.
  Update (VDP (0x8a20), BIT0, BIT0); // G0 fetch SMMU bypass.
  Update (VDP (0x8a08), BIT10 | BIT1 | BIT0, BIT0); // Ignore pixel alpha.
  MmioWrite32 (VDP (0x8a40), 0x68);
  MmioWrite32 (VDP (0x8a44), RASTER_SIZE);
  MmioWrite32 (VDP (0x8a48), 0);
  MmioWrite32 (VDP (0x8a4c), RASTER_SIZE);
  MmioWrite32 (VDP (0x8a50), 0);
  MmioWrite32 (VDP (0x8a54), (UINT32)HG680KD_FB_BASE);
  MmioWrite32 (VDP (0x8a60), DISPLAY_PITCH / 16);
  MmioWrite32 (VDP (0x500c), RASTER_SIZE);
  MmioWrite32 (VDP (0x5080), 0);
  MmioWrite32 (VDP (0x5084), RASTER_SIZE);
  MmioWrite32 (VDP (0x5088), 0);
  MmioWrite32 (VDP (0x508c), RASTER_SIZE);
  MmioWrite32 (VDP (0x509c), RASTER_SIZE);
  Update (VDP (0x5000), LAYER_ENABLE | BITS (7, 0), LAYER_ENABLE | 0xff);
  MmioWrite32 (VDP (0x5004), 1);
}

STATIC
VOID
ConfigureTx (
  VOID
  )
{
  UINTN  Offset;

  Update (VIDEO (0x134), BITS (11, 0), 0x440);
  Update (VIDEO (0x180), BITS (3, 0), BIT3);             // 8 bpc, RGB
  Update (VIDEO (0x18c), BIT10 | BIT0, 0);              // no 4:2:0 divider
  Update (VIDEO (0x1a8), BITS (28, 21) | BITS (8, 0), 0x11); // RGB lane order
  Update (PACKET (0x00), BIT16 | BITS (1, 0), 0);
  Update (PACKET (0x208), BITS (1, 0), 3);              // HDMI, GCP CD enabled
  Update (PACKET (0x260), BIT5 | BIT2 | BIT1 | BIT0, 0); // legacy TMDS

  // AVI v2, RGB limited (BT.709), 16:9 underscan, VIC 16, checksum b9.
  MmioWrite32 (PACKET (0x18), 0x000d0282);
  MmioWrite32 (PACKET (0x1c), 0x04a002b9);
  MmioWrite32 (PACKET (0x20), 0x00000010);
  for (Offset = 0x24; Offset <= 0x38; Offset += 4) {
    MmioWrite32 (PACKET (Offset), 0);
  }

  // DRM InfoFrame v1, EOTF 0 (traditional gamma SDR), checksum 5e.
  MmioWrite32 (PACKET (0xa8), 0x001a0187);
  MmioWrite32 (PACKET (0xac), 0x0000005e);
  for (Offset = 0xb0; Offset <= 0xc8; Offset += 4) {
    MmioWrite32 (PACKET (Offset), 0);
  }
}

EFI_STATUS
Hg680kdStartDisplay (
  VOID
  )
{
  EFI_STATUS  Status;
  UINT32      PixelKHz;
  UINT32      TmdsKHz;

  Hg680kdMuteDisplay ();
  MmioWrite32 (VDP (0x000c), 0); // Polling only, no VDP IRQ handler in UEFI.
  if ((MmioRead32 (DHD_CONTROL) & DHD_ENABLE) != 0) {
    Status = WaitFor (VDP (0xc2a0), BIT1, BIT1, 30, 45000, "DHD0 blank");
    if (EFI_ERROR (Status)) {
      return Status;
    }

    Update (DHD_CONTROL, DHD_ENABLE | DHD_UPDATE, DHD_UPDATE);
    Status = WaitFor (DHD_CONTROL, DHD_UPDATE, 0, 100, 80000, "DHD0 stop");
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  Status = ConfigureClocks ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = ConfigurePhy ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ConfigureScanout ();
  ConfigureTx ();
  Update (DHD_CONTROL, DHD_ENABLE | BIT4 | DHD_UPDATE, DHD_ENABLE | BIT4 | DHD_UPDATE);
  Status = WaitFor (PACKET (0x04), BIT0, BIT0, 1000, 180000, "TX sync");
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = WaitFor (VIDEO (0xc0), BITS (25, 0), (H_TOTAL << 13) | DISPLAY_WIDTH, 1000, 180000, "horizontal timing");
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = WaitFor (VIDEO (0xc4), BITS (25, 0), (V_TOTAL << 13) | DISPLAY_HEIGHT, 1000, 180000, "vertical timing");
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = WaitFor (VDP (0x8b38), MAX_UINT32, (UINT32)HG680KD_FB_BASE, 100, 50000, "G0 address latch");
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Update (PHY (0x64), PHY_OUTPUT, PHY_DRIVERS | BIT11);
  // Give both independently latched detectors time to settle before unmuting.
  Update (VIDEO (0xb8), BIT8, 0);
  MicroSecondDelay (2000);
  Update (VIDEO (0xb8), BIT8, BIT8);
  MicroSecondDelay (20000);
  PixelKHz = MmioRead32 (VIDEO (0xc8));
  TmdsKHz = MmioRead32 (VIDEO (0xcc));
  Update (VIDEO (0xb8), BIT8, 0);
  if ((PixelKHz < PIXEL_KHZ - 8) || (PixelKHz > PIXEL_KHZ + 8) ||
      (TmdsKHz < PIXEL_KHZ - 8) || (TmdsKHz > PIXEL_KHZ + 8)) {
    DEBUG ((DEBUG_ERROR, "HG680KD GOP unexpected clocks: pixel=%u kHz TMDS=%u kHz\n", PixelKHz, TmdsKHz));
    return EFI_DEVICE_ERROR;
  }

  Update (PACKET (0x1a4), BITS (1, 0), 3);
  Update (PACKET (0x1b4), BITS (1, 0), 3);
  Update (PACKET (0x20c), BITS (1, 0), BIT1); // clear AVMUTE
  DEBUG ((DEBUG_INFO, "HG680KD GOP 1920x1080 RGB8 SDR: pixel=%u kHz TMDS=%u kHz G0=%08x\n",
    PixelKHz, TmdsKHz, (UINT32)HG680KD_FB_BASE));
  return EFI_SUCCESS;
}
