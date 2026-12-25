#include "value.h"

// Floating point without a maths library. The x87 unit's 64-bit mantissas give
// enough headroom to print and parse doubles accurately.

namespace py {

typedef long double ld;

static ld pow10(int n) {
    ld r = 1, b = 10;
    for (; n; n >>= 1, b *= b) if (n & 1) r *= b;
    return r;
}
static ld scale10(ld v, int e) {
    // Two steps, as 10^e alone can be out of range for tiny numbers.
    if (e < -300) { v /= pow10(300); e += 300; }
    return e >= 0 ? v * pow10(e) : v / pow10(-e);
}
static ld round_even(ld x) { __asm__ ("frndint" : "+t"(x)); return x; }

bool d_finite(double x) { return x - x == 0; }

Val parse_int(const char *s, int64_t n, int base) {
    const char *start = s;
    int64_t total = n;
    while (n && (*s == ' ' || *s == '\n' || *s == '\t')) { s++; n--; }
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\t')) n--;
    bool neg = false, any = false, bad = false;
    if (n && (*s == '-' || *s == '+')) { neg = *s == '-'; s++; n--; }
    if (n > 2 && s[0] == '0') {
        char c = static_cast<char>(s[1] | 32);
        int b = c == 'x' ? 16 : c == 'b' ? 2 : c == 'o' ? 8 : 0;
        if (b && (base == b || base == 0)) { base = b; s += 2; n -= 2; }
    }
    if (base == 0) base = 10;
    int64_t v = 0;
    for (; n; s++, n--) {
        char c = *s;
        if (c == '_' && any && n > 1) continue;
        int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'z' ? (c | 32) - 'a' + 10 : 99;
        if (d >= base) { bad = true; break; }
        any = true;
        if (__builtin_mul_overflow(v, int64_t{base}, &v) || __builtin_sub_overflow(v, int64_t{d}, &v))
            return fail("OverflowError", "integer too big (scone integers are 64-bit)");
    }
    if (bad || !any) {
        Val r = repr(new_str(start, total));
        if (!r) return r;
        return fail("ValueError", "invalid literal for int() with base %d: %s", base, r.str()->s);
    }
    if (!neg && v == INT64_MIN) return fail("OverflowError", "integer too big (scone integers are 64-bit)");
    return Val::integer(neg ? v : -v);
}

bool parse_float(const char *s, int64_t n, double *out) {
    while (n && (*s == ' ' || *s == '\n' || *s == '\t')) { s++; n--; }
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\t')) n--;
    bool neg = false;
    if (n && (*s == '-' || *s == '+')) { neg = *s == '-'; s++; n--; }
    if (n == 3 && (!memcmp(s, "inf", 3) || !memcmp(s, "nan", 3))) {
        double v = s[0] == 'i' ? __builtin_inf() : __builtin_nan("");
        *out = neg ? -v : v;
        return true;
    }
    uint64_t m = 0;
    int e = 0;
    bool any = false, dot = false;
    for (; n; s++, n--) {
        if (*s == '_' && any) continue;
        if (*s == '.' && !dot) { dot = true; continue; }
        if (*s < '0' || *s > '9') break;
        any = true;
        if (m < 1000000000000000000ull) { m = m * 10 + static_cast<uint64_t>(*s - '0'); if (dot) e--; }
        else if (!dot) e++;
    }
    if (!any) return false;
    if (n && (*s | 32) == 'e') {
        s++; n--;
        bool eneg = false;
        if (n && (*s == '-' || *s == '+')) { eneg = *s == '-'; s++; n--; }
        if (!n) return false;
        int x = 0;
        for (; n && *s >= '0' && *s <= '9'; s++, n--) if (x < 10000) x = x * 10 + (*s - '0');
        e += eneg ? -x : x;
    }
    if (n) return false;
    ld v = m;
    if (m) v = e > 400 ? __builtin_infl() : e < -400 ? 0 : scale10(v, e);
    *out = static_cast<double>(neg ? -v : v);
    return true;
}

// v > 0 and finite. Writes `count` significant digits and returns the exponent
// of the first one: v = d.ddd * 10^exponent.
static int digits_of(double v, int count, char *digits) {
    int e = 0;
    ld x = v;
    // Estimate log10 by scaling into [1, 10).
    for (int step = 256; step; step >>= 1) {
        if (x >= pow10(step)) { x /= pow10(step); e += step; }
        if (x * pow10(step) < 10) { x *= pow10(step); e -= step; }
    }
    ld limit = pow10(count);
    ld r = round_even(scale10(v, count - 1 - e));
    if (r >= limit) { e++; r = round_even(scale10(v, count - 1 - e)); }
    else if (r < limit / 10) { e--; r = round_even(scale10(v, count - 1 - e)); }
    auto u = static_cast<uint64_t>(r);
    for (int i = count - 1; i >= 0; i--) { digits[i] = static_cast<char>('0' + u % 10); u /= 10; }
    return e;
}

static bool special(Text &out, double &v) {
    if (v != v) { out.add("nan"); return true; }
    if (__builtin_signbit(v)) { out.add('-'); v = -v; }
    if (!d_finite(v)) { out.add("inf"); return true; }
    return false;
}

static void add_exponent(Text &out, int e) {
    out.add('e');
    out.add(e < 0 ? '-' : '+');
    if (e < 0) e = -e;
    if (e >= 100) out.add(static_cast<char>('0' + e / 100));
    out.add(static_cast<char>('0' + e / 10 % 10));
    out.add(static_cast<char>('0' + e % 10));
}

static void layout(Text &out, const char *digits, int count, int e, bool scientific, bool point_zero) {
    if (scientific) {
        out.add(digits[0]);
        if (count > 1) { out.add('.'); out.add(digits + 1, count - 1); }
        add_exponent(out, e);
        return;
    }
    if (e < 0) {
        out.add("0.");
        out.pad('0', -e - 1);
        out.add(digits, count);
        return;
    }
    for (int i = 0; i <= e; i++) out.add(i < count ? digits[i] : '0');
    if (count > e + 1) { out.add('.'); out.add(digits + e + 1, count - e - 1); }
    else if (point_zero) out.add(".0");
}

void float_repr(Text &out, double v) {
    if (special(out, v)) return;
    if (v == 0) { out.add("0.0"); return; }
    char digits[24];
    // 15 digits always survive the round trip, except for the very smallest numbers.
    int count = v < 2.3e-308 ? 1 : 15, e = 0;
    for (; count <= 17; count++) {      // the fewest digits that read back as the same number
        e = digits_of(v, count, digits);
        char text[32];
        memcpy(text, digits, static_cast<size_t>(count));
        int len = count + ksnprintf(text + count, 8, "e%d", e - count + 1);
        double back;
        if (count == 17 || (parse_float(text, len, &back) && back == v)) break;
    }
    while (count > 1 && digits[count - 1] == '0') count--;
    layout(out, digits, count, e, e < -4 || e >= 16, true);
}

void float_fixed(Text &out, double v, int precision) {
    if (special(out, v)) return;
    int asked = precision;
    if (precision > 18) precision = 18;
    ld scaled = static_cast<ld>(v) * pow10(precision);
    if (scaled < 9e18L) {
        auto u = static_cast<uint64_t>(round_even(scaled));
        char tmp[32];
        ksnprintf(tmp, sizeof tmp, "%020lu", u);
        const char *whole = tmp;
        const char *split = tmp + 20 - precision;
        while (whole < split - 1 && *whole == '0') whole++;
        out.add(whole, split - whole);
        if (asked) { out.add('.'); out.add(split, precision); }
    } else {
        char digits[24];
        int e = digits_of(v, 17, digits);
        for (int i = 0; i <= e; i++) out.add(i < 17 ? digits[i] : '0');
        if (e < 0) out.add('0');
        if (asked) out.add('.');
        for (int i = 1; i <= precision; i++) {
            int at = e + i;
            out.add(at >= 0 && at < 17 ? digits[at] : '0');
        }
    }
    out.pad('0', asked - precision);
}

void float_exp(Text &out, double v, int precision) {
    if (special(out, v)) return;
    char digits[24] = "00000000000000000000000";
    int count = precision + 1 > 18 ? 18 : precision + 1;
    int e = v == 0 ? 0 : digits_of(v, count, digits);
    out.add(digits[0]);
    if (precision) { out.add('.'); out.add(digits + 1, count - 1); out.pad('0', precision + 1 - count); }
    add_exponent(out, e);
}

void float_general(Text &out, double v, int precision) {
    if (special(out, v)) return;
    if (v == 0) { out.add('0'); return; }
    if (precision < 1) precision = 1;
    int count = precision > 18 ? 18 : precision;
    char digits[24];
    int e = digits_of(v, count, digits);
    while (count > 1 && digits[count - 1] == '0') count--;
    layout(out, digits, count, e, e < -4 || e >= precision, false);
}

double d_floor(double x) {
    if (!(x > -4503599627370496.0 && x < 4503599627370496.0)) return x;
    auto t = static_cast<double>(static_cast<int64_t>(x));
    if (t > x) t -= 1;
    return t == 0 && __builtin_signbit(x) ? -0.0 : t;
}

double d_mod(double a, double b) {      // Python's %: the result has b's sign
    ld x = a, y = b;
    uint16_t status;
    do __asm__ ("fprem; fnstsw %1" : "+t"(x), "=a"(status) : "u"(y)); while (status & 0x400);
    auto r = static_cast<double>(x);
    if (r != 0 && (r < 0) != (b < 0)) r += b;
    else if (r == 0) r = b < 0 ? -0.0 : 0.0;
    return r;
}

double d_sqrt(double x) { __asm__ ("sqrtsd %0, %0" : "+x"(x)); return x; }

static ld exp2l_(ld x) {
    if (x > 20000) return __builtin_infl();
    if (x < -20000) return 0;
    ld n = round_even(x), f = x - n;
    __asm__ ("f2xm1" : "+t"(f));
    f += 1;
    __asm__ ("fscale" : "+t"(f) : "u"(n));
    return f;
}
static ld log2l_(ld x) {
    ld r;
    __asm__ ("fyl2x" : "=t"(r) : "0"(x), "u"(1.0L) : "st(1)");
    return r;
}
constexpr ld LN2 = 0.693147180559945309417232121458176568L;

double d_exp(double x) {
    if (x != x) return x;
    return static_cast<double>(exp2l_(x / LN2));
}
double d_log(double x) {
    if (x != x || x == __builtin_inf()) return x;
    return static_cast<double>(log2l_(x) * LN2);
}
double d_sin(double x) { ld r = x; __asm__ ("fsin" : "+t"(r) : : "cc"); return static_cast<double>(r); }
double d_cos(double x) { ld r = x; __asm__ ("fcos" : "+t"(r) : : "cc"); return static_cast<double>(r); }
double d_atan2(double y, double x) {
    ld r;
    __asm__ ("fpatan" : "=t"(r) : "0"(static_cast<ld>(x)), "u"(static_cast<ld>(y)) : "st(1)");
    return static_cast<double>(r);
}

double d_pow(double a, double b) {
    if (b == 0 || a == 1) return 1;
    if (a != a || b != b) return a + b;
    bool whole = d_floor(b) == b;
    if (whole && b > -1024 && b < 1024) {       // exact whenever the answer is
        int n = static_cast<int>(b < 0 ? -b : b);
        ld r = 1, x = a;
        for (; n; n >>= 1) { if (n & 1) r *= x; if (n > 1) x *= x; }
        return static_cast<double>(b < 0 ? 1 / r : r);
    }
    bool neg = a < 0 && whole && d_mod(b, 2) != 0;
    if (a < 0) a = -a;
    if (a == 0) return b > 0 ? 0 : __builtin_inf();
    if (!d_finite(a)) return b > 0 ? a : 0;
    if (!d_finite(b)) return a == 1 ? 1 : (a > 1) == (b > 0) ? __builtin_inf() : 0;
    auto r = static_cast<double>(exp2l_(log2l_(a) * b));
    return neg ? -r : r;
}

}
