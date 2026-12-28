// Puts the archive with the programs and other files inside the kernel.

.section .rodata.ramdisk, "a"
.balign 4
.global ramdisk_start, ramdisk_end
ramdisk_start:
    .incbin "build/ramdisk.tar"
ramdisk_end:
