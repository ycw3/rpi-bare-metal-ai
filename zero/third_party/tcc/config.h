// How TinyCC is set up for this system. In the original, its configure script writes this
// file.
#pragma once

#define TCC_VERSION "0.9.27"

// What it makes: programs for a 32-bit ARM CPU, version 6, with a floating-point unit.
// Functions get fractions in the normal registers, as in our C library.
#define TCC_TARGET_ARM
#define TCC_ARM_EABI
#define TCC_ARM_VFP
#define TCC_CPU_VERSION 6

// Where it finds things. {B} is the first of these. Some headers are in both directories for
// headers. Those of the C library come first, because they fit the others there.
#define CONFIG_TCCDIR               "/sd/lib/tcc"
#define CONFIG_TCC_SYSINCLUDEPATHS  "/sd/include:{B}/include"
#define CONFIG_TCC_LIBPATHS         "/sd/lib"
#define CONFIG_TCC_CRTPREFIX        "/sd/lib"

// There are no shared libraries. The last one leaves out the options -b and -bt, which look
// for mistakes while a program runs, because they need parts that we don't build.
#define CONFIG_TCC_STATIC
#define CONFIG_TCC_ELFINTERP "-"
#define CONFIG_TCCBOOT
