/* Memory layout. The firmware loads kernel.img at 0x8000 and starts it there,
   so .text.boot has to come first. */

ENTRY(_start)

PHDRS
{
    code PT_LOAD FLAGS(5); /* read, execute */
    data PT_LOAD FLAGS(6); /* read, write */
}

SECTIONS
{
    . = 0x8000;
    __kernel_start = .;
    __text_start = .;

    .text : {
        KEEP(*(.text.boot))
        *(.text .text.*)
    } :code

    /* Permissions are per page, so code, constants and data each start a new one. */
    . = ALIGN(4096);
    __text_end = .;

    .rodata : { *(.rodata .rodata.*) } :code

    . = ALIGN(4096);
    __rodata_end = .;

    .data : { *(.data .data.*) } :data

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } :data

    .stack (NOLOAD) : ALIGN(8) { /* the ARM ABI wants 8-byte alignment */
        __stack_bottom = .;
        . += 16K;
        __stack_top = .;
    } :data

    __kernel_end = .;

    /* C++-style unwinding tables, which libgcc carries but nothing here uses. */
    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note.*) }
}
