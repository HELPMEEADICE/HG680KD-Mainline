// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_PLATFORM_MMIO_H
#define HG680KD_PLATFORM_MMIO_H

// Device windows shared by the SEC page table and the DXE CPU I/O protocol.
#define HG680KD_DEVICE_WINDOWS(Window)                                        \
  Window (FixedPcdGet64 (PcdSerialRegisterBase), SIZE_4KB)                     \
  Window (FixedPcdGet64 (PcdGicDistributorBase), SIZE_64KB)                     \
  Window (FixedPcdGet64 (PcdGicRedistributorsBase), SIZE_512KB)                 \
  Window (FixedPcdGet32 (PcdSP805WatchdogBase), SIZE_4KB)

#endif
