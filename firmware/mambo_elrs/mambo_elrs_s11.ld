/* Linker script for TBS Mambo Internal ELRS 3.x TX (Sector 11 @ 0x080E0000)
 *
 * Flash: ONLY Sector 11 (0x080E0000..0x080FFFFF, 128 KB).
 *        Sectors 0-2 (Bootloader), 3-7 (FreedomTX), 10 (Original Tracer) untouched.
 *        Sector 9 (0x080A0000) is used strictly for persistent ELRS config storage.
 * RAM:   Dedicated Radio SRAM (0x20015000..0x2001FFFF, 44 KB), stack top 0x20020000.
 *        .ramfunc holds self-contained SRAM Flash erase/program routines for Sector 9/11.
 */

MEMORY
{
    FLASH (rx) : ORIGIN = 0x080E0000, LENGTH = 128K
    RAM  (rwx) : ORIGIN = 0x20015000, LENGTH = 44K
}

_estack = ORIGIN(RAM) + LENGTH(RAM); /* 0x20020000 */

ENTRY(elrs_entry)

SECTIONS
{
    .text 0x080E0000 :
    {
        KEEP(*(.header))
        . = ORIGIN(FLASH) + 0x20;
        KEEP(*(.entry))
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    /* Self-contained SRAM routines (Flash config save + Sector 11 WiFi OTA flasher) */
    _siramfunc = LOADADDR(.ramfunc);
    .ramfunc :
    {
        . = ALIGN(4);
        _sramfunc = .;
        KEEP(*(.ramfunc*))
        . = ALIGN(4);
        _eramfunc = .;
    } > RAM AT > FLASH

    _sidata = LOADADDR(.data);
    .data :
    {
        . = ALIGN(4);
        _sdata = .;
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH

    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        _sbss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    /DISCARD/ :
    {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment*)
        *(.note*)
    }
}
