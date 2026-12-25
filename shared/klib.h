#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

// The bits of a C library that both the kernel and programs need.

extern "C" {
void *memcpy(void *__restrict dest, const void *__restrict src, size_t n);
void *memset(void *s, int c, size_t n);
void *memmove(void *dest, const void *src, size_t n);
int memcmp(const void *s1, const void *s2, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
}

// Supports %s %c %d %u %x %p %%, the l/ll/z modifiers, width, '-' and '0'.
int kvsnprintf(char *out, size_t cap, const char *fmt, va_list ap);
[[gnu::format(printf, 3, 4)]] int ksnprintf(char *out, size_t cap, const char *fmt, ...);
