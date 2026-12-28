/* Memory layout of a program. Every program starts at the same address, because
   each one has memory of its own. */

ENTRY(_start)

PHDRS
{
    code PT_LOAD FLAGS(5); /* read, execute */
    data PT_LOAD FLAGS(6); /* read, write */
}

SECTIONS
{
    . = 0x40000000; /* USER_START in arch/mmu.h */

    .text : { *(.text .text.*) } :code
    .rodata : { *(.rodata .rodata.*) } :code

    . = ALIGN(4096);
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.* COMMON) } :data

    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note.*) }
}
