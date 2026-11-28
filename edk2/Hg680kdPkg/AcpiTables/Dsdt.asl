// SPDX-License-Identifier: BSD-2-Clause-Patent

DefinitionBlock ("", "DSDT", 2, "HG680K", "HG680KD ", 0x00000001)
{
    Scope (\_SB)
    {
        Device (CPU0)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, Zero)
        }
        Device (CPU1)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, One)
        }
        Device (CPU2)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 2)
        }
        Device (CPU3)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 3)
        }

        Device (UAR0)
        {
            Name (_HID, "ARMH0011")
            Name (_UID, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0xF8B00000, 0x00001000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 81 }
            })
        }

        Device (XHC0)
        {
            Name (_HID, "HISI0320")
            Name (_CID, "PNP0D15")
            Name (_UID, Zero)
            Name (_CCA, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0xF98A0000, 0x00010000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 96 }
            })
        }

        Device (XHC1)
        {
            Name (_HID, "HISI0320")
            Name (_CID, "PNP0D15")
            Name (_UID, One)
            Name (_CCA, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0xF9890000, 0x00010000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 95 }
            })
        }
    }
}
