#pragma once
#include "parser.h"
#include "value.h"

namespace py {

struct TraceEntry { Val file, function; int line; };

// Everything belonging to one run of Python.
struct Session {
    void *fatal[5];             // where to jump when memory runs out
    Obj *dead;                  // objects waiting to be destroyed
    bool destroying;
    int depth;
    Val interned;               // DICT
    Val builtins;               // DICT
    Val modules;                // DICT: name -> MODULE
    Val argv;                   // LIST
    Val folder;                 // STR: the app's, such as "paint/", or ""
    Val error;                  // the current exception, if any
    Vec<TraceEntry> trace;
    uint64_t random;
    // names the interpreter looks up itself
    Val s_init, s_str, s_repr, s_eq, s_lt, s_len, s_getitem, s_setitem, s_contains, s_iter, s_next,
        s_call, s_bool, s_hash, s_args, s_main, s_name;
};
extern Session *S;

void set_error(const Val &exception);
bool error_is(const char *type);        // is the current exception of this built-in type?
void interrupted();                     // raises KeyboardInterrupt
Val binary(uint8_t op, const Val &a, const Val &b);     // op is an Op
const NativeDef *methods_of(Type t);    // ends with a null name
Val import_module(const Val &name);
void set_attr_in(const Val &dict, const char *name, const Val &v);

}
