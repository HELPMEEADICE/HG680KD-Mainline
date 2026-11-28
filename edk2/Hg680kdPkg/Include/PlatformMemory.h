// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_PLATFORM_MEMORY_H
#define HG680KD_PLATFORM_MEMORY_H

#define HG680KD_FB_BASE    0x07000000ULL
#define HG680KD_FB_RESERVE SIZE_8MB

// Half-open physical ranges for the verified 2 GiB HG680KD. Keep the fixed
// SEC arena (FD and initial stack) within the first low DDR bank.
#define HG680KD_SYSTEM_MEMORY(Range)                                  \
  Range (0x01000000ULL, FixedPcdGet64 (PcdFdBaseAddress))               \
  Range (FixedPcdGet64 (PcdFdBaseAddress) + FixedPcdGet32 (PcdFdSize),  \
         0x053e0000ULL)                                              \
  Range (0x05be0000ULL, 0x063dc000ULL)                                 \
  Range (0x063e0000ULL, HG680KD_FB_BASE)                               \
  Range (HG680KD_FB_BASE + HG680KD_FB_RESERVE, 0x08000000ULL)           \
  Range (0x08400000ULL, 0x17ff8000ULL)                                 \
  Range (0x18000000ULL, 0x7f67f000ULL)

// Leave the original handoff, logs, ATF and scanout backing unmapped at NS.
#define HG680KD_UNMAPPED_DDR(Range)       \
  Range (0x00000000ULL, 0x01000000ULL)   \
  Range (0x053e0000ULL, 0x05be0000ULL)   \
  Range (0x063dc000ULL, 0x063e0000ULL)   \
  Range (0x08000000ULL, 0x08400000ULL)   \
  Range (0x17ff8000ULL, 0x18000000ULL)   \
  Range (0x7f67f000ULL, 0x80000000ULL)

#endif
