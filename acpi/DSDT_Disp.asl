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

        // Battery, read straight from the PMI632 gauge (SPMI slave 2, block 0x48). Only reads.
        Device (BAT0)
        {
            Name (_HID, EisaId ("PNP0C0A"))
            Name (_UID, 0)
            Name (_PCL, Package () { \_SB })
            Name (GAPI, 0xFFFF)     // Gauge channel, 0xFFFF = not looked up yet, 0xFFFE = not usable
            Name (LEFT, Ones)       // Charge left in mA * ms, Ones = not known yet
            Name (THEN, 0)          // Time of the last reading
            Name (FULL, 18000000000) // 5000 mAh in mA * ms

            //HWBEGIN
            OperationRegion (ARBC, SystemMemory, 0x0C400000, 0x3000)
            Field (ARBC, DWordAcc, NoLock, Preserve)
            {
                VERS, 32,
                FEAT, 32,
                Offset (0x2000),
                CMAP, 32768
            }

            // Find the bus channel of a block: slave << 8 | block
            Method (FIND, 1, Serialized)
            {
                If ((VERS >> 28) != 7) { Return (0xFFFE) }
                Local0 = CMAP
                Local2 = (FEAT & 0x7FF)
                If (Local2 > 1024) { Local2 = 1024 }
                Local1 = 0
                While (Local1 < Local2)
                {
                    Local3 = DerefOf (Local0 [(Local1 * 4) + 1])
                    Local4 = DerefOf (Local0 [(Local1 * 4) + 2])
                    If (((Local3 | (Local4 << 8)) & 0x0FFF) == Arg0) { Return (Local1) }
                    Local1++
                }
                Return (0xFFFE)
            }

            // Read up to 4 bytes: channel, register, count. Ones = failed
            Method (RDPM, 3, Serialized)
            {
                OperationRegion (OBSR, SystemMemory, (0x0C440000 + (Arg0 * 0x20)), 0x20)
                Field (OBSR, DWordAcc, NoLock, Preserve)
                {
                    OCMD, 32,
                    Offset (0x08),
                    OSTS, 32,
                    Offset (0x18),
                    ORD0, 32
                }
                OCMD = (0x08000000 | ((Arg1 & 0xFF) << 4) | (Arg2 - 1))
                Local0 = 0
                While (Local0 < 100)
                {
                    Local1 = OSTS
                    If (Local1 & 1)
                    {
                        If (Local1 & 0x0E) { Return (Ones) }
                        Return (ORD0 & ((1 << (Arg2 * 8)) - 1))
                    }
                    Stall (10)
                    Local0++
                }
                Return (Ones)
            }
            //HWEND

            Method (_STA, 0, Serialized)
            {
                If (GAPI == 0xFFFF)
                {
                    Local0 = FIND (0x0248)
                    If (Local0 < 0xFFFE)
                    {
                        // Block type 0x0D = battery gauge
                        If (RDPM (Local0, 0x04, 1) != 0x0D) { Local0 = 0xFFFE }
                    }
                    GAPI = Local0
                }
                If (GAPI == 0xFFFE) { Return (0) }
                Return (0x1F)
            }

            Method (_BIX)
            {
                Return (Package ()
                {
                    0, 1, 5000, 5000, 1, 3870, 500, 250, 0, 80000,
                    60000, 1000, 60000, 1000, 50, 50, "Ahlo 1", "1", "LION", "Bell"
                })
            }

            // Resting voltage in mV and level. Only used when the chip has no usable percentage
            Name (CURV, Package ()
            {
                3400, 0, 3600, 5, 3670, 10, 3710, 20, 3740, 30, 3762, 40, 3787, 50,
                3850, 60, 3930, 70, 4030, 80, 4140, 90, 4290, 100
            })

            Method (LEVL, 1, Serialized)
            {
                If (Arg0 <= DerefOf (CURV [0])) { Return (0) }
                Local0 = 2
                While (Local0 < SizeOf (CURV))
                {
                    Local1 = DerefOf (CURV [Local0])
                    If (Arg0 < Local1)
                    {
                        Local2 = DerefOf (CURV [Local0 - 2])
                        Local3 = DerefOf (CURV [Local0 - 1])
                        Local4 = DerefOf (CURV [Local0 + 1])
                        Return (Local3 + (((Arg0 - Local2) * (Local4 - Local3)) / (Local1 - Local2)))
                    }
                    Local0 += 2
                }
                Return (100)
            }

            Method (_BST, 0, Serialized)
            {
                Local7 = Package () { 1, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF }
                If (GAPI >= 0xFFFE) { Return (Local7) }
                // Voltage in the low half, current in the high half
                Local0 = RDPM (GAPI, 0xC0, 4)
                If (Local0 == Ones) { Return (Local7) }
                Local1 = (((Local0 & 0xFFFF) * 194637) / 1000000)
                Local2 = (Local0 >> 16)
                Local3 = 0
                If (Local2 & 0x8000)
                {
                    Local2 = (0x10000 - Local2)
                    Local3 = 1
                }
                Local2 = ((Local2 * 152588) / 1000000)
                If ((Local1 < 2500) || (Local1 > 4800)) { Return (Local7) }
                Local4 = Timer
                If (LEFT == Ones)
                {
                    // Voltage lost inside the battery, about 0.2 ohm
                    Local5 = (Local2 / 5)
                    If (Local3) { Local5 = LEVL (Local1 - Local5) }
                    Else { Local5 = LEVL (Local1 + Local5) }
                    // Android leaves its own percentage in the gauge, 255 = 100 %
                    Local6 = RDPM (GAPI, 0xBF, 1)
                    If ((Local6 != Ones) && (Local6 != 0))
                    {
                        Local6 = (((Local6 * 100) + 127) / 255)
                        // Use it unless the voltage says something completely different
                        If (((Local6 + 30) >= Local5) && (Local6 <= (Local5 + 30))) { Local5 = Local6 }
                    }
                    LEFT = (Local5 * (FULL / 100))
                }
                Else
                {
                    // Count what went in or out since the last reading. Timer counts 100 ns steps
                    Local5 = (Local2 * ((Local4 - THEN) / 10000))
                    If (Local3)
                    {
                        LEFT += Local5
                        If (LEFT > FULL) { LEFT = FULL }
                    }
                    ElseIf (Local5 >= LEFT) { LEFT = 0 }
                    Else { LEFT -= Local5 }
                }
                THEN = Local4
                If (Local3 && (Local2 > 20)) { Local7 [0] = 2 }
                // Not lower than 8 % until this is proven, so a mistake cannot make Windows shut down
                Local5 = (LEFT / 3600000)
                If (Local5 < 400) { Local5 = 400 }
                Local7 [1] = Local2
                Local7 [2] = Local5
                Local7 [3] = Local1
                Return (Local7)
            }
        }

        // USB-C port power, handled by the port driver: turns 5 V off when the hub is unplugged.
        // Bus map, read channels, and the write channels for PMI632 blocks 11, 12, 13 and 15
        Device (PRT0)
        {
            Name (_HID, "AHLO0002")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0C400000, 0x00003000)
                Memory32Fixed (ReadWrite, 0x0C440000, 0x00008000)
                Memory32Fixed (ReadWrite, 0x0C652000, 0x00004000)
            })
            Method (_STA) { Return (0x0F) }
        }

        // The screen, for the display driver. Only in the special boot image: without this device
        // Windows keeps its own basic display driver. No class code, so nothing else claims it
        Device (DSP0)
        {
            Name (_HID, "AHLO0003")
            Name (_UID, 0)
            Name (_CCA, 0)
            // The display controller. Without any resource Windows does not count this device as the
            // owner of the boot screen, and hands the driver an empty one
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0AE00000, 0x00084000)
            })
            Method (_STA) { Return (0x0F) }
        }
    }
}
