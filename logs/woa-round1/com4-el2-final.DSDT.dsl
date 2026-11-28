/*
 * Intel ACPI Component Architecture
 * AML/ASL+ Disassembler version 20260408 (32-bit version)
 * Copyright (c) 2000 - 2026 Intel Corporation
 *
 * Disassembling to symbolic ASL+ operators
 *
 * Disassembly of artifacts/woa-round1/final/com4-el2-final.DSDT.aml
 *
 * Original Table Header:
 *     Signature        "DSDT"
 *     Length           0x0000017B (379)
 *     Revision         0x02
 *     Checksum         0x64
 *     OEM ID           "HG680K"
 *     OEM Table ID     "HG680KD "
 *     OEM Revision     0x00000001 (1)
 *     Compiler ID      "INTL"
 *     Compiler Version 0x20260408 (539362312)
 */
DefinitionBlock ("", "DSDT", 2, "HG680K", "HG680KD ", 0x00000001)
{
    Scope (_SB)
    {
        Device (CPU0)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, Zero)  // _UID: Unique ID
        }

        Device (CPU1)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, One)  // _UID: Unique ID
        }

        Device (CPU2)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, 0x02)  // _UID: Unique ID
        }

        Device (CPU3)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, 0x03)  // _UID: Unique ID
        }

        Device (UAR0)
        {
            Name (_HID, "ARMH0011")  // _HID: Hardware ID
            Name (_UID, Zero)  // _UID: Unique ID
            Name (_CRS, Buffer (0x17)  // _CRS: Current Resource Settings
            {
                /* 0000 */  0x86, 0x09, 0x00, 0x01, 0x00, 0x00, 0xB0, 0xF8,  // ........
                /* 0008 */  0x00, 0x10, 0x00, 0x00, 0x89, 0x06, 0x00, 0x01,  // ........
                /* 0010 */  0x01, 0x51, 0x00, 0x00, 0x00, 0x79, 0x00         // .Q...y.
            })
        }

        Device (XHC0)
        {
            Name (_HID, "HISI0320")  // _HID: Hardware ID
            Name (_CID, "PNP0D15" /* XHCI USB Controller without debug */)  // _CID: Compatible ID
            Name (_UID, Zero)  // _UID: Unique ID
            Name (_CCA, Zero)  // _CCA: Cache Coherency Attribute
            Name (_CRS, Buffer (0x17)  // _CRS: Current Resource Settings
            {
                /* 0000 */  0x86, 0x09, 0x00, 0x01, 0x00, 0x00, 0x8A, 0xF9,  // ........
                /* 0008 */  0x00, 0x00, 0x01, 0x00, 0x89, 0x06, 0x00, 0x01,  // ........
                /* 0010 */  0x01, 0x60, 0x00, 0x00, 0x00, 0x79, 0x00         // .`...y.
            })
        }

        Device (XHC1)
        {
            Name (_HID, "HISI0320")  // _HID: Hardware ID
            Name (_CID, "PNP0D15" /* XHCI USB Controller without debug */)  // _CID: Compatible ID
            Name (_UID, One)  // _UID: Unique ID
            Name (_CCA, Zero)  // _CCA: Cache Coherency Attribute
            Name (_CRS, Buffer (0x17)  // _CRS: Current Resource Settings
            {
                /* 0000 */  0x86, 0x09, 0x00, 0x01, 0x00, 0x00, 0x89, 0xF9,  // ........
                /* 0008 */  0x00, 0x00, 0x01, 0x00, 0x89, 0x06, 0x00, 0x01,  // ........
                /* 0010 */  0x01, 0x5F, 0x00, 0x00, 0x00, 0x79, 0x00         // ._...y.
            })
        }
    }
}
