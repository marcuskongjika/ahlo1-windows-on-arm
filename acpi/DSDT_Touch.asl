// SPDX-License-Identifier: MPL-2.0
DefinitionBlock ("", "DSDT", 2, "QCOM  ", "SM4450  ", 1)
{
    Scope (\_SB)
    {
        Device (CPU0) { Name (_HID, "ACPI0007") Name (_UID, 0) Method (_STA) { Return (0x0F) } }
        Device (CPU1) { Name (_HID, "ACPI0007") Name (_UID, 1) Method (_STA) { Return (0x0F) } }
        Device (CPU2) { Name (_HID, "ACPI0007") Name (_UID, 2) Method (_STA) { Return (0x0F) } }
        Device (CPU3) { Name (_HID, "ACPI0007") Name (_UID, 3) Method (_STA) { Return (0x0F) } }
        Device (CPU4) { Name (_HID, "ACPI0007") Name (_UID, 4) Method (_STA) { Return (0x0F) } }
        Device (CPU5) { Name (_HID, "ACPI0007") Name (_UID, 5) Method (_STA) { Return (0x0F) } }
        Device (CPU6) { Name (_HID, "ACPI0007") Name (_UID, 6) Method (_STA) { Return (0x0F) } }
        Device (CPU7) { Name (_HID, "ACPI0007") Name (_UID, 7) Method (_STA) { Return (0x0F) } }

        Device (USB0)
        {
            Name (_HID, "PNP0D15")
            Name (_UID, 0)
            Name (_CCA, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0A600000, 0x0000D800)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0xA5 }
            })
            Method (_STA) { Return (0x0F) }
        }

        Device (SDC1)
        {
            Name (_HID, "QCOM24BF")
            Name (_UID, 0)
            Name (_CCA, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x007C4000, 0x00001000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0xA7 }
            })
            Method (_STA) { Return (0x0F) }
            Device (EMMC) { Name (_ADR, 8) Name (_RMV, 0) }
        }

        // Touch chip, driven by a custom driver. The memory is the pin registers of GPIO 0-13
        Device (TCH0)
        {
            Name (_HID, "AHLO0001")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0F100000, 0x0000E000)
            })
            Method (_STA) { Return (0x0F) }
        }
    }
}
