/*******************************************************************************
 * roOs user linker file for x86_64 target
 *
 * Created: 29/03/2023
 *
 * Author: Alexy Torres Aurora Dugo
 *
 ******************************************************************************/

/* Entry point */
ENTRY(__user_entry)

/* Symbols */
_USER_MEMORY_START = 0x0000000000100000;
_USER_MEMORY_END   = 0x0000800000000000;

/* Memory layout */
SECTIONS
{
    . = _USER_MEMORY_START;

    /* Contains the user code */
    . = ALIGN(4K);
    .text ALIGN(4K) : AT(ADDR(.text))
    {
        _USER_START_INIT_ADDR = .;
        *(.init)
        *(.init*)
        _USER_END_INIT_ADDR = .;
        _USER_START_TEXT_ADDR = .;
        *(.text)
        *(.text*)
        _USER_END_TEXT_ADDR = .;
    }

    /* Contains the user read only data */
    . = ALIGN(4K);
    .rodata ALIGN(4K) : AT(ADDR(.rodata))
    {
        _USER_START_RO_DATA_ADDR = .;
        *(.rodata)
        *(.rodata*)
        *(.eh_frame)
        _USER_END_RO_DATA_ADDR = .;
    }

    /* Contains read-only-after-relocation (RELRO) user data */
    . = ALIGN(4K);

    . = ALIGN(4K);
    .init_array ALIGN(8) : AT(ADDR(.init_array))
    {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
        KEEP(*(.init_array .ctors))
        PROVIDE_HIDDEN(__init_array_end = .);
    }
    .fini_array ALIGN(8) : AT(ADDR(.fini_array))
    {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))
        KEEP(*(.fini_array .dtors))
        PROVIDE_HIDDEN(__fini_array_end = .);
    }
    .data.rel.ro ALIGN(8) : AT(ADDR(.data.rel.ro)) { *(.data.rel.ro .data.rel.ro.*) }
    .got ALIGN(8) : AT(ADDR(.got)) { *(.got .got.*) }

    /* Align mutable .data onto a fresh 4K page so RELRO pages are strictly RO */
    . = ALIGN(4K);

    .data ALIGN(4K) : AT(ADDR(.data))
    {
        _USER_START_RW_DATA_ADDR = .;
        _USER_START_DATA_ADDR = .;
        *(.data)
        *(.data*)
        _USER_END_DATA_ADDR = .;
    }

    .bss ALIGN(8) : AT(ADDR(.bss))
    {
        _USER_START_BSS_ADDR = .;
        *(COMMON)
        *(.bss)
        _USER_END_BSS_ADDR = .;
    }
    .tdata ALIGN(8) : AT(ADDR(.tdata))
    {
        _USER_START_TDATA_ADDR = .;
        *(.tdata)
        _USER_END_TDATA_ADDR = .;
    }
    .tbss ALIGN(8) : AT(ADDR(.tbss))
    {
        _USER_START_TBSS_ADDR = .;
        *(.tbss)
        _USER_END_TBSS_ADDR = .;
        _USER_END_RW_DATA_ADDR = .;
    }
}