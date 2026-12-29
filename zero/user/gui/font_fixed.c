// The font of the text screen, for programs. The kernel already has it.

#include <stddef.h>

#include "draw.h"
#include "font.h"

const struct font font_fixed = { FONT_HEIGHT, 12, NULL, font_glyphs };
