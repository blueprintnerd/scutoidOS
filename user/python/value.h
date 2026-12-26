#pragma once
#include <initializer_list>
#include <new>
#include <stddef.h>
#include <stdint.h>
#include "klib.h"

// Values and objects. Objects are reference counted. Reference cycles aren't
// collected while a program runs, but every allocation goes through alloc(),
// and the lot is freed when the program ends.

namespace py {

void *alloc(size_t n);          // never returns null: running out ends the program
void dealloc(void *p);

enum Type : uint8_t {
    ERR,                        // "an exception is set", or "nothing here"
    NONE, BOOL, INT, FLOAT,
    STR, LIST, TUPLE, DICT, SET, RANGE, FUNC, NATIVE, BOUND, CLASS, INST, MODULE, SUPER, ENV,
    CHAR,                       // never a value's type: a char is a STR with is_char set
};

struct Obj {
    uint32_t refs = 0;
    Type type;
    Obj *next_dead = nullptr;
    explicit Obj(Type t) : type(t) {}
};
void destroy(Obj *o);

struct Str; struct List; struct Dict; struct Range; struct Func; struct Native;
struct Bound; struct Class; struct Inst; struct Module; struct Super; struct Env;

struct Val {
    Type t = ERR;
    union { int64_t i; double f; Obj *o; };

    Val() : i(0) {}
    Val(Obj *obj) : t(obj->type), o(obj) { o->refs++; }
    Val(const Val &v) : t(v.t), i(v.i) { if (t >= STR) o->refs++; }
    Val(Val &&v) noexcept : t(v.t), i(v.i) { v.t = ERR; }
    ~Val() { if (t >= STR && --o->refs == 0) destroy(o); }
    Val &operator=(Val v) {
        Type tt = t; t = v.t; v.t = tt;
        int64_t ii = i; i = v.i; v.i = ii;
        return *this;
    }
    explicit operator bool() const { return t != ERR; }

    static Val none() { Val v; v.t = NONE; return v; }
    static Val boolean(bool b) { Val v; v.t = BOOL; v.i = b; return v; }
    static Val integer(int64_t n) { Val v; v.t = INT; v.i = n; return v; }
    static Val real(double d) { Val v; v.t = FLOAT; v.f = d; return v; }

    inline Str *str() const;
    inline List *list() const;      // LIST or TUPLE
    inline Dict *dict() const;      // DICT or SET
    template <class T> T *as() const { return static_cast<T *>(o); }
    bool is_int() const { return t == INT || t == BOOL; }
    bool is_num() const { return is_int() || t == FLOAT; }
    double num() const { return t == FLOAT ? f : static_cast<double>(i); }
};

template <class T> struct Vec {
    T *d = nullptr;
    int64_t n = 0, cap = 0;

    Vec() {}
    Vec(const Vec &) = delete;
    Vec &operator=(const Vec &) = delete;
    ~Vec() { clear(); }
    void clear() {
        T *old = d;
        int64_t count = n;
        d = nullptr;
        n = cap = 0;
        for (int64_t i = 0; i < count; i++) old[i].~T();
        if (old) dealloc(old);
    }
    void reserve(int64_t want) {
        if (want <= cap) return;
        int64_t c = cap * 2 > want ? cap * 2 : want < 4 ? 4 : want;
        // Everything stored here can be moved by copying its bytes.
        auto *fresh = static_cast<T *>(alloc(static_cast<size_t>(c) * sizeof(T)));
        if (n) memcpy(static_cast<void *>(fresh), static_cast<const void *>(d), static_cast<size_t>(n) * sizeof(T));
        if (d) dealloc(d);
        d = fresh;
        cap = c;
    }
    void push(T v) {
        if (n == cap) reserve(n + 1);
        new (&d[n++]) T(static_cast<T &&>(v));
    }
    T pop() { T v = static_cast<T &&>(d[n - 1]); d[--n].~T(); return v; }
    void insert(int64_t at, T v) {
        if (n == cap) reserve(n + 1);
        memmove(static_cast<void *>(d + at + 1), static_cast<const void *>(d + at), static_cast<size_t>(n - at) * sizeof(T));
        new (&d[at]) T(static_cast<T &&>(v));
        n++;
    }
    T remove(int64_t at) {
        T v = static_cast<T &&>(d[at]);
        d[at].~T();
        memmove(static_cast<void *>(d + at), static_cast<const void *>(d + at + 1), static_cast<size_t>(n - at - 1) * sizeof(T));
        n--;
        return v;
    }
    void swap(Vec &o) {
        T *td = d; d = o.d; o.d = td;
        int64_t tn = n; n = o.n; o.n = tn;
        int64_t tc = cap; cap = o.cap; o.cap = tc;
    }
    T &operator[](int64_t i) { return d[i]; }
    const T &operator[](int64_t i) const { return d[i]; }
    T *begin() { return d; }
    T *end() { return d + n; }
};

// Strings are bytes. ASCII behaves as you'd expect; anything else counts as
// several characters.
struct Str : Obj {
    uint64_t hash = 0;          // 0: not computed yet
    int64_t n;
    bool is_char = false;       // from `char c = 'A'`: one character that also does arithmetic
    char s[1];                  // n bytes and a '\0'
    explicit Str(int64_t len) : Obj(STR), n(len) {}
};

struct List : Obj {
    Vec<Val> v;
    explicit List(Type t) : Obj(t) {}
};

struct Dict : Obj {             // keeps insertion order; a SET just ignores the values
    struct Entry { Val k, v; uint64_t hash; };      // k is ERR once deleted
    Vec<Entry> entries;
    int32_t *table = nullptr;   // index into entries, or -1 empty, -2 deleted
    int64_t cap = 0, used = 0, live = 0;
    explicit Dict(Type t) : Obj(t) {}
    ~Dict() { if (table) dealloc(table); }

    // These need a hashable key: check with hash_of() first.
    Val *find(const Val &k, uint64_t h);
    void set(const Val &k, uint64_t h, Val v);
    bool remove(const Val &k, uint64_t h);
    void clear();
    // Shortcuts for string keys.
    Val *find(Str *k);
    void set(Str *k, Val v);
private:
    int64_t slot_of(const Val &k, uint64_t h);
    void rebuild();
};

struct Range : Obj {
    int64_t start, stop, step;
    Range(int64_t a, int64_t b, int64_t c) : Obj(RANGE), start(a), stop(b), step(c) {}
    int64_t count() const;
};

struct Env : Obj {              // the local variables of one function call
    struct Slot { Val name, v; Type type = ERR; };     // type: from `int x`, or ERR for any
    Vec<Slot> slots;
    Val parent;                 // the enclosing function's Env, if any
    Env() : Obj(ENV) {}
};

struct Node;
struct Func : Obj {
    Node *def;
    Val name, closure, module, owner;       // owner: the class it was defined in, for super()
    Vec<Val> defaults;
    explicit Func(Node *d) : Obj(FUNC), def(d) {}
};

struct Kw { Val name, v; };

struct Args {
    const Val *self;            // for methods
    Val *v;
    int64_t n;
    Kw *kw;
    int64_t nkw;
    const Val &operator[](int64_t i) const { return v[i]; }
};
typedef Val (*NativeFn)(Args &a);

struct NativeDef {
    const char *name;
    NativeFn fn;
    int min, max;               // number of arguments; max -1 means any
    bool kw = false;            // accepts keyword arguments
    Type makes = ERR;           // for int, str, list...: the type this is
};
struct Native : Obj {
    const NativeDef *def;
    explicit Native(const NativeDef *d) : Obj(NATIVE), def(d) {}
};

struct Bound : Obj {
    Val self, fn;
    Bound(const Val &s, const Val &f) : Obj(BOUND), self(s), fn(f) {}
};

struct Class : Obj {
    Val name, base, attrs;
    bool is_exception = false;
    Class() : Obj(CLASS) {}
};

struct Inst : Obj {
    Val cls, attrs;
    Inst(const Val &c, const Val &a) : Obj(INST), cls(c), attrs(a) {}
};

struct Module : Obj {
    Val name, attrs;
    Val types;                  // DICT of declared variables' types, once there are any
    Module() : Obj(MODULE) {}
};

struct Super : Obj {
    Val self, start;            // look for attributes from `start` upwards (NONE: nowhere)
    Super(const Val &s, const Val &c) : Obj(SUPER), self(s), start(c) {}
};

Str *Val::str() const { return static_cast<Str *>(o); }
List *Val::list() const { return static_cast<List *>(o); }
Dict *Val::dict() const { return static_cast<Dict *>(o); }

template <class T, class... A> T *make(A &&...a) {
    return new (alloc(sizeof(T))) T(static_cast<A &&>(a)...);
}

Str *new_str_raw(int64_t n);
Val new_str(const char *s, int64_t n);
Val new_str(const char *s);
Val new_char(char c);
static inline bool is_char(const Val &v) { return v.t == STR && v.str()->is_char; }
// Convert a value for a variable declared with a type, as C would. False: exception set.
bool fit(Type type, Val &v, const char *what);
Val intern(const char *s, int64_t n);
Val intern(const char *s);
Val join(const Val &a, const Val &b);       // "a.b", interned
inline const char *find_char(const char *s, char c) {
    for (; *s; s++) if (*s == c) return s;
    return nullptr;
}

struct Text {                   // builds strings
    Vec<char> b;
    void add(char c) { b.push(c); }
    void add(const char *s, int64_t n) {
        if (!n) return;
        b.reserve(b.n + n);
        memcpy(b.d + b.n, s, static_cast<size_t>(n));
        b.n += n;
    }
    void add(const char *s) { add(s, static_cast<int64_t>(strlen(s))); }
    void add(const Val &str) { add(str.str()->s, str.str()->n); }
    void pad(char c, int64_t n) { while (n-- > 0) add(c); }
    Val done() { return new_str(b.d, b.n); }
};

// Sets the current exception and returns an ERR value.
[[gnu::format(printf, 2, 3)]] Val fail(const char *type, const char *fmt, ...);

// Operations. Anything returning Val gives ERR on failure; the int versions give -1.
bool too_deep();                // sets RecursionError
bool has_room(int64_t bytes);   // sets MemoryError
bool hash_of(const Val &v, uint64_t *out);
int equal(const Val &a, const Val &b);
int less(const Val &a, const Val &b);
int truthy(const Val &v);
int contains(const Val &box, const Val &item);
const char *type_name(const Val &v);
Val to_str(const Val &v);
Val repr(const Val &v);
Val length(const Val &v);
Val call(const Val &f, const Val *self, Val *args, int64_t n, Kw *kw = nullptr, int64_t nkw = 0);
Val get_attr(const Val &o, const Val &name, bool quiet = false);
Val get_item(const Val &o, const Val &index);
Val format_value(const Val &v, const char *spec, int64_t n);
Val percent_format(const Val &fmt, const Val &args);
Val to_list(const Val &iterable);
bool is_subclass(const Val &c, const Val &base);
bool is_instance(const Val &v, const Val &cls);
const NativeDef *find_method(Type t, const char *name);
bool is_str_method(const NativeDef *d);
Val native_type(const Val &v);
Val import_native(const char *name);
void add_builtins(Dict *into);

struct Iter {
    Val src;
    int64_t at = 0;
    bool start(const Val &v);               // false: exception set
    int next(Val *out);                     // 1 got one, 0 finished, -1 exception
};

// numbers.cpp
Val parse_int(const char *s, int64_t n, int base);
bool parse_float(const char *s, int64_t n, double *out);
void float_repr(Text &out, double v);
void float_fixed(Text &out, double v, int precision);
void float_exp(Text &out, double v, int precision);
void float_general(Text &out, double v, int precision);
double d_floor(double x);
double d_mod(double a, double b);
double d_pow(double a, double b);
double d_sqrt(double x);
double d_sin(double x);
double d_cos(double x);
double d_atan2(double y, double x);
double d_log(double x);
double d_exp(double x);
bool d_finite(double x);

}
