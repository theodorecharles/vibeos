ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 0x100000;

    .text : ALIGN(16)
    {
        *(.text*)
    } :text

    .rodata : ALIGN(16)
    {
        *(.rodata*)
    } :text

    .note.gnu.build-id : ALIGN(4)
    {
        /* Elf32_Nhdr followed by the four-byte GNU name, then the digest. */
        __build_digest = . + 16;
        KEEP(*(.note.gnu.build-id))
    } :text

    .data : ALIGN(16)
    {
        /* Snapshot only game-owned mutable state for Quit -> launch. */
        __doom_data_start = .;
        */doom/*.o(.data .data.*)
        __doom_data_end = .;
        *(.data*)
    } :data

    __bss_start = .;
    /* On disk, LBA 16..2047 followed by 4096..8190. BSS is cleared in RAM. */
    ASSERT(__bss_start - 0x100000 <= (2048 - 16 + 8191 - 4096) * 512,
           "Kernel loadable sections exceed the boot extents")
    .bss : ALIGN(16)
    {
        __doom_bss_start = .;
        */doom/*.o(COMMON .bss .bss.*)
        __doom_bss_end = .;
        __doom_defaults = .;
        . += __doom_data_end - __doom_data_start;
        *(COMMON)
        *(.bss*)
    } :data
    __bss_end = .;
    ASSERT(__bss_end < 0x800000, "Kernel overlaps graphics buffers")
}
