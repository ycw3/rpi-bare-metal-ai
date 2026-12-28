#pragma once

#include <stddef.h>

void *memset(void *dest, int value, size_t count);
void *memcpy(void *dest, const void *src, size_t count);
void *memmove(void *dest, const void *src, size_t count);
int memcmp(const void *a, const void *b, size_t count);

// The ones without a k are also used by FatFs.
char *strchr(const char *string, int c);
size_t kstrlen(const char *string);
int kstrcmp(const char *a, const char *b); // 0 if they are the same

// Copies a string, cutting it short if it doesn't fit in size bytes.
void kstrlcpy(char *dest, const char *src, size_t size);
