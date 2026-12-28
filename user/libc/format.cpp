// Text to numbers and back: printf, sscanf, strtol and strtod.
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {

int errno;

int vsnprintf(char *out, size_t size, const char *format, va_list args) {
    size_t n = 0;
    auto put = [&](char c) {
        if (n + 1 < size) out[n] = c;
        n++;
    };
    auto fill = [&](char c, int count) { while (count-- > 0) put(c); };
    for (; *format; format++) {
        if (*format != '%') { put(*format); continue; }
        format++;
        bool left = false, zero = false, plus = false, space = false, alt = false;
        for (;; format++) {
            if (*format == '-') left = true;
            else if (*format == '0') zero = true;
            else if (*format == '+') plus = true;
            else if (*format == ' ') space = true;
            else if (*format == '#') alt = true;
            else break;
        }
        auto number = [&] {
            int v = 0;
            if (*format == '*') { format++; return va_arg(args, int); }
            while (isdigit(*format)) v = v * 10 + *format++ - '0';
            return v;
        };
        int width = number(), precision = -1;
        if (width < 0) { left = true; width = -width; }
        if (*format == '.') { format++; precision = number(); }
        int longs = 0;          // -2: char, -1: short, 0: int, 1 and up: 64 bits
        for (;; format++) {
            if (*format == 'h') longs--;
            else if (*format && strchr("lzjt", *format)) longs++;
            else break;
        }
        char digits[400], sign[4] = "";
        const char *body = digits;
        int length = 0, zeros = 0;
        char code = *format;
        bool is_number = true;
        switch (code) {
        case '\0': format--; continue;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
            uint64_t v;
            if (code == 'd' || code == 'i') {
                int64_t i = longs > 0 ? va_arg(args, int64_t) : va_arg(args, int);
                if (longs == -1) i = static_cast<short>(i);
                if (longs < -1) i = static_cast<signed char>(i);
                v = i < 0 ? 0 - static_cast<uint64_t>(i) : static_cast<uint64_t>(i);
                strcpy(sign, i < 0 ? "-" : plus ? "+" : space ? " " : "");
            } else {
                v = longs > 0 || code == 'p' ? va_arg(args, uint64_t) : va_arg(args, unsigned);
                if (longs == -1) v = static_cast<unsigned short>(v);
                if (longs < -1) v = static_cast<unsigned char>(v);
                if (code == 'p' || (alt && v && (code == 'x' || code == 'X'))) strcpy(sign, code == 'X' ? "0X" : "0x");
            }
            unsigned base = code == 'o' ? 8 : code == 'x' || code == 'X' || code == 'p' ? 16 : 10;
            const char *letters = code == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            char *p = digits + sizeof digits;
            for (; v; v /= base) *--p = letters[v % base];
            length = static_cast<int>(digits + sizeof digits - p);
            body = p;
            if (precision >= 0) zero = false;           // it says how many digits there are instead
            else precision = 1;
            if (code == 'o' && alt && precision <= length) precision = length + 1;
            if (precision > length) zeros = precision - length;
            break;
        }
        case 'f': case 'F': {
            double v = va_arg(args, double);
            bool negative = __builtin_signbit(v);
            strcpy(sign, negative ? "-" : plus ? "+" : space ? " " : "");
            if (negative) v = -v;
            if (__builtin_isnan(v) || __builtin_isinf(v)) { body = __builtin_isnan(v) ? "nan" : "inf"; length = 3; zero = false; break; }
            if (precision < 0) precision = 6;
            int kept = precision > 18 ? 18 : precision;     // a double has no more to give
            uint64_t scale = 1;
            for (int i = 0; i < kept; i++) scale *= 10;
            // Past 2^63 it's a whole number, which we print the first 19 or so digits of.
            int extra = 0;
            while (v >= 9.2e18) { v /= 10; extra++; }
            auto whole = static_cast<uint64_t>(v);
            // More precise than a double, so 0.15 rounds as it should.
            long double rest = (static_cast<long double>(v) - static_cast<long double>(whole)) * static_cast<long double>(scale);
            auto part = static_cast<uint64_t>(rest);
            long double over = rest - static_cast<long double>(part);
            if (over > 0.5L || (over == 0.5L && ((kept ? part : whole) & 1))) part++;
            if (part >= scale) { part -= scale; whole++; }
            char *p = digits + 40;
            for (int i = 0; i < kept; i++) { *--p = static_cast<char>('0' + part % 10); part /= 10; }
            if (precision || alt) *--p = '.';
            char *point = p;
            if (extra) {
                // Make room for the zeros by writing the whole part further along.
                char *q = digits + 40 + extra;
                memmove(q - kept - (point[0] == '.' && (precision || alt)), point, static_cast<size_t>(digits + 40 - point));
                point = q - (digits + 40 - point);
                memset(point - extra, '0', static_cast<size_t>(extra));
                p = point - extra;
                do { *--p = static_cast<char>('0' + whole % 10); whole /= 10; } while (whole);
                length = static_cast<int>(q - p);
            } else {
                do { *--p = static_cast<char>('0' + whole % 10); whole /= 10; } while (whole);
                length = static_cast<int>(digits + 40 - p);
            }
            body = p;
            int more = precision - kept;                // zeros at the very end
            int pad = width - length - more - static_cast<int>(strlen(sign));
            if (!left && !zero) fill(' ', pad);
            for (char *s = sign; *s; s++) put(*s);
            if (!left && zero) fill('0', pad);
            for (int i = 0; i < length; i++) put(body[i]);
            fill('0', more);
            if (left) fill(' ', pad);
            continue;
        }
        case 'c': digits[0] = static_cast<char>(va_arg(args, int)); length = 1; is_number = false; break;
        case 's':
            body = va_arg(args, const char *);
            if (!body) body = "(null)";
            while ((precision < 0 || length < precision) && body[length]) length++;
            is_number = false;
            break;
        case '%': put('%'); continue;
        default: put('%'); put(code); continue;
        }
        int pad = width - length - zeros - static_cast<int>(strlen(sign));
        if (left || !is_number) zero = false;
        if (!left && !zero) fill(' ', pad);
        for (char *s = sign; *s; s++) put(*s);
        if (zero) fill('0', pad);
        fill('0', zeros);
        for (int i = 0; i < length; i++) put(body[i]);
        if (left) fill(' ', pad);
    }
    if (size) out[n < size ? n : size - 1] = '\0';
    return static_cast<int>(n);
}

int vsprintf(char *to, const char *format, va_list args) { return vsnprintf(to, INT_MAX, format, args); }
int sprintf(char *to, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int n = vsprintf(to, format, args);
    va_end(args);
    return n;
}
int snprintf(char *to, size_t size, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int n = vsnprintf(to, size, format, args);
    va_end(args);
    return n;
}

// Reads digits from s up to `end` (null: no limit). Null if there weren't any.
static const char *read_number(const char *s, const char *end, int base, bool *negative, uint64_t *value, bool *too_big) {
    auto at = [&](const char *p) { return end && p >= end ? '\0' : *p; };
    while (isspace(at(s))) s++;
    *negative = at(s) == '-';
    if (at(s) == '-' || at(s) == '+') s++;
    auto digit = [&](char c) {
        int d = isdigit(c) ? c - '0' : isalpha(c) ? tolower(c) - 'a' + 10 : 99;
        return d < base ? d : -1;
    };
    int asked = base;
    if (!base) base = 16;
    if (base == 16 && at(s) == '0' && tolower(at(s + 1)) == 'x' && digit(at(s + 2)) >= 0) s += 2;
    else if (!asked) base = at(s) == '0' ? 8 : 10;
    const char *start = s;
    *value = 0;
    *too_big = false;
    for (int d; at(s) && (d = digit(at(s))) >= 0; s++) {
        uint64_t next;
        if (__builtin_mul_overflow(*value, static_cast<uint64_t>(base), &next) || __builtin_add_overflow(next, static_cast<uint64_t>(d), &next)) *too_big = true;
        else *value = next;
    }
    return s == start ? nullptr : s;
}

unsigned long strtoul(const char *s, char **end, int base) {
    bool negative, too_big;
    uint64_t v;
    const char *after = read_number(s, nullptr, base, &negative, &v, &too_big);
    if (end) *end = const_cast<char *>(after ? after : s);
    if (!after) return 0;
    if (too_big) { errno = ERANGE; return ULONG_MAX; }
    return negative ? 0 - v : v;
}
long strtol(const char *s, char **end, int base) {
    bool negative, too_big;
    uint64_t v;
    const char *after = read_number(s, nullptr, base, &negative, &v, &too_big);
    if (end) *end = const_cast<char *>(after ? after : s);
    if (!after) return 0;
    uint64_t most = uint64_t{LONG_MAX} + negative;
    if (too_big || v > most) { errno = ERANGE; return negative ? LONG_MIN : LONG_MAX; }
    return static_cast<long>(negative ? 0 - v : v);
}

// Good to about 17 digits, though the very last may differ from other systems.
static const char *read_double(const char *s, const char *end, double *out) {
    auto at = [&](const char *p) { return end && p >= end ? '\0' : *p; };
    while (isspace(at(s))) s++;
    bool negative = at(s) == '-', any = false;
    if (at(s) == '-' || at(s) == '+') s++;
    long double v = 0;
    int power = 0;
    for (bool point = false; ; s++) {
        if (at(s) == '.' && !point) { point = true; continue; }
        if (!isdigit(at(s))) break;
        any = true;
        if (v < 1e18L) { v = v * 10 + (*s - '0'); power -= point; }
        else power += !point;
    }
    if (!any) return nullptr;
    if (tolower(at(s)) == 'e') {
        bool minus = at(s + 1) == '-';
        const char *p = s + 1 + (minus || at(s + 1) == '+');
        if (isdigit(at(p))) {
            int e = 0;
            for (; isdigit(at(p)); p++) if (e < 100000) e = e * 10 + *p - '0';
            power += minus ? -e : e;
            s = p;
        }
    }
    long double scale = 1, ten = 10;
    for (unsigned p = static_cast<unsigned>(power < 0 ? -power : power); p; p /= 2, ten *= ten) if (p & 1) scale *= ten;
    if (v != 0) v = power < 0 ? v / scale : v * scale;
    *out = static_cast<double>(negative ? -v : v);
    return s;
}
double strtod(const char *s, char **end) {
    double v = 0;
    const char *after = read_double(s, nullptr, &v);
    if (end) *end = const_cast<char *>(after ? after : s);
    return v;
}
int atoi(const char *s) { return static_cast<int>(strtol(s, nullptr, 10)); }
long atol(const char *s) { return strtol(s, nullptr, 10); }
double atof(const char *s) { return strtod(s, nullptr); }

int sscanf(const char *from, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int found = 0;
    const char *s = from;
    for (; *format; format++) {
        if (isspace(*format)) { while (isspace(*s)) s++; continue; }
        if (*format != '%') {
            if (*s == *format) { s++; continue; }
            if (!*s && !found) found = EOF;
            break;
        }
        format++;
        bool skip = *format == '*';
        if (skip) format++;
        int width = 0, longs = 0;
        while (isdigit(*format)) width = width * 10 + *format++ - '0';
        for (; *format == 'l' || *format == 'h' || *format == 'z'; format++) longs += *format == 'h' ? -1 : 1;
        if (!*format) break;
        char code = *format;
        if (code != 'c' && code != '%') while (isspace(*s)) s++;
        if (code == '%') { if (*s != '%') break; s++; continue; }
        if (!*s) { if (!found) found = EOF; break; }
        if (code == 'c' || code == 's') {
            char *to = skip ? nullptr : va_arg(args, char *);
            int n = 0, most = width ? width : code == 'c' ? 1 : INT_MAX;
            for (; n < most && *s && (code == 'c' || !isspace(*s)); n++, s++) if (to) to[n] = *s;
            if (to && code == 's') to[n] = '\0';
        } else if (code == 'f') {
            double v;
            const char *after = read_double(s, width ? s + width : nullptr, &v);
            if (!after) break;
            s = after;
            if (!skip) { if (longs > 0) *va_arg(args, double *) = v; else *va_arg(args, float *) = static_cast<float>(v); }
        } else {
            int base = code == 'i' ? 0 : code == 'x' || code == 'X' ? 16 : code == 'o' ? 8 : 10;
            bool negative, too_big;
            uint64_t v;
            const char *after = read_number(s, width ? s + width : nullptr, base, &negative, &v, &too_big);
            if (!after) break;
            s = after;
            if (negative) v = 0 - v;
            if (skip) continue;
            if (longs > 0) *va_arg(args, uint64_t *) = v;
            else if (longs == 0) *va_arg(args, unsigned *) = static_cast<unsigned>(v);
            else if (longs == -1) *va_arg(args, unsigned short *) = static_cast<unsigned short>(v);
            else *va_arg(args, unsigned char *) = static_cast<unsigned char>(v);
        }
        if (!skip) found++;
    }
    va_end(args);
    return found;
}

}
