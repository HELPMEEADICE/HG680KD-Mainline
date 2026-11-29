// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_SETUP_H
#define HG680KD_SETUP_H

#define HG680KD_SETUP_FORMSET_GUID \
  { 0xa6a11a55, 0x29fb, 0x4076, { 0x8a, 0xaa, 0x98, 0x0b, 0xc8, 0x80, 0x22, 0x32 } }

#define SETUP_FORM_MAIN       1
#define SETUP_FORM_ADVANCED   2
#define SETUP_FORM_CHIPSET    3
#define SETUP_FORM_MONITOR    4
#define SETUP_FORM_BOOT       5
#define SETUP_FORM_EXIT       6

#define SETUP_BOOT_LINUX      0x101
#define SETUP_BOOT_WINPE      0x102
#define SETUP_BOOT_SHELL      0x103
#define SETUP_BOOT_MANAGER    0x104
#define SETUP_SAVE_RESET      0x105
#define SETUP_DISCARD_EXIT    0x106
#define SETUP_LAUNCH_SHELL    0x107
#define SETUP_SERIAL_DEFAULT  0x108

#ifndef VFRCOMPILE

#define HG680KD_SETUP_SESSION_GUID \
  { 0xd097811b, 0x1911, 0x493d, { 0xbb, 0xd4, 0x79, 0xd7, 0x4b, 0xe9, 0x74, 0xf1 } }

#define HG680KD_LINUX_BOOT_NAME  L"HG680KD Linux 7.3.6 (EFI Stub)"
#define HG680KD_WINPE_BOOT_NAME  L"Windows on ARM WinPE Desktop"
#define HG680KD_SHELL_BOOT_NAME  L"UEFI Built-in Shell"

// Private state for one UiApp invocation. The public HII interfaces are unchanged.
typedef struct {
  EFI_HII_HANDLE  HiiHandle;
  EFI_STRING_ID   DateToken;
  EFI_STRING_ID   TimeToken;
  UINT16          Action;
  UINT16          Form;
  UINTN           ClockField;
  BOOLEAN         ClockChanged;
  CHAR16          Status[96];
  VOID            (EFIAPI *Refresh)(IN UINT16 Form);
  EFI_STATUS      (EFIAPI *AdjustClock)(IN BOOLEAN Date, IN INTN Step);
} HG680KD_SETUP_SESSION;

#endif
#endif
