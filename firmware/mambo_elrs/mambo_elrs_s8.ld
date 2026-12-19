/* Linker script for TBS Mambo Internal ELRS 3.x TX (Sector 8 @ 0x08080000)
 *
 * Flash: ONLY Sector 8 (0x08080000..0x0809FFFF, 128 KB).
 *        Sectors 0-2 (Bootloader), 3-7 (FreedomTX), 10 (Original Tracer), 11 untouched.
 *        Sector 9 (0x080A0000) is used strictly for persistent ELRS config storage.
 * RAM:   Dedicated Radio SRAM (0x20015000..0x2001FFFF, 44 KB), stack top 0x20020000.
 *        .ramfunc holds self-contained SRAM Flash erase/program routines for Sector 8/9.
 */

MEMORY
{
    FLASH (rx) : ORIGIN = 0x08080000, LENGTH = 128K
    RAM  (rwx) : ORIGIN = 0x20015000, LENGTH = 44K
}

_estack = ORIGIN(RAM) + LENGTH(RAM); /* 0x20020000 */

ENTRY(elrs_entry)

SECTIONS
{
    .text 0x08080000 :
    {
        KEEP(*(.header))
        . = ORIGIN(FLASH) + 0x20;
        KEEP(*(.entry))
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    /* Self-contained SRAM routines (Flash config save + Sector 8 WiFi OTA flasher) */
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
