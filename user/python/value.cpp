#include "interp.h"

namespace py {

// ---- objects -------------------------------------------------------------------

static void free_object(Obj *o) {
    switch (o->type) {
    case LIST: case TUPLE: static_cast<List *>(o)->~List(); break;
    case DICT: case SET: static_cast<Dict *>(o)->~Dict(); break;
    case FUNC: static_cast<Func *>(o)->~Func(); break;
    case BOUND: static_cast<Bound *>(o)->~Bound(); break;
    case CLASS: static_cast<Class *>(o)->~Class(); break;
    case INST: static_cast<Inst *>(o)->~Inst(); break;
    case MODULE: static_cast<Module *>(o)->~Module(); break;
    case SUPER: static_cast<Super *>(o)->~Super(); break;
    case ENV: static_cast<Env *>(o)->~Env(); break;
    default: break;
    }
    dealloc(o);
}

void destroy(Obj *o) {
    // Freeing an object can release others. Queue them instead of recursing, so
    // a very long chain can't overflow the stack.
    o->next_dead = S->dead;
    S->dead = o;
    if (S->destroying) return;
    S->destroying = true;
    while (S->dead) {
        Obj *next = S->dead;
        S->dead = next->next_dead;
        free_object(next);
    }
    S->destroying = false;
}

Str *new_str_raw(int64_t n) {
    auto *s = new (alloc(sizeof(Str) + static_cast<size_t>(n))) Str(n);
    s->s[n] = '\0';
    return s;
}
Val new_str(const char *s, int64_t n) {
    Str *r = new_str_raw(n);
    if (n) memcpy(r->s, s, static_cast<size_t>(n));
    return r;
}
Val new_str(const char *s) { return new_str(s, static_cast<int64_t>(strlen(s))); }

Val new_char(char c) {
    Val v = new_str(&c, 1);
    v.str()->is_char = true;
    return v;
}

bool fit(Type type, Val &v, const char *what) {
    const char *name = "?";
    switch (type) {
    case INT:
        name = "int";
        if (v.is_int()) { v = Val::integer(v.i); return true; }
        if (is_char(v)) { v = Val::integer(static_cast<uint8_t>(v.str()->s[0])); return true; }
        if (v.t == FLOAT) {
            if (!(v.f > -9.2e18 && v.f < 9.2e18)) { fail("OverflowError", "%s: that float is too big for an int", what); return false; }
            v = Val::integer(static_cast<int64_t>(v.f));
            return true;
        }
        break;
    case FLOAT:
        name = "float";
        if (v.is_num()) { v = Val::real(v.num()); return true; }
        break;
    case BOOL:
        name = "bool";
        if (v.is_num()) { v = Val::boolean(truthy(v)); return true; }
        break;
    case CHAR:
        name = "char";
        if (is_char(v)) return true;
        if (v.t == STR && v.str()->n == 1) { v = new_char(v.str()->s[0]); return true; }
        if (v.t == STR) { fail("ValueError", "%s: a char is exactly one character, not %ld", what, v.str()->n); return false; }
        if (v.is_int()) {
            if (v.i < 0 || v.i > 127) { fail("ValueError", "%s: a char must be 0 to 127, not %ld", what, v.i); return false; }
            v = new_char(static_cast<char>(v.i));
            return true;
        }
        break;
    case STR:
        name = "str";
        if (is_char(v)) v = new_str(v.str()->s, 1);
        if (v.t == STR) return true;
        break;
    case NONE:
        name = "nothing (void)";
        if (v.t == NONE) return true;
        break;
    default: return true;
    }
    // The commonest slip deserves a hint: `int age = input()`.
    bool hint = v.t == STR && (type == INT || type == FLOAT);
    fail("TypeError", "%s should be %s, not %s%s%s%s", what, name, type_name(v), hint ? " (use " : "", hint ? name : "", hint ? "(...))" : "");
    return false;
}

Val intern(const char *s, int64_t n) {
    Val v = new_str(s, n);
    Dict *d = S->interned.dict();
    if (Val *have = d->find(v.str())) return *have;
    d->set(v.str(), v);
    return v;
}
Val intern(const char *s) { return intern(s, static_cast<int64_t>(strlen(s))); }
Val join(const Val &a, const Val &b) {
    Text t;
    t.add(a);
    t.add('.');
    t.add(b);
    return intern(t.b.d, t.b.n);
}

int64_t Range::count() const {
    // Unsigned arithmetic, as the span of a range can exceed 63 bits.
    auto a = static_cast<uint64_t>(start), b = static_cast<uint64_t>(stop);
    uint64_t c;
    if (step > 0) c = start < stop ? (b - a - 1) / static_cast<uint64_t>(step) + 1 : 0;
    else c = start > stop ? (a - b - 1) / (0 - static_cast<uint64_t>(step)) + 1 : 0;
    return c > INT64_MAX ? INT64_MAX : static_cast<int64_t>(c);
}

// ---- dictionaries ----------------------------------------------------------------

static uint64_t str_hash(Str *s) {
    if (!s->hash) {
        uint64_t h = 14695981039346656037ull;
        for (int64_t i = 0; i < s->n; i++) h = (h ^ static_cast<uint8_t>(s->s[i])) * 1099511628211ull;
        h ^= h >> 32;
        s->hash = h ? h : 1;
    }
    return s->hash;
}

int64_t Dict::slot_of(const Val &k, uint64_t h) {
    if (!cap) return -1;
    uint64_t mask = static_cast<uint64_t>(cap - 1);
    for (uint64_t i = h & mask;; i = (i + 1) & mask) {
        int32_t e = table[i];
        if (e == -1) return -1;
        if (e < 0 || entries[e].hash != h) continue;
        const Val &have = entries[e].k;
        if (have.t == k.t && have.i == k.i) return static_cast<int64_t>(i);
        if (equal(have, k) == 1) return static_cast<int64_t>(i);
    }
}

void Dict::rebuild() {
    Vec<Entry> fresh;
    fresh.reserve(live + 1);
    for (Entry &e : entries) if (e.k) fresh.push(static_cast<Entry &&>(e));
    int64_t want = 8;
    while (want < live * 3) want *= 2;
    auto *t = static_cast<int32_t *>(alloc(static_cast<size_t>(want) * 4));
    if (table) dealloc(table);
    table = t;
    cap = want;
    entries.swap(fresh);
    for (int64_t i = 0; i < cap; i++) table[i] = -1;
    uint64_t mask = static_cast<uint64_t>(cap - 1);
    for (int64_t e = 0; e < entries.n; e++) {
        uint64_t i = entries[e].hash & mask;
        while (table[i] != -1) i = (i + 1) & mask;
        table[i] = static_cast<int32_t>(e);
    }
    used = entries.n;
}

Val *Dict::find(const Val &k, uint64_t h) {
    int64_t s = slot_of(k, h);
    return s < 0 ? nullptr : &entries[table[s]].v;
}

void Dict::set(const Val &k, uint64_t h, Val v) {
    if (Val *have = find(k, h)) { *have = v; return; }
    if ((used + 1) * 3 >= cap * 2) rebuild();
    uint64_t mask = static_cast<uint64_t>(cap - 1), i = h & mask;
    while (table[i] != -1) i = (i + 1) & mask;
    table[i] = static_cast<int32_t>(entries.n);
    entries.push({k, v, h});
    used++;
    live++;
}

bool Dict::remove(const Val &k, uint64_t h) {
    int64_t s = slot_of(k, h);
    if (s < 0) return false;
    Entry &e = entries[table[s]];
    table[s] = -2;
    live--;
    Val old_k = static_cast<Val &&>(e.k), old_v = static_cast<Val &&>(e.v);
    return true;
}

void Dict::clear() {
    if (table) dealloc(table);
    table = nullptr;
    cap = used = live = 0;
    Vec<Entry> old;
    old.swap(entries);
}

Val *Dict::find(Str *k) { return find(Val(k), str_hash(k)); }
void Dict::set(Str *k, Val v) { set(Val(k), str_hash(k), v); }

// ---- comparing -------------------------------------------------------------------

bool hash_of(const Val &v, uint64_t *out) {
    auto mix = [](uint64_t x) { x *= 0x9E3779B97F4A7C15ull; return x ^ x >> 32; };
    switch (v.t) {
    case NONE: *out = 0x1234567; return true;
    case BOOL: case INT: *out = mix(static_cast<uint64_t>(v.i)); return true;
    case FLOAT:
        // 1.0 and 1 are the same key.
        if (v.f > -9e18 && v.f < 9e18 && static_cast<double>(static_cast<int64_t>(v.f)) == v.f)
            *out = mix(static_cast<uint64_t>(static_cast<int64_t>(v.f)));
        else *out = mix(static_cast<uint64_t>(v.i));
        return true;
    case STR: *out = str_hash(v.str()); return true;
    case TUPLE: {
        if (too_deep()) return false;
        uint64_t h = 99;
        for (Val &x : v.list()->v) {
            uint64_t k;
            if (!hash_of(x, &k)) return false;
            h = mix(h ^ k) + 7;
        }
        *out = h;
        return true;
    }
    case LIST: case DICT: case SET:
        fail("TypeError", "unhashable type: '%s'", type_name(v));
        return false;
    case INST: {
        Val f = get_attr(v, S->s_hash, true);
        if (!f) break;
        Val r = call(f, nullptr, nullptr, 0);
        if (!r) return false;
        if (!r.is_int()) { fail("TypeError", "__hash__ should return an int"); return false; }
        *out = mix(static_cast<uint64_t>(r.i));
        return true;
    }
    default: break;
    }
    *out = mix(static_cast<uint64_t>(v.i));
    return true;
}

int equal(const Val &a, const Val &b) {
    if (a.is_num() && b.is_num()) {
        if (a.t != FLOAT && b.t != FLOAT) return a.i == b.i;
        return a.num() == b.num();
    }
    if (a.t == INST || b.t == INST) {
        for (int side = 0; side < 2; side++) {
            const Val &x = side ? b : a, &y = side ? a : b;
            if (x.t != INST) continue;
            Val f = get_attr(x, S->s_eq, true);
            if (!f) continue;
            Val arg = y;
            Val r = call(f, nullptr, &arg, 1);
            return r ? truthy(r) : -1;
        }
        return a.t == b.t && a.o == b.o;
    }
    if (a.t != b.t) return 0;
    if (a.t == NONE || a.o == b.o) return 1;
    // Strings come before the depth check, because raising an exception compares
    // strings to find its class.
    if (a.t == STR) return a.str()->n == b.str()->n && !memcmp(a.str()->s, b.str()->s, static_cast<size_t>(a.str()->n));
    if (too_deep()) return -1;
    switch (a.t) {
    case LIST: case TUPLE: {
        if (a.list()->v.n != b.list()->v.n) return 0;
        for (int64_t i = 0; i < a.list()->v.n && i < b.list()->v.n; i++) {
            Val x = a.list()->v[i], y = b.list()->v[i];
            int r = equal(x, y);
            if (r != 1) return r;
        }
        return 1;
    }
    case DICT: case SET: {
        Dict *x = a.dict(), *y = b.dict();
        if (x->live != y->live) return 0;
        for (int64_t i = 0; i < x->entries.n; i++) {
            if (!x->entries[i].k) continue;
            Val *other = y->find(x->entries[i].k, x->entries[i].hash);
            if (!other) return 0;
            if (a.t == SET) continue;
            Val p = x->entries[i].v, q = *other;
            int r = equal(p, q);
            if (r != 1) return r;
        }
        return 1;
    }
    case RANGE: {
        auto *x = a.as<Range>(), *y = b.as<Range>();
        return x->start == y->start && x->stop == y->stop && x->step == y->step;
    }
    case BOUND: {
        auto *x = a.as<Bound>(), *y = b.as<Bound>();
        return x->self.o == y->self.o && x->fn.o == y->fn.o;
    }
    case NATIVE: return a.as<Native>()->def == b.as<Native>()->def;
    default: return 0;
    }
}

int less(const Val &a, const Val &b) {
    if (a.is_num() && b.is_num()) {
        if (a.t != FLOAT && b.t != FLOAT) return a.i < b.i;
        return a.num() < b.num();
    }
    if (a.t == INST) {
        Val f = get_attr(a, S->s_lt, true);
        if (f) {
            Val arg = b;
            Val r = call(f, nullptr, &arg, 1);
            return r ? truthy(r) : -1;
        }
    }
    if (a.t == b.t && a.t == STR) {
        int64_t n = a.str()->n < b.str()->n ? a.str()->n : b.str()->n;
        int c = memcmp(a.str()->s, b.str()->s, static_cast<size_t>(n));
        return c ? c < 0 : a.str()->n < b.str()->n;
    }
    if (a.t == b.t && (a.t == LIST || a.t == TUPLE)) {
        if (too_deep()) return -1;
        for (int64_t i = 0; i < a.list()->v.n && i < b.list()->v.n; i++) {
            Val x = a.list()->v[i], y = b.list()->v[i];
            int e = equal(x, y);
            if (e < 0) return -1;
            if (!e) return less(x, y);
        }
        return a.list()->v.n < b.list()->v.n;
    }
    if (a.t == SET && b.t == SET) {
        if (a.dict()->live >= b.dict()->live) return 0;
        for (Dict::Entry &e : a.dict()->entries) if (e.k && !b.dict()->find(e.k, e.hash)) return 0;
        return 1;
    }
    fail("TypeError", "'<' not supported between instances of '%s' and '%s'", type_name(a), type_name(b));
    return -1;
}

int truthy(const Val &v) {
    switch (v.t) {
    case ERR: case NONE: return 0;
    case BOOL: case INT: return v.i != 0;
    case FLOAT: return v.f != 0;
    case STR: return v.str()->n != 0;
    case LIST: case TUPLE: return v.list()->v.n != 0;
    case DICT: case SET: return v.dict()->live != 0;
    case RANGE: return v.as<Range>()->count() != 0;
    case INST: {
        Val f = get_attr(v, S->s_bool, true);
        if (!f) f = get_attr(v, S->s_len, true);
        if (!f) return 1;
        Val r = call(f, nullptr, nullptr, 0);
        return r ? truthy(r) : -1;
    }
    default: return 1;
    }
}

int contains(const Val &box, const Val &item) {
    switch (box.t) {
    case STR: {
        if (item.t != STR) {
            fail("TypeError", "'in <string>' requires string as left operand, not %s", type_name(item));
            return -1;
        }
        Str *h = box.str(), *n = item.str();
        for (int64_t i = 0; i + n->n <= h->n; i++) if (!memcmp(h->s + i, n->s, static_cast<size_t>(n->n))) return 1;
        return 0;
    }
    case DICT: case SET: {
        uint64_t h;
        if (!hash_of(item, &h)) return -1;
        return box.dict()->find(item, h) != nullptr;
    }
    case INST: {
        Val f = get_attr(box, S->s_contains, true);
        if (!f) break;
        Val arg = item;
        Val r = call(f, nullptr, &arg, 1);
        return r ? truthy(r) : -1;
    }
    case RANGE: {
        auto *r = box.as<Range>();
        if (!item.is_int()) break;
        if (r->step > 0 ? item.i < r->start || item.i >= r->stop : item.i > r->start || item.i <= r->stop) return 0;
        // The distance always fits in 64 unsigned bits.
        auto a = static_cast<uint64_t>(item.i), b = static_cast<uint64_t>(r->start), step = static_cast<uint64_t>(r->step);
        return r->step > 0 ? (a - b) % step == 0 : (b - a) % (0 - step) == 0;
    }
    default: break;
    }
    Iter it;
    if (!it.start(box)) return -1;
    Val x;
    int r;
    while ((r = it.next(&x)) == 1) {
        int e = equal(x, item);
        if (e) return e;
    }
    return r;
}

// ---- text ------------------------------------------------------------------------

const char *type_name(const Val &v) {
    switch (v.t) {
    case ERR: return "?";
    case NONE: return "NoneType";
    case BOOL: return "bool";
    case INT: return "int";
    case FLOAT: return "float";
    case STR: return v.str()->is_char ? "char" : "str";
    case LIST: return "list";
    case TUPLE: return "tuple";
    case DICT: return "dict";
    case SET: return "set";
    case RANGE: return "range";
    case FUNC: return "function";
    case NATIVE: return v.as<Native>()->def->makes ? "type" : "builtin_function_or_method";
    case BOUND: return "method";
    case CLASS: return "type";
    case INST: return v.as<Inst>()->cls.as<Class>()->name.str()->s;
    case MODULE: return "module";
    case SUPER: return "super";
    case ENV: case CHAR: return "?";
    }
    return "?";
}

static void add_int(Text &out, int64_t i) {
    char tmp[24];
    out.add(tmp, ksnprintf(tmp, sizeof tmp, "%ld", i));
}

static void repr_str(Text &out, Str *s) {
    bool single = false, dbl = false;
    for (int64_t i = 0; i < s->n; i++) { single |= s->s[i] == '\''; dbl |= s->s[i] == '"'; }
    char q = single && !dbl ? '"' : '\'';
    out.add(q);
    for (int64_t i = 0; i < s->n; i++) {
        char c = s->s[i];
        if (c == q || c == '\\') { out.add('\\'); out.add(c); }
        else if (c == '\n') out.add("\\n");
        else if (c == '\t') out.add("\\t");
        else if (c == '\r') out.add("\\r");
        else if ((c >= 0 && c < 32) || c == 127) {
            char tmp[8];
            ksnprintf(tmp, sizeof tmp, "\\x%02x", static_cast<unsigned>(c));
            out.add(tmp);
        } else out.add(c);
    }
    out.add(q);
}

static bool add_repr(Text &out, const Val &v, int depth);

static bool add_items(Text &out, const Val &v, int depth) {
    bool first = true;
    for (int64_t i = 0; i < v.list()->v.n; i++) {
        if (!first) out.add(", ");
        first = false;
        Val x = v.list()->v[i];
        if (!add_repr(out, x, depth + 1)) return false;
    }
    return true;
}

static void add_address(Text &out, const char *what, const char *name, Obj *o) {
    char tmp[160];
    ksnprintf(tmp, sizeof tmp, "<%s%s at 0x%lx>", what, name, reinterpret_cast<uintptr_t>(o));
    out.add(tmp);
}

static bool add_repr(Text &out, const Val &v, int depth) {
    if (depth > 40) { out.add("..."); return true; }    // probably contains itself
    switch (v.t) {
    case ERR: case ENV: case CHAR: out.add("?"); return true;
    case NONE: out.add("None"); return true;
    case BOOL: out.add(v.i ? "True" : "False"); return true;
    case INT: add_int(out, v.i); return true;
    case FLOAT: float_repr(out, v.f); return true;
    case STR: repr_str(out, v.str()); return true;
    case LIST:
        out.add('[');
        if (!add_items(out, v, depth)) return false;
        out.add(']');
        return true;
    case TUPLE:
        out.add('(');
        if (!add_items(out, v, depth)) return false;
        out.add(v.list()->v.n == 1 ? ",)" : ")");
        return true;
    case DICT: case SET: {
        if (v.t == SET && !v.dict()->live) { out.add("set()"); return true; }
        out.add('{');
        bool first = true;
        for (int64_t i = 0; i < v.dict()->entries.n; i++) {
            Val k = v.dict()->entries[i].k, x = v.dict()->entries[i].v;
            if (!k) continue;
            if (!first) out.add(", ");
            first = false;
            if (!add_repr(out, k, depth + 1)) return false;
            if (v.t == SET) continue;
            out.add(": ");
            if (!add_repr(out, x, depth + 1)) return false;
        }
        out.add('}');
        return true;
    }
    case RANGE: {
        auto *r = v.as<Range>();
        out.add("range(");
        add_int(out, r->start);
        out.add(", ");
        add_int(out, r->stop);
        if (r->step != 1) { out.add(", "); add_int(out, r->step); }
        out.add(')');
        return true;
    }
    case FUNC: add_address(out, "function ", v.as<Func>()->name.str()->s, v.o); return true;
    case NATIVE:
        out.add(v.as<Native>()->def->makes ? "<class '" : "<built-in function ");
        out.add(v.as<Native>()->def->name);
        out.add(v.as<Native>()->def->makes ? "'>" : ">");
        return true;
    case BOUND: add_address(out, "bound method of ", type_name(v.as<Bound>()->self), v.o); return true;
    case CLASS: out.add("<class '"); out.add(v.as<Class>()->name); out.add("'>"); return true;
    case MODULE: out.add("<module '"); out.add(v.as<Module>()->name); out.add("'>"); return true;
    case SUPER: out.add("<super>"); return true;
    case INST: {
        Val f = get_attr(v, S->s_repr, true);
        if (f) {
            if (too_deep()) return false;
            Val r = call(f, nullptr, nullptr, 0);
            if (!r) return false;
            if (r.t != STR) { fail("TypeError", "__repr__ returned non-string (type %s)", type_name(r)); return false; }
            out.add(r);
            return true;
        }
        if (v.as<Inst>()->cls.as<Class>()->is_exception) {
            out.add(type_name(v));
            Val *args = v.as<Inst>()->attrs.dict()->find(S->s_args.str());
            out.add('(');
            if (args && args->t == TUPLE && !add_items(out, *args, depth)) return false;
            out.add(')');
            return true;
        }
        add_address(out, type_name(v), " object", v.o);
        return true;
    }
    }
    return true;
}

Val repr(const Val &v) {
    Text out;
    return add_repr(out, v, 0) ? out.done() : Val();
}

Val to_str(const Val &v) {
    if (v.t == STR) return v;
    if (v.t == INST) {
        Val f = get_attr(v, S->s_str, true);
        if (f) {
            if (too_deep()) return Val();
            Val r = call(f, nullptr, nullptr, 0);
            if (r && r.t != STR) return fail("TypeError", "__str__ returned non-string (type %s)", type_name(r));
            return r;
        }
        if (v.as<Inst>()->cls.as<Class>()->is_exception) {
            Val *args = v.as<Inst>()->attrs.dict()->find(S->s_args.str());
            if (!args || args->t != TUPLE || !args->list()->v.n) return new_str("");
            if (args->list()->v.n > 1) return repr(*args);
            Val only = args->list()->v[0];
            return !strcmp(type_name(v), "KeyError") ? repr(only) : to_str(only);
        }
    }
    return repr(v);
}

Val length(const Val &v) {
    switch (v.t) {
    case STR: return Val::integer(v.str()->n);
    case LIST: case TUPLE: return Val::integer(v.list()->v.n);
    case DICT: case SET: return Val::integer(v.dict()->live);
    case RANGE: return Val::integer(v.as<Range>()->count());
    case INST: {
        Val f = get_attr(v, S->s_len, true);
        if (f) {
            Val r = call(f, nullptr, nullptr, 0);
            if (r && r.t != INT) return fail("TypeError", "__len__ should return an int");
            return r;
        }
        break;
    }
    default: break;
    }
    return fail("TypeError", "object of type '%s' has no len()", type_name(v));
}

// ---- formatting --------------------------------------------------------------------

// [[fill]align][sign][#][0][width][,][.precision][type]
Val format_value(const Val &v, const char *spec, int64_t n) {
    if (!n) return to_str(v);
    const char *end = spec + n;
    char fill = ' ', align = 0, sign = '-', type = 0;
    bool alt = false, comma = false;
    int64_t width = 0, precision = -1;
    auto is_align = [](char c) { return c == '<' || c == '>' || c == '^' || c == '='; };
    if (n >= 2 && is_align(spec[1])) { fill = spec[0]; align = spec[1]; spec += 2; }
    else if (is_align(*spec)) align = *spec++;
    if (spec < end && (*spec == '+' || *spec == '-' || *spec == ' ')) sign = *spec++;
    if (spec < end && *spec == '#') { alt = true; spec++; }
    if (spec < end && *spec == '0') { if (!align) { fill = '0'; align = '='; } spec++; }
    while (spec < end && *spec >= '0' && *spec <= '9' && width < 100000) width = width * 10 + (*spec++ - '0');
    if (spec < end && (*spec == ',' || *spec == '_')) { comma = true; spec++; }
    if (spec < end && *spec == '.') {
        precision = 0;
        spec++;
        while (spec < end && *spec >= '0' && *spec <= '9' && precision < 1000) precision = precision * 10 + (*spec++ - '0');
    }
    if (spec < end) type = *spec++;
    if (spec != end) return fail("ValueError", "invalid format specifier");

    Text body;
    bool neg = false, numeric = v.is_num() && !(v.t == BOOL && !type);
    bool float_type = type && (type == 'f' || type == 'F' || type == 'e' || type == 'g' || type == '%');
    if (numeric && (v.t == FLOAT || float_type)) {
        double d = v.num();
        neg = __builtin_signbit(d) && d == d;
        if (neg) d = -d;
        int p = precision < 0 ? 6 : static_cast<int>(precision);
        switch (type) {
        case 'f': case 'F': float_fixed(body, d, p); break;
        case '%': float_fixed(body, d * 100, p); body.add('%'); break;
        case 'e': float_exp(body, d, p); break;
        case 'g': float_general(body, d, p); break;
        case 0: if (precision < 0) float_repr(body, d); else float_general(body, d, p); break;
        default: return fail("ValueError", "unknown format code '%c' for object of type 'float'", type);
        }
    } else if (numeric) {
        neg = v.i < 0;
        uint64_t u = neg ? 0 - static_cast<uint64_t>(v.i) : static_cast<uint64_t>(v.i);
        unsigned base = type == 'x' || type == 'X' ? 16 : type == 'b' ? 2 : type == 'o' ? 8 : 10;
        if (type == 'c') { neg = false; body.add(static_cast<char>(v.i)); }
        else if (type && type != 'd' && type != 'n' && base == 10)
            return fail("ValueError", "unknown format code '%c' for object of type 'int'", type);
        else {
            if (alt && base != 10) { body.add('0'); body.add(type); }
            char tmp[66], *p = tmp + sizeof tmp;
            const char *digits = type == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            do { *--p = digits[u % base]; u /= base; } while (u);
            body.add(p, tmp + sizeof tmp - p);
        }
    } else {
        if (type && type != 's') return fail("ValueError", "unknown format code '%c' for object of type '%s'", type, type_name(v));
        Val s = to_str(v);
        if (!s) return s;
        int64_t len = s.str()->n;
        body.add(s.str()->s, precision >= 0 && precision < len ? precision : len);
    }
    if (comma && numeric) {
        Text with;
        int64_t whole = 0;
        while (whole < body.b.n && body.b[whole] >= '0' && body.b[whole] <= '9') whole++;
        for (int64_t i = 0; i < body.b.n; i++) {
            if (i && i < whole && (whole - i) % 3 == 0) with.add(',');
            with.add(body.b[i]);
        }
        body.b.swap(with.b);
    }
    char mark = !numeric ? 0 : neg ? '-' : sign != '-' ? sign : 0;
    if (!align) align = numeric ? '>' : '<';
    int64_t space = width - body.b.n - (mark != 0);
    if (space < 0) space = 0;
    int64_t left = align == '>' ? space : align == '^' ? space / 2 : 0;
    Text out;
    out.pad(fill, left);
    if (mark) out.add(mark);
    if (align == '=') out.pad(fill, space);
    out.add(body.b.d, body.b.n);
    if (align == '<' || align == '^') out.pad(fill, space - left);
    return out.done();
}

Val percent_format(const Val &fmt, const Val &args) {
    Text out;
    const char *s = fmt.str()->s, *end = s + fmt.str()->n;
    int64_t used = 0;
    int64_t have = args.t == TUPLE ? args.list()->v.n : 1;
    for (; s < end; s++) {
        if (*s != '%') { out.add(*s); continue; }
        if (++s < end && *s == '%') { out.add('%'); continue; }
        Text spec;
        bool left = false;
        for (; s < end && (*s == '-' || *s == '+' || *s == ' ' || *s == '#' || *s == '0'); s++) {
            if (*s == '-') left = true;
            else spec.add(*s);
        }
        while (s < end && ((*s >= '0' && *s <= '9') || *s == '.')) spec.add(*s++);
        while (s < end && (*s == 'l' || *s == 'h' || *s == 'z')) s++;       // C's size letters mean nothing here
        if (s >= end) return fail("ValueError", "incomplete format");
        if (used >= have) return fail("TypeError", "not enough arguments for format string");
        Val v = args.t == TUPLE ? args.list()->v[used] : args;
        used++;
        char c = *s;
        if (c == 's' || c == 'r') {
            v = c == 's' ? to_str(v) : repr(v);
            if (!v) return v;
            c = 's';
        } else if (c == 'c' && v.t == STR && v.str()->n == 1) {
            c = 's';
        } else if (c == 'i' || c == 'd' || c == 'u') {
            if (is_char(v)) v = Val::integer(static_cast<uint8_t>(v.str()->s[0]));
            if (!v.is_num()) return fail("TypeError", "%%d format: a number is required, not %s", type_name(v));
            if (v.t == FLOAT) v = Val::integer(static_cast<int64_t>(v.f));
            c = 'd';
        } else if (!v.is_num()) return fail("TypeError", "a number is required, not %s", type_name(v));
        spec.add(c);
        Text full;
        full.add(left ? '<' : '>');
        // "0" padding goes after the sign, which "=" does.
        if (!left && spec.b.n && spec.b[0] == '0') { full.b.n = 0; full.add("0="); }
        full.add(spec.b.d, spec.b.n);
        Val r = format_value(v, full.b.d, full.b.n);
        if (!r) return r;
        out.add(r);
    }
    if (used < have && args.t == TUPLE) return fail("TypeError", "not all arguments converted during string formatting");
    if (!used && args.t != TUPLE && args.t != DICT) return fail("TypeError", "not all arguments converted during string formatting");
    return out.done();
}

// ---- iteration -----------------------------------------------------------------------

bool Iter::start(const Val &v) {
    at = 0;
    switch (v.t) {
    case STR: case LIST: case TUPLE: case RANGE: src = v; return true;
    case DICT: case SET: {
        // Walk a copy of the keys, so changing the dict meanwhile is safe.
        auto *l = make<List>(LIST);
        src = l;
        l->v.reserve(v.dict()->live);
        for (Dict::Entry &e : v.dict()->entries) if (e.k) l->v.push(e.k);
        return true;
    }
    case INST: {
        Val f = get_attr(v, S->s_iter, true);
        if (!f) break;
        Val r = call(f, nullptr, nullptr, 0);
        if (!r) return false;
        if (r.t != INST) return start(r);
        src = get_attr(r, S->s_next, true);
        if (!src) { fail("TypeError", "iter() returned non-iterator of type '%s'", type_name(r)); return false; }
        return true;
    }
    default: break;
    }
    fail("TypeError", "'%s' object is not iterable", type_name(v));
    return false;
}

int Iter::next(Val *out) {
    switch (src.t) {
    case STR:
        if (at >= src.str()->n) return 0;
        *out = new_str(src.str()->s + at++, 1);
        return 1;
    case LIST: case TUPLE:
        if (at >= src.list()->v.n) return 0;
        *out = src.list()->v[at++];
        return 1;
    case RANGE: {
        auto *r = src.as<Range>();
        if (at >= r->count()) return 0;
        *out = Val::integer(r->start + at++ * r->step);
        return 1;
    }
    default: {
        Val v = call(src, nullptr, nullptr, 0);
        if (v) { *out = v; return 1; }
        if (!error_is("StopIteration")) return -1;
        S->error = Val();
        return 0;
    }
    }
}

Val to_list(const Val &iterable) {
    Iter it;
    if (!it.start(iterable)) return Val();
    if (iterable.t == RANGE && !has_room(iterable.as<Range>()->count() > INT64_MAX / 32 ? INT64_MAX : iterable.as<Range>()->count() * 32)) return Val();
    auto *l = make<List>(LIST);
    Val out = l, x;
    int r;
    while ((r = it.next(&x)) == 1) l->v.push(x);
    return r < 0 ? Val() : out;
}

}
