#include "klib.h"

// GCC and Clang reserve the right to generate calls to the following
// 4 functions even if they are not directly called.
extern "C" {

void *memcpy(void *__restrict dest, const void *__restrict src, size_t n) {
    auto *pdest = static_cast<uint8_t *>(dest);
    const auto *psrc = static_cast<const uint8_t *>(src);

    // Whole pictures get copied with this, so do it 8 bytes at a time.
    size_t words = n / 8;
    __asm__ volatile ("rep movsq" : "+D"(pdest), "+S"(psrc), "+c"(words) : : "memory");
    for (size_t i = 0; i < n % 8; i++) {
        pdest[i] = psrc[i];
    }

    return dest;
}

void *memset(void *s, int c, size_t n) {
    auto *p = static_cast<uint8_t *>(s);

    for (size_t i = 0; i < n; i++) {
        p[i] = static_cast<uint8_t>(c);
    }

    return s;
}

void *memmove(void *dest, const void *src, size_t n) {
    auto *pdest = static_cast<uint8_t *>(dest);
    const auto *psrc = static_cast<const uint8_t *>(src);

    if (src > dest) {
        for (size_t i = 0; i < n; i++) {
            pdest[i] = psrc[i];
        }
    } else if (src < dest) {
        for (size_t i = n; i > 0; i--) {
            pdest[i - 1] = psrc[i - 1];
        }
    }

    return dest;
}

int memcmp(const void *s1, const void *s2, size_t n) {
    const auto *p1 = static_cast<const uint8_t *>(s1);
    const auto *p2 = static_cast<const uint8_t *>(s2);

    for (size_t i = 0; i < n; i++) {
        if (p1[i] != p2[i]) {
            return p1[i] < p2[i] ? -1 : 1;
        }
    }

    return 0;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return static_cast<unsigned char>(*a) - static_cast<unsigned char>(*b);
}

int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        if (*a != *b) return static_cast<unsigned char>(*a) - static_cast<unsigned char>(*b);
        if (!*a) break;
    }
    return 0;
}
}

int kvsnprintf(char *out, size_t cap, const char *fmt, va_list ap) {
    size_t n = 0;
    auto put = [&](char c) {
        if (n + 1 < cap) out[n] = c;
        n++;
    };
    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(*fmt); continue; }
        fmt++;
        bool left = false, zero = false;
        for (;; fmt++) {
            if (*fmt == '-') left = true;
            else if (*fmt == '0') zero = true;
            else break;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        bool wide = false;
        while (*fmt == 'l' || *fmt == 'z') { wide = true; fmt++; }

        char tmp[24];
        const char *s = tmp;
        size_t len = 0;
        bool neg = false;
        uint64_t v = 0;
        unsigned base = 10;
        switch (*fmt) {
        case '\0': fmt--; continue;
        case '%': put('%'); continue;
        case 'c': tmp[0] = static_cast<char>(va_arg(ap, int)); len = 1; zero = false; break;
        case 's':
            s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            len = strlen(s);
            zero = false;
            break;
        case 'd': {
            int64_t i = wide ? va_arg(ap, int64_t) : va_arg(ap, int);
            neg = i < 0;
            v = neg ? 0 - static_cast<uint64_t>(i) : static_cast<uint64_t>(i);
            goto number;
        }
        case 'p': wide = true; [[fallthrough]];
        case 'x': base = 16; [[fallthrough]];
        case 'u':
            v = wide ? va_arg(ap, uint64_t) : va_arg(ap, unsigned);
        number: {
            char *p = tmp + sizeof tmp;
            do { *--p = "0123456789abcdef"[v % base]; v /= base; } while (v);
            s = p;
            len = static_cast<size_t>(tmp + sizeof tmp - p);
            break;
        }
        default: put('%'); put(*fmt); continue;
        }
        int pad = width - static_cast<int>(len) - neg;
        if (!left && !zero) while (pad-- > 0) put(' ');
        if (neg) put('-');
        if (!left && zero) while (pad-- > 0) put('0');
        for (size_t i = 0; i < len; i++) put(s[i]);
        if (left) while (pad-- > 0) put(' ');
    }
    if (cap) out[n < cap ? n : cap - 1] = '\0';
    return static_cast<int>(n);
}

int ksnprintf(char *out, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}
