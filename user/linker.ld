OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 0x400000;
    .text : { *(.text .text.*) } :text

    . = ALIGN(0x1000);
    .rodata : {
        *(.rodata .rodata.*)

        /* Shell commands: see COMMAND() in shell/shell.h */
        . = ALIGN(8);
        commands_start = .;
        KEEP(*(.commands))
        commands_end = .;

        /* Files from an app's folder: see ../tools/apps.cpp */
        . = ALIGN(8);
        embedded_start = .;
        KEEP(*(.embedded))
        embedded_end = .;
    } :rodata

    . = ALIGN(0x1000);
    .init_array : {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
        KEEP(*(.init_array))
        PROVIDE_HIDDEN(__init_array_end = .);
    } :data
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.*) *(COMMON) } :data

    /DISCARD/ : { *(.eh_frame*) *(.note .note.*) }
}
