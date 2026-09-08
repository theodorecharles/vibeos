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

    .data : ALIGN(16)
    {
        *(.data*)
    } :data

    __bss_start = .;
    .bss : ALIGN(16)
    {
        *(COMMON)
        *(.bss*)
    } :data
    __bss_end = .;
    ASSERT(__bss_end < 0x800000, "Kernel overlaps graphics buffers")
}
