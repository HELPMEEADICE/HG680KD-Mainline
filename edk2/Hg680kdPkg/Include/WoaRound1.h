// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_WOA_ROUND1_H
#define HG680KD_WOA_ROUND1_H

#include <Base.h>

#define HG_WOA_PAYLOAD_BASE  0x10000000ULL
#define HG_WOA_PAYLOAD_MAX   SIZE_64MB
#define HG_WOA_MAGIC        SIGNATURE_64 ('H', 'G', 'W', 'O', 'A', 'R', '1', 0)

typedef struct {
  UINT64    Magic;
  UINT32    ImageSize;
  UINT32    ImageCrc32;
} HG_WOA_PAYLOAD;

#define HG_WOA_FILE_GUID \
  { 0xa211f28c, 0x5547, 0x49e3, { 0xb0, 0x96, 0x58, 0xb5, 0xeb, 0x41, 0x2a, 0xfe } }

#endif
