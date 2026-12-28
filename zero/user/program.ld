/* Memory layout of a program. Every program starts at the same address, because
   each one has memory of its own. */

ENTRY(_start)

PHDRS
{
    code PT_LOAD FILEHDR PHDRS FLAGS(5); /* read, execute */
    data PT_LOAD FLAGS(6);               /* read, write */
    thread PT_TLS FLAGS(4);              /* see .tdata below */
}

SECTIONS
{
    /* USER_START in arch/mmu.h. The program's own list of segments comes first. */
    . = 0x40000000 + SIZEOF_HEADERS;

    /* .init and .fini are two functions that are put together from pieces in several
       files. The C library calls them at the start and the end. */
    .init : { KEEP(*(.init)) } :code
    .text : { *(.text .text.*) } :code
    .fini : { KEEP(*(.fini)) } :code
    .rodata : { *(.rodata .rodata.*) } :code

    /* The data needs a page of its own in memory, because it has other permissions, but
       not in the file. So move on by exactly one page. */
    . = . + 4096;

    /* Variables that every thread has a copy of: their initial values. */
    .tdata : { *(.tdata .tdata.*) } :data :thread
    .tbss : { *(.tbss .tbss.*) } :data :thread

    /* Lists of functions that the C library calls before and after main(). */
    .init_array :
    {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(.init_array .init_array.*))
        PROVIDE_HIDDEN(__init_array_end = .);
    } :data
    .fini_array :
    {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(.fini_array .fini_array.*))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } :data

    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.* COMMON) } :data

    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note.*) }
}
