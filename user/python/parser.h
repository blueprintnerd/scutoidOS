#pragma once
#include "value.h"

namespace py {

enum Kind : uint8_t {
    // expressions
    N_CONST, N_NAME, N_FSTR, N_FMT, N_LIST, N_TUPLE, N_DICT, N_SET, N_BIN, N_NEG, N_POS, N_INVERT,
    N_AND, N_OR, N_NOT, N_CMP, N_IFEXP, N_CALL, N_ATTR, N_INDEX, N_SLICE, N_LAMBDA, N_COMP,
    N_COMPFOR, N_STAR, N_STARSTAR,
    // statements
    N_EXPR, N_ASSIGN, N_AUG, N_IF, N_WHILE, N_FOR, N_DEF, N_CLASS, N_RETURN, N_BREAK, N_CONTINUE,
    N_PASS, N_DEL, N_ASSERT, N_RAISE, N_TRY, N_EXCEPT, N_IMPORT, N_FROM, N_BLOCK, N_PARAM, N_ALIAS, N_DECL, N_DECLS,
};

enum Op : uint8_t {
    O_ADD, O_SUB, O_MUL, O_DIV, O_FLOORDIV, O_MOD, O_POW, O_AND, O_OR, O_XOR, O_SHL, O_SHR,
    O_EQ, O_NE, O_LT, O_LE, O_GT, O_GE, O_IN, O_NOTIN, O_IS, O_ISNOT,
};

// One node type for the whole tree. What a, b, c and list mean depends on the kind.
struct Node {
    Kind kind;
    uint8_t op = 0;
    Type type = ERR;                // N_DECL, N_PARAM: declared type. N_DEF: return type
    int line;
    Val val;                        // constant, or name
    Node *a = nullptr, *b = nullptr, *c = nullptr;
    Vec<Node *> list, list2;
    // N_DEF and N_LAMBDA only:
    Vec<Val> assigned, globals, nonlocals;
    // N_CALL: remembers the last built-in method found
    const NativeDef *cached = nullptr;
    Type cached_type = ERR;
    Node(Kind k, int l) : kind(k), line(l) {}
};

// Returns an N_BLOCK, or nullptr with SyntaxError set and *error_line filled in.
Node *parse(const char *src, int64_t n, int *error_line);
// For the interactive prompt: does this need more lines?
bool incomplete(const char *src, int64_t n);

}
