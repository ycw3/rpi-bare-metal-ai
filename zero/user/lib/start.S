// Where every program starts. The kernel has already set up its stack and zeroed
// its .bss.

.syntax unified
.arm

.text
.global _start
_start:
    bl      main
    bl      _exit                   // with main's return value, still in r0
