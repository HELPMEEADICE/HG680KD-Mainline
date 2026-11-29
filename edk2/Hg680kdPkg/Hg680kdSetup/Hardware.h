// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_SETUP_HARDWARE_H
#define HG680KD_SETUP_HARDWARE_H

VOID
SetupSensorStart (
  VOID
  );

VOID
SetupSensorStop (
  VOID
  );

VOID
SetupUpdateHardware (
  IN EFI_HII_HANDLE  HiiHandle,
  IN UINT16          Form
  );

EFI_STATUS
SetupRestoreCom4 (
  VOID
  );

#endif
