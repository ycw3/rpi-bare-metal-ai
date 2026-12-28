// Puts the compiled programs inside the kernel, along with a list of them. The
// kernel starts everything on the list.

.macro program name, file
    .section .rodata.programs.data, "a"
    .balign 4
1:  .incbin "build/user/\file\().elf"
2:
    .section .rodata.programs.names, "a"
3:  .asciz "\name"
    .section .rodata.programs.list, "a"
    .word   3b, 1b, 2b
.endm

.section .rodata.programs.list, "a"
.balign 4
.global programs
programs:

program crash, crash
program count, count
program count, count
program hello, hello

.section .rodata.programs.list, "a"
.global programs_end
programs_end:
