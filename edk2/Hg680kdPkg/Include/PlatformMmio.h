// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_PLATFORM_MMIO_H
#define HG680KD_PLATFORM_MMIO_H

#define HG680KD_PERI_BASE       0xf8a20000
#define HG680KD_CRG_BASE        0xf8a22000
#define HG680KD_PMC_BASE        0xf8a23000
#define HG680KD_VDP_BASE        0xf8cc0000
#define HG680KD_TX_VIDEO_BASE   0xf8ce0800
#define HG680KD_TX_AUDIO_BASE   0xf8ce1000
#define HG680KD_TX_PACKET_BASE  0xf8ce1800
#define HG680KD_HDMI_PHY_BASE   0xf8d30000
#define HG680KD_OTG_PHY_BASE    0xf9865000
#define HG680KD_USB2_PHY0_BASE  0xf9866000
#define HG680KD_OTG_XHCI_BASE   0xf9890000
#define HG680KD_XHCI_BASE      0xf98a0000
#define HG680KD_XHCI_SIZE      SIZE_64KB
#define HG680KD_USB2_PHY1_BASE  0xf9960000

#ifdef HG680KD_AMI_UI
#define HG680KD_SETUP_WINDOWS(Window)  Window (HG680KD_PMC_BASE, SIZE_4KB)
#else
#define HG680KD_SETUP_WINDOWS(Window)
#endif

// Device windows shared by the SEC page table and the DXE CPU I/O protocol.
#define HG680KD_DEVICE_WINDOWS(Window)                                        \
  Window (FixedPcdGet64 (PcdSerialRegisterBase), SIZE_4KB)                     \
  Window (FixedPcdGet64 (PcdGicDistributorBase), SIZE_64KB)                     \
  Window (FixedPcdGet64 (PcdGicRedistributorsBase), SIZE_512KB)                 \
  Window (FixedPcdGet32 (PcdSP805WatchdogBase), SIZE_4KB)                       \
  Window (HG680KD_CRG_BASE, SIZE_4KB)                                        \
  HG680KD_SETUP_WINDOWS (Window)                                             \
  Window (HG680KD_VDP_BASE, SIZE_64KB)                                        \
  Window (HG680KD_TX_VIDEO_BASE & ~(SIZE_4KB - 1), SIZE_8KB)                  \
  Window (HG680KD_HDMI_PHY_BASE, SIZE_4KB)                                   \
  Window (HG680KD_PERI_BASE, SIZE_4KB)                                       \
  Window (HG680KD_OTG_PHY_BASE, SIZE_4KB)                                    \
  Window (HG680KD_USB2_PHY0_BASE, SIZE_4KB)                                   \
  Window (HG680KD_OTG_XHCI_BASE, HG680KD_XHCI_SIZE)                           \
  Window (HG680KD_XHCI_BASE, HG680KD_XHCI_SIZE)                               \
  Window (HG680KD_USB2_PHY1_BASE, SIZE_4KB)

#endif
