// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_PLATFORM_MMIO_H
#define HG680KD_PLATFORM_MMIO_H

#define HG680KD_CRG_BASE        0xf8a22000
#define HG680KD_VDP_BASE        0xf8cc0000
#define HG680KD_TX_VIDEO_BASE   0xf8ce0800
#define HG680KD_TX_AUDIO_BASE   0xf8ce1000
#define HG680KD_TX_PACKET_BASE  0xf8ce1800
#define HG680KD_HDMI_PHY_BASE   0xf8d30000

// Device windows shared by the SEC page table and the DXE CPU I/O protocol.
#define HG680KD_DEVICE_WINDOWS(Window)                                        \
  Window (FixedPcdGet64 (PcdSerialRegisterBase), SIZE_4KB)                     \
  Window (FixedPcdGet64 (PcdGicDistributorBase), SIZE_64KB)                     \
  Window (FixedPcdGet64 (PcdGicRedistributorsBase), SIZE_512KB)                 \
  Window (FixedPcdGet32 (PcdSP805WatchdogBase), SIZE_4KB)                       \
  Window (HG680KD_CRG_BASE, SIZE_4KB)                                        \
  Window (HG680KD_VDP_BASE, SIZE_64KB)                                        \
  Window (HG680KD_TX_VIDEO_BASE & ~(SIZE_4KB - 1), SIZE_8KB)                  \
  Window (HG680KD_HDMI_PHY_BASE, SIZE_4KB)

#endif
