// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_TABLE_HEADER_H
#define HG680KD_TABLE_HEADER_H

#include <Base.h>
#include <IndustryStandard/Acpi65.h>

#define HG_ACPI_HEADER(Signature, Type, Revision) \
  { (Signature), sizeof (Type), (Revision), 0, \
    { 'H', 'G', '6', '8', '0', 'K' }, \
    SIGNATURE_64 ('H', 'G', '6', '8', '0', 'K', 'D', ' '), \
    1, SIGNATURE_32 ('H', 'G', 'K', 'D'), 1 }

#define HG_UART_NAME "\\_SB.UAR0"
#define HG_UART_GAS  { 0, 32, 0, 3, 0xf8b00000ULL }

#endif
