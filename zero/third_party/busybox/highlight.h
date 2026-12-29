/* Colors for C, Lua and Python. This is not part of BusyBox.
 *
 * Licensed under GPLv2, like BusyBox. See the file LICENSE.
 */

/* Call this before asking for colors. The language depends on the end of the file's name. start
 * and end are where the text is, which must not change until the last question. */
void highlight_start(const char *filename, const char *start, const char *end);

/* The color for a character, as a number for the terminal: 31 is red, and so on. 0 means no
 * special color. The address can't be lower than that of the call before. */
char highlight_character(const char *at);
