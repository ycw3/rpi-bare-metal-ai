/* Memory layout of a program. Every program starts at the same address, because
   each one has memory of its own. */

ENTRY(_start)

PHDRS
{
    code PT_LOAD FILEHDR PHDRS FLAGS(5); /* read, execute */
    data PT_LOAD FLAGS(6);               /* read, write */
}

SECTIONS
{
    /* USER_START in arch/mmu.h. The program's own list of segments comes first. */
    . = 0x40000000 + SIZEOF_HEADERS;

    .text : { *(.text .text.*) } :code
    .rodata : { *(.rodata .rodata.*) } :code

    /* The data needs a page of its own in memory, because it has other permissions, but
       not in the file. So move on by exactly one page. */
    . = . + 4096;
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.* COMMON) } :data

    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note.*) }
}
