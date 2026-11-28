// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_DISPLAY_H
#define HG680KD_DISPLAY_H

#define DISPLAY_WIDTH   1920U
#define DISPLAY_HEIGHT  1080U
#define DISPLAY_PITCH   (DISPLAY_WIDTH * 4U)
#define DISPLAY_BYTES   (DISPLAY_PITCH * DISPLAY_HEIGHT)

EFI_STATUS
Hg680kdStartDisplay (
  VOID
  );

VOID
Hg680kdMuteDisplay (
  VOID
  );

#endif
