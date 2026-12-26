OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)
PHDRS {
    code PT_LOAD FILEHDR PHDRS FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 0x08200000 + SIZEOF_HEADERS;
    .text : {
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(8);
        __init_begin = .;
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
        KEEP(*(.init_array))
        __init_end = .;
    } :code
    . = ALIGN(4096);
    .data : { *(.data .data.*) } :data
    .bss (NOLOAD) : {
        *(.bss .bss.* COMMON)
        /* Keep the writable segment valid even for tiny diagnostics. */
        . = MAX(., 1);
    } :data
    /DISCARD/ : { *(.comment .note.* .eh_frame*) }
}
