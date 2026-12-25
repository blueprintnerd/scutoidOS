#include "interp.h"
#include "scone.h"
#include "script.h"

// The built-in functions and the methods of built-in types.
// To add a function: write it, then add a line to `functions` near the bottom.

namespace py {

namespace {

bool int_arg(Args &a, int64_t i, int64_t *out) {
    if (i >= a.n) return true;                  // keep the caller's default
    if (!a[i].is_int()) { fail("TypeError", "expected an int, not %s", type_name(a[i])); return false; }
    *out = a[i].i;
    return true;
}
bool str_arg(Args &a, int64_t i) {
    if (a[i].t == STR) return true;
    fail("TypeError", "expected a str, not %s", type_name(a[i]));
    return false;
}
// Finds keyword argument `name`, or null.
const Val *kw_arg(Args &a, const char *name) {
    for (int64_t i = 0; i < a.nkw; i++) if (!strcmp(a.kw[i].name.str()->s, name)) return &a.kw[i].v;
    return nullptr;
}
bool check_kw(Args &a, const char *x, const char *y = "", const char *z = "", const char *w = "") {
    for (int64_t i = 0; i < a.nkw; i++) {
        const char *k = a.kw[i].name.str()->s;
        if (strcmp(k, x) && strcmp(k, y) && strcmp(k, z) && strcmp(k, w)) {
            fail("TypeError", "unexpected keyword argument '%s'", k);
            return false;
        }
    }
    return true;
}
Val pair(const Val &x, const Val &y) {
    auto *t = make<List>(TUPLE);
    Val out = t;
    t->v.reserve(2);
    t->v.push(x);
    t->v.push(y);
    return out;
}
Val call1(const Val &f, const Val &x) { Val arg = x; return call(f, nullptr, &arg, 1); }

// Calls fn(value) for everything in an iterable. False if anything failed.
template <class F> bool each(const Val &src, F fn) {
    Iter it;
    if (!it.start(src)) return false;
    Val x;
    int r;
    while ((r = it.next(&x)) == 1) {
        if (check_interrupt()) { interrupted(); return false; }
        if (!fn(x)) return false;
    }
    return r == 0;
}

// ---- functions ----

Val f_print(Args &a) {
    if (!check_kw(a, "sep", "end", "flush")) return Val();
    Text out;
    const Val *sep = kw_arg(a, "sep"), *end = kw_arg(a, "end");
    for (const Val *v : {sep, end})
        if (v && v->t != STR && v->t != NONE) return fail("TypeError", "sep and end must be strings");
    for (int64_t i = 0; i < a.n; i++) {
        if (i) { if (sep && sep->t == STR) out.add(*sep); else out.add(' '); }
        Val s = to_str(a[i]);
        if (!s) return s;
        out.add(s);
    }
    if (end && end->t == STR) out.add(*end); else out.add('\n');
    console_write(out.b.d, static_cast<size_t>(out.b.n));
    return Val::none();
}

Val f_input(Args &a) {
    Val prompt = a.n ? to_str(a[0]) : new_str("");
    if (!prompt) return prompt;
    if (gfx_active()) return fail("RuntimeError", "input() can't be used while graphics are showing");
    char line[512];
    long n = readline(prompt.str()->s, line, sizeof line);
    if (n == READ_INTERRUPTED) return fail("KeyboardInterrupt", "%s", "");
    if (n == READ_EOF) return fail("EOFError", "end of input");
    return new_str(line, n);
}

Val f_len(Args &a) { return length(a[0]); }
Val f_repr(Args &a) { return repr(a[0]); }
Val f_id(Args &a) { return Val::integer(a[0].i); }
Val f_hash(Args &a) { uint64_t h; return hash_of(a[0], &h) ? Val::integer(static_cast<int64_t>(h >> 2)) : Val(); }
Val f_callable(Args &a) {
    Type t = a[0].t;
    return Val::boolean(t == FUNC || t == NATIVE || t == BOUND || t == CLASS || (t == INST && get_attr(a[0], S->s_call, true)));
}

Val f_int(Args &a) {
    if (!a.n) return Val::integer(0);
    const Val &v = a[0];
    int64_t base = 10;
    if (!int_arg(a, 1, &base)) return Val();
    if (a.n > 1 && v.t != STR) return fail("TypeError", "int() can't convert non-string with explicit base");
    if (base != 0 && (base < 2 || base > 36)) return fail("ValueError", "int() base must be >= 2 and <= 36, or 0");
    if (v.t == STR) return parse_int(v.str()->s, v.str()->n, static_cast<int>(base));
    if (v.is_int()) return Val::integer(v.i);
    if (v.t == FLOAT) {
        if (!d_finite(v.f)) return fail(v.f != v.f ? "ValueError" : "OverflowError", "cannot convert float %s to integer", v.f != v.f ? "NaN" : "infinity");
        if (v.f >= 9223372036854775808.0 || v.f < -9223372036854775808.0)
            return fail("OverflowError", "integer too big (scone integers are 64-bit)");
        return Val::integer(static_cast<int64_t>(v.f));
    }
    if (v.t == INST) {
        Val f = get_attr(v, intern("__int__"), true);
        if (f) return call(f, nullptr, nullptr, 0);
    }
    return fail("TypeError", "int() argument must be a string or a number, not '%s'", type_name(v));
}

Val f_float(Args &a) {
    if (!a.n) return Val::real(0);
    const Val &v = a[0];
    if (v.is_num()) return Val::real(v.num());
    if (v.t == STR) {
        double d;
        if (parse_float(v.str()->s, v.str()->n, &d)) return Val::real(d);
        Val r = repr(v);
        return fail("ValueError", "could not convert string to float: %s", r.str()->s);
    }
    if (v.t == INST) {
        Val f = get_attr(v, intern("__float__"), true);
        if (f) return call(f, nullptr, nullptr, 0);
    }
    return fail("TypeError", "float() argument must be a string or a number, not '%s'", type_name(v));
}

Val f_str(Args &a) { return a.n ? to_str(a[0]) : new_str(""); }
Val f_char(Args &a) {
    Val v = a.n ? a[0] : Val::integer(0);
    return fit(CHAR, v, "char()") ? v : Val();
}
Val f_bool(Args &a) {
    int t = a.n ? truthy(a[0]) : 0;
    return t < 0 ? Val() : Val::boolean(t);
}
Val f_list(Args &a) { return a.n ? to_list(a[0]) : Val(make<List>(LIST)); }
Val f_tuple(Args &a) {
    if (!a.n) return make<List>(TUPLE);
    if (a[0].t == TUPLE) return a[0];
    Val l = to_list(a[0]);
    if (!l) return l;
    auto *t = make<List>(TUPLE);
    t->v.swap(l.list()->v);
    return t;
}
bool dict_add(const Val &d, const Val &src) {
    if (src.t == DICT) {
        for (int64_t i = 0; i < src.dict()->entries.n; i++) {
            Dict::Entry e = src.dict()->entries[i];
            if (e.k) d.dict()->set(e.k, e.hash, e.v);
        }
        return true;
    }
    return each(src, [&](const Val &x) {
        Val p = to_list(x);
        uint64_t h;
        if (!p) return false;
        if (p.list()->v.n != 2) { fail("ValueError", "dictionary update needs pairs"); return false; }
        if (!hash_of(p.list()->v[0], &h)) return false;
        d.dict()->set(p.list()->v[0], h, p.list()->v[1]);
        return true;
    });
}
Val f_dict(Args &a) {
    Val d = make<Dict>(DICT);
    if (a.n && !dict_add(d, a[0])) return Val();
    for (int64_t i = 0; i < a.nkw; i++) d.dict()->set(a.kw[i].name.str(), a.kw[i].v);
    return d;
}
bool set_add(const Val &s, const Val &src) {
    return each(src, [&](const Val &x) {
        uint64_t h;
        if (!hash_of(x, &h)) return false;
        s.dict()->set(x, h, Val::none());
        return true;
    });
}
Val f_set(Args &a) {
    Val s = make<Dict>(SET);
    return a.n && !set_add(s, a[0]) ? Val() : s;
}
Val f_object(Args &) { return fail("TypeError", "object() isn't supported; use a class"); }

Val f_type(Args &a) {
    if (a[0].t == INST) return a[0].as<Inst>()->cls;
    return native_type(a[0]);
}
Val f_isinstance(Args &a) {
    const Val &c = a[1];
    if (c.t != TUPLE && c.t != CLASS && !(c.t == NATIVE && c.as<Native>()->def->makes))
        return fail("TypeError", "isinstance() arg 2 must be a type or tuple of types");
    return Val::boolean(is_instance(a[0], c));
}
Val f_issubclass(Args &a) {
    if (a[0].t != CLASS || a[1].t != CLASS) return fail("TypeError", "issubclass() needs classes");
    return Val::boolean(is_subclass(a[0], a[1]));
}
Val f_hasattr(Args &a) { return str_arg(a, 1) ? Val::boolean(static_cast<bool>(get_attr(a[0], a[1], true))) : Val(); }
Val f_getattr(Args &a) {
    if (!str_arg(a, 1)) return Val();
    Val v = get_attr(a[0], a[1], a.n > 2);
    return v || a.n < 3 ? v : a[2];
}
Val f_setattr(Args &a) {
    if (!str_arg(a, 1)) return Val();
    if (a[0].t != INST) return fail("TypeError", "setattr() needs an object made from a class");
    a[0].as<Inst>()->attrs.dict()->set(a[1].str(), a[2]);
    return Val::none();
}

Val f_range(Args &a) {
    int64_t start = 0, stop = 0, step = 1;
    if (a.n == 1) { if (!int_arg(a, 0, &stop)) return Val(); }
    else if (!int_arg(a, 0, &start) || !int_arg(a, 1, &stop) || !int_arg(a, 2, &step)) return Val();
    if (!step) return fail("ValueError", "range() arg 3 must not be zero");
    return make<Range>(start, stop, step);
}

Val f_abs(Args &a) {
    if (a[0].is_int()) {
        if (a[0].i == INT64_MIN) return fail("OverflowError", "integer too big (scone integers are 64-bit)");
        return Val::integer(a[0].i < 0 ? -a[0].i : a[0].i);
    }
    if (a[0].t == FLOAT) return Val::real(__builtin_signbit(a[0].f) ? -a[0].f : a[0].f);
    return fail("TypeError", "bad operand type for abs(): '%s'", type_name(a[0]));
}

Val extreme(Args &a, bool want_max) {
    if (!check_kw(a, "key", "default")) return Val();
    const Val *key = kw_arg(a, "key"), *otherwise = kw_arg(a, "default");
    Val src;
    if (a.n == 1) src = a[0];
    else {
        auto *l = make<List>(LIST);
        src = l;
        for (int64_t i = 0; i < a.n; i++) l->v.push(a[i]);
    }
    Val best, best_key;
    bool ok = each(src, [&](const Val &x) {
        Val k = key && key->t != NONE ? call1(*key, x) : x;
        if (!k) return false;
        if (best) {
            int r = want_max ? less(best_key, k) : less(k, best_key);
            if (r <= 0) return r == 0;
        }
        best = x;
        best_key = k;
        return true;
    });
    if (!ok) return Val();
    if (best) return best;
    return otherwise ? *otherwise : fail("ValueError", "%s() of an empty sequence", want_max ? "max" : "min");
}
Val f_min(Args &a) { return extreme(a, false); }
Val f_max(Args &a) { return extreme(a, true); }

Val f_sum(Args &a) {
    int64_t whole = 0;
    if (a.n > 1 && !a[1].is_num()) return fail("TypeError", "sum() can only add numbers");
    double real = 0;
    bool is_real = a.n > 1 && a[1].t == FLOAT;
    if (a.n > 1) { if (is_real) real = a[1].f; else whole = a[1].i; }
    double lost = 0;        // compensated summation, as recent Pythons do
    auto add = [&](double x) {
        double t = real + x;
        double big = real < 0 ? -real : real, ax = x < 0 ? -x : x;
        lost += big >= ax ? (real - t) + x : (x - t) + real;
        real = t;
    };
    bool ok = each(a[0], [&](const Val &x) {
        if (!x.is_num()) { fail("TypeError", "sum() can't add '%s'", type_name(x)); return false; }
        if (!is_real && x.t == FLOAT) { is_real = true; real = static_cast<double>(whole); }
        if (is_real) add(x.num());
        else if (__builtin_add_overflow(whole, x.i, &whole)) { fail("OverflowError", "integer too big (scone integers are 64-bit)"); return false; }
        return true;
    });
    if (!ok) return Val();
    return is_real ? Val::real(d_finite(lost) ? real + lost : real) : Val::integer(whole);
}

struct SortItem { Val key, v; };
// Stable merge sort. False if a comparison failed.
bool merge_sort(SortItem *d, SortItem *tmp, int64_t n, bool reverse) {
    if (n < 2) return true;
    int64_t half = n / 2;
    if (!merge_sort(d, tmp, half, reverse) || !merge_sort(d + half, tmp, n - half, reverse)) return false;
    int64_t i = 0, j = half, k = 0;
    bool ok = true;
    while (i < half && j < n) {
        int r = !ok ? 0 : reverse ? less(d[i].key, d[j].key) : less(d[j].key, d[i].key);
        if (r < 0) { ok = false; r = 0; }
        SortItem &from = r ? d[j++] : d[i++];
        tmp[k].key = static_cast<Val &&>(from.key);
        tmp[k++].v = static_cast<Val &&>(from.v);
    }
    for (; i < half; i++, k++) { tmp[k].key = static_cast<Val &&>(d[i].key); tmp[k].v = static_cast<Val &&>(d[i].v); }
    for (int64_t m = 0; m < k; m++) { d[m].key = static_cast<Val &&>(tmp[m].key); d[m].v = static_cast<Val &&>(tmp[m].v); }
    return ok;
}
bool sort_list(List *l, Args &a) {
    if (!check_kw(a, "key", "reverse")) return false;
    const Val *key = kw_arg(a, "key"), *rev = kw_arg(a, "reverse");
    int reverse = rev ? truthy(*rev) : 0;
    if (reverse < 0) return false;
    Vec<SortItem> items, tmp;
    items.reserve(l->v.n);
    tmp.reserve(l->v.n);
    for (int64_t i = 0; i < l->v.n; i++) {
        Val x = l->v[i], k = key && key->t != NONE ? call1(*key, x) : x;
        if (!k) return false;
        items.push({k, x});
        tmp.push({Val(), Val()});
    }
    bool ok = merge_sort(items.d, tmp.d, items.n, reverse);
    Vec<Val> sorted;
    for (SortItem &i : items) sorted.push(i.v);
    l->v.swap(sorted);
    return ok;
}
Val f_sorted(Args &a) {
    Val l = to_list(a[0]);
    return l && sort_list(l.list(), a) ? l : Val();
}
Val f_reversed(Args &a) {
    Val l = to_list(a[0]);
    if (!l) return l;
    Vec<Val> &v = l.list()->v;
    for (int64_t i = 0, j = v.n - 1; i < j; i++, j--) { Val t = v[i]; v[i] = v[j]; v[j] = t; }
    return l;
}
Val f_enumerate(Args &a) {
    if (!check_kw(a, "start")) return Val();
    int64_t i = 0;
    if (!int_arg(a, 1, &i)) return Val();
    if (const Val *s = kw_arg(a, "start")) if (s->is_int()) i = s->i;
    auto *l = make<List>(LIST);
    Val out = l;
    return each(a[0], [&](const Val &x) { l->v.push(pair(Val::integer(i++), x)); return true; }) ? out : Val();
}
// Steps through several iterables together, as zip and map do.
template <class F> bool each_zip(Args &a, int64_t first, F fn) {
    int64_t n = a.n - first;
    Vec<Iter> its;
    for (int64_t i = 0; i < n; i++) {
        Iter it;
        if (!it.start(a[first + i])) return false;
        its.push(it);
    }
    while (n) {
        Vec<Val> row;
        row.reserve(n);
        for (Iter &it : its) {
            Val x;
            int r = it.next(&x);
            if (r <= 0) return r == 0;
            row.push(x);
        }
        if (check_interrupt()) { interrupted(); return false; }
        if (!fn(row)) return false;
    }
    return true;
}
Val f_zip(Args &a) {
    auto *l = make<List>(LIST);
    Val out = l;
    bool ok = each_zip(a, 0, [&](Vec<Val> &row) {
        auto *t = make<List>(TUPLE);
        t->v.swap(row);
        l->v.push(Val(t));
        return true;
    });
    return ok ? out : Val();
}
Val f_map(Args &a) {
    auto *l = make<List>(LIST);
    Val out = l;
    bool ok = each_zip(a, 1, [&](Vec<Val> &row) {
        Val v = call(a[0], nullptr, row.d, row.n);
        if (v) l->v.push(v);
        return static_cast<bool>(v);
    });
    return ok ? out : Val();
}
Val f_filter(Args &a) {
    auto *l = make<List>(LIST);
    Val out = l;
    bool ok = each(a[1], [&](const Val &x) {
        Val v = a[0].t == NONE ? x : call1(a[0], x);
        int t = v ? truthy(v) : -1;
        if (t > 0) l->v.push(x);
        return t >= 0;
    });
    return ok ? out : Val();
}
Val any_all(Args &a, bool any) {
    Iter it;
    if (!it.start(a[0])) return Val();
    Val x;
    int r;
    while ((r = it.next(&x)) == 1) {
        int t = truthy(x);
        if (t < 0) return Val();
        if (t == any) return Val::boolean(any);
    }
    return r < 0 ? Val() : Val::boolean(!any);
}
Val f_any(Args &a) { return any_all(a, true); }
Val f_all(Args &a) { return any_all(a, false); }

Val f_ord(Args &a) {
    if (!str_arg(a, 0)) return Val();
    if (a[0].str()->n != 1) return fail("TypeError", "ord() expected one character, got %ld", a[0].str()->n);
    return Val::integer(static_cast<uint8_t>(a[0].str()->s[0]));
}
Val f_chr(Args &a) {
    int64_t c = 0;
    if (!int_arg(a, 0, &c)) return Val();
    if (c < 0 || c > 127) return fail("ValueError", "chr() only does 0 to 127 in scone python");
    char ch = static_cast<char>(c);
    return new_str(&ch, 1);
}
Val based(Args &a, const char *spec) {
    int64_t v = 0;
    if (!int_arg(a, 0, &v)) return Val();
    return format_value(Val::integer(v), spec, 2);
}
Val f_hex(Args &a) { return based(a, "#x"); }
Val f_bin(Args &a) { return based(a, "#b"); }
Val f_oct(Args &a) { return based(a, "#o"); }
Val f_format(Args &a) {
    if (a.n < 2) return to_str(a[0]);
    return str_arg(a, 1) ? format_value(a[0], a[1].str()->s, a[1].str()->n) : Val();
}

Val f_round(Args &a) {
    bool to_int = a.n < 2 || a[1].t == NONE;
    int64_t digits = 0;
    if (!to_int && !int_arg(a, 1, &digits)) return Val();
    if (a[0].is_int()) {
        if (digits >= 0) return Val::integer(a[0].i);
        if (digits < -18) return Val::integer(0);
        int64_t unit = 1;
        for (int64_t i = digits; i; i++) unit *= 10;
        int64_t rest = a[0].i % unit;
        if (rest < 0) rest += unit;
        int64_t down = a[0].i - rest, half = unit / 2;
        bool odd = (down / unit) & 1;
        return Val::integer(rest > half || (rest == half && odd) ? down + unit : down);
    }
    if (a[0].t != FLOAT) return fail("TypeError", "type %s can't be rounded", type_name(a[0]));
    double d = a[0].f;
    if (to_int) {
        if (!d_finite(d) || d >= 9e18 || d <= -9e18) return fail("OverflowError", "cannot convert that float to an integer");
        double r = d_floor(d + 0.5);
        if (d_floor(d) + 0.5 == d) r = d_mod(d_floor(d), 2) == 0 ? d_floor(d) : d_floor(d) + 1;
        else if (d - d_floor(d) < 0.5) r = d_floor(d);
        return Val::integer(static_cast<int64_t>(r));
    }
    if (digits < 0) {
        double unit = d_pow(10, static_cast<double>(-digits));
        return Val::real(d_floor(d / unit + 0.5) * unit);
    }
    if (digits > 18 || !d_finite(d)) return a[0];
    Text t;
    float_fixed(t, d, static_cast<int>(digits));
    parse_float(t.b.d, t.b.n, &d);
    return Val::real(d);
}
Val f_pow(Args &a) {
    if (a.n == 3) {
        if (!a[0].is_int() || !a[1].is_int() || !a[2].is_int()) return fail("TypeError", "pow() with 3 arguments needs ints");
        if (a[1].i < 0 || a[2].i <= 0) return fail("ValueError", "pow() with 3 arguments needs positive numbers");
        __int128 r = 1, b = a[0].i, m = a[2].i;
        // Reduce with 64-bit pieces: there's no 128-bit division in the kernel.
        auto mod = [&](unsigned __int128 v) {
            uint64_t hi = static_cast<uint64_t>(v >> 64), lo = static_cast<uint64_t>(v), q, rem;
            auto d = static_cast<uint64_t>(m);
            hi %= d;
            __asm__ ("divq %4" : "=a"(q), "=d"(rem) : "a"(lo), "d"(hi), "r"(d) : "cc");
            return static_cast<__int128>(rem);
        };
        int64_t base = a[0].i % a[2].i;
        b = base < 0 ? base + a[2].i : base;
        r = mod(1);
        for (int64_t e = a[1].i; e; e >>= 1) {
            if (e & 1) r = mod(static_cast<unsigned __int128>(r * b));
            b = mod(static_cast<unsigned __int128>(b * b));
        }
        return Val::integer(static_cast<int64_t>(r));
    }
    return binary(O_POW, a[0], a[1]);
}
Val f_divmod(Args &a) {
    Val q = binary(O_FLOORDIV, a[0], a[1]);
    if (!q) return q;
    Val r = binary(O_MOD, a[0], a[1]);
    return r ? pair(q, r) : r;
}

Val f_exit(Args &) { return fail("SystemExit", "%s", ""); }
Val f_super(Args &) { return fail("RuntimeError", "super() takes no arguments in scone python"); }
Val f_iter(Args &a) { return a[0].t == INST ? get_attr(a[0], S->s_iter) : to_list(a[0]); }
Val f_dir(Args &a) {
    auto *l = make<List>(LIST);
    Val out = l;
    auto add = [&](const Val &d) { for (Dict::Entry &e : d.dict()->entries) if (e.k) l->v.push(e.k); };
    if (!a.n) return fail("TypeError", "dir() needs an argument in scone python");
    if (a[0].t == MODULE) add(a[0].as<Module>()->attrs);
    else if (a[0].t == INST || a[0].t == CLASS) {
        if (a[0].t == INST) add(a[0].as<Inst>()->attrs);
        for (Val c = a[0].t == INST ? a[0].as<Inst>()->cls : a[0]; c.t == CLASS; c = Val(c.as<Class>()->base)) add(c.as<Class>()->attrs);
    } else {
        for (const NativeDef *d = methods_of(a[0].t); d && d->name; d++) l->v.push(new_str(d->name));
    }
    Args none{nullptr, nullptr, 0, nullptr, 0};
    Val unique = make<Dict>(SET);
    if (!set_add(unique, out)) return Val();
    out = to_list(unique);
    return sort_list(out.list(), none) ? out : Val();
}

const NativeDef functions[] = {
    {"print", f_print, 0, -1, true}, {"input", f_input, 0, 1}, {"len", f_len, 1, 1}, {"repr", f_repr, 1, 1},
    {"id", f_id, 1, 1}, {"hash", f_hash, 1, 1}, {"callable", f_callable, 1, 1},
    {"int", f_int, 0, 2, false, INT}, {"float", f_float, 0, 1, false, FLOAT}, {"str", f_str, 0, 1, false, STR}, {"char", f_char, 0, 1, false, CHAR},
    {"bool", f_bool, 0, 1, false, BOOL}, {"list", f_list, 0, 1, false, LIST}, {"tuple", f_tuple, 0, 1, false, TUPLE},
    {"dict", f_dict, 0, 1, true, DICT}, {"set", f_set, 0, 1, false, SET}, {"range", f_range, 1, 3, false, RANGE},
    {"object", f_object, 0, 0, false, ENV}, {"type", f_type, 1, 1, false, CLASS},
    {"isinstance", f_isinstance, 2, 2}, {"issubclass", f_issubclass, 2, 2}, {"hasattr", f_hasattr, 2, 2},
    {"getattr", f_getattr, 2, 3}, {"setattr", f_setattr, 3, 3}, {"abs", f_abs, 1, 1},
    {"min", f_min, 1, -1, true}, {"max", f_max, 1, -1, true}, {"sum", f_sum, 1, 2}, {"sorted", f_sorted, 1, 1, true},
    {"reversed", f_reversed, 1, 1}, {"enumerate", f_enumerate, 1, 2, true}, {"zip", f_zip, 0, -1},
    {"map", f_map, 2, -1}, {"filter", f_filter, 2, 2}, {"any", f_any, 1, 1}, {"all", f_all, 1, 1},
    {"ord", f_ord, 1, 1}, {"chr", f_chr, 1, 1}, {"hex", f_hex, 1, 1}, {"bin", f_bin, 1, 1}, {"oct", f_oct, 1, 1},
    {"format", f_format, 1, 2}, {"round", f_round, 1, 2}, {"pow", f_pow, 2, 3}, {"divmod", f_divmod, 2, 2},
    {"exit", f_exit, 0, 1}, {"quit", f_exit, 0, 1}, {"super", f_super, 0, 0}, {"iter", f_iter, 1, 1},
    {"dir", f_dir, 0, 1},
};

Val no_make(Args &) { return fail("TypeError", "can't create that type directly"); }
const NativeDef other_types[] = {
    {"NoneType", no_make, 0, -1, true, NONE}, {"function", no_make, 0, -1, true, FUNC},
    {"builtin_function_or_method", no_make, 0, -1, true, NATIVE}, {"method", no_make, 0, -1, true, BOUND},
    {"module", no_make, 0, -1, true, MODULE},
};

// ---- str methods ----

Str *me(Args &a) { return a.self->str(); }
bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
char upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; }
bool letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

template <class F> Val mapped(Args &a, F fn) {
    Str *s = me(a), *r = new_str_raw(s->n);
    for (int64_t i = 0; i < s->n; i++) r->s[i] = fn(i, s->s[i]);
    return r;
}
template <class F> Val every(Args &a, F fn) {
    Str *s = me(a);
    for (int64_t i = 0; i < s->n; i++) if (!fn(s->s[i])) return Val::boolean(false);
    return Val::boolean(s->n > 0);
}
Val s_upper(Args &a) { return mapped(a, [](int64_t, char c) { return upper(c); }); }
Val s_lower(Args &a) { return mapped(a, [](int64_t, char c) { return lower(c); }); }
Val s_swapcase(Args &a) { return mapped(a, [](int64_t, char c) { return lower(c) == c ? upper(c) : lower(c); }); }
Val s_capitalize(Args &a) { return mapped(a, [](int64_t i, char c) { return i ? lower(c) : upper(c); }); }
Val s_title(Args &a) {
    Str *s = me(a);
    return mapped(a, [&](int64_t i, char c) { return i && letter(s->s[i - 1]) ? lower(c) : upper(c); });
}
Val s_isdigit(Args &a) { return every(a, digit); }
Val s_isalpha(Args &a) { return every(a, letter); }
Val s_isalnum(Args &a) { return every(a, [](char c) { return letter(c) || digit(c); }); }
Val s_isspace(Args &a) { return every(a, space); }
Val cased(Args &a, bool up) {
    bool any = false;
    Str *s = me(a);
    for (int64_t i = 0; i < s->n; i++) {
        if (!letter(s->s[i])) continue;
        any = true;
        if ((upper(s->s[i]) == s->s[i]) != up) return Val::boolean(false);
    }
    return Val::boolean(any);
}
Val s_isupper(Args &a) { return cased(a, true); }
Val s_islower(Args &a) { return cased(a, false); }

Val strip(Args &a, bool left, bool right) {
    Str *s = me(a);
    bool given = a.n && a[0].t != NONE;
    if (given && !str_arg(a, 0)) return Val();
    auto drop = [&](char c) {
        if (!given) return space(c);
        for (int64_t i = 0; i < a[0].str()->n; i++) if (a[0].str()->s[i] == c) return true;
        return false;
    };
    int64_t from = 0, to = s->n;
    while (left && from < to && drop(s->s[from])) from++;
    while (right && to > from && drop(s->s[to - 1])) to--;
    return new_str(s->s + from, to - from);
}
Val s_strip(Args &a) { return strip(a, true, true); }
Val s_lstrip(Args &a) { return strip(a, true, false); }
Val s_rstrip(Args &a) { return strip(a, false, true); }

int64_t find_in(Str *h, Str *n, int64_t from) {
    for (int64_t i = from; i + n->n <= h->n; i++) if (!memcmp(h->s + i, n->s, static_cast<size_t>(n->n))) return i;
    return -1;
}
Val s_find(Args &a) {
    int64_t from = 0;
    if (!str_arg(a, 0) || !int_arg(a, 1, &from)) return Val();
    if (from < 0) from = from + me(a)->n < 0 ? 0 : from + me(a)->n;
    return Val::integer(find_in(me(a), a[0].str(), from));
}
Val s_rfind(Args &a) {
    if (!str_arg(a, 0)) return Val();
    int64_t last = -1;
    for (int64_t i = 0; (i = find_in(me(a), a[0].str(), i)) >= 0; i++) last = i;
    return Val::integer(last);
}
Val s_index(Args &a) {
    Val r = s_find(a);
    return r && r.i < 0 ? fail("ValueError", "substring not found") : r;
}
Val s_count(Args &a) {
    if (!str_arg(a, 0)) return Val();
    int64_t n = 0, step = a[0].str()->n ? a[0].str()->n : 1;
    for (int64_t i = 0; (i = find_in(me(a), a[0].str(), i)) >= 0; i += step) n++;
    return Val::integer(n);
}
Val s_replace(Args &a) {
    int64_t limit = -1;
    if (!str_arg(a, 0) || !str_arg(a, 1) || !int_arg(a, 2, &limit)) return Val();
    Str *s = me(a), *old = a[0].str();
    Text out;
    int64_t i = 0;
    if (!old->n) {
        for (; i <= s->n; i++) {
            if (limit) { out.add(a[1]); limit--; }
            if (i < s->n) out.add(s->s[i]);
        }
        return out.done();
    }
    for (int64_t at; limit && (at = find_in(s, old, i)) >= 0; i = at + old->n, limit--) {
        out.add(s->s + i, at - i);
        out.add(a[1]);
    }
    out.add(s->s + i, s->n - i);
    return out.done();
}
Val s_split(Args &a) {
    int64_t limit = -1;
    if (!int_arg(a, 1, &limit)) return Val();
    Str *s = me(a);
    auto *l = make<List>(LIST);
    Val out = l;
    int64_t i = 0;
    if (!a.n || a[0].t == NONE) {
        for (;;) {
            while (i < s->n && space(s->s[i])) i++;
            if (i == s->n) return out;
            int64_t start = i;
            if (limit >= 0 && l->v.n == limit) i = s->n;
            while (i < s->n && !space(s->s[i])) i++;
            l->v.push(new_str(s->s + start, i - start));
        }
    }
    if (!str_arg(a, 0)) return Val();
    if (!a[0].str()->n) return fail("ValueError", "empty separator");
    for (int64_t at; (limit < 0 || l->v.n < limit) && (at = find_in(s, a[0].str(), i)) >= 0; i = at + a[0].str()->n)
        l->v.push(new_str(s->s + i, at - i));
    l->v.push(new_str(s->s + i, s->n - i));
    return out;
}
Val s_splitlines(Args &a) {
    Str *s = me(a);
    auto *l = make<List>(LIST);
    Val out = l;
    for (int64_t i = 0; i < s->n;) {
        int64_t start = i;
        while (i < s->n && s->s[i] != '\n') i++;
        l->v.push(new_str(s->s + start, i - start));
        i++;
    }
    return out;
}
Val s_partition(Args &a) {
    if (!str_arg(a, 0)) return Val();
    Str *s = me(a);
    int64_t at = find_in(s, a[0].str(), 0);
    auto *t = make<List>(TUPLE);
    Val out = t;
    t->v.push(at < 0 ? *a.self : new_str(s->s, at));
    t->v.push(at < 0 ? new_str("") : a[0]);
    t->v.push(at < 0 ? new_str("") : new_str(s->s + at + a[0].str()->n, s->n - at - a[0].str()->n));
    return out;
}
Val s_join(Args &a) {
    Text out;
    bool first = true;
    bool ok = each(a[0], [&](const Val &x) {
        if (x.t != STR) { fail("TypeError", "join() needs strings, but found %s", type_name(x)); return false; }
        if (!first) out.add(*a.self);
        first = false;
        out.add(x);
        return true;
    });
    return ok ? out.done() : Val();
}
Val ends(Args &a, bool start) {
    Str *s = me(a);
    auto test = [&](const Val &p) {
        int64_t n = p.str()->n;
        return n <= s->n && !memcmp(start ? s->s : s->s + s->n - n, p.str()->s, static_cast<size_t>(n));
    };
    if (a[0].t == TUPLE) {
        for (Val &p : a[0].list()->v) if (p.t == STR && test(p)) return Val::boolean(true);
        return Val::boolean(false);
    }
    return str_arg(a, 0) ? Val::boolean(test(a[0])) : Val();
}
Val s_startswith(Args &a) { return ends(a, true); }
Val s_endswith(Args &a) { return ends(a, false); }
Val justify(Args &a, char how) {
    int64_t width = 0;
    if (!int_arg(a, 0, &width) || (a.n > 1 && !str_arg(a, 1))) return Val();
    if (a.n > 1 && a[1].str()->n != 1) return fail("TypeError", "the fill character must be exactly one character long");
    char fill = a.n > 1 ? a[1].str()->s[0] : ' ';
    int64_t pad = width - me(a)->n;
    if (pad <= 0) return *a.self;
    if (!has_room(width)) return Val();
    int64_t left = how == '<' ? 0 : how == '>' ? pad : pad / 2 + (pad & width & 1);
    Text out;
    out.pad(fill, left);
    out.add(*a.self);
    out.pad(fill, pad - left);
    return out.done();
}
Val s_ljust(Args &a) { return justify(a, '<'); }
Val s_rjust(Args &a) { return justify(a, '>'); }
Val s_center(Args &a) { return justify(a, '^'); }
Val s_zfill(Args &a) {
    int64_t width = 0;
    if (!int_arg(a, 0, &width) || !has_room(width)) return Val();
    Str *s = me(a);
    bool sign = s->n && (s->s[0] == '-' || s->s[0] == '+');
    Text out;
    if (sign) out.add(s->s[0]);
    out.pad('0', width - s->n);
    out.add(s->s + sign, s->n - sign);
    return out.done();
}
Val s_format(Args &a) {
    Str *s = me(a);
    Text out;
    int64_t next = 0;
    for (int64_t i = 0; i < s->n; i++) {
        char c = s->s[i];
        if ((c == '{' || c == '}') && i + 1 < s->n && s->s[i + 1] == c) { out.add(c); i++; continue; }
        if (c == '}') return fail("ValueError", "single '}' in format string");
        if (c != '{') { out.add(c); continue; }
        int64_t start = ++i;
        while (i < s->n && s->s[i] != '}' && s->s[i] != ':') i++;
        Val field = new_str(s->s + start, i - start), v;
        int64_t spec = i;
        if (i < s->n && s->s[i] == ':') { spec = ++i; while (i < s->n && s->s[i] != '}') i++; }
        if (i >= s->n) return fail("ValueError", "'{' was never closed in format string");
        if (!field.str()->n || digit(field.str()->s[0])) {
            int64_t at = next;
            if (field.str()->n) {
                Val n = parse_int(field.str()->s, field.str()->n, 10);
                if (!n) return n;
                at = n.i;
            } else next++;
            if (at >= a.n) return fail("IndexError", "not enough arguments for format string");
            v = a[at];
        } else {
            const Val *k = kw_arg(a, field.str()->s);
            if (!k) return fail("KeyError", "%s", field.str()->s);
            v = *k;
        }
        v = format_value(v, s->s + spec, i - spec);
        if (!v) return v;
        out.add(v);
    }
    return out.done();
}

const NativeDef str_methods[] = {
    {"upper", s_upper, 0, 0}, {"lower", s_lower, 0, 0}, {"swapcase", s_swapcase, 0, 0},
    {"capitalize", s_capitalize, 0, 0}, {"title", s_title, 0, 0}, {"isdigit", s_isdigit, 0, 0},
    {"isnumeric", s_isdigit, 0, 0}, {"isdecimal", s_isdigit, 0, 0}, {"isalpha", s_isalpha, 0, 0},
    {"isalnum", s_isalnum, 0, 0}, {"isspace", s_isspace, 0, 0}, {"isupper", s_isupper, 0, 0},
    {"islower", s_islower, 0, 0}, {"strip", s_strip, 0, 1}, {"lstrip", s_lstrip, 0, 1}, {"rstrip", s_rstrip, 0, 1},
    {"find", s_find, 1, 2}, {"rfind", s_rfind, 1, 1}, {"index", s_index, 1, 2}, {"count", s_count, 1, 1},
    {"replace", s_replace, 2, 3}, {"split", s_split, 0, 2}, {"splitlines", s_splitlines, 0, 0},
    {"partition", s_partition, 1, 1}, {"join", s_join, 1, 1}, {"startswith", s_startswith, 1, 1},
    {"endswith", s_endswith, 1, 1}, {"ljust", s_ljust, 1, 2}, {"rjust", s_rjust, 1, 2}, {"center", s_center, 1, 2},
    {"zfill", s_zfill, 1, 1}, {"format", s_format, 0, -1, true}, {nullptr, nullptr, 0, 0},
};

// ---- list and tuple methods ----

Vec<Val> &items(Args &a) { return a.self->list()->v; }
Val l_append(Args &a) { items(a).push(a[0]); return Val::none(); }
Val l_extend(Args &a) {
    Val more = to_list(a[0]);
    if (!more) return more;
    for (Val &x : more.list()->v) items(a).push(x);
    return Val::none();
}
Val l_insert(Args &a) {
    int64_t i = 0, n = items(a).n;
    if (!int_arg(a, 0, &i)) return Val();
    if (i < 0) i = i + n < 0 ? 0 : i + n;
    items(a).insert(i > n ? n : i, a[1]);
    return Val::none();
}
Val l_pop(Args &a) {
    int64_t i = -1, n = items(a).n;
    if (!int_arg(a, 0, &i)) return Val();
    if (!n) return fail("IndexError", "pop from empty list");
    if (i < 0) i += n;
    if (i < 0 || i >= n) return fail("IndexError", "pop index out of range");
    return items(a).remove(i);
}
int64_t position(Args &a) {     // -1: not there, -2: failed
    for (int64_t i = 0; i < items(a).n; i++) {
        Val x = items(a)[i];
        int r = equal(x, a[0]);
        if (r) return r < 0 ? -2 : i;
    }
    return -1;
}
Val l_remove(Args &a) {
    int64_t i = position(a);
    if (i == -1) return fail("ValueError", "list.remove(x): x not in list");
    if (i < 0) return Val();
    items(a).remove(i);
    return Val::none();
}
Val l_index(Args &a) {
    int64_t i = position(a);
    if (i != -1) return i < 0 ? Val() : Val::integer(i);
    Val r = repr(a[0]);
    return r ? fail("ValueError", "%s is not in %s", r.str()->s, type_name(*a.self)) : r;
}
Val l_count(Args &a) {
    int64_t n = 0;
    for (int64_t i = 0; i < items(a).n; i++) {
        Val x = items(a)[i];
        int r = equal(x, a[0]);
        if (r < 0) return Val();
        n += r;
    }
    return Val::integer(n);
}
Val l_sort(Args &a) { return sort_list(a.self->list(), a) ? Val::none() : Val(); }
Val l_reverse(Args &a) {
    Vec<Val> &v = items(a);
    for (int64_t i = 0, j = v.n - 1; i < j; i++, j--) { Val t = v[i]; v[i] = v[j]; v[j] = t; }
    return Val::none();
}
Val l_clear(Args &a) { Vec<Val> old; old.swap(items(a)); return Val::none(); }
Val l_copy(Args &a) { return to_list(*a.self); }

const NativeDef list_methods[] = {
    {"append", l_append, 1, 1}, {"extend", l_extend, 1, 1}, {"insert", l_insert, 2, 2}, {"pop", l_pop, 0, 1},
    {"remove", l_remove, 1, 1}, {"index", l_index, 1, 1}, {"count", l_count, 1, 1}, {"sort", l_sort, 0, 0, true},
    {"reverse", l_reverse, 0, 0}, {"clear", l_clear, 0, 0}, {"copy", l_copy, 0, 0}, {nullptr, nullptr, 0, 0},
};
const NativeDef tuple_methods[] = {{"index", l_index, 1, 1}, {"count", l_count, 1, 1}, {nullptr, nullptr, 0, 0}};

// ---- dict and set methods ----

Val d_get(Args &a) {
    uint64_t h;
    if (!hash_of(a[0], &h)) return Val();
    Val *v = a.self->dict()->find(a[0], h);
    return v ? *v : a.n > 1 ? a[1] : Val::none();
}
Val d_list(Args &a, char what) {
    auto *l = make<List>(LIST);
    Val out = l;
    l->v.reserve(a.self->dict()->live);
    for (Dict::Entry &e : a.self->dict()->entries)
        if (e.k) l->v.push(what == 'k' ? e.k : what == 'v' ? e.v : pair(e.k, e.v));
    return out;
}
Val d_keys(Args &a) { return d_list(a, 'k'); }
Val d_values(Args &a) { return d_list(a, 'v'); }
Val d_items(Args &a) { return d_list(a, 'i'); }
Val d_pop(Args &a) {
    uint64_t h;
    if (!hash_of(a[0], &h)) return Val();
    Val *v = a.self->dict()->find(a[0], h);
    if (!v) return a.n > 1 ? a[1] : get_item(*a.self, a[0]);        // raises KeyError
    Val out = *v;
    a.self->dict()->remove(a[0], h);
    return out;
}
Val d_setdefault(Args &a) {
    uint64_t h;
    if (!hash_of(a[0], &h)) return Val();
    if (Val *v = a.self->dict()->find(a[0], h)) return *v;
    Val v = a.n > 1 ? a[1] : Val::none();
    a.self->dict()->set(a[0], h, v);
    return v;
}
Val d_update(Args &a) {
    if (a.n && !dict_add(*a.self, a[0])) return Val();
    for (int64_t i = 0; i < a.nkw; i++) a.self->dict()->set(a.kw[i].name.str(), a.kw[i].v);
    return Val::none();
}
Val d_clear(Args &a) { a.self->dict()->clear(); return Val::none(); }
Val d_copy(Args &a) {
    Val out = make<Dict>(a.self->t);
    for (Dict::Entry &e : a.self->dict()->entries) if (e.k) out.dict()->set(e.k, e.hash, e.v);
    return out;
}
const NativeDef dict_methods[] = {
    {"get", d_get, 1, 2}, {"keys", d_keys, 0, 0}, {"values", d_values, 0, 0}, {"items", d_items, 0, 0},
    {"pop", d_pop, 1, 2}, {"setdefault", d_setdefault, 1, 2}, {"update", d_update, 0, 1, true},
    {"clear", d_clear, 0, 0}, {"copy", d_copy, 0, 0}, {nullptr, nullptr, 0, 0},
};

Val e_add(Args &a) {
    uint64_t h;
    if (!hash_of(a[0], &h)) return Val();
    a.self->dict()->set(a[0], h, Val::none());
    return Val::none();
}
Val e_discard(Args &a) {
    uint64_t h;
    if (!hash_of(a[0], &h)) return Val();
    a.self->dict()->remove(a[0], h);
    return Val::none();
}
Val e_remove(Args &a) {
    uint64_t h;
    if (!hash_of(a[0], &h)) return Val();
    if (a.self->dict()->remove(a[0], h)) return Val::none();
    Val r = repr(a[0]);
    return r ? fail("KeyError", "%s", r.str()->s) : r;
}
Val e_update(Args &a) { return set_add(*a.self, a[0]) ? Val::none() : Val(); }
Val e_union(Args &a) { Val s = d_copy(a); return set_add(s, a[0]) ? s : Val(); }
Val e_filter(Args &a, bool keep) {
    Val other = make<Dict>(SET), out = make<Dict>(SET);
    if (!set_add(other, a[0])) return Val();
    for (Dict::Entry &e : a.self->dict()->entries)
        if (e.k && (other.dict()->find(e.k, e.hash) != nullptr) == keep) out.dict()->set(e.k, e.hash, Val::none());
    return out;
}
Val e_intersection(Args &a) { return e_filter(a, true); }
Val e_difference(Args &a) { return e_filter(a, false); }
const NativeDef set_methods[] = {
    {"add", e_add, 1, 1}, {"discard", e_discard, 1, 1}, {"remove", e_remove, 1, 1}, {"update", e_update, 1, 1},
    {"union", e_union, 1, 1}, {"intersection", e_intersection, 1, 1}, {"difference", e_difference, 1, 1},
    {"clear", d_clear, 0, 0}, {"copy", d_copy, 0, 0}, {nullptr, nullptr, 0, 0},
};

}

const NativeDef *methods_of(Type t) {
    switch (t) {
    case STR: return str_methods;
    case LIST: return list_methods;
    case TUPLE: return tuple_methods;
    case DICT: return dict_methods;
    case SET: return set_methods;
    default: return nullptr;
    }
}

const NativeDef *find_method(Type t, const char *name) {
    for (const NativeDef *d = methods_of(t); d && d->name; d++) if (!strcmp(d->name, name)) return d;
    return nullptr;
}

bool is_str_method(const NativeDef *d) { return d >= str_methods && d < str_methods + sizeof str_methods / sizeof *str_methods; }

Val native_type(const Val &v) {
    Type t = v.t;
    if (is_char(v)) t = CHAR;
    if (t == NATIVE && v.as<Native>()->def->makes) t = CLASS;
    for (const NativeDef &d : functions) if (d.makes == t) return *S->builtins.dict()->find(intern(d.name).str());
    for (const NativeDef &d : other_types) if (d.makes == t) return make<Native>(&d);
    return fail("TypeError", "unknown type");
}

void add_builtins(Dict *into) {
    for (const NativeDef &d : functions) into->set(intern(d.name).str(), Val(make<Native>(&d)));
}

}
