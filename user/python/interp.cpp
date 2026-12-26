#include "interp.h"
#include "py.h"
#include "scone.h"
#include "embedded.h"

uintptr_t py_stack_limit;

namespace py {

Session *S;

// ---- memory ----------------------------------------------------------------------

namespace {

struct Alloc { Alloc *prev, *next; };       // in front of every allocation
Alloc all = {&all, &all};
constexpr int MAX_DEPTH = 1000;

// The file for a module: the app's own first, then the ones in user/lib/. A folder
// of files is a module too, and doesn't need any code of its own.
const Embedded *find_module(const Val &name, bool *folder = nullptr) {
    Text path;
    path.add(S->folder);
    int64_t start = path.b.n;
    for (const char *c = name.str()->s; *c; c++) path.add(*c == '.' ? '/' : *c);
    auto with = [&](const char *end) {
        Text t;
        t.add(path.b.d, path.b.n);
        t.add(end);
        t.add('\0');
        return find_embedded(t.b.d);
    };
    if (const Embedded *e = with(".py")) return e;
    if (const Embedded *e = with("/__init__.py")) return e;
    path.add('\0');
    if (start && embedded_folder(path.b.d)) {
        if (folder) *folder = true;
        return nullptr;
    }
    Text shared;
    shared.add(name);
    shared.add(".py");
    shared.add('\0');
    return find_embedded(shared.b.d);
}
bool module_exists(const Val &name) { bool folder = false; return find_module(name, &folder) || folder; }

}

void *alloc(size_t n) {
    auto *a = static_cast<Alloc *>(kmalloc(n + sizeof(Alloc)));
    if (!a) {
        // There's no clean way to carry on from the middle of anything, so
        // abandon the whole program. run_session() frees it all.
        print("\x1b[91mMemoryError: out of memory\x1b[0m\n");
        __builtin_longjmp(S->fatal, 1);
    }
    a->prev = &all;
    a->next = all.next;
    a->next->prev = a;
    all.next = a;
    return a + 1;
}

void dealloc(void *p) {
    Alloc *a = static_cast<Alloc *>(p) - 1;
    a->prev->next = a->next;
    a->next->prev = a->prev;
    kfree(a);
}

bool has_room(int64_t bytes) {
    if (static_cast<size_t>(bytes) < (heap_total() - heap_used()) / 2) return true;
    fail("MemoryError", "not enough memory");
    return false;
}

bool too_deep() {
    if (reinterpret_cast<uintptr_t>(__builtin_frame_address(0)) > py_stack_limit) return false;
    fail("RecursionError", "nested too deeply");
    return true;
}

// ---- exceptions --------------------------------------------------------------------

void set_error(const Val &e) {
    S->error = e;
    S->trace.clear();
}

void interrupted() {
    input_clear();              // the Ctrl+C itself, and anything typed before it
    interrupt_requested = false;
    fail("KeyboardInterrupt", "%s", "");
}

static Val new_exception(const Val &cls, const Val &args) {
    Val attrs = make<Dict>(DICT);
    attrs.dict()->set(S->s_args.str(), args);
    return make<Inst>(cls, attrs);
}

Val fail(const char *type, const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    Val name = new_str(type);
    Val *cls = S->builtins.dict()->find(name.str());
    auto *args = make<List>(TUPLE);
    Val holder = args;
    args->v.push(new_str(buf));
    set_error(new_exception(*cls, holder));
    return Val();
}

bool is_subclass(const Val &c, const Val &base) {
    Val at = c;
    while (at.t == CLASS) {
        if (at.o == base.o) return true;
        at = at.as<Class>()->base;
    }
    return false;
}

bool error_is(const char *type) {
    if (S->error.t != INST) return false;
    Val name = new_str(type);
    Val *cls = S->builtins.dict()->find(name.str());
    return cls && is_subclass(S->error.as<Inst>()->cls, *cls);
}

bool is_instance(const Val &v, const Val &cls) {
    if (cls.t == TUPLE) {
        for (Val &c : cls.list()->v) if (is_instance(v, c)) return true;
        return false;
    }
    if (cls.t == CLASS) return v.t == INST && is_subclass(v.as<Inst>()->cls, cls);
    if (cls.t == NATIVE) {
        const NativeDef *d = cls.as<Native>()->def;
        if (!strcmp(d->name, "object")) return true;
        if (d->makes == CHAR) return is_char(v);
        return d->makes == v.t || (d->makes == INT && v.t == BOOL);
    }
    return false;
}

// ---- attributes and items ------------------------------------------------------------

static Val class_lookup(const Val &cls, const Val &name) {
    Val at = cls;
    while (at.t == CLASS) {
        if (Val *v = at.as<Class>()->attrs.dict()->find(name.str())) return *v;
        at = at.as<Class>()->base;
    }
    return Val();
}

// What super().__init__ means when no class above defines one.
static Val base_init(Args &a) {
    const Val &self = *a.self;
    if (self.t == INST && self.as<Inst>()->cls.as<Class>()->is_exception) {
        auto *t = make<List>(TUPLE);
        Val args = t;
        for (int64_t i = 0; i < a.n; i++) t->v.push(a[i]);
        self.as<Inst>()->attrs.dict()->set(S->s_args.str(), args);
    }
    return Val::none();
}
static const NativeDef base_init_def = {"__init__", base_init, 0, -1};

Val get_attr(const Val &o, const Val &name, bool quiet) {
    const char *n = name.str()->s;
    switch (o.t) {
    case INST: {
        auto *in = o.as<Inst>();
        if (Val *v = in->attrs.dict()->find(name.str())) return *v;
        Val v = class_lookup(in->cls, name);
        if (v.t == FUNC) return make<Bound>(o, v);
        if (v) return v;
        if (!strcmp(n, "__class__")) return in->cls;
        if (!strcmp(n, "__dict__")) return in->attrs;
        break;
    }
    case CLASS: {
        Val v = class_lookup(o, name);
        if (v) return v;
        if (!strcmp(n, "__name__")) return o.as<Class>()->name;
        if (!strcmp(n, "__init__")) return make<Native>(&base_init_def);
        if (!quiet) return fail("AttributeError", "type object '%s' has no attribute '%s'", o.as<Class>()->name.str()->s, n);
        return Val();
    }
    case MODULE:
        if (Val *v = o.as<Module>()->attrs.dict()->find(name.str())) return *v;
        if (!quiet) return fail("AttributeError", "module '%s' has no attribute '%s'", o.as<Module>()->name.str()->s, n);
        return Val();
    case SUPER: {
        auto *s = o.as<Super>();
        Val v = class_lookup(s->start, name);
        if (v.t == FUNC) return make<Bound>(s->self, v);
        if (v) return v;
        if (!strcmp(n, "__init__")) return make<Bound>(s->self, Val(make<Native>(&base_init_def)));
        break;
    }
    case FUNC:
        if (!strcmp(n, "__name__")) return o.as<Func>()->name;
        break;
    case NATIVE:
        if (!strcmp(n, "__name__")) return new_str(o.as<Native>()->def->name);
        // str.upper and friends
        if (o.as<Native>()->def->makes == STR)
            if (const NativeDef *d = find_method(STR, n)) return make<Native>(d);
        break;
    default:
        if (const NativeDef *d = find_method(o.t, n)) return make<Bound>(o, Val(make<Native>(d)));
        break;
    }
    if (!quiet) fail("AttributeError", "'%s' object has no attribute '%s'", type_name(o), n);
    return Val();
}

static bool set_attr(const Val &o, const Val &name, const Val &v) {
    Dict *d = o.t == INST ? o.as<Inst>()->attrs.dict() : o.t == CLASS ? o.as<Class>()->attrs.dict()
            : o.t == MODULE ? o.as<Module>()->attrs.dict() : nullptr;
    if (!d) {
        fail("AttributeError", "can't set attribute '%s' on '%s' object", name.str()->s, type_name(o));
        return false;
    }
    d->set(name.str(), v);
    return true;
}

static bool sequence_index(const Val &index, int64_t n, const char *what, int64_t *out) {
    if (!index.is_int()) {
        fail("TypeError", "%s indices must be integers, not %s", what, type_name(index));
        return false;
    }
    int64_t i = index.i < 0 ? index.i + n : index.i;
    if (i < 0 || i >= n) { fail("IndexError", "%s index out of range", what); return false; }
    *out = i;
    return true;
}

static Val key_error(const Val &key) {
    fail("KeyError", "?");
    Val *args = S->error.as<Inst>()->attrs.dict()->find(S->s_args.str());
    args->list()->v[0] = key;
    return Val();
}

Val get_item(const Val &o, const Val &index) {
    int64_t i;
    switch (o.t) {
    case LIST: case TUPLE:
        if (!sequence_index(index, o.list()->v.n, type_name(o), &i)) return Val();
        return o.list()->v[i];
    case STR:
        if (!sequence_index(index, o.str()->n, "string", &i)) return Val();
        return new_str(o.str()->s + i, 1);
    case RANGE:
        if (!sequence_index(index, o.as<Range>()->count(), "range", &i)) return Val();
        return Val::integer(o.as<Range>()->start + i * o.as<Range>()->step);
    case DICT: {
        uint64_t h;
        if (!hash_of(index, &h)) return Val();
        Val *v = o.dict()->find(index, h);
        return v ? *v : key_error(index);
    }
    case INST: {
        Val f = get_attr(o, S->s_getitem, true);
        if (!f) break;
        Val arg = index;
        return call(f, nullptr, &arg, 1);
    }
    default: break;
    }
    return fail("TypeError", "'%s' object is not subscriptable", type_name(o));
}

static bool set_item(const Val &o, const Val &index, const Val &v) {
    int64_t i;
    switch (o.t) {
    case LIST:
        if (!sequence_index(index, o.list()->v.n, "list", &i)) return false;
        o.list()->v[i] = v;
        return true;
    case DICT: {
        uint64_t h;
        if (!hash_of(index, &h)) return false;
        o.dict()->set(index, h, v);
        return true;
    }
    case INST: {
        Val f = get_attr(o, S->s_setitem, true);
        if (!f) break;
        Val args[2] = {index, v};
        return static_cast<bool>(call(f, nullptr, args, 2));
    }
    default: break;
    }
    fail("TypeError", "'%s' object does not support item assignment", type_name(o));
    return false;
}

// ---- running code ----------------------------------------------------------------------

namespace {

struct Frame {
    Env *env = nullptr;         // local variables, inside a function
    Dict *scope = nullptr;      // otherwise: the module's or class body's names
    Val closure;                // ENV of the function around this one
    Module *module = nullptr;
    Func *fn = nullptr;
    Val ret;
    Val handling;               // the exception being handled, for a bare `raise`
    int line = 0;
};

enum Flow { NEXT, BREAK, CONTINUE, RETURN, FAILED };

Val eval(Node *n, Frame &f);
Flow run_block(Node *b, Frame &f);

bool listed(const Vec<Val> &names, const Val &name) {
    for (int64_t i = 0; i < names.n; i++) if (names[i].o == name.o) return true;
    return false;
}

Val *env_find(Env *e, const Val &name) {
    for (Env::Slot &s : e->slots) if (s.name.o == name.o) return s.v ? &s.v : nullptr;
    return nullptr;
}

Val *closure_find(const Val &start, const Val &name) {
    for (const Val *at = &start; at->t == ENV; at = &at->as<Env>()->parent)
        if (Val *v = env_find(at->as<Env>(), name)) return v;
    return nullptr;
}

Val lookup(Frame &f, const Val &name) {
    if (f.env) {
        if (Val *v = env_find(f.env, name)) return *v;
        Node *def = f.fn->def;
        if (!listed(def->globals, name)) {
            if (listed(def->assigned, name) && !listed(def->nonlocals, name))
                return fail("UnboundLocalError", "local variable '%s' used before it was given a value", name.str()->s);
            if (Val *v = closure_find(f.env->parent, name)) return *v;
        }
    } else {
        if (Val *v = f.scope->find(name.str())) return *v;
        if (Val *v = closure_find(f.closure, name)) return *v;
    }
    if (Val *v = f.module->attrs.dict()->find(name.str())) return *v;
    if (Val *v = S->builtins.dict()->find(name.str())) return *v;
    return fail("NameError", "name '%s' is not defined", name.str()->s);
}

// Module variables. `declared` is the type if this is a declaration.
bool store_global(Module *m, const Val &name, Val v, Type declared) {
    Type type = declared;
    if (declared) {
        if (!m->types) m->types = make<Dict>(DICT);
        m->types.dict()->set(name.str(), Val::integer(declared));
    } else if (m->types) {
        if (Val *t = m->types.dict()->find(name.str())) type = static_cast<Type>(t->i);
    }
    if (type && !fit(type, v, name.str()->s)) return false;
    m->attrs.dict()->set(name.str(), v);
    return true;
}

bool store_slot(Env::Slot &s, Val v, Type declared) {
    if (declared) s.type = declared;
    if (s.type && !fit(s.type, v, s.name.str()->s)) return false;
    s.v = v;
    return true;
}

bool store(Frame &f, const Val &name, const Val &v, Type declared = ERR) {
    if (!f.env) {
        if (f.scope == f.module->attrs.dict()) return store_global(f.module, name, v, declared);
        Val x = v;                      // in a class body, only the first value is converted
        if (declared && !fit(declared, x, name.str()->s)) return false;
        f.scope->set(name.str(), x);
        return true;
    }
    Node *def = f.fn->def;
    if (def->globals.n && listed(def->globals, name)) return store_global(f.module, name, v, declared);
    if (def->nonlocals.n && listed(def->nonlocals, name)) {
        for (const Val *at = &f.env->parent; at->t == ENV; at = &at->as<Env>()->parent)
            for (Env::Slot &s : at->as<Env>()->slots)
                if (s.name.o == name.o && s.v) return store_slot(s, v, declared);
        fail("NameError", "no variable '%s' in an enclosing function", name.str()->s);
        return false;
    }
    for (Env::Slot &s : f.env->slots) if (s.name.o == name.o) return store_slot(s, v, declared);
    Env::Slot fresh = {name, Val()};
    if (!store_slot(fresh, v, declared)) return false;
    f.env->slots.push(fresh);
    return true;
}

// int x = 5
bool declare(Node *d, Frame &f) {
    f.line = d->line;
    const char *name = d->val.str()->s;
    Val v;
    if (d->a && !(v = eval(d->a, f))) return false;
    if (!d->op) {
        if (!v) v = d->type == STR ? new_str("") : d->type == CHAR ? new_char(0) : Val::integer(0);
        return store(f, d->val, v, d->type);
    }
    int64_t size = -1;
    if (d->b) {
        Val n = eval(d->b, f);
        if (!n) return false;
        if (!n.is_int() || n.i < 1) { fail("ValueError", "%s: an array's size must be a positive int", name); return false; }
        size = n.i;
    }
    if (d->type == CHAR) {              // text; as in C, one place is for the end marker
        if (!v) v = new_str("");
        if (!fit(STR, v, name)) return false;
        if (size > 0 && v.str()->n >= size) {
            fail("ValueError", "%s has room for %ld characters, not %ld", name, size - 1, v.str()->n);
            return false;
        }
        return store(f, d->val, v, STR);
    }
    auto *l = make<List>(LIST);
    Val out = l;
    if (v) {
        Val given = to_list(v);
        if (!given) return false;
        if (size > 0 && given.list()->v.n > size) {
            fail("ValueError", "%s has room for %ld values, not %ld", name, size, given.list()->v.n);
            return false;
        }
        for (Val &x : given.list()->v) l->v.push(x);
    }
    if (size > 0) {
        if (size > INT64_MAX / 32 || !has_room(size * 32)) { if (!S->error) fail("MemoryError", "not enough memory"); return false; }
        while (l->v.n < size) l->v.push(d->type == STR ? new_str("") : Val::integer(0));
    }
    for (Val &x : l->v) if (!fit(d->type, x, name)) return false;
    return store(f, d->val, out);
}

bool unstore(Frame &f, const Val &name) {
    uint64_t h;
    if (f.env && !listed(f.fn->def->globals, name)) {
        if (Val *v = env_find(f.env, name)) { *v = Val(); return true; }
    } else {
        Dict *d = f.env ? f.module->attrs.dict() : f.scope;
        if (hash_of(name, &h) && d->remove(name, h)) return true;
    }
    fail("NameError", "name '%s' is not defined", name.str()->s);
    return false;
}

bool assign(Node *t, const Val &v, Frame &f) {
    switch (t->kind) {
    case N_NAME: return store(f, t->val, v);
    case N_ATTR: {
        Val o = eval(t->a, f);
        return o && set_attr(o, t->val, v);
    }
    case N_INDEX: {
        Val o = eval(t->a, f);
        if (!o) return false;
        Val i = eval(t->b, f);
        return i && set_item(o, i, v);
    }
    default: {
        Val items = v.t == TUPLE || v.t == LIST ? v : to_list(v);
        if (!items) return false;
        // Hold the values: assigning could change the list being unpacked.
        Vec<Val> held;
        for (Val &x : items.list()->v) held.push(x);
        if (held.n < t->list.n) {
            fail("ValueError", "not enough values to unpack (expected %ld, got %ld)", t->list.n, held.n);
            return false;
        }
        if (held.n > t->list.n) {
            fail("ValueError", "too many values to unpack (expected %ld)", t->list.n);
            return false;
        }
        for (int64_t i = 0; i < t->list.n; i++) if (!assign(t->list[i], held[i], f)) return false;
        return true;
    }
    }
}

const char *const op_names[] = {"+", "-", "*", "/", "//", "%", "**", "&", "|", "^", "<<", ">>"};
const char *const op_methods[] = {"__add__", "__sub__", "__mul__", "__truediv__", "__floordiv__", "__mod__",
                                  "__pow__", "__and__", "__or__", "__xor__", "__lshift__", "__rshift__"};
const char *const op_reversed[] = {"__radd__", "__rsub__", "__rmul__", "__rtruediv__", "__rfloordiv__", "__rmod__",
                                   "__rpow__", "__rand__", "__ror__", "__rxor__", "__rlshift__", "__rrshift__"};

// Of a char, a one-character string, or an int.
int64_t char_code(const Val &v) { return v.t == STR ? static_cast<uint8_t>(v.str()->s[0]) : v.i; }

Val too_big() { return fail("OverflowError", "integer too big (scone integers are 64-bit)"); }

Val int_op(uint8_t op, int64_t a, int64_t b) {
    int64_t r;
    switch (op) {
    case O_ADD: return __builtin_add_overflow(a, b, &r) ? too_big() : Val::integer(r);
    case O_SUB: return __builtin_sub_overflow(a, b, &r) ? too_big() : Val::integer(r);
    case O_MUL: return __builtin_mul_overflow(a, b, &r) ? too_big() : Val::integer(r);
    case O_DIV:
        if (!b) return fail("ZeroDivisionError", "division by zero");
        return Val::real(static_cast<double>(static_cast<long double>(a) / static_cast<long double>(b)));
    case O_FLOORDIV: case O_MOD:
        if (!b) return fail("ZeroDivisionError", op == O_MOD ? "integer modulo by zero" : "integer division or modulo by zero");
        if (b == -1) return op == O_MOD ? Val::integer(0) : int_op(O_SUB, 0, a);
        if (op == O_MOD) { r = a % b; return Val::integer(r && (r < 0) != (b < 0) ? r + b : r); }
        r = a / b;
        return Val::integer(a % b && (a < 0) != (b < 0) ? r - 1 : r);
    case O_POW: {
        if (b < 0) {
            if (!a) return fail("ZeroDivisionError", "0.0 cannot be raised to a negative power");
            return Val::real(d_pow(static_cast<double>(a), static_cast<double>(b)));
        }
        r = 1;
        for (;;) {
            if (b & 1 && __builtin_mul_overflow(r, a, &r)) return too_big();
            b >>= 1;
            if (!b) return Val::integer(r);
            if (__builtin_mul_overflow(a, a, &a)) return too_big();
        }
    }
    case O_AND: return Val::integer(a & b);
    case O_OR: return Val::integer(a | b);
    case O_XOR: return Val::integer(a ^ b);
    case O_SHL:
        if (b < 0) return fail("ValueError", "negative shift count");
        if (!a) return Val::integer(0);
        if (b > 62) return too_big();
        return __builtin_mul_overflow(a, int64_t{1} << b, &r) ? too_big() : Val::integer(r);
    default:
        if (b < 0) return fail("ValueError", "negative shift count");
        return Val::integer(a >> (b > 63 ? 63 : b));
    }
}

Val repeat(const Val &v, int64_t times) {
    if (times < 0) times = 0;
    int64_t n = v.t == STR ? v.str()->n : v.list()->v.n, total, bytes;
    if (__builtin_mul_overflow(n, times, &total) || __builtin_mul_overflow(total, v.t == STR ? 1 : 16, &bytes)) bytes = INT64_MAX;
    if (!has_room(bytes)) return Val();
    if (v.t == STR) {
        Str *r = new_str_raw(total);
        for (int64_t i = 0; i < times && n; i++) memcpy(r->s + i * n, v.str()->s, static_cast<size_t>(n));
        return r;
    }
    auto *l = make<List>(v.t);
    Val out = l;
    l->v.reserve(total);
    for (int64_t i = 0; i < times && n; i++) for (int64_t j = 0; j < n; j++) l->v.push(v.list()->v[j]);
    return out;
}

}

Val binary(uint8_t op, const Val &a, const Val &b) {
    // A char next to a number, or `c - 'a'`, works on character codes as in C.
    if ((is_char(a) && (b.is_int() || (op == O_SUB && b.t == STR && b.str()->n == 1)))
        || (is_char(b) && (a.is_int() || (op == O_SUB && a.t == STR && a.str()->n == 1))))
        return int_op(op, char_code(a), char_code(b));
    if (a.is_int() && b.is_int()) {
        if (a.t == BOOL && b.t == BOOL && (op == O_AND || op == O_OR || op == O_XOR))
            return Val::boolean(op == O_AND ? a.i & b.i : op == O_OR ? a.i | b.i : a.i ^ b.i);
        return int_op(op, a.i, b.i);
    }
    if (a.is_num() && b.is_num()) {
        double x = a.num(), y = b.num();
        switch (op) {
        case O_ADD: return Val::real(x + y);
        case O_SUB: return Val::real(x - y);
        case O_MUL: return Val::real(x * y);
        case O_DIV:
            if (y == 0) return fail("ZeroDivisionError", "division by zero");
            return Val::real(x / y);
        case O_FLOORDIV:
            if (y == 0) return fail("ZeroDivisionError", "division by zero");
            return Val::real(d_floor((x - d_mod(x, y)) / y + 0.5));
        case O_MOD:
            if (y == 0) return fail("ZeroDivisionError", "division by zero");
            return Val::real(d_mod(x, y));
        case O_POW:
            if (x == 0 && y < 0) return fail("ZeroDivisionError", "0.0 cannot be raised to a negative power");
            if (x < 0 && d_floor(y) != y) return fail("ValueError", "complex numbers aren't supported");
            return Val::real(d_pow(x, y));
        default: break;
        }
    }
    if (a.t == INST || b.t == INST) {
        for (int side = 0; side < 2; side++) {
            const Val &self = side ? b : a;
            if (self.t != INST) continue;
            Val f = get_attr(self, intern(side ? op_reversed[op] : op_methods[op]), true);
            if (!f) continue;
            Val arg = side ? a : b;
            return call(f, nullptr, &arg, 1);
        }
    }
    if (op == O_ADD && a.t == b.t) {
        if (a.t == STR) {
            Str *r = new_str_raw(a.str()->n + b.str()->n);
            memcpy(r->s, a.str()->s, static_cast<size_t>(a.str()->n));
            memcpy(r->s + a.str()->n, b.str()->s, static_cast<size_t>(b.str()->n));
            return r;
        }
        if (a.t == LIST || a.t == TUPLE) {
            auto *l = make<List>(a.t);
            Val out = l;
            l->v.reserve(a.list()->v.n + b.list()->v.n);
            for (Val &x : a.list()->v) l->v.push(x);
            for (Val &x : b.list()->v) l->v.push(x);
            return out;
        }
    }
    if (op == O_MUL) {
        bool sa = a.t == STR || a.t == LIST || a.t == TUPLE, sb = b.t == STR || b.t == LIST || b.t == TUPLE;
        if (sa && b.is_int()) return repeat(a, b.i);
        if (sb && a.is_int()) return repeat(b, a.i);
    }
    if (op == O_MOD && a.t == STR) return percent_format(a, b);
    if (a.t == SET && b.t == SET && (op == O_AND || op == O_OR || op == O_SUB || op == O_XOR)) {
        auto *r = make<Dict>(SET);
        Val out = r;
        for (Dict::Entry &e : a.dict()->entries) {
            if (!e.k) continue;
            bool both = b.dict()->find(e.k, e.hash) != nullptr;
            if (op == O_OR || (op == O_AND) == both) r->set(e.k, e.hash, Val::none());
        }
        if (op == O_OR || op == O_XOR)
            for (Dict::Entry &e : b.dict()->entries)
                if (e.k && (op == O_OR || !a.dict()->find(e.k, e.hash))) r->set(e.k, e.hash, Val::none());
        return out;
    }
    if (a.t == DICT && b.t == DICT && op == O_OR) {
        auto *r = make<Dict>(DICT);
        Val out = r;
        for (Dict::Entry &e : a.dict()->entries) if (e.k) r->set(e.k, e.hash, e.v);
        for (Dict::Entry &e : b.dict()->entries) if (e.k) r->set(e.k, e.hash, e.v);
        return out;
    }
    if (op == O_ADD && a.t == STR) return fail("TypeError", "can only concatenate str (not \"%s\") to str", type_name(b));
    return fail("TypeError", "unsupported operand type(s) for %s: '%s' and '%s'", op_names[op], type_name(a), type_name(b));
}

namespace {

int compare(uint8_t op, const Val &a, const Val &b) {
    if (op <= O_GE && ((is_char(a) && b.is_int()) || (is_char(b) && a.is_int())))
        return compare(op, Val::integer(char_code(a)), Val::integer(char_code(b)));
    int r;
    switch (op) {
    case O_EQ: return equal(a, b);
    case O_NE: r = equal(a, b); return r < 0 ? r : !r;
    case O_LT: return less(a, b);
    case O_GT: return less(b, a);
    case O_LE: case O_GE: {
        const Val &x = op == O_LE ? a : b, &y = op == O_LE ? b : a;
        if (x.is_num() && y.is_num()) return less(x, y) || equal(x, y);     // right for nan
        if (a.t == INST) {
            Val f = get_attr(a, intern(op == O_LE ? "__le__" : "__ge__"), true);
            if (f) {
                Val arg = b;
                Val v = call(f, nullptr, &arg, 1);
                return v ? truthy(v) : -1;
            }
        }
        if (x.t == SET && y.t == SET) { r = less(x, y); return r ? r : equal(x, y); }
        r = less(y, x);
        return r < 0 ? r : !r;
    }
    case O_IN: return contains(b, a);
    case O_NOTIN: r = contains(b, a); return r < 0 ? r : !r;
    default: {
        bool same = a.t == b.t && (a.t == NONE || a.i == b.i);
        if (a.t == NATIVE && b.t == NATIVE) same = a.as<Native>()->def == b.as<Native>()->def;
        return same == (op == O_IS);
    }
    }
}

Val slice(const Val &o, Node *s, Frame &f) {
    Val part[3];
    Node *nodes[3] = {s->a, s->b, s->c};
    for (int i = 0; i < 3; i++) {
        if (!nodes[i]) { part[i] = Val::none(); continue; }
        part[i] = eval(nodes[i], f);
        if (!part[i]) return Val();
        if (part[i].t != NONE && !part[i].is_int()) return fail("TypeError", "slice indices must be integers or None");
    }
    if (o.t != STR && o.t != LIST && o.t != TUPLE) return fail("TypeError", "'%s' object can't be sliced", type_name(o));
    int64_t n = o.t == STR ? o.str()->n : o.list()->v.n;
    int64_t step = part[2].t == NONE ? 1 : part[2].i;
    if (!step) return fail("ValueError", "slice step cannot be zero");
    if (step > n + 1) step = n + 1;             // keeps the loop below from overflowing
    if (step < -n - 1) step = -n - 1;
    auto clamp = [&](const Val &v, int64_t otherwise) {
        if (v.t == NONE) return otherwise;
        int64_t i = v.i < 0 ? v.i + n : v.i;
        int64_t low = step > 0 ? 0 : -1, high = step > 0 ? n : n - 1;
        return i < low ? low : i > high ? high : i;
    };
    int64_t start = clamp(part[0], step > 0 ? 0 : n - 1), stop = clamp(part[1], step > 0 ? n : -1);
    if (o.t == STR) {
        if (step == 1) return new_str(o.str()->s + start, stop > start ? stop - start : 0);
        Text t;
        for (int64_t i = start; step > 0 ? i < stop : i > stop; i += step) t.add(o.str()->s[i]);
        return t.done();
    }
    auto *l = make<List>(o.t);
    Val out = l;
    for (int64_t i = start; step > 0 ? i < stop : i > stop; i += step) l->v.push(o.list()->v[i]);
    return out;
}

Val make_function(Node *n, Frame &f, const Val &name) {
    auto *fn = make<Func>(n);
    Val out = fn;
    fn->name = name;
    fn->closure = f.env ? Val(f.env) : f.closure;
    fn->module = Val(f.module);
    for (Node *p : n->list) {
        Val d;
        if (p->a) { d = eval(p->a, f); if (!d) return Val(); }
        fn->defaults.push(d);
    }
    return out;
}

Val call_function(const Val &fv, const Val *self, Val *args, int64_t n, Kw *kw, int64_t nkw) {
    auto *fn = fv.as<Func>();
    Node *def = fn->def;
    if (S->depth >= MAX_DEPTH) return fail("RecursionError", "maximum recursion depth exceeded");
    if (too_deep()) return Val();

    auto *env = make<Env>();
    Val env_ref = env;
    env->parent = fn->closure;
    env->slots.reserve(def->list.n + 2);
    const char *name = fn->name.str()->s;
    int64_t total = n + (self != nullptr), next = 0, positional = 0;
    auto arg = [&](int64_t i) -> const Val & { return self ? (i ? args[i - 1] : *self) : args[i]; };
    Dict *extra = nullptr;
    for (Node *p : def->list) {
        Val v;
        if (p->op == 0) { positional++; if (next < total) v = arg(next++); }
        else if (p->op == 1) {
            auto *rest = make<List>(TUPLE);
            v = rest;
            while (next < total) rest->v.push(arg(next++));
        } else if (p->op == 2) v = extra = make<Dict>(DICT);
        env->slots.push({p->val, v});
    }
    if (next < total)
        return fail("TypeError", "%s() takes %ld positional arguments but %ld were given", name, positional, total);
    for (int64_t k = 0; k < nkw; k++) {
        Env::Slot *slot = nullptr;
        for (int64_t i = 0; i < def->list.n; i++)
            if ((def->list[i]->op == 0 || def->list[i]->op == 3) && equal(def->list[i]->val, kw[k].name) == 1) slot = &env->slots[i];
        if (slot) {
            if (slot->v) return fail("TypeError", "%s() got multiple values for argument '%s'", name, kw[k].name.str()->s);
            slot->v = kw[k].v;
        } else if (extra) extra->set(kw[k].name.str(), kw[k].v);
        else return fail("TypeError", "%s() got an unexpected keyword argument '%s'", name, kw[k].name.str()->s);
    }
    for (int64_t i = 0; i < def->list.n; i++) {
        if (env->slots[i].v) continue;
        env->slots[i].v = fn->defaults[i];
        if (!env->slots[i].v) return fail("TypeError", "%s() missing required argument: '%s'", name, def->list[i]->val.str()->s);
    }

    for (int64_t i = 0; i < def->list.n; i++) {
        Env::Slot &slot = env->slots[i];
        slot.type = def->list[i]->type;
        if (slot.type && !fit(slot.type, slot.v, slot.name.str()->s)) return Val();
    }

    Frame f;
    f.env = env;
    f.module = fn->module.as<Module>();
    f.fn = fn;
    f.line = def->line;
    S->depth++;
    Val result;
    if (def->kind == N_LAMBDA) result = eval(def->a, f);
    else {
        Flow flow = run_block(def->a, f);
        if (flow == RETURN) result = f.ret;
        else if (flow != FAILED) result = Val::none();
        if (result && def->type) {
            char what[80];
            ksnprintf(what, sizeof what, "%s()'s result", name);
            if (!fit(def->type, result, what)) result = Val();
        }
    }
    S->depth--;
    if (!result) S->trace.push({f.module->name, fn->name, f.line});
    return result;
}

Val instantiate(const Val &cls, Val *args, int64_t n, Kw *kw, int64_t nkw) {
    Val attrs = make<Dict>(DICT);
    Val self = make<Inst>(cls, attrs);
    bool exception = cls.as<Class>()->is_exception;
    if (exception) {
        auto *t = make<List>(TUPLE);
        attrs.dict()->set(S->s_args.str(), Val(t));
        for (int64_t i = 0; i < n; i++) t->v.push(args[i]);
    }
    Val init = class_lookup(cls, S->s_init);
    if (init) {
        Val r = call(init, &self, args, n, kw, nkw);
        if (!r) return r;
        if (r.t != NONE) return fail("TypeError", "__init__() should return None");
    } else if ((n && !exception) || nkw) return fail("TypeError", "%s() takes no arguments", cls.as<Class>()->name.str()->s);
    return self;
}

Val eval_call(Node *n, Frame &f) {
    Val fn, self;
    const NativeDef *direct = nullptr;      // a method of a built-in type
    if (n->a->kind == N_ATTR) {
        self = eval(n->a->a, f);
        if (!self) return self;
        const Val &name = n->a->val;
        if (self.t == INST) {
            // Skip creating a bound method that would be thrown away at once.
            if (Val *own = self.as<Inst>()->attrs.dict()->find(name.str())) { fn = *own; self = Val(); }
            else {
                fn = class_lookup(self.as<Inst>()->cls, name);
                if (fn.t != FUNC) { fn = get_attr(self, name); self = Val(); }
            }
        } else if (self.t < FUNC) {
            if (n->cached_type != self.t) {
                n->cached = find_method(self.t, name.str()->s);
                n->cached_type = self.t;
            }
            direct = n->cached;
            if (!direct) return get_attr(self, name);       // raises AttributeError
        } else { fn = get_attr(self, name); self = Val(); }
    } else fn = eval(n->a, f);
    if (!fn && !direct) return Val();

    Vec<Val> args;
    args.reserve(n->list.n);
    for (Node *a : n->list) {
        if (a->kind == N_STAR) {
            Val v = eval(a->a, f);
            if (!v || !(v = to_list(v))) return Val();
            for (Val &x : v.list()->v) args.push(x);
            continue;
        }
        Val v = eval(a, f);
        if (!v) return v;
        args.push(static_cast<Val &&>(v));
    }
    Vec<Kw> kw;
    for (Node *a : n->list2) {
        Val v = eval(a->a, f);
        if (!v) return v;
        if (a->kind == N_STARSTAR) {
            if (v.t != DICT) return fail("TypeError", "argument after ** must be a dict");
            for (Dict::Entry &e : v.dict()->entries) {
                if (!e.k) continue;
                if (e.k.t != STR) return fail("TypeError", "keywords must be strings");
                kw.push({e.k, e.v});
            }
        } else kw.push({a->val, v});
    }
    if (direct) {
        Native tmp(direct);
        tmp.refs = 1;                       // lives on the stack, so must never reach zero
        Val callee(&tmp);
        Val r = call(callee, &self, args.d, args.n, kw.d, kw.n);
        return r;
    }
    // super() needs to know which method it's in.
    if (fn.t == NATIVE && !args.n && !strcmp(fn.as<Native>()->def->name, "super")) {
        // Step out of any lambdas to the method itself.
        if (!f.fn || f.fn->owner.t != CLASS || !f.env->slots.n || !f.env->slots[0].v)
            return fail("RuntimeError", "super() only works directly inside a method");
        Val base = f.fn->owner.as<Class>()->base;
        return make<Super>(f.env->slots[0].v, base);
    }
    return call(fn, self ? &self : nullptr, args.d, args.n, kw.d, kw.n);
}

// A comprehension's variable is its own, so the type of an outer one with the
// same name doesn't apply to it.
bool assign_loose(Node *t, const Val &x, Frame &f) {
    if (t->kind != N_NAME) return assign(t, x, f);
    if (!f.env) { f.scope->set(t->val.str(), x); return true; }
    for (Env::Slot &s : f.env->slots) if (s.name.o == t->val.o) { s.v = x; return true; }
    f.env->slots.push({t->val, x});
    return true;
}

// Runs the remaining `for` clauses of a comprehension and collects results.
bool comprehend(Node *n, int64_t depth, const Val &out, Frame &f) {
    if (depth == n->list.n) {
        Val v = eval(n->a, f);
        if (!v) return false;
        if (n->op == '[') { out.list()->v.push(v); return true; }
        uint64_t h;
        if (!hash_of(v, &h)) return false;
        Val x = Val::none();
        if (n->op == ':' && !(x = eval(n->b, f))) return false;
        out.dict()->set(v, h, x);
        return true;
    }
    Node *c = n->list[depth];
    Val src = eval(c->b, f);
    if (!src) return false;
    Iter it;
    if (!it.start(src)) return false;
    Val x;
    int r;
    while ((r = it.next(&x)) == 1) {
        if (check_interrupt()) {
            interrupted();
            return false;
        }
        if (!assign_loose(c->a, x, f)) return false;
        bool keep = true;
        for (Node *cond : c->list) {
            Val v = eval(cond, f);
            int t = v ? truthy(v) : -1;
            if (t < 0) return false;
            if (!t) { keep = false; break; }
        }
        if (keep && !comprehend(n, depth + 1, out, f)) return false;
    }
    return r == 0;
}

void target_names(Node *t, Vec<Val> &names) {
    if (t->kind == N_NAME) names.push(t->val);
    else if (t->kind == N_TUPLE || t->kind == N_LIST) for (Node *x : t->list) target_names(x, names);
}

Val comprehension(Node *n, Frame &f) {
    // A comprehension's variables are its own: put back whatever they hid.
    Vec<Val> names, saved;
    for (Node *c : n->list) target_names(c->a, names);
    for (Val &name : names) {
        Val *v = f.env ? env_find(f.env, name) : f.scope->find(name.str());
        saved.push(v ? *v : Val());
    }
    Val out;
    if (n->op == '[') out = make<List>(LIST);
    else out = make<Dict>(n->op == ':' ? DICT : SET);
    bool ok = comprehend(n, 0, out, f);
    for (int64_t i = 0; i < names.n; i++) {
        if (f.env) {
            for (Env::Slot &s : f.env->slots) if (s.name.o == names[i].o) s.v = saved[i];
        } else if (saved[i]) f.scope->set(names[i].str(), saved[i]);
        else {
            uint64_t h;
            if (hash_of(names[i], &h)) f.scope->remove(names[i], h);
        }
    }
    return ok ? out : Val();
}

Val eval(Node *n, Frame &f) {
    switch (n->kind) {
    case N_CONST: return n->val;
    case N_NAME: return lookup(f, n->val);
    default: break;
    }
    if (too_deep()) return Val();
    switch (n->kind) {
    case N_FSTR: {
        Text out;
        for (Node *p : n->list) {
            if (p->kind == N_CONST) { out.add(p->val); continue; }
            Val v = eval(p->a, f);
            if (!v) return v;
            if (p->op == 'r') v = repr(v);
            else if (p->op == 's') v = to_str(v);
            if (!v) return v;
            if (p->b) {
                Val spec = eval(p->b, f);
                if (!spec) return spec;
                v = format_value(v, spec.str()->s, spec.str()->n);
            } else v = to_str(v);
            if (!v) return v;
            out.add(v);
        }
        return out.done();
    }
    case N_LIST: case N_TUPLE: {
        auto *l = make<List>(n->kind == N_LIST ? LIST : TUPLE);
        Val out = l;
        l->v.reserve(n->list.n);
        for (Node *x : n->list) {
            Val v = eval(x, f);
            if (!v) return v;
            l->v.push(static_cast<Val &&>(v));
        }
        return out;
    }
    case N_DICT: case N_SET: {
        auto *d = make<Dict>(n->kind == N_DICT ? DICT : SET);
        Val out = d;
        for (int64_t i = 0; i < n->list.n; i++) {
            Val k = eval(n->list[i], f);
            uint64_t h;
            if (!k || !hash_of(k, &h)) return Val();
            Val v = Val::none();
            if (n->kind == N_DICT && !(v = eval(n->list[++i], f))) return v;
            d->set(k, h, v);
        }
        return out;
    }
    case N_BIN: {
        Val a = eval(n->a, f);
        if (!a) return a;
        Val b = eval(n->b, f);
        if (!b) return b;
        return binary(n->op, a, b);
    }
    case N_NEG: case N_POS: case N_INVERT: {
        Val v = eval(n->a, f);
        if (!v) return v;
        if (n->kind == N_INVERT && v.is_int()) return Val::integer(~v.i);
        if (n->kind == N_NEG && v.is_int()) return int_op(O_SUB, 0, v.i);
        if (n->kind == N_NEG && v.t == FLOAT) return Val::real(-v.f);
        if (n->kind == N_POS && v.is_num()) return v.t == BOOL ? Val::integer(v.i) : v;
        if (n->kind == N_NEG && v.t == INST) {
            Val m = get_attr(v, intern("__neg__"), true);
            if (m) return call(m, nullptr, nullptr, 0);
        }
        return fail("TypeError", "bad operand type for unary %c: '%s'", n->kind == N_NEG ? '-' : n->kind == N_POS ? '+' : '~', type_name(v));
    }
    case N_AND: case N_OR: {
        Val a = eval(n->a, f);
        if (!a) return a;
        int t = truthy(a);
        if (t < 0) return Val();
        return t == (n->kind == N_OR) ? a : eval(n->b, f);
    }
    case N_NOT: {
        Val v = eval(n->a, f);
        if (!v) return v;
        int t = truthy(v);
        return t < 0 ? Val() : Val::boolean(!t);
    }
    case N_CMP: {
        Val left = eval(n->list[0]->a, f);
        if (!left) return left;
        for (int64_t i = 1; i < n->list.n; i++) {
            Val right = eval(n->list[i]->a, f);
            if (!right) return right;
            int r = compare(n->list[i]->op, left, right);
            if (r < 0) return Val();
            if (!r) return Val::boolean(false);
            left = right;
        }
        return Val::boolean(true);
    }
    case N_IFEXP: {
        Val c = eval(n->a, f);
        if (!c) return c;
        int t = truthy(c);
        return t < 0 ? Val() : eval(t ? n->b : n->c, f);
    }
    case N_CALL: return eval_call(n, f);
    case N_ATTR: {
        Val o = eval(n->a, f);
        return o ? get_attr(o, n->val) : o;
    }
    case N_INDEX: {
        Val o = eval(n->a, f);
        if (!o) return o;
        if (n->b->kind == N_SLICE) return slice(o, n->b, f);
        Val i = eval(n->b, f);
        return i ? get_item(o, i) : i;
    }
    case N_LAMBDA: return make_function(n, f, intern("<lambda>"));
    case N_COMP: return comprehension(n, f);
    default: return fail("SyntaxError", "that can't be used as a value");
    }
}

bool delete_target(Node *t, Frame &f) {
    if (t->kind == N_TUPLE || t->kind == N_LIST) {
        for (Node *x : t->list) if (!delete_target(x, f)) return false;
        return true;
    }
    if (t->kind == N_NAME) return unstore(f, t->val);
    Val o = eval(t->a, f);
    if (!o) return false;
    uint64_t h;
    if (t->kind == N_ATTR) {
        if (o.t == INST && hash_of(t->val, &h) && o.as<Inst>()->attrs.dict()->remove(t->val, h)) return true;
        fail("AttributeError", "'%s' object has no attribute '%s'", type_name(o), t->val.str()->s);
        return false;
    }
    Val i = eval(t->b, f);
    if (!i) return false;
    if (o.t == LIST) {
        int64_t at;
        if (!sequence_index(i, o.list()->v.n, "list", &at)) return false;
        o.list()->v.remove(at);
        return true;
    }
    if (o.t == DICT) {
        if (!hash_of(i, &h)) return false;
        if (o.dict()->remove(i, h)) return true;
        key_error(i);
        return false;
    }
    fail("TypeError", "'%s' object doesn't support item deletion", type_name(o));
    return false;
}

bool define_class(Node *n, Frame &f) {
    auto *c = make<Class>();
    Val cls = c;
    c->name = n->val;
    c->base = Val::none();
    c->attrs = make<Dict>(DICT);
    if (n->b) {
        Val base = eval(n->b, f);
        if (!base) return false;
        if (base.t == CLASS) { c->base = base; c->is_exception = base.as<Class>()->is_exception; }
        else if (base.t != NATIVE || strcmp(base.as<Native>()->def->name, "object")) {
            fail("TypeError", "can't inherit from built-in types in scone python");
            return false;
        }
    }
    Frame body;
    body.scope = c->attrs.dict();
    body.closure = f.env ? Val(f.env) : f.closure;
    body.module = f.module;
    Flow flow = run_block(n->a, body);
    if (flow == FAILED) { f.line = body.line; return false; }
    for (Dict::Entry &e : c->attrs.dict()->entries)
        if (e.v.t == FUNC && !e.v.as<Func>()->owner) e.v.as<Func>()->owner = cls;
    for (Node *d : n->list2) {
        Val dec = eval(d, f);
        if (!dec) return false;
        Val arg = cls;
        cls = call(dec, nullptr, &arg, 1);
        if (!cls) return false;
    }
    return store(f, n->val, cls);
}

int exception_matches(const Val &e, const Val &cls) {
    if (cls.t == TUPLE) {
        for (Val &c : cls.list()->v) { int r = exception_matches(e, c); if (r) return r; }
        return 0;
    }
    if (cls.t != CLASS || !cls.as<Class>()->is_exception) {
        fail("TypeError", "except needs an exception class, not %s", type_name(cls));
        return -1;
    }
    return is_subclass(e.as<Inst>()->cls, cls);
}

Flow run_try(Node *n, Frame &f) {
    int depth = S->depth;
    Flow flow = run_block(n->a, f);
    if (flow == FAILED && n->list.n) {
        S->depth = depth;
        Val e = S->error;
        Vec<TraceEntry> trace;
        trace.swap(S->trace);
        int line = f.line;
        S->error = Val();
        // A bare `except:` doesn't catch Ctrl+C or exit(), so programs can always be stopped.
        Val everything = *S->builtins.dict()->find(intern("Exception").str());
        bool handled = false;
        for (Node *x : n->list) {
            Val cls = everything;
            if (x->a && !(cls = eval(x->a, f))) { handled = true; break; }      // the new error wins
            int m = exception_matches(e, cls);
            if (m < 0) { handled = true; break; }
            if (!m) continue;
            handled = true;
            if (x->val && !store(f, x->val, e)) break;
            Val outer = f.handling;
            f.handling = e;
            flow = run_block(x->b, f);
            f.handling = outer;
            break;
        }
        if (!handled) {
            S->error = e;
            S->trace.swap(trace);
            f.line = line;
        }
    } else if (flow == NEXT && n->b) flow = run_block(n->b, f);
    if (n->c) {
        Val e = S->error, ret = f.ret;
        Vec<TraceEntry> trace;
        trace.swap(S->trace);
        int line = f.line;
        S->error = Val();
        Flow last = run_block(n->c, f);
        if (last != NEXT) return last;
        S->error = e;
        S->trace.swap(trace);
        f.ret = ret;
        if (flow == FAILED) f.line = line;
    }
    return flow;
}

Flow run_loop_body(Node *b, Frame &f) {
    Flow r = run_block(b, f);
    return r == CONTINUE ? NEXT : r;
}

Flow run_statement(Node *n, Frame &f) {
    f.line = n->line;
    if (check_interrupt()) {
        interrupted();
        return FAILED;
    }
    switch (n->kind) {
    case N_EXPR: return eval(n->a, f) ? NEXT : FAILED;
    case N_ASSIGN: {
        Val v = eval(n->a, f);
        if (!v) return FAILED;
        for (Node *t : n->list) if (!assign(t, v, f)) return FAILED;
        return NEXT;
    }
    case N_DECLS:
        for (Node *d : n->list) if (!declare(d, f)) return FAILED;
        return NEXT;
    case N_AUG: {
        // Evaluate `a` and `i` of a[i] += x only once.
        Val o, i, old;
        if (n->a->kind == N_NAME) old = lookup(f, n->a->val);
        else {
            o = eval(n->a->a, f);
            if (!o) return FAILED;
            if (n->a->kind == N_INDEX) { i = eval(n->a->b, f); if (i) old = get_item(o, i); }
            else old = get_attr(o, n->a->val);
        }
        if (!old) return FAILED;
        Val x = eval(n->b, f);
        if (!x) return FAILED;
        if (n->op == O_ADD && old.t == LIST) {      // changes the list itself, as Python does
            Val more = to_list(x);
            if (!more) return FAILED;
            for (Val &m : more.list()->v) old.list()->v.push(m);
        } else {
            old = binary(n->op, old, x);
            if (!old) return FAILED;
        }
        bool ok = n->a->kind == N_NAME ? store(f, n->a->val, old)
                : n->a->kind == N_INDEX ? set_item(o, i, old) : set_attr(o, n->a->val, old);
        return ok ? NEXT : FAILED;
    }
    case N_IF:
        for (Node *at = n; at; at = at->c) {
            if (at->kind == N_BLOCK) return run_block(at, f);
            f.line = at->line;
            Val c = eval(at->a, f);
            int t = c ? truthy(c) : -1;
            if (t < 0) return FAILED;
            if (t) return run_block(at->b, f);
        }
        return NEXT;
    case N_WHILE:
        for (;;) {
            f.line = n->line;
            Val c = eval(n->a, f);
            int t = c ? truthy(c) : -1;
            if (t < 0) return FAILED;
            if (!t) return n->c ? run_block(n->c, f) : NEXT;
            Flow r = run_loop_body(n->b, f);
            if (r == BREAK) return NEXT;
            if (r != NEXT) return r;
        }
    case N_FOR: {
        Val src = eval(n->list[0], f);
        Iter it;
        if (!src || !it.start(src)) return FAILED;
        for (;;) {
            Val x;
            f.line = n->line;
            int r = it.next(&x);
            if (r < 0) return FAILED;
            if (!r) return n->c ? run_block(n->c, f) : NEXT;
            if (!assign(n->a, x, f)) return FAILED;
            Flow flow = run_loop_body(n->b, f);
            if (flow == BREAK) return NEXT;
            if (flow != NEXT) return flow;
        }
    }
    case N_DEF: {
        Val fn = make_function(n, f, n->val);
        for (int64_t i = 0; fn && i < n->list2.n; i++) {
            Val dec = eval(n->list2[i], f);
            if (!dec) return FAILED;
            Val arg = fn;
            fn = call(dec, nullptr, &arg, 1);
        }
        return fn && store(f, n->val, fn) ? NEXT : FAILED;
    }
    case N_CLASS: return define_class(n, f) ? NEXT : FAILED;
    case N_RETURN:
        f.ret = n->a ? eval(n->a, f) : Val::none();
        return f.ret ? RETURN : FAILED;
    case N_BREAK: return BREAK;
    case N_CONTINUE: return CONTINUE;
    case N_PASS: return NEXT;
    case N_DEL: return delete_target(n->a, f) ? NEXT : FAILED;
    case N_ASSERT: {
        Val c = eval(n->a, f);
        int t = c ? truthy(c) : -1;
        if (t < 0) return FAILED;
        if (t) return NEXT;
        Val msg;
        if (n->b && (!(msg = eval(n->b, f)) || !(msg = to_str(msg)))) return FAILED;
        fail("AssertionError", "%s", msg ? msg.str()->s : "");
        return FAILED;
    }
    case N_RAISE: {
        Val e = n->a ? eval(n->a, f) : f.handling;
        if (!e) { if (!n->a) fail("RuntimeError", "nothing to re-raise"); return FAILED; }
        if (e.t == CLASS && e.as<Class>()->is_exception) { e = call(e, nullptr, nullptr, 0); if (!e) return FAILED; }
        if (e.t != INST || !e.as<Inst>()->cls.as<Class>()->is_exception) {
            fail("TypeError", "exceptions must derive from BaseException");
            return FAILED;
        }
        set_error(e);
        return FAILED;
    }
    case N_TRY: return run_try(n, f);
    case N_IMPORT:
        for (Node *a : n->list) {
            Val m = import_module(a->val);
            // `import a.b` gives you `a`, with b inside it. `import a.b as c` gives you b.
            const char *name = a->val.str()->s, *dot = find_char(name, '.');
            if (m && dot && a->a == a) m = import_module(intern(name, dot - name));
            if (!m || !store(f, a->a == a && dot ? intern(name, dot - name) : a->a->val, m)) return FAILED;
        }
        return NEXT;
    case N_FROM: {
        Val m = import_module(n->val);
        if (!m) return FAILED;
        if (!n->list.n) {
            for (Dict::Entry &e : m.as<Module>()->attrs.dict()->entries)
                if (e.k && e.k.str()->s[0] != '_' && !store(f, e.k, e.v)) return FAILED;
            return NEXT;
        }
        for (Node *a : n->list) {
            Val v = get_attr(m, a->val, true);
            if (!v && module_exists(join(n->val, a->val))) {      // a file in that folder
                v = import_module(join(n->val, a->val));
                if (!v) return FAILED;
            }
            if (!v) {
                fail("ImportError", "cannot import name '%s' from '%s'", a->val.str()->s, n->val.str()->s);
                return FAILED;
            }
            if (!store(f, a->a->val, v)) return FAILED;
        }
        return NEXT;
    }
    default:
        fail("SyntaxError", "unknown statement");
        return FAILED;
    }
}

Flow run_block(Node *b, Frame &f) {
    if (too_deep()) return FAILED;
    for (Node *s : b->list) {
        Flow r = run_statement(s, f);
        if (r != NEXT) return r;
    }
    return NEXT;
}

}

Val call(const Val &f, const Val *self, Val *args, int64_t n, Kw *kw, int64_t nkw) {
    switch (f.t) {
    case FUNC: return call_function(f, self, args, n, kw, nkw);
    case NATIVE: {
        const NativeDef *d = f.as<Native>()->def;
        if (nkw && !d->kw) return fail("TypeError", "%s() takes no keyword arguments", d->name);
        if (!self && is_str_method(d)) {        // str.upper("x")
            if (!n) return fail("TypeError", "%s() needs a string", d->name);
            self = &args[0];
            args++;
            n--;
            if (self->t != STR) return fail("TypeError", "%s() needs a string", d->name);
        }
        if (n < d->min || (d->max >= 0 && n > d->max)) {
            if (d->min == d->max) return fail("TypeError", "%s() takes %d argument%s (%ld given)", d->name, d->min, d->min == 1 ? "" : "s", n);
            if (n < d->min) return fail("TypeError", "%s() needs at least %d argument%s (%ld given)", d->name, d->min, d->min == 1 ? "" : "s", n);
            return fail("TypeError", "%s() takes at most %d arguments (%ld given)", d->name, d->max, n);
        }
        Val nothing;
        Args a{self ? self : &nothing, args, n, kw, nkw};
        return d->fn(a);
    }
    case BOUND: {
        auto *b = f.as<Bound>();
        Val fn = b->fn, me = b->self;
        return call(fn, &me, args, n, kw, nkw);
    }
    case CLASS: return instantiate(f, args, n, kw, nkw);
    case INST: {
        Val m = get_attr(f, S->s_call, true);
        if (m) return call(m, nullptr, args, n, kw, nkw);
        break;
    }
    default: break;
    }
    return fail("TypeError", "'%s' object is not callable", type_name(f));
}

void set_attr_in(const Val &dict, const char *name, const Val &v) { dict.dict()->set(intern(name).str(), v); }

// ---- modules and sessions ----------------------------------------------------------------

namespace {

Val new_module(const char *name) {
    auto *m = make<Module>();
    Val out = m;
    m->name = new_str(name);
    m->attrs = make<Dict>(DICT);
    return out;
}

// Run source code in a module. With `echo`, print the value of a lone expression.
bool run_source(const Val &module, const char *src, int64_t n, bool echo) {
    int line = 0;
    Node *b = parse(src, n, &line);
    if (!b) {
        S->trace.clear();
        S->trace.push({module.as<Module>()->name, Val::none(), line});
        return false;
    }
    Frame f;
    f.module = module.as<Module>();
    f.scope = f.module->attrs.dict();
    bool ok;
    if (echo && b->list.n == 1 && b->list[0]->kind == N_EXPR) {
        f.line = b->line;
        Val v = eval(b->list[0]->a, f);
        ok = static_cast<bool>(v);
        if (ok && v.t != NONE) {
            Val r = repr(v);
            ok = static_cast<bool>(r);
            if (ok) { console_write(r.str()->s, static_cast<size_t>(r.str()->n)); print("\n"); }
        }
    } else ok = run_block(b, f) != FAILED;
    if (!ok) S->trace.push({f.module->name, Val::none(), f.line});
    return ok;
}

void print_error() {
    if (error_is("SystemExit")) { S->error = Val(); return; }
    Val e = S->error;
    Vec<TraceEntry> trace;
    trace.swap(S->trace);
    S->error = Val();
    gfx_end();
    print("\x1b[91m");
    for (int64_t i = trace.n - 1, shown = 0; i >= 0; i--, shown++) {
        if (shown == 8 && i > 8) {
            kprintf("  ... %ld more ...\n", i - 7);
            i = 7;
        }
        TraceEntry &t = trace[i];
        kprintf("  %s, line %d%s%s\n", t.file.str()->s, t.line, t.function.t == STR ? ", in " : "",
                t.function.t == STR ? t.function.str()->s : "");
    }
    print(type_name(e));
    Val msg = to_str(e);
    if (msg && msg.str()->n) {
        print(": ");
        console_write(msg.str()->s, static_cast<size_t>(msg.str()->n));
    }
    S->error = Val();
    print("\x1b[0m\n");
}

void add_exceptions() {
    const char *const list[][2] = {
        {"BaseException", nullptr}, {"Exception", "BaseException"}, {"KeyboardInterrupt", "BaseException"},
        {"SystemExit", "BaseException"}, {"ArithmeticError", "Exception"}, {"ZeroDivisionError", "ArithmeticError"},
        {"OverflowError", "ArithmeticError"}, {"LookupError", "Exception"}, {"IndexError", "LookupError"},
        {"KeyError", "LookupError"}, {"AssertionError", "Exception"}, {"AttributeError", "Exception"},
        {"EOFError", "Exception"}, {"ImportError", "Exception"}, {"ModuleNotFoundError", "ImportError"},
        {"MemoryError", "Exception"}, {"NameError", "Exception"}, {"UnboundLocalError", "NameError"},
        {"OSError", "Exception"}, {"RuntimeError", "Exception"}, {"NotImplementedError", "RuntimeError"},
        {"RecursionError", "RuntimeError"}, {"StopIteration", "Exception"}, {"SyntaxError", "Exception"},
        {"TypeError", "Exception"}, {"ValueError", "Exception"},
    };
    Dict *b = S->builtins.dict();
    for (auto &e : list) {
        auto *c = make<Class>();
        Val cls = c;
        c->name = intern(e[0]);
        c->base = e[1] ? *b->find(intern(e[1]).str()) : Val::none();
        c->attrs = make<Dict>(DICT);
        c->is_exception = true;
        b->set(c->name.str(), cls);
    }
}

void start_session(const char *name, int argc, char **argv) {
    S->interned = make<Dict>(DICT);
    S->builtins = make<Dict>(DICT);
    S->modules = make<Dict>(DICT);
    S->argv = make<List>(LIST);
    for (int i = 0; i < argc; i++) S->argv.list()->v.push(new_str(argv[i]));
    int64_t folder = 0;
    for (int64_t i = 0; name[i]; i++) if (name[i] == '/') { folder = i + 1; break; }
    S->folder = new_str(name, folder);
    S->random = __builtin_ia32_rdtsc() | 1;
    S->s_init = intern("__init__"); S->s_str = intern("__str__"); S->s_repr = intern("__repr__");
    S->s_eq = intern("__eq__"); S->s_lt = intern("__lt__"); S->s_len = intern("__len__");
    S->s_getitem = intern("__getitem__"); S->s_setitem = intern("__setitem__");
    S->s_contains = intern("__contains__"); S->s_iter = intern("__iter__"); S->s_next = intern("__next__");
    S->s_call = intern("__call__"); S->s_bool = intern("__bool__"); S->s_hash = intern("__hash__");
    S->s_args = intern("args"); S->s_main = intern("__main__"); S->s_name = intern("__name__");
    add_exceptions();
    add_builtins(S->builtins.dict());
}

void repl() {
    Val m = new_module("<typed>");
    m.as<Module>()->attrs.dict()->set(S->s_name.str(), S->s_main);
    static History history;
    print("scone pseudo-python. exit() or Ctrl+D to leave, Ctrl+C to interrupt.\n");
    char line[512];
    for (;;) {
        Text src;
        long n = readline("\x1b[95m>>>\x1b[0m ", line, sizeof line, &history);
        if (n == READ_EOF) return;
        if (n == READ_INTERRUPTED) continue;
        src.add(line, n);
        src.add('\n');
        bool cancelled = false;
        while (incomplete(src.b.d, src.b.n)) {
            n = readline("\x1b[95m...\x1b[0m ", line, sizeof line, &history);
            if (n < 0) { cancelled = true; break; }
            src.add(line, n);
            src.add('\n');
        }
        S->error = Val();
        if (cancelled) continue;
        S->depth = 0;
        S->trace.clear();
        if (!run_source(m, src.b.d, src.b.n, true)) {
            if (error_is("SystemExit")) return;
            print_error();
        }
        gfx_end();
    }
}

struct Job { const char *name, *src; size_t len; int argc; char **argv; };

// Kept apart from run_session because of the setjmp there.
[[gnu::noinline]] void run_job(const Job &job) {
    start_session(job.name, job.argc, job.argv);
    if (!job.src) { repl(); return; }
    Val m = new_module(job.name);
    m.as<Module>()->attrs.dict()->set(S->s_name.str(), S->s_main);
    if (!run_source(m, job.src, static_cast<int64_t>(job.len), false)) print_error();
}

[[gnu::noinline]] void run_session(const Job &job) {
    auto *s = static_cast<Session *>(kmalloc(sizeof(Session)));
    if (!s) { print("Not enough memory to start Python.\n"); return; }
    memset(static_cast<void *>(s), 0, sizeof *s);       // every field is happy to start as zeros
    S = s;
    if (!__builtin_setjmp(S->fatal)) run_job(job);
    gfx_end();
    // Free everything that's left without running destructors.
    while (all.next != &all) {
        Alloc *a = all.next;
        all.next = a->next;
        kfree(a);
    }
    all.prev = &all;
    kfree(S);
    S = nullptr;
    interrupt_requested = false;
}

}

Val import_module(const Val &name) {
    Dict *mods = S->modules.dict();
    if (Val *m = mods->find(name.str())) return *m;
    if (too_deep()) return Val();
    // For a.b.c, first a.b, which it then becomes a part of.
    const char *s = name.str()->s, *last = nullptr;
    for (const char *c = s; *c; c++) if (*c == '.') last = c;
    Val parent;
    if (last) {
        parent = import_module(intern(s, last - s));
        if (!parent) return parent;
    }
    Val m = last ? Val() : import_native(s);
    if (S->error) return Val();
    if (!m) {
        bool folder = false;
        const Embedded *e = find_module(name, &folder);
        if (!e && !folder) return fail("ModuleNotFoundError", "no module named '%s'", s);
        m = new_module(e ? e->name : s);
        m.as<Module>()->attrs.dict()->set(S->s_name.str(), name);
        mods->set(name.str(), m);
        if (e && !run_source(m, e->start, e->end - e->start, false)) {
            uint64_t h;
            // Don't leave a half-loaded module behind.
            if (hash_of(name, &h)) mods->remove(name, h);
            return Val();
        }
    } else mods->set(name.str(), m);
    if (last) set_attr_in(parent.as<Module>()->attrs, last + 1, m);
    return m;
}

}

void py_run(const char *name, const char *source, size_t length, int argc, char **argv) {
    py::run_session({name, source, length, argc, argv});
}

void py_repl() { py::run_session({"", nullptr, 0, 0, nullptr}); }
