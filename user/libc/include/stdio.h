#pragma once
#include <stdarg.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define EOF (-1)
#define BUFSIZ 1024
#define FILENAME_MAX 256
enum { SEEK_SET, SEEK_CUR, SEEK_END };

typedef struct FILE FILE;
extern FILE *stdin, *stdout, *stderr;       // the terminal

FILE *fopen(const char *path, const char *mode);
int fclose(FILE *f);                        // a file only really gets written now, or with fflush()
int fflush(FILE *f);
size_t fread(void *to, size_t size, size_t count, FILE *f);
size_t fwrite(const void *from, size_t size, size_t count, FILE *f);
int fseek(FILE *f, long offset, int from);
long ftell(FILE *f);
void rewind(FILE *f);
int feof(FILE *f);
int ferror(FILE *f);
int fgetc(FILE *f);
char *fgets(char *to, int size, FILE *f);
int fputc(int c, FILE *f);
int fputs(const char *s, FILE *f);
int puts(const char *s);
int putchar(int c);
#define getc fgetc
#define putc fputc
int remove(const char *path);
int rename(const char *from, const char *to);

// All the usual codes work except %n, %e and %g.
__attribute__((format(printf, 1, 2))) int printf(const char *format, ...);
__attribute__((format(printf, 2, 3))) int fprintf(FILE *f, const char *format, ...);
__attribute__((format(printf, 2, 3))) int sprintf(char *to, const char *format, ...);
__attribute__((format(printf, 3, 4))) int snprintf(char *to, size_t size, const char *format, ...);
int vprintf(const char *format, va_list args);
int vfprintf(FILE *f, const char *format, va_list args);
int vsprintf(char *to, const char *format, va_list args);
int vsnprintf(char *to, size_t size, const char *format, va_list args);
// %d %i %u %x %o %f %s and %c.
__attribute__((format(scanf, 2, 3))) int sscanf(const char *from, const char *format, ...);
#ifdef __cplusplus
}
#endif
