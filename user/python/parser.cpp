#include "parser.h"

namespace py {

namespace {

enum TokKind : uint8_t { T_END, T_NEWLINE, T_INDENT, T_DEDENT, T_NAME, T_KEYWORD, T_NUM, T_STR, T_FSTR, T_OP };

struct Tok {
    TokKind kind;
    int line;
    uint32_t op;        // T_OP: up to three characters packed together
    Val val;            // T_NAME, T_KEYWORD, T_NUM, T_STR, T_FSTR (raw text)
    bool raw;           // T_FSTR: was rf"..."
};

constexpr uint32_t op(const char *s) {
    uint32_t v = 0;
    while (*s) v = v << 8 | static_cast<uint8_t>(*s++);
    return v;
}

const char *const keywords[] = {
    "and", "as", "assert", "break", "class", "continue", "def", "del", "elif", "else", "except",
    "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not",
    "or", "pass", "raise", "return", "try", "while", "None", "True", "False",
    "async", "await", "with", "yield",
};

bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c & 0x80); }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

void add_utf8(Text &out, uint32_t c) {
    auto put = [&](uint32_t b) { out.add(static_cast<char>(b)); };
    if (c < 0x80) put(c);
    else if (c < 0x800) { put(0xC0 | c >> 6); put(0x80 | (c & 63)); }
    else if (c < 0x10000) { put(0xE0 | c >> 12); put(0x80 | (c >> 6 & 63)); put(0x80 | (c & 63)); }
    else { put(0xF0 | (c >> 18 & 7)); put(0x80 | (c >> 12 & 63)); put(0x80 | (c >> 6 & 63)); put(0x80 | (c & 63)); }
}

// Expand backslash escapes.
Val unescape(const char *s, int64_t n) {
    Text out;
    for (int64_t i = 0; i < n; i++) {
        if (s[i] != '\\' || i + 1 == n) { out.add(s[i]); continue; }
        char c = s[++i];
        switch (c) {
        case '\n': break;
        case 'n': out.add('\n'); break;
        case 't': out.add('\t'); break;
        case 'r': out.add('\r'); break;
        case 'b': out.add('\b'); break;
        case 'a': out.add('\a'); break;
        case 'f': out.add('\f'); break;
        case 'v': out.add('\v'); break;
        case '\\': case '\'': case '"': out.add(c); break;
        case 'x': case 'u': case 'U': {
            int want = c == 'x' ? 2 : c == 'u' ? 4 : 8;
            uint32_t v = 0;
            for (int k = 0; k < want; k++) {
                char h = i + 1 < n ? s[++i] : 'z';
                int d = is_digit(h) ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : -1;
                if (d < 0) return fail("SyntaxError", "bad \\%c escape in string", c);
                v = v << 4 | static_cast<uint32_t>(d);
            }
            add_utf8(out, v);
            break;
        }
        default:
            if (c >= '0' && c <= '7') {
                uint32_t v = static_cast<uint32_t>(c - '0');
                for (int k = 0; k < 2 && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '7'; k++)
                    v = v * 8 + static_cast<uint32_t>(s[++i] - '0');
                add_utf8(out, v);
            } else {
                out.add('\\');
                out.add(c);
            }
        }
    }
    return out.done();
}

struct Lexer {
    const char *p, *end;
    int line;
    Vec<Tok> toks;
    int depth = 0;              // open brackets
    bool open_string = false;   // ended inside a triple-quoted string

    bool error(const char *msg) { fail("SyntaxError", "%s", msg); return false; }
    char at(int64_t i) const { return p + i < end ? p[i] : '\0'; }
    void add(TokKind k, Val v = Val(), uint32_t o = 0, bool raw = false) { toks.push({k, line, o, v, raw}); }

    bool string(bool raw, bool f) {
        char q = *p;
        bool triple = at(1) == q && at(2) == q;
        p += triple ? 3 : 1;
        const char *start = p;
        int first_line = line;
        for (;; p++) {
            if (p >= end) {
                open_string = triple;
                return error("string was never closed");
            }
            if (*p == '\n') {
                if (!triple) return error("string was never closed");
                line++;
            }
            if (*p == '\\') {
                p++;
                if (p < end && *p == '\n') line++;
                continue;
            }
            if (*p == q && (!triple || (at(1) == q && at(2) == q))) break;
        }
        Val v = raw || f ? new_str(start, p - start) : unescape(start, p - start);
        if (!v) return false;
        p += triple ? 3 : 1;
        toks.push({f ? T_FSTR : T_STR, first_line, 0, v, raw});
        return true;
    }

    bool number() {
        const char *start = p;
        if (*p == '0' && ((at(1) | 32) == 'x' || (at(1) | 32) == 'b' || (at(1) | 32) == 'o')) {
            p += 2;
            while (p < end && (is_alpha(*p) || is_digit(*p))) p++;
            Val v = parse_int(start, p - start, 0);
            if (!v) return false;
            add(T_NUM, v);
            return true;
        }
        bool real = false;
        while (is_digit(at(0)) || (at(0) == '_' && is_digit(at(1)))) p++;
        if (at(0) == '.') { real = true; p++; while (is_digit(at(0)) || (at(0) == '_' && is_digit(at(1)))) p++; }
        if ((at(0) | 32) == 'e' && (is_digit(at(1)) || ((at(1) == '-' || at(1) == '+') && is_digit(at(2))))) {
            real = true;
            p += 2;
            while (is_digit(at(0))) p++;
        }
        if (is_alpha(at(0))) return error("invalid number");
        if (real) {
            double d;
            if (!parse_float(start, p - start, &d)) return error("invalid number");
            add(T_NUM, Val::real(d));
        } else {
            Val v = parse_int(start, p - start, 10);
            if (!v) return false;
            add(T_NUM, v);
        }
        return true;
    }

    // `inner` is for the expressions inside f-strings: no newlines or indentation.
    bool run(bool inner) {
        Vec<int> indents;
        indents.push(0);
        bool fresh = !inner;
        while (true) {
            if (fresh) {
                int width = 0;
                while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) {
                    if (*p == '\t') width = (width / 8 + 1) * 8;
                    else if (*p == ' ') width++;
                    p++;
                }
                if (p >= end) break;
                if (*p == '#') while (p < end && *p != '\n') p++;
                if (p >= end) break;
                if (*p == '\n') { p++; line++; continue; }
                fresh = false;
                if (width > indents[indents.n - 1]) { indents.push(width); add(T_INDENT); }
                while (width < indents[indents.n - 1]) { indents.pop(); add(T_DEDENT); }
                if (width != indents[indents.n - 1]) return error("indentation doesn't match any outer level");
            }
            if (p >= end) break;
            char c = *p;
            if (c == ' ' || c == '\t' || c == '\r') { p++; continue; }
            if (c == '#') { while (p < end && *p != '\n') p++; continue; }
            if (c == '\n') {
                p++;
                if (depth == 0 && !inner) { add(T_NEWLINE); fresh = true; }
                line++;
                continue;
            }
            if (c == '\\') {
                p++;
                if (at(0) == '\r') p++;
                if (at(0) != '\n') return error("unexpected character after \\");
                p++;
                line++;
                continue;
            }
            if (is_digit(c) || (c == '.' && is_digit(at(1)))) { if (!number()) return false; continue; }
            if (c == '"' || c == '\'') { if (!string(false, false)) return false; continue; }
            if (is_alpha(c)) {
                const char *s = p;
                while (p < end && (is_alpha(*p) || is_digit(*p))) p++;
                int64_t n = p - s;
                if (n <= 2 && (at(0) == '"' || at(0) == '\'')) {
                    bool raw = false, f = false, ok = true;
                    for (int64_t i = 0; i < n; i++) {
                        char k = static_cast<char>(s[i] | 32);
                        if (k == 'r') raw = true; else if (k == 'f') f = true; else ok = false;
                    }
                    if (!ok) return error("only r and f string prefixes are supported");
                    if (!string(raw, f)) return false;
                    continue;
                }
                Val name = intern(s, n);
                bool kw = false;
                for (const char *k : keywords) if (!strcmp(k, name.str()->s)) kw = true;
                add(kw ? T_KEYWORD : T_NAME, name);
                continue;
            }
            const char *const ops[] = {"**=", "//=", ">>=", "<<=", "**", "//", ">>", "<<", "==", "!=", "<=", ">=",
                                       "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "->", ":="};
            uint32_t found = 0;
            for (const char *o : ops) {
                int64_t n = static_cast<int64_t>(strlen(o));
                if (end - p >= n && !memcmp(p, o, static_cast<size_t>(n))) { found = op(o); p += n; break; }
            }
            if (!found) {
                bool ok = false;
                for (const char *o = "+-*/%()[]{}<>=.,:;&|^~@"; *o; o++) if (*o == c) ok = true;
                if (!ok) return error("unexpected character");
                if (c == '(' || c == '[' || c == '{') depth++;
                if (c == ')' || c == ']' || c == '}') { if (depth == 0) return error("unmatched closing bracket"); depth--; }
                found = static_cast<uint8_t>(c);
                p++;
            }
            add(T_OP, Val(), found);
        }
        if (!inner) {
            if (toks.n && toks[toks.n - 1].kind != T_NEWLINE) add(T_NEWLINE);
            for (int64_t i = 1; i < indents.n; i++) add(T_DEDENT);
        }
        add(T_END);
        return true;
    }
};

struct Parser {
    Vec<Tok> *toks;
    int64_t at = 0;
    Node *fn = nullptr;         // the function being parsed
    int loops = 0;
    bool no_in = false;         // parsing a for-target, so `in` isn't an operator

    Tok &cur() { return (*toks)[at]; }
    int line() { return cur().line; }
    Node *node(Kind k) { return make<Node>(k, line()); }
    Node *node(Kind k, int l) { return make<Node>(k, l); }

    Node *error(const char *msg) { fail("SyntaxError", "%s", msg); return nullptr; }
    Node *unexpected() {
        Tok &t = cur();
        switch (t.kind) {
        case T_END: return error("unexpected end of code");
        case T_NEWLINE: return error("unexpected end of line");
        case T_INDENT: return error("unexpected indent");
        case T_DEDENT: return error("unexpected unindent");
        case T_NAME: case T_KEYWORD: fail("SyntaxError", "didn't expect '%s' here", t.val.str()->s); return nullptr;
        case T_OP: {
            char s[4];
            int n = 0;
            for (int shift = 16; shift >= 0; shift -= 8) if (char c = static_cast<char>(t.op >> shift)) s[n++] = c;
            s[n] = '\0';
            fail("SyntaxError", "didn't expect '%s' here", s);
            return nullptr;
        }
        default: return error("invalid syntax");
        }
    }

    bool is(const char *o) { return cur().kind == T_OP && cur().op == op(o); }
    bool is_kw(const char *k) { return cur().kind == T_KEYWORD && !strcmp(cur().val.str()->s, k); }
    bool eat(const char *o) { if (!is(o)) return false; at++; return true; }
    bool eat_kw(const char *k) { if (!is_kw(k)) return false; at++; return true; }
    bool need(const char *o) {
        if (eat(o)) return true;
        if (cur().kind == T_NEWLINE || cur().kind == T_END) fail("SyntaxError", "expected '%s'", o);
        else unexpected();
        return false;
    }

    // Is this the start of `int x`? Two names in a row mean nothing in ordinary
    // Python, so none of its meaning changes.
    Type declared_type() {
        if (cur().kind != T_NAME || (*toks)[at + 1].kind != T_NAME) return ERR;
        const char *s = cur().val.str()->s;
        const struct { const char *name; Type type; } types[] = {
            {"int", INT}, {"float", FLOAT}, {"double", FLOAT}, {"bool", BOOL}, {"char", CHAR}, {"str", STR}, {"void", NONE}};
        for (auto &t : types) if (!strcmp(s, t.name)) return t.type;
        return ERR;
    }

    // int x = 1, y    char name[64]    int numbers[] = [1, 2, 3]
    // Each N_DECL has: type, val: name, a: value, b: array size, op: 1 if an array
    Node *declaration(Type type) {
        Node *all = node(N_DECLS);
        if (type == NONE) return error("a variable can't be void");
        at++;
        do {
            if (cur().kind != T_NAME) return unexpected();
            Node *d = node(N_DECL);
            d->type = type;
            d->val = cur().val;
            note_assigned(d->val);
            at++;
            if (eat("[")) {
                d->op = 1;
                if (!is("]") && !(d->b = expr())) return nullptr;
                if (!need("]")) return nullptr;
            }
            if (eat("=") && !(d->a = expr())) return nullptr;
            if (d->op && !d->a && !d->b) return error("an array needs a size or a value");
            all->list.push(d);
        } while (eat(","));
        return all;
    }

    void note_assigned(const Val &name) {
        if (!fn) return;
        for (Val &v : fn->assigned) if (v.o == name.o) return;
        fn->assigned.push(name);
    }

    // ---- expressions ----

    Node *fstring(const char *s, int64_t n, bool raw, int l) {
        Node *out = node(N_FSTR, l);
        Text lit;
        auto flush = [&]() -> bool {
            if (!lit.b.n) return true;
            Node *c = node(N_CONST, l);
            c->val = raw ? lit.done() : unescape(lit.b.d, lit.b.n);
            lit.b.n = 0;
            out->list.push(c);
            return static_cast<bool>(c->val);
        };
        for (int64_t i = 0; i < n; i++) {
            char c = s[i];
            if ((c == '{' || c == '}') && i + 1 < n && s[i + 1] == c) { lit.add(c); i++; continue; }
            if (c == '}') return error("single '}' in f-string (write '}}')");
            if (c != '{') { lit.add(c); continue; }
            if (!flush()) return nullptr;
            int64_t start = ++i, depth = 0;
            char quote = 0;
            for (; i < n; i++) {
                char k = s[i];
                if (quote) { if (k == quote) quote = 0; continue; }
                if (k == '"' || k == '\'') quote = k;
                else if (k == '(' || k == '[' || k == '{') depth++;
                else if ((k == ')' || k == ']' || k == '}') && depth) depth--;
                else if (!depth && k == '!' && i + 1 < n && s[i + 1] == '=') i++;
                else if (!depth && (k == '}' || k == ':' || k == '!')) break;
            }
            if (i >= n) return error("'{' was never closed in f-string");
            Lexer lx{s + start, s + i, l, {}};
            if (!lx.run(true)) return nullptr;
            Vec<Tok> *saved = toks;
            int64_t saved_at = at;
            toks = &lx.toks;
            at = 0;
            Node *e = expr_list();
            if (e && cur().kind != T_END) e = unexpected();
            toks = saved;
            at = saved_at;
            if (!e) return nullptr;
            Node *f = node(N_FMT, l);
            f->a = e;
            if (s[i] == '!') {
                if (i + 2 >= n || (s[i + 1] != 'r' && s[i + 1] != 's')) return error("f-string: only !r and !s are supported");
                f->op = static_cast<uint8_t>(s[i + 1]);
                i += 2;
            }
            if (s[i] == ':') {
                int64_t spec = ++i;
                for (depth = 0; i < n; i++) {
                    if (s[i] == '{') depth++;
                    else if (s[i] == '}' && depth-- == 0) break;
                }
                if (i >= n) return error("'{' was never closed in f-string");
                f->b = fstring(s + spec, i - spec, raw, l);
                if (!f->b) return nullptr;
            }
            if (s[i] != '}') return error("expected '}' in f-string");
            out->list.push(f);
        }
        return flush() ? out : nullptr;
    }

    Node *strings() {
        // Neighbouring strings join together.
        Node *joined = node(N_FSTR);
        bool formatted = false;
        Text all;
        for (; cur().kind == T_STR || cur().kind == T_FSTR; at++) {
            if (cur().kind == T_FSTR) {
                formatted = true;
                Node *f = fstring(cur().val.str()->s, cur().val.str()->n, cur().raw, cur().line);
                if (!f) return nullptr;
                for (Node *part : f->list) joined->list.push(part);
            } else {
                Node *c = node(N_CONST);
                c->val = cur().val;
                all.add(cur().val);
                joined->list.push(c);
            }
        }
        if (formatted) return joined;
        Node *c = node(N_CONST, joined->line);
        c->val = intern(all.b.d, all.b.n);
        return c;
    }

    // for x in y if z ... after the first element of a comprehension
    Node *comprehension(char kind, Node *elt, Node *value, const char *close) {
        Node *c = node(N_COMP, elt->line);
        c->op = static_cast<uint8_t>(kind);
        c->a = elt;
        c->b = value;
        while (eat_kw("for")) {
            Node *f = node(N_COMPFOR);
            f->a = targets();
            if (!f->a) return nullptr;
            if (!eat_kw("in")) return error("expected 'in'");
            f->b = or_expr();
            if (!f->b) return nullptr;
            while (eat_kw("if")) {
                Node *cond = or_expr();
                if (!cond) return nullptr;
                f->list.push(cond);
            }
            c->list.push(f);
        }
        return need(close) ? c : nullptr;
    }

    Node *atom() {
        Tok &t = cur();
        int l = t.line;
        if (t.kind == T_NUM) { Node *n = node(N_CONST); n->val = t.val; at++; return n; }
        if (t.kind == T_NAME) { Node *n = node(N_NAME); n->val = t.val; at++; return n; }
        if (t.kind == T_STR || t.kind == T_FSTR) return strings();
        if (t.kind == T_KEYWORD) {
            Val v;
            if (is_kw("None")) v = Val::none();
            else if (is_kw("True")) v = Val::boolean(true);
            else if (is_kw("False")) v = Val::boolean(false);
            else return unexpected();
            Node *n = node(N_CONST);
            n->val = v;
            at++;
            return n;
        }
        bool saved = no_in;
        no_in = false;
        Node *r = nullptr;
        if (eat("(")) {
            if (eat(")")) r = node(N_TUPLE, l);
            else if (Node *e = expr()) {
                if (is_kw("for")) r = comprehension('[', e, nullptr, ")");
                else if (is(",")) {
                    Node *tup = node(N_TUPLE, l);
                    tup->list.push(e);
                    bool ok = true;
                    while (eat(",") && !is(")")) {
                        Node *x = expr();
                        if (!x) { ok = false; break; }
                        tup->list.push(x);
                    }
                    if (ok && need(")")) r = tup;
                } else if (need(")")) r = e;
            }
        } else if (eat("[")) {
            Node *list = node(N_LIST, l);
            bool ok = true;
            while (ok && !is("]")) {
                Node *x = expr();
                if (!x) { ok = false; break; }
                if (is_kw("for") && list->list.n == 0) { no_in = saved; return comprehension('[', x, nullptr, "]"); }
                list->list.push(x);
                if (!eat(",")) break;
            }
            if (ok && need("]")) r = list;
        } else if (eat("{")) {
            Node *d = node(N_DICT, l);
            bool ok = true;
            while (ok && !is("}")) {
                Node *k = expr(), *v = nullptr;
                if (!k) { ok = false; break; }
                if (d->list.n == 0 && !is(":")) d->kind = N_SET;
                if (d->kind == N_DICT) {
                    if (!need(":") || !(v = expr())) { ok = false; break; }
                }
                if (is_kw("for") && d->list.n == 0) {
                    no_in = saved;
                    return comprehension(d->kind == N_DICT ? ':' : '{', k, v, "}");
                }
                d->list.push(k);
                if (v) d->list.push(v);
                if (!eat(",")) break;
            }
            if (ok && need("}")) r = d;
        } else {
            unexpected();
        }
        no_in = saved;
        return r;
    }

    Node *call_args(Node *callee) {
        Node *c = node(N_CALL, callee->line);
        c->a = callee;
        while (!is(")")) {
            int l = line();
            if (eat("*") || is("**")) {
                Node *s = node((*toks)[at - 1].op == '*' && !is("**") ? N_STAR : N_STARSTAR, l);
                if (s->kind == N_STARSTAR) at++;
                s->a = expr();
                if (!s->a) return nullptr;
                (s->kind == N_STAR ? c->list : c->list2).push(s);
            } else if (cur().kind == T_NAME && (*toks)[at + 1].kind == T_OP && (*toks)[at + 1].op == '=') {
                Node *k = node(N_ALIAS);
                k->val = cur().val;
                at += 2;
                k->a = expr();
                if (!k->a) return nullptr;
                c->list2.push(k);
            } else {
                Node *x = expr();
                if (!x) return nullptr;
                if (is_kw("for") && c->list.n == 0) {
                    x = comprehension('[', x, nullptr, ")");
                    if (!x) return nullptr;
                    c->list.push(x);
                    return c;
                }
                if (c->list2.n) return error("positional argument after keyword argument");
                c->list.push(x);
            }
            if (!eat(",")) break;
        }
        return need(")") ? c : nullptr;
    }

    Node *subscript(Node *of) {
        Node *ix = node(N_INDEX, of->line);
        ix->a = of;
        Node *first = nullptr;
        if (!is(":")) {
            first = expr_list();
            if (!first) return nullptr;
        }
        if (eat(":")) {
            Node *s = node(N_SLICE);
            s->a = first;
            if (!is(":") && !is("]") && !(s->b = expr())) return nullptr;
            if (eat(":") && !is("]") && !(s->c = expr())) return nullptr;
            first = s;
        }
        ix->b = first;
        return need("]") ? ix : nullptr;
    }

    Node *postfix() {
        Node *e = atom();
        while (e) {
            bool saved = no_in;
            no_in = false;
            if (eat("(")) e = call_args(e);
            else if (eat("[")) e = subscript(e);
            else if (eat(".")) {
                if (cur().kind != T_NAME) return error("expected a name after '.'");
                Node *a = node(N_ATTR);
                a->a = e;
                a->val = cur().val;
                at++;
                e = a;
            } else { no_in = saved; break; }
            no_in = saved;
        }
        return e;
    }

    Node *unary() {
        if (too_deep()) return nullptr;
        int l = line();
        Kind k = is("-") ? N_NEG : is("+") ? N_POS : is("~") ? N_INVERT : N_CONST;
        if (k != N_CONST) {
            at++;
            Node *n = node(k, l);
            n->a = unary();
            return n->a ? n : nullptr;
        }
        Node *base = postfix();
        if (base && eat("**")) {
            Node *n = node(N_BIN, l);
            n->op = O_POW;
            n->a = base;
            n->b = unary();
            return n->b ? n : nullptr;
        }
        return base;
    }

    // Returns the precedence of the binary operator here, or 0.
    int binary_op(uint8_t *o) {
        if (cur().kind != T_OP) return 0;
        switch (cur().op) {
        case op("|"): *o = O_OR; return 1;
        case op("^"): *o = O_XOR; return 2;
        case op("&"): *o = O_AND; return 3;
        case op("<<"): *o = O_SHL; return 4;
        case op(">>"): *o = O_SHR; return 4;
        case op("+"): *o = O_ADD; return 5;
        case op("-"): *o = O_SUB; return 5;
        case op("*"): *o = O_MUL; return 6;
        case op("/"): *o = O_DIV; return 6;
        case op("//"): *o = O_FLOORDIV; return 6;
        case op("%"): *o = O_MOD; return 6;
        default: return 0;
        }
    }

    Node *binary(int min) {
        Node *left = unary();
        uint8_t o;
        for (int prec; left && (prec = binary_op(&o)) >= min && prec; ) {
            Node *n = node(N_BIN);
            at++;
            n->op = o;
            n->a = left;
            n->b = binary(prec + 1);
            if (!n->b) return nullptr;
            left = n;
        }
        return left;
    }

    bool compare_op(uint8_t *o) {
        if (cur().kind == T_OP) {
            switch (cur().op) {
            case op("=="): *o = O_EQ; break;
            case op("!="): *o = O_NE; break;
            case op("<"): *o = O_LT; break;
            case op("<="): *o = O_LE; break;
            case op(">"): *o = O_GT; break;
            case op(">="): *o = O_GE; break;
            default: return false;
            }
            at++;
            return true;
        }
        if (!no_in && eat_kw("in")) { *o = O_IN; return true; }
        if (is_kw("not") && (*toks)[at + 1].kind == T_KEYWORD && !strcmp((*toks)[at + 1].val.str()->s, "in")) {
            at += 2;
            *o = O_NOTIN;
            return true;
        }
        if (eat_kw("is")) { *o = eat_kw("not") ? O_ISNOT : O_IS; return true; }
        return false;
    }

    Node *comparison() {
        if (is_kw("not")) {
            if (too_deep()) return nullptr;
            Node *n = node(N_NOT);
            at++;
            n->a = comparison();
            return n->a ? n : nullptr;
        }
        Node *left = binary(1);
        if (!left) return nullptr;
        uint8_t o;
        Node *cmp = nullptr;            // a < b < c: list is {a, b, c}, each with its operator
        while (compare_op(&o)) {
            if (!cmp) {
                cmp = node(N_CMP, left->line);
                Node *first = node(N_EXPR);
                first->a = left;
                cmp->list.push(first);
            }
            Node *item = node(N_EXPR);
            item->op = o;
            item->a = binary(1);
            if (!item->a) return nullptr;
            cmp->list.push(item);
        }
        return cmp ? cmp : left;
    }

    Node *logic(const char *word, Kind k) {
        auto part = [&] { return k == N_OR ? logic("and", N_AND) : comparison(); };
        Node *left = part();
        while (left && is_kw(word)) {
            Node *n = node(k);
            at++;
            n->a = left;
            n->b = part();
            if (!n->b) return nullptr;
            left = n;
        }
        return left;
    }
    Node *or_expr() { return logic("or", N_OR); }

    Node *expr() {
        if (is_kw("lambda")) {
            Node *f = node(N_LAMBDA);
            at++;
            if (!params(f, ":")) return nullptr;
            Node *outer = fn;
            fn = f;
            f->a = expr();
            fn = outer;
            return f->a ? f : nullptr;
        }
        Node *v = or_expr();
        if (v && eat_kw("if")) {
            Node *n = node(N_IFEXP, v->line);
            n->b = v;
            n->a = or_expr();
            if (!n->a) return nullptr;
            if (!eat_kw("else")) return error("expected 'else'");
            n->c = expr();
            return n->c ? n : nullptr;
        }
        if (v && is(":=")) return error("':=' isn't supported in scone python");
        return v;
    }

    bool list_ends() {
        Tok &t = cur();
        if (t.kind == T_NEWLINE || t.kind == T_END) return true;
        return t.kind == T_OP && (t.op == '=' || t.op == ')' || t.op == ']' || t.op == '}' || t.op == ':' || t.op == ';');
    }

    Node *expr_list() {
        Node *first = expr();
        if (!first || !is(",")) return first;
        Node *t = node(N_TUPLE, first->line);
        t->list.push(first);
        while (eat(",") && !list_ends()) {
            Node *x = expr();
            if (!x) return nullptr;
            t->list.push(x);
        }
        return t;
    }

    bool check_target(Node *t, bool note) {
        switch (t->kind) {
        case N_NAME: if (note) note_assigned(t->val); return true;
        case N_ATTR: return true;
        case N_INDEX:
            if (t->b->kind == N_SLICE) { error("assigning to a slice isn't supported"); return false; }
            return true;
        case N_LIST: case N_TUPLE:
            for (Node *n : t->list) if (!check_target(n, note)) return false;
            return true;
        default: error("can't assign to that"); return false;
        }
    }

    // The variables of a for loop or comprehension.
    Node *targets() {
        bool saved = no_in;
        no_in = true;
        Node *first = postfix();
        if (first && is(",")) {
            Node *t = node(N_TUPLE);
            t->list.push(first);
            while (eat(",") && !is_kw("in")) {
                Node *x = postfix();
                if (!x) { first = nullptr; break; }
                t->list.push(x);
            }
            if (first) first = t;
        }
        no_in = saved;
        return first && check_target(first, false) ? first : nullptr;
    }

    void note_targets(Node *t) {
        if (t->kind == N_NAME) note_assigned(t->val);
        else if (t->kind == N_LIST || t->kind == N_TUPLE) for (Node *n : t->list) note_targets(n);
    }

    // ---- statements ----

    // list gets N_PARAM nodes: op 0 plain, 1 *args, 2 **kwargs, 3 keyword-only
    bool params(Node *f, const char *close) {
        bool star = false, defaults = false, done = false;
        while (!is(close)) {
            Node *p = node(N_PARAM);
            if (done) { error("**kwargs must be the last parameter"); return false; }
            if (eat("**")) { p->op = 2; done = true; }
            else if (eat("*")) {
                if (star) { error("only one * parameter is allowed"); return false; }
                star = true;
                if (is(",")) { at++; continue; }
                p->op = 1;
            } else if (star) p->op = 3;
            if (Type type = declared_type()) {
                if (type == NONE) { error("a parameter can't be void"); return false; }
                if (p->op == 1 || p->op == 2) { error("* parameters can't have a type"); return false; }
                p->type = type;
                at++;
            }
            if (cur().kind != T_NAME) { unexpected(); return false; }
            p->val = cur().val;
            for (Node *q : f->list) if (q->val.o == p->val.o) { error("duplicate parameter name"); return false; }
            at++;
            if (f->kind == N_DEF && eat(":") && !expr()) return false;      // annotations are ignored
            if (p->op != 1 && p->op != 2) {
                if (eat("=")) {
                    p->a = expr();
                    if (!p->a) return false;
                    if (p->op == 0) defaults = true;
                } else if (defaults && p->op == 0) {
                    error("parameter without a default follows one with a default");
                    return false;
                }
            }
            f->list.push(p);
            if (!eat(",")) break;
        }
        return need(close);
    }

    Node *block() {
        if (!need(":")) return nullptr;
        Node *b = node(N_BLOCK);
        if (cur().kind != T_NEWLINE) return simple_line(b) ? b : nullptr;
        at++;
        if (cur().kind != T_INDENT) return error("expected an indented block");
        at++;
        while (cur().kind != T_DEDENT) if (!statement(b)) return nullptr;
        at++;
        return b;
    }

    bool simple_line(Node *into) {
        for (;;) {
            Node *s = simple();
            if (!s) return false;
            into->list.push(s);
            if (!eat(";")) break;
            if (cur().kind == T_NEWLINE) break;
        }
        if (cur().kind != T_NEWLINE) { unexpected(); return false; }
        at++;
        return true;
    }

    // A module's name, which can be like shapes.round.
    Node *dotted_name() {
        if (cur().kind != T_NAME) return unexpected();
        Node *n = node(N_ALIAS);
        n->val = cur().val;
        at++;
        while (eat(".")) {
            if (cur().kind != T_NAME) return unexpected();
            n->val = join(n->val, cur().val);
            at++;
        }
        return n;
    }

    // name [as other]: val is the name, a->val the name to bind
    Node *alias(bool dots = false) {
        Node *n = dotted_name();
        if (!n) return nullptr;
        const char *dot = find_char(n->val.str()->s, '.');
        if (dot && !dots) return error("there can't be a . in this name");
        n->a = n;
        if (eat_kw("as")) {
            if (cur().kind != T_NAME) return unexpected();
            n->a = node(N_ALIAS);
            n->a->val = cur().val;
            at++;
            dot = nullptr;
        }
        note_assigned(dot ? intern(n->val.str()->s, dot - n->val.str()->s) : n->a->val);    // import a.b sets a
        return n;
    }

    Node *simple() {
        int l = line();
        if (cur().kind == T_KEYWORD) {
            if (eat_kw("pass")) return node(N_PASS, l);
            if (is_kw("break") || is_kw("continue")) {
                if (!loops) return error("break and continue only work inside a loop");
                Node *n = node(is_kw("break") ? N_BREAK : N_CONTINUE);
                at++;
                return n;
            }
            if (eat_kw("return")) {
                if (!fn) return error("'return' outside a function");
                Node *n = node(N_RETURN, l);
                if (cur().kind != T_NEWLINE && !is(";") && !(n->a = expr_list())) return nullptr;
                return n;
            }
            if (is_kw("global") || is_kw("nonlocal")) {
                bool global = is_kw("global");
                do {
                    at++;
                    if (cur().kind != T_NAME) return unexpected();
                    if (!fn && !global) return error("'nonlocal' outside a function");
                    if (fn) (global ? fn->globals : fn->nonlocals).push(cur().val);
                    at++;
                } while (is(","));
                return node(N_PASS, l);
            }
            if (eat_kw("del")) {
                Node *n = node(N_DEL, l);
                n->a = expr_list();
                return n->a && check_target(n->a, true) ? n : nullptr;
            }
            if (eat_kw("assert")) {
                Node *n = node(N_ASSERT, l);
                n->a = expr();
                if (!n->a) return nullptr;
                if (eat(",") && !(n->b = expr())) return nullptr;
                return n;
            }
            if (eat_kw("raise")) {
                Node *n = node(N_RAISE, l);
                if (cur().kind != T_NEWLINE && !is(";")) {
                    if (!(n->a = expr())) return nullptr;
                    if (eat_kw("from") && !expr()) return nullptr;
                }
                return n;
            }
            if (eat_kw("import")) {
                Node *n = node(N_IMPORT, l);
                do {
                    Node *a = alias(true);
                    if (!a) return nullptr;
                    n->list.push(a);
                } while (eat(","));
                return n;
            }
            if (eat_kw("from")) {
                Node *n = node(N_FROM, l);
                Node *m = dotted_name();
                if (!m) return nullptr;
                n->val = m->val;
                if (!eat_kw("import")) return error("expected 'import'");
                if (eat("*")) {
                    if (fn) return error("'import *' only works outside functions");
                    return n;
                }
                bool paren = eat("(");
                do {
                    if (paren && is(")")) break;
                    Node *a = alias();
                    if (!a) return nullptr;
                    n->list.push(a);
                } while (eat(","));
                if (paren && !need(")")) return nullptr;
                return n;
            }
            for (const char *k : {"yield", "with", "async", "await"})
                if (is_kw(k)) { fail("SyntaxError", "'%s' isn't supported in scone python", k); return nullptr; }
        }

        if (Type type = declared_type()) return declaration(type);
        Node *e = expr_list();
        if (!e) return nullptr;
        if (is(":") && e->kind != N_TUPLE) {        // x: int = 5
            at++;
            if (!expr() || !check_target(e, true)) return nullptr;
            if (!is("=")) return node(N_PASS, l);
        }
        if (is("=")) {
            Node *n = node(N_ASSIGN, l);
            while (eat("=")) {
                if (!check_target(e, true)) return nullptr;
                n->list.push(e);
                e = expr_list();
                if (!e) return nullptr;
            }
            n->a = e;
            return n;
        }
        if (cur().kind == T_OP) {
            const struct { const char *s; Op o; } augs[] = {
                {"+=", O_ADD}, {"-=", O_SUB}, {"*=", O_MUL}, {"/=", O_DIV}, {"//=", O_FLOORDIV}, {"%=", O_MOD},
                {"**=", O_POW}, {"&=", O_AND}, {"|=", O_OR}, {"^=", O_XOR}, {"<<=", O_SHL}, {">>=", O_SHR}};
            for (auto &a : augs) {
                if (!eat(a.s)) continue;
                if (e->kind != N_NAME && e->kind != N_ATTR && e->kind != N_INDEX) return error("can't assign to that");
                if (!check_target(e, true)) return nullptr;
                Node *n = node(N_AUG, l);
                n->op = a.o;
                n->a = e;
                n->b = expr_list();
                return n->b ? n : nullptr;
            }
        }
        Node *n = node(N_EXPR, l);
        n->a = e;
        return n;
    }

    Node *if_rest(int l) {
        Node *n = node(N_IF, l);
        n->a = expr();
        if (!n->a || !(n->b = block())) return nullptr;
        int l2 = line();
        if (eat_kw("elif")) return (n->c = if_rest(l2)) ? n : nullptr;
        if (eat_kw("else")) return (n->c = block()) ? n : nullptr;
        return n;
    }

    Node *function() {
        Node *f = node(N_DEF);
        f->type = declared_type();          // `int add(...)`: the type stands in for `def`
        at++;
        if (cur().kind != T_NAME) return unexpected();
        f->val = cur().val;
        note_assigned(f->val);
        at++;
        if (!need("(") || !params(f, ")")) return nullptr;
        if (eat("->") && !expr()) return nullptr;
        Node *outer = fn;
        int outer_loops = loops;
        fn = f;
        loops = 0;
        f->a = block();
        fn = outer;
        loops = outer_loops;
        return f->a ? f : nullptr;
    }

    Node *class_() {
        Node *c = node(N_CLASS);
        at++;
        if (cur().kind != T_NAME) return unexpected();
        c->val = cur().val;
        note_assigned(c->val);
        at++;
        if (eat("(")) {
            if (!is(")") && !(c->b = expr())) return nullptr;
            if (is(",")) return error("a class can only have one base class in scone python");
            if (!need(")")) return nullptr;
        }
        Node *outer = fn;
        int outer_loops = loops;
        fn = nullptr;
        loops = 0;
        c->a = block();
        fn = outer;
        loops = outer_loops;
        return c->a ? c : nullptr;
    }

    // a: body, list: N_EXCEPT nodes, b: else, c: finally
    Node *try_() {
        Node *t = node(N_TRY);
        at++;
        if (!(t->a = block())) return nullptr;
        while (is_kw("except")) {
            Node *x = node(N_EXCEPT);
            at++;
            if (!is(":")) {
                if (!(x->a = expr_list())) return nullptr;
                if (eat_kw("as")) {
                    if (cur().kind != T_NAME) return unexpected();
                    x->val = cur().val;
                    note_assigned(x->val);
                    at++;
                }
            }
            if (!(x->b = block())) return nullptr;
            t->list.push(x);
        }
        if (t->list.n && eat_kw("else") && !(t->b = block())) return nullptr;
        if (eat_kw("finally") && !(t->c = block())) return nullptr;
        if (!t->list.n && !t->c) return error("'try' needs an 'except' or a 'finally'");
        return t;
    }

    bool statement(Node *into) {
        if (too_deep()) return false;
        Node *s = nullptr;
        int l = line();
        if (is_kw("if")) { at++; s = if_rest(l); }
        else if (is_kw("while")) {
            at++;
            s = node(N_WHILE, l);
            loops++;
            bool ok = (s->a = expr()) && (s->b = block());
            loops--;
            if (!ok || (eat_kw("else") && !(s->c = block()))) return false;
        } else if (is_kw("for")) {
            at++;
            s = node(N_FOR, l);
            if (!(s->a = targets())) return false;
            note_targets(s->a);
            if (!eat_kw("in")) { error("expected 'in'"); return false; }
            Node *body = nullptr;
            Node *iter = expr_list();
            loops++;
            if (iter) body = block();
            loops--;
            if (!body) return false;
            s->list.push(iter);
            s->b = body;
            if (eat_kw("else") && !(s->c = block())) return false;
        } else if (is_kw("def") || (declared_type() && (*toks)[at + 2].kind == T_OP && (*toks)[at + 2].op == '(')) s = function();
        else if (is_kw("class")) s = class_();
        else if (is_kw("try")) s = try_();
        else if (is("@")) {
            Vec<Node *> decorators;
            while (eat("@")) {
                Node *d = expr();
                if (!d) return false;
                if (cur().kind != T_NEWLINE) { unexpected(); return false; }
                at++;
                decorators.push(d);
            }
            if (is_kw("def") || declared_type()) s = function();
            else if (is_kw("class")) s = class_();
            else { error("expected a function or class after a decorator"); return false; }
            if (s) while (decorators.n) s->list2.push(decorators.pop());
        } else return simple_line(into);
        if (!s) return false;
        into->list.push(s);
        return true;
    }
};

}

Node *parse(const char *src, int64_t n, int *error_line) {
    Lexer lx{src, src + n, 1, {}};
    if (!lx.run(false)) { *error_line = lx.line; return nullptr; }
    Parser p{&lx.toks};
    Node *b = p.node(N_BLOCK);
    while (p.cur().kind != T_END)
        if (!p.statement(b)) {
            // At the end of a line, blame that line and not the next.
            *error_line = p.cur().line;
            return nullptr;
        }
    return b;
}

bool incomplete(const char *src, int64_t n) {
    Lexer lx{src, src + n, 1, {}};
    bool ok = lx.run(false);
    if (!ok) return lx.open_string;
    if (lx.depth) return true;
    // A block continues until a blank line.
    bool block = false;
    for (Tok &t : lx.toks)
        if (t.kind == T_INDENT) block = true;
    int64_t last = lx.toks.n - 1;
    while (last >= 0 && (lx.toks[last].kind == T_END || lx.toks[last].kind == T_NEWLINE || lx.toks[last].kind == T_DEDENT)) last--;
    if (last < 0) return false;
    bool opens = lx.toks[last].kind == T_OP && lx.toks[last].op == ':';
    bool decorator = lx.toks[0].kind == T_OP && lx.toks[0].op == '@';
    if (!block && !opens && !decorator) return false;
    return !(n >= 2 && src[n - 1] == '\n' && src[n - 2] == '\n');
}

}
