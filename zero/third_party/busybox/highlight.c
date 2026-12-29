/* Colors for C, Lua and Python. This is not part of BusyBox.
 *
 * It cuts the text into pieces, such as a word, a number or a comment, from the start of the file
 * up to where vi needs the colors. That happens each time that vi draws. It's fast enough, and
 * there is nothing to remember, so nothing can be wrong after a change.
 *
 * Licensed under GPLv2, like BusyBox. See the file LICENSE.
 */
#include "highlight.h"

#include <ctype.h>
#include <string.h>

enum {
	PLAIN     = 0,
	STRING    = 32, /* green */
	KEYWORD   = 33, /* yellow */
	VALUE     = 35, /* magenta: numbers, true, None and so on */
	COMMENT   = 36, /* cyan */
	DIRECTIVE = 94, /* bright blue: #include in C, @property in Python */
};

struct language {
	const char *endings;  /* of file names */
	const char *keywords; /* each one with a space before and after it */
	const char *values;
	const char *line_comment;
};

static const struct language languages[] = {
	{
		" .c .h ",
		" auto bool break case char const continue default do double else enum extern float for"
		" goto if inline int int8_t int16_t int32_t int64_t long register restrict return short"
		" signed size_t sizeof static struct switch typedef uint8_t uint16_t uint32_t uint64_t"
		" uintptr_t union unsigned void volatile while ",
		" NULL false true ", "//",
	},
	{
		" .lua ",
		" and break do else elseif end for function goto if in local not or repeat return then"
		" until while ",
		" false nil true ", "--",
	},
	{
		" .py ",
		" and as assert async await break class continue def del elif else except finally for from"
		" global if import in is lambda nonlocal not or pass raise return try while with yield ",
		" False None True ", "#",
	},
};
enum { C, LUA, PYTHON };

static const struct language *language; /* or NULL */
static const char *text_start, *text_end;
static const char *piece_end; /* the piece that we are in goes up to here */
static char color;            /* and has this color */

/* Whether a word is in a list like " one two ". */
static int contains(const char *list, const char *word, size_t length)
{
	for (const char *at = list; (at = strstr(at, " ")) && at[1]; at++) {
		if (strncmp(at + 1, word, length) == 0 && at[1 + length] == ' ')
			return 1;
	}
	return 0;
}

void highlight_start(const char *filename, const char *start, const char *end)
{
	const char *ending = filename ? strrchr(filename, '.') : NULL;
	language = NULL;
	for (unsigned i = 0; ending && i < sizeof languages / sizeof languages[0]; i++) {
		if (contains(languages[i].endings, ending, strlen(ending)))
			language = &languages[i];
	}
	text_start = piece_end = start;
	text_end = end;
	color = PLAIN;
}

static int starts_with(const char *at, const char *what)
{
	size_t length = strlen(what);
	return (size_t)(text_end - at) >= length && memcmp(at, what, length) == 0;
}

/* Returns the place after what, or the end of the text if it isn't there. */
static const char *find_after(const char *at, const char *what)
{
	while (at < text_end && !starts_with(at, what))
		at++;
	return at < text_end ? at + strlen(what) : text_end;
}

static const char *find_line_end(const char *at)
{
	while (at < text_end && *at != '\n')
		at++;
	return at;
}

/* at is the quote. The string ends with another one like it, or with the line, unless there is a
 * \ before that. */
static const char *skip_string(const char *at)
{
	char quote = *at++;
	while (at < text_end && *at != quote && *at != '\n')
		at += *at == '\\' && at + 1 < text_end ? 2 : 1;
	return at < text_end && *at == quote ? at + 1 : at;
}

static int is_word(char c)
{
	return isalnum((unsigned char)c) || c == '_';
}

/* The first thing in the line that isn't a space. */
static const char *find_line_start(const char *at)
{
	while (at > text_start && at[-1] != '\n')
		at--;
	while (at < text_end && (*at == ' ' || *at == '\t'))
		at++;
	return at;
}

/* In Lua, [[...]] is a string that can have many lines, and so is [==[...]==]. Returns its end, or
 * NULL if there is none here. */
static const char *skip_long_brackets(const char *at)
{
	char end[32] = "]";
	unsigned level = 0;
	if (at >= text_end || *at != '[')
		return NULL;
	for (at++; at < text_end && *at == '=' && level < sizeof end - 3; at++)
		end[++level] = '=';
	if (at >= text_end || *at != '[')
		return NULL;
	end[++level] = ']';
	return find_after(at + 1, end);
}

/* Returns the end of the piece that starts here, and sets its color. */
static const char *next_piece(const char *at)
{
	int number = language - languages;
	const char *end;

	/* Comments */
	color = COMMENT;
	if (number == LUA && starts_with(at, "--") && (end = skip_long_brackets(at + 2)))
		return end;
	if (number == C && starts_with(at, "/*"))
		return find_after(at + 2, "*/");
	if (starts_with(at, language->line_comment))
		return find_line_end(at);

	/* Strings */
	color = STRING;
	if (number == PYTHON && (starts_with(at, "\"\"\"") || starts_with(at, "'''"))) {
		const char quotes[] = { *at, *at, *at, '\0' };
		return find_after(at + 3, quotes);
	}
	if (number == LUA && (end = skip_long_brackets(at)))
		return end;
	if (*at == '"' || *at == '\'')
		return skip_string(at);
	if (number == C && *at == '<' && *find_line_start(at) == '#') { /* #include <stdio.h> */
		end = at;
		while (end < text_end && *end != '>' && *end != '\n' && *end != ' ')
			end++;
		if (end < text_end && *end == '>')
			return end + 1;
	}

	color = DIRECTIVE;
	if ((number == C && *at == '#') || (number == PYTHON && *at == '@')) {
		if (find_line_start(at) == at) {
			for (at++; at < text_end && (*at == ' ' || is_word(*at) || *at == '.'); at++) {
				if (*at == ' ' && is_word(at[-1]))
					break;
			}
			return at;
		}
	}

	/* Numbers, such as 12, 0x1F, 1.5e-3 and 100u, and words */
	if (isdigit((unsigned char)*at)
	    || (*at == '.' && at + 1 < text_end && isdigit((unsigned char)at[1]))) {
		color = VALUE;
		int is_hex = at + 1 < text_end && (at[1] | 0x20) == 'x';
		for (at++; at < text_end; at++) {
			int is_sign = (*at == '+' || *at == '-') && (at[-1] | 0x20) == 'e' && !is_hex;
			if (!is_word(*at) && *at != '.' && !is_sign)
				break;
		}
		return at;
	}
	color = PLAIN;
	if (!is_word(*at))
		return at + 1;
	for (end = at; end < text_end && is_word(*end); end++)
		;
	if (contains(language->keywords, at, end - at))
		color = KEYWORD;
	else if (contains(language->values, at, end - at))
		color = VALUE;
	return end;
}

char highlight_character(const char *at)
{
	if (!language)
		return PLAIN;
	while (piece_end <= at && piece_end < text_end)
		piece_end = next_piece(piece_end);
	return color;
}
