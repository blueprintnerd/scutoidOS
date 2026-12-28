// The rest of the C library: memory, ending, text, sorting and maths.
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "scone.h"
#include "sys.h"

extern "C" {

void *malloc(size_t size) { return kmalloc(size); }
void free(void *p) { kfree(p); }
void *realloc(void *p, size_t size) { return krealloc(p, size); }
void *calloc(size_t count, size_t size) {
    size_t bytes;
    if (__builtin_mul_overflow(count, size, &bytes)) return nullptr;
    void *p = kmalloc(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}

static void (*at_exit[32])();
static int at_exit_count;
int atexit(void (*f)()) {
    if (at_exit_count == 32) return -1;
    at_exit[at_exit_count++] = f;
    return 0;
}
void exit(int status) {
    while (at_exit_count) at_exit[--at_exit_count]();
    fflush(nullptr);
    sys_exit(status);
}
void abort() { sys_exit(134); }

char *getenv(const char *) { return nullptr; }
int system(const char *) { return -1; }
time_t time(time_t *t) {
    time_t now = unix_time();
    if (t) *t = now;
    return now;
}

int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }

static uint64_t seed = 1;
void srand(unsigned s) { seed = s; }
int rand() {
    seed = seed * 6364136223846793005u + 1442695040888963407u;
    return static_cast<int>(seed >> 33);
}

// A heap sort: never slow, and it needs no memory.
void qsort(void *list, size_t count, size_t size, int (*compare)(const void *, const void *)) {
    auto *p = static_cast<char *>(list);
    auto swap = [&](size_t a, size_t b) {
        for (size_t i = 0; i < size; i++) { char c = p[a * size + i]; p[a * size + i] = p[b * size + i]; p[b * size + i] = c; }
    };
    auto sink = [&](size_t i, size_t n) {
        for (size_t child; (child = i * 2 + 1) < n; i = child) {
            if (child + 1 < n && compare(p + child * size, p + (child + 1) * size) < 0) child++;
            if (compare(p + i * size, p + child * size) >= 0) return;
            swap(i, child);
        }
    };
    for (size_t i = count / 2; i-- > 0;) sink(i, count);
    for (size_t n = count; n-- > 1;) { swap(0, n); sink(0, n); }
}

// ---- text ----

void *memchr(const void *p, int c, size_t n) {
    auto *s = static_cast<const unsigned char *>(p);
    for (; n; n--, s++) if (*s == static_cast<unsigned char>(c)) return const_cast<unsigned char *>(s);
    return nullptr;
}
char *strcpy(char *to, const char *from) { memcpy(to, from, strlen(from) + 1); return to; }
char *strncpy(char *to, const char *from, size_t n) {
    size_t i = 0;
    for (; i < n && from[i]; i++) to[i] = from[i];
    for (; i < n; i++) to[i] = '\0';
    return to;
}
char *strcat(char *to, const char *from) { strcpy(to + strlen(to), from); return to; }
char *strncat(char *to, const char *from, size_t n) {
    char *end = to + strlen(to);
    while (n-- && *from) *end++ = *from++;
    *end = '\0';
    return to;
}
char *strchr(const char *s, int c) {
    for (;; s++) {
        if (*s == static_cast<char>(c)) return const_cast<char *>(s);
        if (!*s) return nullptr;
    }
}
char *strrchr(const char *s, int c) {
    const char *found = nullptr;
    for (;; s++) {
        if (*s == static_cast<char>(c)) found = s;
        if (!*s) return const_cast<char *>(found);
    }
}
char *strstr(const char *s, const char *find) {
    size_t n = strlen(find);
    for (;; s++) {
        if (!strncmp(s, find, n)) return const_cast<char *>(s);
        if (!*s) return nullptr;
    }
}
char *strtok(char *s, const char *separators) {
    static char *next;
    if (s) next = s;
    if (!next) return nullptr;
    while (*next && strchr(separators, *next)) next++;
    if (!*next) return next = nullptr;
    char *word = next;
    while (*next && !strchr(separators, *next)) next++;
    if (*next) *next++ = '\0';
    else next = nullptr;
    return word;
}
char *strdup(const char *s) {
    size_t n = strlen(s) + 1;
    auto *p = static_cast<char *>(malloc(n));
    return p ? static_cast<char *>(memcpy(p, s, n)) : nullptr;
}
int strncasecmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        int d = tolower(static_cast<unsigned char>(*a)) - tolower(static_cast<unsigned char>(*b));
        if (d || !*a) return d;
    }
    return 0;
}
int strcasecmp(const char *a, const char *b) { return strncasecmp(a, b, SIZE_MAX); }
char *strerror(int error) {
    const char *s;
    switch (error) {
    case 0: s = "no error"; break;
    case ENOENT: s = "not found"; break;
    case ENOMEM: s = "out of memory"; break;
    case EACCES: s = "not allowed"; break;
    case EEXIST: s = "already exists"; break;
    case ENOTDIR: s = "not a folder"; break;
    case EISDIR: s = "it's a folder"; break;
    case EINVAL: s = "that doesn't make sense"; break;
    case ENOSPC: s = "the disk is full"; break;
    case ERANGE: s = "too big"; break;
    default: s = "something went wrong";
    }
    return const_cast<char *>(s);
}

// ---- maths. The processor's older floating point unit does the hard ones. ----

double fabs(double x) { return __builtin_fabs(x); }
double sqrt(double x) { __asm__ ("sqrtsd %0, %0" : "+x"(x)); return x; }
double floor(double x) {
    if (!(fabs(x) < 4503599627370496.0)) return x;          // too big to have a fraction, or not a number
    auto whole = static_cast<double>(static_cast<int64_t>(x));
    return whole > x ? whole - 1 : whole;
}
double ceil(double x) { return -floor(-x); }
double fmod(double x, double y) {
    long double r = x;
    unsigned short status;
    do __asm__ ("fprem; fnstsw %1" : "+t"(r), "=a"(status) : "u"(static_cast<long double>(y)) : "cc");
    while (status & 0x400);
    return static_cast<double>(r);
}
double sin(double x) { long double r = x; __asm__ ("fsin" : "+t"(r) : : "cc"); return static_cast<double>(r); }
double cos(double x) { long double r = x; __asm__ ("fcos" : "+t"(r) : : "cc"); return static_cast<double>(r); }
double tan(double x) { return sin(x) / cos(x); }
double atan2(double y, double x) {
    long double r;
    __asm__ ("fpatan" : "=t"(r) : "0"(static_cast<long double>(x)), "u"(static_cast<long double>(y)) : "st(1)");
    return static_cast<double>(r);
}
double atan(double x) { return atan2(x, 1); }
double pow(double x, double y) {
    if (y == 0 || x == 1) return 1;
    bool whole = floor(y) == y;
    if (x == 0) return y > 0 ? 0 : __builtin_inf();
    if (x < 0 && !whole) return __builtin_nan("");
    if (whole && fabs(y) <= 1024) {                         // exact, where that's possible
        long double r = 1, by = x;
        for (auto n = static_cast<unsigned>(fabs(y)); n; n /= 2, by *= by) if (n & 1) r *= by;
        return static_cast<double>(y < 0 ? 1 / r : r);
    }
    long double power;                                      // y * log2(|x|)
    __asm__ ("fyl2x" : "=t"(power) : "0"(static_cast<long double>(fabs(x))), "u"(static_cast<long double>(y)) : "st(1)");
    if (power > 1100) return __builtin_inf();
    if (power < -1100) return 0;
    long double n = floor(static_cast<double>(power)), r = power - n;
    __asm__ ("f2xm1" : "+t"(r));                            // 2^r - 1
    r += 1;
    __asm__ ("fscale" : "+t"(r) : "u"(n));
    return static_cast<double>(x < 0 && fmod(y, 2) != 0 ? -r : r);
}

}
