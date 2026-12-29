// How MicroPython is set up for this system. GCC and TinyCC both use this, so there is nothing
// in it that TinyCC can't compile.

// The same level as MicroPython's standard version for Unix.
#define MICROPY_CONFIG_ROM_LEVEL (MICROPY_CONFIG_ROM_LEVEL_EXTRA_FEATURES)

#define MICROPY_PY_SYS_PLATFORM "rpi-bare-metal-ai"

// Where "import" looks for modules, after the directory of the program.
#define MICROPY_PY_SYS_PATH_DEFAULT "/sd/lib/micropython"

// Finding out what is in the CPU's registers, and jumping out of functions when something goes
// wrong, usually takes assembly inside of C code. setjmp() can do both.
#define MICROPY_NLR_SETJMP    (1)
#define MICROPY_GCREGS_SETJMP (1)

// Don't turn Python into instructions for the CPU. To run them, MicroPython would use an
// instruction for the cache that programs aren't allowed to use on this CPU.
#define MICROPY_EMIT_ARM (0)

#include "variants/mpconfigvariant_common.h"

// For controlling hardware, which only the kernel can do here.
#undef MICROPY_PY_MACHINE
#undef MICROPY_PY_MACHINE_PULSE
#undef MICROPY_PY_MACHINE_PIN_BASE
#define MICROPY_PY_MACHINE (0)

// The part that runs programs can use a table with addresses of labels, which is faster. Most
// entries are the same label, and TinyCC forgets all of those but one.
#ifdef __TINYC__
#undef MICROPY_OPT_COMPUTED_GOTO
#define MICROPY_OPT_COMPUTED_GOTO (0)
#endif
