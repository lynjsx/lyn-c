/* One component of a .lync file -> a function in C and its browser code.
 *
 * The body is C. It is read as a list of statements; what follows the state of the component is worked out twice:
 * on the server for the page, and in the browser by a function D that does the same again after every change.
 *   - A variable that gets its value from state, or under a condition on state, is "derived": D makes it.
 *   - A condition that reads no state is decided on the server. The browser gets the answer ($c1), not the parts.
 *   - A condition on state can go both ways later, so both ways run on the server, to collect what the browser
 *     needs for them ("captures"); only the one that counts now draws.
 * Captures are collected while the page is drawn, and only for what is drawn or can be: what a hidden branch
 * reads never reaches the page. Of objects and lists only the fields that browser code reads are sent. */
#define _POSIX_C_SOURCE 200809L
#include "lyn_module.h"
#include "lyn_html.h"
#include "lyn_ops.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { F_STATE = 1, F_EVENT = 2, F_MARK = 4, F_COMP = 8, F_HTML = 16, F_DERIVED = 32, F_AWAIT = 64, F_BROWSER = 128 /* only the browser can do it */ };

typedef enum { V_SERVER, V_STATE, V_DERIVED, V_FN, V_CHILDREN, V_PROPS, V_LOCAL } VKind;
typedef struct Stmt Stmt;
typedef struct Var {
    const char *name, *js, *type;
    VKind       kind;
    size_t      pos;
    int         depth;          /* conditions on state around its declaration */
    int         level;          /* V_LOCAL: which arrow function */
    bool        node, is_bool, is_int, multi, ctx, live, konst;
    const char *key;            /* name of a context */
    bool        bad;            /* browser code can't have its value */
    size_t      bad_at;
    const char *bad_why;
    Nd         *from;           /* V_LOCAL: the list its value comes from, and the way to it */
    const char *seg;
    Stmt       *st;             /* V_FN */
    int         seen;
    bool        async_;
} Var;
typedef struct Scope { Var *v; struct Scope *up; } Scope;

typedef enum { ST_RAW, ST_DECL, ST_HOOK, ST_FN, ST_ASSIGN, ST_IF, ST_BLOCK, ST_RETURN, ST_PAGE } StKind;
struct Stmt {
    StKind       k;
    size_t       s, e;          /* whole text */
    size_t       xs, xe;        /* the expression */
    Var         *var;
    const char  *type;          /* declarations, as written */
    const char  *op;            /* =, +=, ++; Page_...: its name */
    Scope       *sc;            /* names before it */
    Stmt        *a, *b;
    Stmt       **v;
    int          n, cap;
    bool         has_x;
    Nd          *fn;
    int          depth;
};

typedef struct { LynBuf texts, attrs, events, blocks; bool d, server, nav, any, is_live; LynVal *ctx; } Reg;

typedef struct {
    LynModule  *m;
    LynDecl    *decl;
    LynMem    **mem;
    const char *t;              /* the text of the file */
    LynBuf     *c;              /* C so far */
    LynBuf     *d;              /* body of D so far */
    Var       **vars;
    int         nvars, cvars;
    int         tmp, id, el, place;
    bool        pending_any;    /* a return hangs on state */
    bool        page_any[3];    /* title, head, redirect hang on state */
    bool        uses_d;
    const char *buf;            /* C name of the LynBuf that is drawn into */
    Reg        *reg;
    LynBuf      fns, regs, root;
    LynVal     *hctx;           /* contexts the functions of fn use */
    bool        hserver, hnav, hlive;
    int         nret;
    bool        failed;
    const char *why;            /* why an expression of C can't follow the state */
    size_t      why_at;
    int         level;
    const Var  *self;           /* the state that gets a value here */
    bool        in_d, in_handler, in_block, root_used;
    bool        blocks, context, server, live;
    int         fn_seen;
} Cx;

#define NEW(cx, T) ((T *)lyn_mem((cx)->mem, sizeof(T)))

static const char *fm(Cx *cx, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    char *s = (char *)lyn_mem(cx->mem, (size_t)n + 1);
    vsnprintf(s, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    return s;
}
static const char *cut(Cx *cx, size_t s, size_t e) { return lyn_mem_text(cx->mem, cx->t + s, e > s ? e - s : 0); }

static void err(Cx *cx, size_t pos, const char *code, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    lyn_src_verror(&cx->m->src, pos, code, fmt, ap);
    va_end(ap);
    cx->failed = true;
}

static void cstr(LynBuf *b, const char *s) {
    lynbuf_putc(b, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') { lynbuf_putc(b, '\\'); lynbuf_putc(b, (char)*p); }
        else if (*p == '\n') lynbuf_puts(b, "\\n");
        else if (*p == '?') lynbuf_puts(b, "\\?");
        else if (*p < 32 || *p == 127) lynbuf_appendf(b, "\\%03o", *p);
        else lynbuf_putc(b, (char)*p);
    }
    lynbuf_putc(b, '"');
}
static void jstr(LynBuf *b, const char *s) { /* also safe inside <script> */
    lynbuf_putc(b, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') { lynbuf_putc(b, '\\'); lynbuf_putc(b, (char)*p); }
        else if (*p == '\n') lynbuf_puts(b, "\\n");
        else if (*p == '<') lynbuf_puts(b, "\\x3c");
        else if (*p < 32 || *p == 127) lynbuf_appendf(b, "\\x%02x", *p);
        else if (*p == 0xE2 && p[1] == 0x80 && (p[2] == 0xA8 || p[2] == 0xA9)) { lynbuf_puts(b, p[2] == 0xA8 ? "\\u2028" : "\\u2029"); p += 2; }
        else lynbuf_putc(b, (char)*p);
    }
    lynbuf_putc(b, '"');
}
static const char *cq(Cx *cx, const char *s) { LynBuf b; lynbuf_init(&b); cstr(&b, s); const char *r = lyn_mem_text(cx->mem, b.data, b.len); lynbuf_free(&b); return r; }
static bool is_ident(const char *s) { if (!*s || isdigit((unsigned char)*s)) return false; for (; *s; s++) if (!lyn_word_char(*s)) return false; return true; }
static bool has(const char *const *l, const char *s) { for (int i = 0; l[i]; i++) if (strcmp(l[i], s) == 0) return true; return false; }

#define OUT(...) lynbuf_appendf(cx->c, __VA_ARGS__)

static void line(Cx *cx, size_t pos) {
    OUT("\n#line %d ", lyn_src_line(&cx->m->src, pos));
    cstr(cx->c, cx->m->src.path);
    lynbuf_putc(cx->c, '\n');
}

/* ================= Names ================= */

static Var *lookup(const Scope *sc, const char *name) {
    for (; sc; sc = sc->up) if (strcmp(sc->v->name, name) == 0) return sc->v;
    return NULL;
}
static Scope *bind(Cx *cx, Scope *up, Var *v) { Scope *s = NEW(cx, Scope); s->v = v; s->up = up; return s; }

static Var *new_var(Cx *cx, const char *name, VKind k, size_t pos) {
    Var *v = NEW(cx, Var);
    v->name = name; v->kind = k; v->pos = pos; v->type = ""; v->seg = "";
    int same = 0;
    for (int i = 0; i < cx->nvars; i++) same += strcmp(cx->vars[i]->name, name) == 0;
    v->js = same || k == V_LOCAL ? fm(cx, "%s$%d", name, cx->nvars) : name;
    if (cx->nvars == cx->cvars) {
        int c = cx->cvars ? cx->cvars * 2 : 32;
        Var **n = (Var **)lyn_mem(cx->mem, (size_t)c * sizeof(Var *));
        if (cx->nvars) memcpy(n, cx->vars, (size_t)cx->nvars * sizeof(Var *));
        cx->vars = n; cx->cvars = c;
    }
    cx->vars[cx->nvars++] = v;
    return v;
}

/* ================= The body as a list of statements ================= */

static void st_add(Cx *cx, Stmt *list, Stmt *x) {
    if (!x) return;
    if (list->n == list->cap) {
        int c = list->cap ? list->cap * 2 : 8;
        Stmt **v = (Stmt **)lyn_mem(cx->mem, (size_t)c * sizeof(Stmt *));
        if (list->n) memcpy(v, list->v, (size_t)list->n * sizeof(Stmt *));
        list->v = v; list->cap = c;
    }
    list->v[list->n++] = x;
}

static size_t word_end(const char *t, size_t i, size_t e) { while (i < e && lyn_word_char(t[i])) i++; return i; }
static bool word_is(const char *t, size_t i, size_t e, const char *w) { size_t n = strlen(w); return i + n <= e && memcmp(t + i, w, n) == 0 && (i + n == e || !lyn_word_char(t[i + n])); }

/* From i to the first `stop` outside of brackets, strings and markup; e when there is none */
static size_t until(Cx *cx, size_t i, size_t e, const char *stop) {
    size_t from = i;
    while (i < e) {
        char c = cx->t[i];
        if (c == '<' && lyn_starts_markup(cx->t, i, e, from)) {
            LynParser p = {.src = &cx->m->src, .pos = i, .end = e};
            if (!lyn_parse_markup(&p)) { cx->failed = true; return e; }
            i = p.pos;
            continue;
        }
        size_t j = lyn_c_skip(cx->t, i, e);
        if (j != i) { i = j; continue; }
        if (strchr(stop, c)) return i;
        if (strchr("([{", c)) {
            size_t was = lyn_arr_len(cx->m->src.errors);
            j = lyn_markup_match(&cx->m->src, i, e);
            if (j >= e) { if (lyn_arr_len(cx->m->src.errors) == was) err(cx, i, "SYNTAX", "This %c is never closed", c); cx->failed = true; return e; }
            i = j;
        }
        i++;
    }
    return e;
}

static Stmt *new_st(Cx *cx, StKind k, size_t s, Scope *sc) { Stmt *x = NEW(cx, Stmt); x->k = k; x->s = s; x->sc = sc; x->op = ""; x->type = ""; return x; }
static Stmt *statements(Cx *cx, size_t *i, size_t e, Scope **sc);

/* Over one whole statement of C */
static size_t skip_statement(Cx *cx, size_t i, size_t e) {
    i = lyn_c_space(cx->t, i, e);
    if (i >= e || cx->failed) return e;
    const char *t = cx->t;
    if (t[i] == '{') { size_t j = lyn_markup_match(&cx->m->src, i, e); return j < e ? j + 1 : e; }
    if (word_is(t, i, e, "for") || word_is(t, i, e, "while") || word_is(t, i, e, "switch") || word_is(t, i, e, "if")) {
        bool is_if = t[i] == 'i';
        size_t j = lyn_c_space(t, word_end(t, i, e), e);
        if (j >= e || t[j] != '(') return e;
        j = lyn_c_match(t, j, e);
        j = skip_statement(cx, j + 1, e);
        size_t k = lyn_c_space(t, j, e);
        return is_if && word_is(t, k, e, "else") ? skip_statement(cx, k + 4, e) : j;
    }
    if (word_is(t, i, e, "do")) { i = skip_statement(cx, i + 2, e); i = until(cx, i, e, ";"); return i < e ? i + 1 : e; }
    i = until(cx, i, e, ";");
    return i < e ? i + 1 : e;
}

static void facts(Var *v) {
    static const char *const INTS[] = {"int", "short", "long", "int64_t", "int32_t", "int16_t", "int8_t", "uint64_t", "uint32_t", "uint16_t", "uint8_t", "size_t", "ssize_t", "unsigned", NULL};
    const char *t = v->type;
    v->node = strstr(t, "LynNode") != NULL;
    v->is_bool = strstr(t, "bool") != NULL || strstr(t, "_Bool") != NULL;
    if (strchr(t, '*') || strchr(t, '[')) return;
    char w[80];
    for (const char *p = t; *p;) {
        size_t n = 0;
        while (lyn_word_char(p[n])) n++;
        if (n && n < sizeof(w)) { memcpy(w, p, n); w[n] = '\0'; if (has(INTS, w)) v->is_int = true; }
        p += n ? n : 1;
    }
}

/* type name = value, name2[10]; -> true when [i, semi) is a declaration */
static bool declaration(Cx *cx, size_t i, size_t semi, Stmt *list, Scope **sc) {
    const char *t = cx->t;
    size_t words = 0, p = i, name_s = 0, name_e = 0, last = 0;
    while (p < semi) {
        p = lyn_c_space(t, p, semi);
        if (p >= semi) break;
        if (t[p] == '*') { p++; if (!words) return false; continue; }
        if (!lyn_word_char(t[p]) || isdigit((unsigned char)t[p])) break;
        size_t e = word_end(t, p, semi);
        if (words == 0 && (word_is(t, p, e, "return") || word_is(t, p, e, "goto") || word_is(t, p, e, "break") || word_is(t, p, e, "continue") || word_is(t, p, e, "typedef"))) return false;
        last = p; name_s = p; name_e = e;
        words++;
        p = e;
    }
    if (words < 2) return false;
    if (p < semi && !strchr("=,[", t[p])) return false;
    if (p < semi && t[p] == '=' && t[p + 1] == '=') return false;
    (void)last;
    size_t base_e = name_s;
    while (base_e > i && (t[base_e - 1] == '*' || isspace((unsigned char)t[base_e - 1]))) base_e--;
    const char *base = cut(cx, i, base_e);
    bool is_static = strncmp(base, "static", 6) == 0 && !lyn_word_char(base[6]);
    size_t ds = base_e;
    for (;;) { /* each name */
        size_t q = lyn_c_space(t, ds, semi), stars = 0;
        while (q < semi && (t[q] == '*' || isspace((unsigned char)t[q]) || word_is(t, q, semi, "const"))) { if (t[q] == '*') stars++; q = t[q] == 'c' ? q + 5 : q + 1; }
        name_s = q; name_e = word_end(t, q, semi);
        if (name_e == name_s) return list->n > 0;
        size_t comma = until(cx, name_e, semi, ",");
        size_t x = lyn_c_space(t, name_e, comma);
        Var *v = new_var(cx, cut(cx, name_s, name_e), V_SERVER, name_s);
        bool arr = x < comma && t[x] == '[';
        v->type = fm(cx, "%s%s%s", base, stars ? " *" : "", arr ? "[]" : "");
        if (stars > 1) v->type = fm(cx, "%s **", base);
        facts(v);
        if (arr || is_static) v->multi = true;
        Stmt *st = new_st(cx, arr || is_static ? ST_RAW : ST_DECL, i, *sc);
        st->var = v;
        st->type = fm(cx, "%s%.*s", base, (int)stars, "******");
        st->e = semi + 1;
        if (!arr && x < comma && t[x] == '=') { st->has_x = true; st->xs = lyn_c_space(t, x + 1, comma); st->xe = comma; }
        if (st->has_x && !arr && !is_static) {
            static const char *const HOOK[] = {"state", "context", "live", NULL};
            for (int h = 0; HOOK[h]; h++) {
                if (!word_is(t, st->xs, st->xe, HOOK[h])) continue;
                size_t o = lyn_c_space(t, st->xs + strlen(HOOK[h]), st->xe);
                if (o >= st->xe || t[o] != '(') continue;
                size_t c = lyn_c_match(t, o, st->xe);
                if (c >= st->xe || lyn_c_space(t, c + 1, st->xe) < st->xe) { err(cx, st->xs, "STATE", "%s(...) stands alone: LynVal *%s = %s(...);", HOOK[h], v->name, HOOK[h]); continue; }
                st->k = ST_HOOK;
                st->op = HOOK[h];
                st->xs = o + 1; st->xe = c;
                v->kind = V_STATE;
                v->ctx = h == 1; v->live = h == 2;
                if (!strstr(v->type, "LynVal") || stars != 1) err(cx, name_s, "STATE", "What follows the state is a LynVal *: write LynVal *%s = %s(...);", v->name, HOOK[h]);
            }
        }
        st_add(cx, list, st);
        *sc = bind(cx, *sc, v);
        if (st->k == ST_RAW) { /* one text for all its names */
            while (comma < semi) {
                size_t c2 = lyn_c_space(t, comma + 1, semi);
                while (c2 < semi && (t[c2] == '*' || isspace((unsigned char)t[c2]))) c2++;
                size_t ce = word_end(t, c2, semi);
                if (ce > c2) { Var *w = new_var(cx, cut(cx, c2, ce), V_SERVER, c2); w->type = v->type; w->multi = true; *sc = bind(cx, *sc, w); }
                comma = until(cx, ce, semi, ",");
            }
            return true;
        }
        if (comma >= semi) return true;
        ds = comma + 1;
    }
}

static Stmt *statement(Cx *cx, size_t *ip, size_t e, Stmt *list, Scope **sc) {
    const char *t = cx->t;
    size_t i = *ip;
    if (t[i] == '{') {
        size_t close = lyn_markup_match(&cx->m->src, i, e);
        if (close >= e) { err(cx, i, "SYNTAX", "This { is never closed"); *ip = e; return NULL; }
        Stmt *b = new_st(cx, ST_BLOCK, i, *sc);
        Scope *in = *sc;
        size_t p = i + 1;
        b->a = statements(cx, &p, close, &in);
        b->e = *ip = close + 1;
        return b;
    }
    if (t[i] == ';') { *ip = i + 1; return NULL; }
    if (t[i] == '#') {
        Stmt *r = new_st(cx, ST_RAW, i, *sc);
        while (i < e && t[i] != '\n') i += t[i] == '\\' ? 2 : 1;
        r->e = *ip = i < e ? i + 1 : e;
        return r;
    }
    size_t we = word_end(t, i, e);
    if (word_is(t, i, e, "if")) {
        size_t o = lyn_c_space(t, we, e);
        if (o >= e || t[o] != '(') { err(cx, i, "SYNTAX", "After if comes a condition in brackets"); *ip = e; return NULL; }
        size_t c = lyn_markup_match(&cx->m->src, o, e);
        if (c >= e) { err(cx, o, "SYNTAX", "This ( is never closed"); *ip = e; return NULL; }
        Stmt *st = new_st(cx, ST_IF, i, *sc);
        st->xs = o + 1; st->xe = c; st->has_x = true;
        size_t p = lyn_c_space(t, c + 1, e);
        for (int k = 0; k < 2; k++) {
            if (p >= e) { err(cx, i, "SYNTAX", "Here a statement is missing"); *ip = e; return NULL; }
            Stmt *b = new_st(cx, ST_BLOCK, p, *sc), *l = new_st(cx, ST_BLOCK, p, *sc);
            Scope *in = *sc;
            if (t[p] == '{') { b = statement(cx, &p, e, l, &in); if (!b) { *ip = e; return NULL; } }
            else { Stmt *x = statement(cx, &p, e, l, &in); st_add(cx, l, x); b->a = l; b->e = p; }
            if (k) st->b = b; else st->a = b;
            size_t q = lyn_c_space(t, p, e);
            if (k || !word_is(t, q, e, "else")) break;
            p = lyn_c_space(t, q + 4, e);
        }
        st->e = *ip = p;
        return st;
    }
    if (word_is(t, i, e, "return")) {
        size_t semi = until(cx, we, e, ";");
        if (semi >= e && !cx->failed) err(cx, i, "SYNTAX", "After the value of return comes ;");
        Stmt *st = new_st(cx, ST_RETURN, i, *sc);
        st->xs = lyn_c_space(t, we, semi); st->xe = semi; st->has_x = st->xs < semi;
        st->e = *ip = semi < e ? semi + 1 : e;
        return st;
    }
    if (word_is(t, i, e, "for") || word_is(t, i, e, "while") || word_is(t, i, e, "switch") || word_is(t, i, e, "do")) {
        Stmt *r = new_st(cx, ST_RAW, i, *sc);
        r->op = "loop";
        r->e = *ip = skip_statement(cx, i, e);
        return r;
    }
    if (word_is(t, i, e, "fn") || word_is(t, i, e, "async")) {
        size_t f = t[i] == 'a' ? lyn_c_space(t, we, e) : i;
        size_t n = lyn_c_space(t, word_end(t, f, e), e), ne = word_end(t, n, e), o = lyn_c_space(t, ne, e);
        if (word_is(t, f, e, "fn") && ne > n && o < e && t[o] == '(') {
            size_t c = lyn_c_match(t, o, e), b = c < e ? lyn_c_space(t, c + 1, e) : e;
            size_t be = b < e && t[b] == '{' ? lyn_c_match(t, b, e) : e;
            if (be >= e) { err(cx, f, "SYNTAX", "fn %s(...) { ... } isn't complete", cut(cx, n, ne)); *ip = e; return NULL; }
            Stmt *st = new_st(cx, ST_FN, i, *sc);
            Var *v = new_var(cx, cut(cx, n, ne), V_FN, n);
            for (Scope *x = *sc; x; x = x->up) if (strcmp(x->v->name, v->name) == 0 && x->v->kind == V_FN) err(cx, n, "DUPLICATE", "There are two fn %s in this component", v->name);
            v->st = st;
            st->var = v;
            st->fn = lyn_nd(cx->mem, N_ARROW, i, be + 1);
            for (size_t p = lyn_c_space(t, o + 1, c); p < c;) {
                size_t pe = word_end(t, p, c);
                Nd *a = lyn_nd(cx->mem, N_ID, p, pe);
                a->str = cut(cx, p, pe);
                if (pe == p) { err(cx, p, "SYNTAX", "In the brackets of fn stand names only: fn add(item, amount) { ... }"); break; }
                lyn_nd_add(cx->mem, st->fn, a);
                p = lyn_c_space(t, pe, c);
                if (p < c && t[p] != ',') { err(cx, p, "SYNTAX", "In the brackets of fn stand names only, without types: fn add(item, amount) { ... }"); break; }
                p = lyn_c_space(t, p + 1, c);
            }
            LynParser p = {.src = &cx->m->src, .pos = b + 1, .end = be};
            st->fn->b = lyn_parse_whole_body(&p);
            if (!st->fn->b) cx->failed = true;
            st->e = *ip = be + 1;
            *sc = bind(cx, *sc, v);
            return st;
        }
    }
    size_t semi = until(cx, i, e, ";");
    if (semi >= e && !cx->failed) { err(cx, i, "SYNTAX", "This statement has no ; at its end"); *ip = e; return NULL; }
    *ip = semi < e ? semi + 1 : e;
    if (cx->failed) return NULL;
    static const char *const PAGE[] = {"Page_title", "Page_head", "Page_redirect", NULL};
    for (int k = 0; PAGE[k]; k++) {
        if (!word_is(t, i, e, PAGE[k])) continue;
        size_t o = lyn_c_space(t, we, semi);
        if (o >= semi || t[o] != '(') continue;
        size_t c = lyn_markup_match(&cx->m->src, o, semi);
        if (c >= semi || lyn_c_space(t, c + 1, semi) < semi) continue;
        Stmt *st = new_st(cx, ST_PAGE, i, *sc);
        st->op = PAGE[k]; st->xs = o + 1; st->xe = c; st->has_x = true; st->e = semi + 1;
        return st;
    }
    if (declaration(cx, i, semi, list, sc)) return NULL;
    /* name = value; name += value; name++; */
    bool pre = (t[i] == '+' && t[i + 1] == '+') || (t[i] == '-' && t[i + 1] == '-');
    size_t n = pre ? lyn_c_space(t, i + 2, semi) : i, ne = word_end(t, n, semi), o = lyn_c_space(t, ne, semi);
    Var *v = ne > n ? lookup(*sc, cut(cx, n, ne)) : NULL;
    if (v && v->kind == V_SERVER) {
        static const char *const OPS[] = {"+=", "-=", "*=", "/=", "%=", "++", "--", NULL};
        Stmt *st = new_st(cx, ST_ASSIGN, i, *sc);
        st->var = v; st->e = semi + 1;
        if (pre && o >= semi) { st->op = t[i] == '+' ? "++" : "--"; v->multi = true; return st; }
        if (t[o] == '=' && t[o + 1] != '=') { st->op = "="; st->has_x = true; st->xs = lyn_c_space(t, o + 1, semi); st->xe = semi; v->multi = true; return st; }
        for (int k = 0; !pre && OPS[k]; k++) {
            if (o + 2 > semi || memcmp(t + o, OPS[k], 2) != 0) continue;
            st->op = OPS[k];
            st->has_x = k < 5;
            st->xs = lyn_c_space(t, o + 2, semi); st->xe = semi;
            if ((k >= 5) == (st->xs >= semi)) { v->multi = true; return st; }
        }
    }
    if (v && v->kind == V_STATE && o < semi && ((t[o] == '=' && t[o + 1] != '=') || t[o + 1] == '=' || t[o] == '+'))
        err(cx, i, "STATE", "%s is state: give it its first value in state(...). It changes in handlers: onClick={() => { %s = ...; }}", v->name, v->name);
    Stmt *r = new_st(cx, ST_RAW, i, *sc);
    r->e = semi + 1;
    return r;
}

static Stmt *statements(Cx *cx, size_t *i, size_t e, Scope **sc) {
    Stmt *list = new_st(cx, ST_BLOCK, *i, *sc);
    for (;;) {
        *i = lyn_c_space(cx->t, *i, e);
        if (*i >= e || cx->failed) break;
        Stmt *x = statement(cx, i, e, list, sc);
        st_add(cx, list, x);
    }
    list->e = e;
    return list;
}

/* ================= What follows the state ================= */

typedef struct { Cx *cx; const Scope *sc; int want; bool hit; const char *name; void (*each)(Cx *, Var *, size_t, size_t); size_t s, e; } Seek;

static void seek_nd(Seek *k, const Nd *n, const Nd *const *hide, int nhide) {
    if (!n || (k->hit && !k->each)) return;
    if (n->k == N_ID) {
        for (int i = 0; i < nhide; i++) if (strcmp(hide[i]->str, n->str) == 0) return;
        Var *v = lookup(k->sc, n->str);
        if (v && (v->kind == V_STATE || v->kind == V_DERIVED)) { if (!k->hit) k->name = v->name; k->hit = true; }
        if (k->each && v) k->each(k->cx, v, n->s, n->e);
        return;
    }
    const Nd *h[40];
    int nh = 0;
    for (; nh < nhide; nh++) h[nh] = hide[nh];
    if (n->k == N_ARROW) { for (int i = 0; i < n->n && nh < 40; i++) h[nh++] = n->v[i]; }
    else for (int i = 0; i < n->n; i++) seek_nd(k, n->v[i], h, nh);
    if (n->k == N_ATTR && strncmp(n->str, "on", 2) == 0 && isupper((unsigned char)n->str[2])) return; /* handlers read the state when they run */
    for (int i = 0; i < n->nattr; i++) seek_nd(k, n->attr[i], h, nh);
    seek_nd(k, n->a, h, nh); seek_nd(k, n->b, h, nh); seek_nd(k, n->c, h, nh); seek_nd(k, n->d, h, nh);
}

static void seek(Seek *k, size_t s, size_t e) {
    const char *t = k->cx->t;
    size_t from = s;
    char before = 0;
    while (s < e) {
        if (t[s] == '<' && lyn_starts_markup(t, s, e, from)) {
            LynParser p = {.src = &k->cx->m->src, .pos = s, .end = e, .quiet = true};
            Nd *n = lyn_parse_markup(&p);
            if (n) { seek_nd(k, n, NULL, 0); s = p.pos; before = '>'; continue; }
        }
        size_t j = lyn_c_skip(t, s, e);
        if (j != s) { s = j; before = '"'; continue; }
        if (isspace((unsigned char)t[s])) { s++; continue; }
        if (lyn_word_char(t[s])) {
            size_t we = word_end(t, s, e);
            bool member = before == '.' || (before == '>' && s >= 2 && t[s - 2] == '-' );
            if (!member && !isdigit((unsigned char)t[s])) {
                char w[128];
                size_t n = we - s;
                if (n < sizeof(w)) {
                    memcpy(w, t + s, n); w[n] = '\0';
                    Var *v = lookup(k->sc, w);
                    if (v && (v->kind == V_STATE || v->kind == V_DERIVED)) { if (!k->hit) k->name = v->name; k->hit = true; }
                    if (v && k->each) k->each(k->cx, v, s, we);
                }
            }
            s = we;
            before = 'a';
            continue;
        }
        before = t[s++];
    }
}
static const char *follows(Cx *cx, const Scope *sc, size_t s, size_t e) { /* the state that [s, e) reads, or NULL */
    Seek k = {.cx = cx, .sc = sc};
    seek(&k, s, e);
    return k.hit ? k.name : NULL;
}

static bool g_changes(Cx *cx, size_t s, size_t e) { /* is the name at [s, e) given a value here? */
    const char *t = cx->t;
    size_t j = e;
    while (isspace((unsigned char)t[j])) j++;
    if (t[j] == '=' && t[j + 1] != '=') return true;
    if (t[j] && t[j + 1] == '=' && strchr("+-*/%|&^", t[j])) return true;
    if ((t[j] == '+' && t[j + 1] == '+') || (t[j] == '-' && t[j + 1] == '-')) return true;
    j = s;
    while (j && isspace((unsigned char)t[j - 1])) j--;
    if (j >= 2 && ((t[j - 1] == '+' && t[j - 2] == '+') || (t[j - 1] == '-' && t[j - 2] == '-'))) return true;
    return j >= 1 && t[j - 1] == '&' && (j < 2 || t[j - 2] != '&');
}

static const char *g_why;
static size_t g_at;
static void mark_multi(Cx *cx, Var *v, size_t s, size_t e) { (void)cx; (void)s; (void)e; if (v->kind == V_SERVER) v->multi = true; }
static void mark_bad(Cx *cx, Var *v, size_t s, size_t e) {
    if (v->kind != V_SERVER && v->kind != V_DERIVED) return;
    bool box = strstr(v->type, "LynVal") != NULL || strchr(v->type, '[') != NULL;
    if (v->bad || (!g_changes(cx, s, e) && !(box && v->kind == V_SERVER))) return;
    v->bad = true; v->bad_at = g_at; v->bad_why = g_why;
}
static void mark_bad_changed(Cx *cx, Var *v, size_t s, size_t e) { if (v->kind != V_STATE && g_changes(cx, s, e)) mark_bad(cx, v, s, e); }

static bool ends_by_return(const Stmt *x) {
    if (!x) return false;
    if (x->k == ST_RETURN) return true;
    if (x->k == ST_IF) return x->b && ends_by_return(x->a) && ends_by_return(x->b);
    if (x->k == ST_BLOCK) { if (x->a) return ends_by_return(x->a); return x->n && ends_by_return(x->v[x->n - 1]); }
    return false;
}
static bool has_return(const Stmt *x) {
    if (!x) return false;
    if (x->k == ST_RETURN) return true;
    if (has_return(x->a) || has_return(x->b)) return true;
    for (int i = 0; i < x->n; i++) if (has_return(x->v[i])) return true;
    return false;
}

static int page_kind(const char *op) { return op[5] == 't' ? 0 : op[5] == 'h' ? 1 : 2; }

/* One round: gives whether something new was found. depth: conditions on state around x */
static bool spread(Cx *cx, Stmt *x, int depth) {
    if (!x) return false;
    bool ch = false;
    x->depth = depth;
    const char *f;
    switch (x->k) {
        case ST_BLOCK:
            if (x->a) ch |= spread(cx, x->a, depth);
            for (int i = 0; i < x->n; i++) {
                ch |= spread(cx, x->v[i], depth);
            }
            break;
        case ST_IF: {
            bool st = follows(cx, x->sc, x->xs, x->xe) != NULL;
            if (st && (has_return(x->a) || has_return(x->b)) && !cx->pending_any) { cx->pending_any = true; ch = true; }
            ch |= spread(cx, x->a, depth + st);
            ch |= spread(cx, x->b, depth + st);
            break;
        }
        case ST_DECL: case ST_ASSIGN: {
            Var *v = x->var;
            if (x->k == ST_DECL) v->depth = depth;
            if (v->kind != V_SERVER) break;
            bool events = false;
            if (v->node && x->has_x) { /* markup with handlers in a variable: the browser draws it */
                for (size_t i = x->xs; i + 3 < x->xe; i++) if (cx->t[i] == ' ' && cx->t[i + 1] == 'o' && cx->t[i + 2] == 'n' && isupper((unsigned char)cx->t[i + 3])) events = true;
            }
            f = x->has_x ? follows(cx, x->sc, x->xs, x->xe) : NULL;
            if (f || events || (x->k == ST_ASSIGN && depth > v->depth)) { v->kind = V_DERIVED; ch = true; }
            break;
        }
        case ST_PAGE: {
            int k = page_kind(x->op);
            if (!cx->page_any[k] && (depth || cx->pending_any || follows(cx, x->sc, x->xs, x->xe))) { cx->page_any[k] = true; ch = true; }
            break;
        }
        default: break;
    }
    return ch;
}
static void raws(Cx *cx, Stmt *x) {
    if (!x) return;
    if (x->k == ST_RAW) {
        Seek k = {.cx = cx, .sc = x->sc, .each = mark_multi};
        seek(&k, x->s, x->e);
        if (k.hit || x->depth) {
            const char *name = k.hit ? k.name : NULL;
            g_at = x->s;
            g_why = name ? fm(cx, "%s from %s, which changes in the browser, and this statement runs on the server only", *x->op ? "in a loop" : "here", name)
                         : "under a condition that changes in the browser, and this statement runs on the server only";
            k.each = mark_bad;
            seek(&k, x->s, x->e);
        } else {
            g_at = x->s;
            g_why = "in a statement that runs on the server only, and it follows the state elsewhere";
            k.each = mark_bad_changed;
            bool any = false;
            for (int i = 0; i < cx->nvars; i++) any = any || cx->vars[i]->kind == V_DERIVED;
            if (any) {
                /* only what is derived: a server value may change wherever it likes */
                for (int i = 0; i < cx->nvars; i++) if (cx->vars[i]->kind == V_SERVER) cx->vars[i]->seen = cx->vars[i]->bad ? 2 : 1;
                seek(&k, x->s, x->e);
                for (int i = 0; i < cx->nvars; i++) { Var *v = cx->vars[i]; if (v->seen == 1) v->bad = false; v->seen = 0; }
            }
        }
    }
    raws(cx, x->a); raws(cx, x->b);
    for (int i = 0; i < x->n; i++) raws(cx, x->v[i]);
}

/* ================= C expressions that follow the state ================= */

static Nd *cexpr(Cx *cx, size_t s, size_t e, Scope *sc);

static Nd *cant(Cx *cx, size_t pos, const char *fmt, ...) {
    if (!cx->why) {
        va_list ap;
        char b[400];
        va_start(ap, fmt);
        vsnprintf(b, sizeof(b), fmt, ap);
        va_end(ap);
        cx->why = lyn_mem_text(cx->mem, b, strlen(b));
        cx->why_at = pos;
    }
    return NULL;
}
static Nd *mk(Cx *cx, NdKind k, size_t s, size_t e, const char *op, Nd *a, Nd *b) { Nd *n = lyn_nd(cx->mem, k, s, e); n->op = op; n->a = a; n->b = b; return n; }
static Nd *mk_cast(Cx *cx, const char *type, Nd *a, Nd *fb) { if (!a) return NULL; Nd *n = mk(cx, N_CAST, a->s, a->e, "", a, fb); n->str = type; return n; }
static Nd *mk_str(Cx *cx, size_t s, size_t e, const char *t) { Nd *n = lyn_nd(cx->mem, N_STR, s, e); n->str = t; return n; }
static Nd *mk_num(Cx *cx, size_t s, size_t e, double d) { Nd *n = lyn_nd(cx->mem, N_NUM, s, e); n->num = d; return n; }

/* A piece of C that reads no state. Literals stay literals, so that the browser has them in its code. */
static Nd *leaf(Cx *cx, size_t s, size_t e, Scope *sc) {
    const char *t = cx->t;
    size_t n = e - s;
    if (t[s] == '"' && lyn_c_skip(t, s, e) == e) {
        LynParser p = {.src = &cx->m->src, .pos = s, .end = e, .quiet = true};
        Nd *x = lyn_parse_whole_expr(&p);
        if (x && x->k == N_STR) return x;
    }
    bool digits = isdigit((unsigned char)t[s]);
    for (size_t i = s; digits && i < e; i++) digits = isdigit((unsigned char)t[i]) || t[i] == '.';
    if (digits) return mk_num(cx, s, e, strtod(cut(cx, s, e), NULL));
    static const struct { const char *w; NdKind k; } L[] = {{"true", N_TRUE}, {"false", N_FALSE}, {"NULL", N_NULL}, {NULL, N_NULL}};
    for (int i = 0; L[i].w; i++) if (strlen(L[i].w) == n && memcmp(t + s, L[i].w, n) == 0) return lyn_nd(cx->mem, L[i].k, s, e);
    if (word_end(t, s, e) == e) {
        const char *w = cut(cx, s, e);
        if (lookup(sc, w)) { Nd *x = lyn_nd(cx->mem, N_ID, s, e); x->str = w; return x; }
    }
    Nd *x = lyn_nd(cx->mem, N_SERVER, s, e);
    x->str = cut(cx, s, e);
    /* what C calls an int is a yes or no here */
    int depth = 0;
    for (size_t i = s; i < e; i++) {
        size_t j = lyn_c_skip(t, i, e);
        if (j != i) { i = j - 1; continue; }
        char c = t[i], d = i + 1 < e ? t[i + 1] : '\0';
        if (strchr("([{", c)) depth++;
        else if (strchr(")]}", c)) depth--;
        else if (depth) continue;
        else if (c == '?') { x->opt = false; break; }
        else if ((c == '=' && d == '=') || (c == '!' && (d == '=' || i == s)) || (c == '&' && d == '&') || (c == '|' && d == '|')) { x->opt = true; i++; }
        else if ((c == '<' || c == '>') && d != c && !(c == '>' && i > s && t[i - 1] == '-')) x->opt = true;
    }
    if (x->opt) x->str = fm(cx, "(bool)(%s)", x->str);
    return x;
}

static bool intish(const Nd *n) {
    if (!n) return false;
    if (n->k == N_NUM) return n->num == floor(n->num) && !n->paren;
    if (n->k == N_CAST) return *n->str == 'i' || *n->str == 't' || *n->str == 'u';
    if (n->k == N_ID) return n->var && (((Var *)n->var)->is_int);
    if (n->k == N_BIN && strchr("+-*%", n->op[0]) && !n->op[1]) return intish(n->a) && intish(n->b);
    return false;
}

static int split_args(Cx *cx, size_t s, size_t e, size_t (*a)[2], int max) {
    int n = 0;
    while (lyn_c_space(cx->t, s, e) < e && n < max) {
        size_t c = until(cx, s, e, ",");
        size_t x = lyn_c_space(cx->t, s, c), y = c;
        while (y > x && isspace((unsigned char)cx->t[y - 1])) y--;
        a[n][0] = x; a[n][1] = y;
        n++;
        s = c + 1;
        if (c >= e) break;
    }
    return n;
}

static Nd *ccall(Cx *cx, const char *f, size_t s, size_t e, size_t as, size_t ae, Scope *sc) {
    size_t a[12][2];
    int n = split_args(cx, as, ae, a, 12);
#define A(i) ((i) < n ? cexpr(cx, a[i][0], a[i][1], sc) : NULL)
    static const struct { const char *f; const char *type; } AS[] = {{"lyn_as_str", "str"}, {"lyn_as_int", "int"}, {"lyn_as_double", "double"}, {"lyn_as_bool", "bool"},
        {"lyn_to_int", "int"}, {"lyn_to_double", "double"}, {"lyn_is_truthy", "bool"}, {NULL, NULL}};
    for (int i = 0; AS[i].f; i++) {
        if (strcmp(AS[i].f, f) != 0) continue;
        Nd *v = A(0), *fb = n > 1 ? A(1) : i == 6 ? lyn_nd(cx->mem, N_FALSE, s, e) : mk_num(cx, s, e, 0);
        return v && fb ? mk_cast(cx, AS[i].type, v, fb) : NULL;
    }
    static const struct { const char *f; const char *type; } GET[] = {{"lyn_obj_get", NULL}, {"lyn_obj_get_str", "str"}, {"lyn_obj_get_int", "int"}, {"lyn_obj_get_double", "double"}, {"lyn_obj_get_bool", "bool"}, {NULL, NULL}};
    for (int i = 0; GET[i].f; i++) {
        if (strcmp(GET[i].f, f) != 0 || n < 2) continue;
        Nd *o = A(0), *k = A(1), *fb = n > 2 ? A(2) : NULL;
        if (!o || !k || (n > 2 && !fb)) return NULL;
        Nd *m = mk(cx, k->k == N_STR && is_ident(k->str) ? N_MEMBER : N_INDEX, s, e, "", o, k);
        if (m->k == N_MEMBER) { m->str = k->str; m->b = NULL; }
        return i ? mk_cast(cx, GET[i].type, m, fb) : m;
    }
    if (strcmp(f, "lyn_arr_len") == 0) { Nd *m = mk(cx, N_MEMBER, s, e, "", A(0), NULL); m->str = "length"; return m->a ? mk_cast(cx, "int", m, mk_num(cx, s, e, 0)) : NULL; }
    if (strcmp(f, "lyn_arr_get") == 0) { Nd *m = mk(cx, N_INDEX, s, e, "", A(0), A(1)); return m->a && m->b ? m : NULL; }
    if (strcmp(f, "strlen") == 0) return mk_cast(cx, "units", A(0), NULL);
    if (strcmp(f, "lyn_p") == 0 || strcmp(f, "lyn_str") == 0 || strcmp(f, "lyn_clone") == 0 || strcmp(f, "lyn_double") == 0) return A(0);
    if (strcmp(f, "lyn_int") == 0) return mk_cast(cx, "trunc", A(0), NULL);
    if (strcmp(f, "lyn_bool") == 0) return mk_cast(cx, "Bool", A(0), NULL);
    if (strcmp(f, "lyn_empty") == 0 || strcmp(f, "lyn_null") == 0) return lyn_nd(cx->mem, N_NULL, s, e);
    if (strcmp(f, "strcmp") == 0) return cant(cx, s, "strcmp(a, b) follows the state when it is compared with 0: strcmp(a, b) == 0");
    if (strcmp(f, "lyn_fmt_php") == 0 || strcmp(f, "lyn_fmt_money_sym") == 0) {
        Nd *c = lyn_nd(cx->mem, N_CALL, s, e), *id = lyn_nd(cx->mem, N_ID, s, e);
        id->str = f[8] == 'p' ? "fmtPhp" : "fmtMoney";
        c->a = id;
        for (int i = 0; i < n; i++) { Nd *x = A(i); if (!x) return NULL; lyn_nd_add(cx->mem, c, x); }
        return c;
    }
    if (strcmp(f, "lyn_fmt") == 0) {
        Nd *fmt = A(0), *tp = lyn_nd(cx->mem, N_TPL, s, e);
        if (!fmt || fmt->k != N_STR) return cant(cx, s, "The format of lyn_fmt has to be text in quotes to follow the state");
        LynBuf b; lynbuf_init(&b);
        lynbuf_puts(&b, "");
        int ai = 1;
        for (const char *p = fmt->str; *p; p++) {
            if (*p != '%') { lynbuf_putc(&b, *p); continue; }
            if (p[1] == '%') { lynbuf_putc(&b, '%'); p++; continue; }
            int dec = -1;
            const char *q = p + 1;
            if (*q == '.' && isdigit((unsigned char)q[1])) { dec = q[1] - '0'; q += 2; }
            while (*q == 'l' || *q == 'z') q++;
            Nd *x = A(ai);
            ai++;
            if (!x) { lynbuf_free(&b); return cx->why ? NULL : cant(cx, s, "lyn_fmt has fewer values than its format asks for"); }
            if (*q == 'd' || *q == 'i' || *q == 'u') x = mk_cast(cx, "trunc", x, NULL);
            else if (*q == 'f' && dec >= 0) {
                Nd *c = lyn_nd(cx->mem, N_CALL, s, e), *m = mk(cx, N_MEMBER, s, e, "", mk(cx, N_POS, s, e, "+", x, NULL), NULL);
                m->str = "toFixed"; c->a = m; lyn_nd_add(cx->mem, c, mk_num(cx, s, e, dec));
                x = c;
            } else if (*q != 's' || dec >= 0) { lynbuf_free(&b); return cant(cx, s, "Of the formats of lyn_fmt, %%s, %%d, %%lld and %%.2f can follow the state"); }
            if (b.len) { lyn_nd_add(cx->mem, tp, mk_str(cx, s, e, lyn_mem_text(cx->mem, b.data, b.len))); lynbuf_clear(&b); }
            lyn_nd_add(cx->mem, tp, x);
            p = q;
        }
        if (b.len) lyn_nd_add(cx->mem, tp, mk_str(cx, s, e, lyn_mem_text(cx->mem, b.data, b.len)));
        lynbuf_free(&b);
        return tp;
    }
#undef A
    return cant(cx, s, "%s() runs on the server only, so its result can't follow the state", f);
}

/* strcmp(a, b) alone in [s, e) */
static bool is_strcmp(Cx *cx, size_t s, size_t e, size_t a[2][2]) {
    if (!word_is(cx->t, s, e, "strcmp")) return false;
    size_t o = lyn_c_space(cx->t, s + 6, e), c = o < e && cx->t[o] == '(' ? lyn_c_match(cx->t, o, e) : e;
    return c < e && lyn_c_space(cx->t, c + 1, e) >= e && split_args(cx, o + 1, c, a, 2) == 2;
}

static void shrink(Cx *cx, size_t *s, size_t *e) {
    const char *t = cx->t;
    *s = lyn_c_space(t, *s, *e);
    for (;;) { /* white space and comments at the end */
        while (*e > *s && isspace((unsigned char)t[*e - 1])) (*e)--;
        if (*e >= *s + 4 && t[*e - 1] == '/' && t[*e - 2] == '*') { size_t i = *e - 3; while (i > *s && !(t[i - 1] == '/' && t[i] == '*')) i--; if (i > *s || t[*s] == '/') { *e = i ? i - 1 : 0; continue; } }
        break;
    }
}

static bool holds_markup(Cx *cx, size_t s, size_t e) {
    for (size_t i = s; i < e;) {
        if (cx->t[i] == '<' && lyn_starts_markup(cx->t, i, e, s)) return true;
        size_t j = lyn_c_skip(cx->t, i, e);
        i = j == i ? i + 1 : j;
    }
    return false;
}
static void see_node(Cx *cx, Var *v, size_t s, size_t e) { (void)cx; (void)s; (void)e; if (v->node) g_at = 1; }

static Nd *cexpr(Cx *cx, size_t s, size_t e, Scope *sc) {
    const char *t = cx->t;
    shrink(cx, &s, &e);
    if (s >= e) return cant(cx, s, "Here a value is missing");
    if (t[s] == '<' && lyn_starts_markup(t, s, e, s)) {
        LynParser p = {.src = &cx->m->src, .pos = s, .end = e};
        Nd *n = lyn_parse_markup(&p);
        if (!n) { cx->failed = true; return cant(cx, s, "markup"); }
        if (lyn_c_space(t, p.pos, e) < e) { err(cx, p.pos, "SYNTAX", "After the closing tag nothing may follow. Several elements stand in <>...</>"); return NULL; }
        return n;
    }
    g_at = 0;
    Seek nk = {.cx = cx, .sc = sc, .each = see_node};
    seek(&nk, s, e);
    bool mark = holds_markup(cx, s, e);
    if (!mark && !nk.hit && !g_at) return leaf(cx, s, e, sc);
    if (t[s] == '(') {
        size_t c = lyn_markup_match(&cx->m->src, s, e);
        if (c == e - 1) { Nd *n = cexpr(cx, s + 1, c, sc); if (n) n->paren = true; return n; }
        /* (type)x */
        size_t w = lyn_c_space(t, s + 1, c);
        bool type = w < c;
        for (size_t i = w; i < c; i++) type = type && (lyn_word_char(t[i]) || t[i] == '*' || isspace((unsigned char)t[i]));
        size_t r = lyn_c_space(t, c + 1, e);
        if (type && r < e && (lyn_word_char(t[r]) || t[r] == '(' || t[r] == '*' || t[r] == '-' || t[r] == '!') && !lookup(sc, cut(cx, w, word_end(t, w, c)))) {
            /* a cast binds tighter than any operator: only when none is left outside */
            bool op = false;
            for (size_t i = r; i < e; i++) {
                size_t j = lyn_c_skip(t, i, e);
                if (j != i) { i = j - 1; continue; }
                if (strchr("([{", t[i])) { i = lyn_c_match(t, i, e); continue; }
                if (strchr("?:|&=<>+/%,", t[i]) || (strchr("*-!", t[i]) && i > r)) op = true;
            }
            if (!op) {
                Var v = {.type = cut(cx, w, c)};
                facts(&v);
                Nd *x = cexpr(cx, r, e, sc);
                if (!x || strchr(v.type, '*')) return x;
                return v.is_bool ? mk_cast(cx, "Bool", x, NULL) : v.is_int ? mk_cast(cx, "trunc", x, NULL) : mk(cx, N_POS, s, e, "+", x, NULL);
            }
        }
    }
    /* The operator that binds least */
    static const char *const LEVEL[][5] = {{"?"}, {"||"}, {"&&"}, {"==", "!="}, {"<=", ">=", "<", ">"}, {"+", "-"}, {"*", "/", "%"}};
    size_t at = e, q_end = e;
    int lev = 99;
    const char *op = NULL;
    bool value = false; /* a value stands in front: - is minus, * is times */
    for (size_t i = s; i < e;) {
        if (t[i] == '<' && lyn_starts_markup(t, i, e, s) && !value) {
            LynParser p = {.src = &cx->m->src, .pos = i, .end = e};
            if (!lyn_parse_markup(&p)) { cx->failed = true; return cant(cx, i, "markup"); }
            i = p.pos; value = true;
            continue;
        }
        size_t j = lyn_c_skip(t, i, e);
        if (j != i) { value = value || (t[i] == '"' || t[i] == '\''); i = j; continue; }
        char c = t[i];
        if (isspace((unsigned char)c)) { i++; continue; }
        if (strchr("([{", c)) { i = lyn_markup_match(&cx->m->src, i, e) + 1; value = true; continue; }
        if (lyn_word_char(c)) { i = word_end(t, i, e); value = true; continue; }
        if (c == '-' && i + 1 < e && t[i + 1] == '>') { i += 2; value = false; continue; }
        if (c == '.') { i++; continue; }
        if ((c == '<' || c == '>') && i + 1 < e && t[i + 1] == c) return cant(cx, i, "%c%c works on the bits of a number, and that can't follow the state", c, c);
        if (c == '?' && lev > 0) { lev = 0; at = i; op = "?"; break; }
        bool hit = false;
        for (int l = 1; l < 7 && value && !hit; l++)
            for (int k = 0; k < 4 && LEVEL[l][k] && !hit; k++) {
                size_t ol = strlen(LEVEL[l][k]);
                if (i + ol > e || memcmp(t + i, LEVEL[l][k], ol) != 0) continue;
                if (ol == 1 && i + 1 < e && t[i + 1] == '=' ) continue;
                hit = true;
                if (l <= lev) { lev = l; at = i; op = LEVEL[l][k]; }
                i += ol;
                value = false;
            }
        if (hit) continue;
        if (value && strchr("&|^=,", c)) return cant(cx, i, "%c can't stand in what follows the state", c);
        i++;
    }
    if (op && *op == '?') {
        int d = 0;
        for (size_t i = at + 1; i < e;) {
            if (t[i] == '<' && lyn_starts_markup(t, i, e, at)) { LynParser p = {.src = &cx->m->src, .pos = i, .end = e}; if (!lyn_parse_markup(&p)) { cx->failed = true; return cant(cx, i, "markup"); } i = p.pos; continue; }
            size_t j = lyn_c_skip(t, i, e);
            if (j != i) { i = j; continue; }
            if (strchr("([{", t[i])) { i = lyn_markup_match(&cx->m->src, i, e) + 1; continue; }
            if (t[i] == '?') d++;
            else if (t[i] == ':' && d-- == 0) { q_end = i; break; }
            i++;
        }
        if (q_end >= e) return cant(cx, at, "This ? has no :");
        Nd *n = mk(cx, N_COND, s, e, "", cexpr(cx, s, at, sc), NULL);
        if (n->a) n->b = cexpr(cx, at + 1, q_end, sc);
        if (n->b) n->c = cexpr(cx, q_end + 1, e, sc);
        return n->c ? n : NULL;
    }
    if (op) {
        size_t r = at + strlen(op), a2[2][2], ls = s, le = at, rs = r, re = e;
        shrink(cx, &ls, &le);
        shrink(cx, &rs, &re);
        if (lev == 3 || lev == 4) {
            bool zero = re == rs + 1 && t[rs] == '0';
            if (zero && is_strcmp(cx, ls, le, a2)) {
                Nd *n = mk(cx, N_BIN, s, e, op, cexpr(cx, a2[0][0], a2[0][1], sc), cexpr(cx, a2[1][0], a2[1][1], sc));
                return n->a && n->b ? n : NULL;
            }
        }
        Nd *l = cexpr(cx, ls, le, sc), *rn = l ? cexpr(cx, rs, re, sc) : NULL;
        if (!rn) return NULL;
        if (lev == 1 || lev == 2) return mk(cx, lev == 1 ? N_OR : N_AND, s, e, op, l, rn);
        Nd *n = mk(cx, N_BIN, s, e, op, l, rn);
        if (*op == '/' && intish(l) && intish(rn)) return mk_cast(cx, "trunc", n, NULL);
        return n;
    }
    size_t a2[2][2];
    if (t[s] == '!') {
        size_t x = lyn_c_space(t, s + 1, e);
        if (is_strcmp(cx, x, e, a2)) { Nd *n = mk(cx, N_BIN, s, e, "==", cexpr(cx, a2[0][0], a2[0][1], sc), cexpr(cx, a2[1][0], a2[1][1], sc)); return n->a && n->b ? n : NULL; }
        Nd *a = cexpr(cx, x, e, sc);
        return a ? mk(cx, N_NOT, s, e, "!", a, NULL) : NULL;
    }
    if (t[s] == '-') { Nd *a = cexpr(cx, s + 1, e, sc); return a ? mk(cx, N_NEG, s, e, "-", a, NULL) : NULL; }
    if (t[s] == '*') { /* the first character of a text */
        Nd *a = cexpr(cx, s + 1, e, sc);
        return a ? mk_cast(cx, "first", a, NULL) : NULL;
    }
    size_t we = word_end(t, s, e);
    if (we == e) { Nd *x = lyn_nd(cx->mem, N_ID, s, e); x->str = cut(cx, s, e); return x; }
    if (we > s) {
        size_t o = lyn_c_space(t, we, e);
        if (t[o] == '(') {
            size_t c = lyn_markup_match(&cx->m->src, o, e);
            if (c == e - 1) return ccall(cx, cut(cx, s, we), s, e, o + 1, c, sc);
        }
        if (t[o] == '[' && lyn_c_match(t, o, e) == e - 1) {
            Nd *a = leaf(cx, s, we, sc), *i = cexpr(cx, o + 1, e - 1, sc);
            return i ? mk(cx, N_INDEX, s, e, "", a, i) : NULL;
        }
    }
    return cant(cx, s, "This piece of C can't follow the state");
}

/* ================= What the names in browser code mean ================= */

typedef struct { Cx *cx; Scope *sc; bool handler; bool quiet_bad; } Res;

static const char *const BROWSER[] = {"window", "document", "console", "navigator", "location", "history", "localStorage", "sessionStorage", "fetch", "setTimeout", "setInterval",
    "clearTimeout", "clearInterval", "requestAnimationFrame", "cancelAnimationFrame", "alert", "confirm", "prompt", "Math", "JSON", "Date", "Object", "Array", "String", "Number",
    "Boolean", "Promise", "Set", "Map", "WeakMap", "Error", "TypeError", "RegExp", "Symbol", "Intl", "URL", "URLSearchParams", "FormData", "File", "Blob", "FileReader", "Image",
    "Audio", "Event", "CustomEvent", "KeyboardEvent", "HTMLElement", "Element", "Node", "AbortController", "Headers", "Request", "Response", "WebSocket", "EventSource",
    "IntersectionObserver", "ResizeObserver", "MutationObserver", "Notification", "crypto", "performance", "screen", "getComputedStyle", "matchMedia", "structuredClone",
    "queueMicrotask", "encodeURIComponent", "decodeURIComponent", "encodeURI", "decodeURI", "parseInt", "parseFloat", "isNaN", "isFinite", "NaN", "Infinity", "atob", "btoa",
    "scrollTo", "open", "print", "BigInt", "Uint8Array", "TextEncoder", "TextDecoder", "globalThis", NULL};

static void use_ctx(Cx *cx, Var *v) {
    if (v->ctx) lyn_obj_set_str(cx->reg ? cx->reg->ctx : cx->hctx, v->js, v->key);
    if (v->live) { if (cx->reg) cx->reg->is_live = true; else cx->hlive = true; }
}

static bool is_event_attr(const Nd *a) { return strncmp(a->str, "on", 2) == 0 && isupper((unsigned char)a->str[2]); }

static void res(Res *r, Nd *n);
/* save(x); as a statement: nobody uses the result, so it needs no await. It gets one, so that its mistakes are seen. */
static void wait_for(Res *r, Nd *n) {
    Nd *c = n->a;
    if (!r->handler || !c || c->k != N_CALL || c->a->k != N_ID || lookup(r->sc, c->a->str)) return;
    LynDecl *d = lyn_find_decl(r->cx->m, c->a->str, false, c->s, true);
    if (d && d->kind == D_FN && d->guarded) n->a = mk(r->cx, N_AWAIT, c->s, c->e, "", c, NULL);
}

static void res_arrow(Res *r, Nd *n, Nd *list, const char *how) {
    Cx *cx = r->cx;
    Scope *sc = r->sc;
    cx->level++;
    if (cx->level > 60) { err(cx, n->s, "SYNTAX", "This is nested too deeply"); cx->level--; return; }
    for (int i = 0; i < n->n; i++) {
        Var *v = new_var(cx, n->v[i]->str, V_LOCAL, n->v[i]->s);
        v->level = cx->level;
        n->v[i]->var = v;
        if (how) {
            bool red = strcmp(how, "reduce") == 0;
            if (strcmp(how, "sort") == 0 || (red ? i == 1 : i == 0)) { v->from = list; v->seg = "[]"; }
        }
        r->sc = bind(cx, r->sc, v);
    }
    if (!how) wait_for(r, n);
    res(r, n->a);
    res(r, n->b);
    n->fl = (n->a ? n->a->fl : 0) | (n->b ? n->b->fl : 0);
    n->loc = ((n->a ? n->a->loc : 0) | (n->b ? n->b->loc : 0)) & ~((uint64_t)1 << cx->level);
    if (n->async_) n->fl &= ~F_AWAIT;
    cx->level--;
    r->sc = sc;
}

static void take_fl(Nd *n, const Nd *x) { if (x) { n->fl |= x->fl; n->loc |= x->loc; } }

static bool callable(const LynDecl *d) { return d->kind == D_FN && d->guarded; }

/* The browser code of cx's component calls d; Studio shows who calls what */
static void called_from(const Cx *cx, LynDecl *d) {
    d->called = true;
    if (!d->callers) d->callers = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(d->callers); i++) if (strcmp(lyn_as_str(lyn_arr_get(d->callers, i), ""), cx->decl->qname) == 0) return;
    lyn_arr_push(d->callers, lyn_str(cx->decl->qname));
}

/* A call by browser code of a function that runs on the server */
static bool server_call(Res *r, Nd *n, const char *name, bool awaited) {
    Cx *cx = r->cx;
    LynDecl *d = lyn_find_decl(cx->m, name, false, n->s, true);
    if (!d) {
        const LynProto *p = lyn_find_proto(cx->m->pr, name);
        if (!p) return false;
        if (p->sdk) err(cx, n->s, "CALL", "%s() runs on the server only. Call it in a function of your own, with // @Public, // @Auth or // @Permission(\"...\") above it", name);
        else err(cx, n->s, "CALL", "%s() runs on the server. To call it from here, put it in a source file of Lyn and say above it who may: // @Public (everybody), // @Auth (who is signed in) or // @Permission(\"...\")", name);
        return true;
    }
    if (!callable(d)) {
        err(cx, n->s, "CALL", d->kind == D_COMP ? "%s is a component, not a function" : "%s can't be called from the browser. Above it, say who may: // @Public (everybody), // @Auth (who is signed in) or // @Permission(\"...\")", name);
        return true;
    }
    if (!awaited) { err(cx, n->s, "CALL", "%s runs on the server, so its result comes later: write await %s(...)", name, name); return true; }
    int take = 0;
    for (int i = 0; i < d->proto.nparams; i++) take += !strstr(d->proto.params[i].type, "LynReq");
    bool raw = take == 1 && strstr(d->proto.params[0].type, "LynVal") && strcmp(d->proto.params[0].name, "args") == 0;
    bool spread_ = false;
    for (int i = 0; i < n->n; i++) spread_ = spread_ || n->v[i]->k == N_SPREAD;
    if (!raw && !spread_ && n->n != take) err(cx, n->s, "CALL", "%s takes %d value%s, and here %s %d", name, take, take == 1 ? "" : "s", n->n == 1 ? "is" : "are", n->n);
    called_from(cx, d);
    n->str = d->wire;
    n->fl |= F_AWAIT;
    if (cx->reg) cx->reg->server = true; else cx->hserver = true;
    return true;
}

static void res_id(Res *r, Nd *n) {
    Cx *cx = r->cx;
    Var *v = lookup(r->sc, n->str);
    if (!v) {
        if (r->handler && has(BROWSER, n->str)) { n->mode = 1; n->fl |= F_BROWSER; return; }
        if (strcmp(n->str, "NaN") == 0 || strcmp(n->str, "Infinity") == 0) { n->mode = 1; return; }
        /* something else of C: a global, a macro. The C compiler says when there is no such name. */
        n->k = N_SERVER;
        return;
    }
    n->var = v;
    if (v->bad && !r->quiet_bad) {
        err(cx, n->s, "STATE", "%s gets its value %s (line %d). Work it out where it is shown, in markup, or in a handler", v->name, v->bad_why, lyn_src_line(&cx->m->src, v->bad_at));
        return;
    }
    if (v->kind == V_STATE) { n->fl |= F_STATE; use_ctx(cx, v); }
    if (v->kind == V_DERIVED) n->fl |= F_STATE | F_DERIVED;
    if (v->kind == V_CHILDREN) n->fl |= F_HTML;
    if (v->node) n->fl |= v->kind == V_DERIVED ? F_MARK : F_HTML;
    if (v->kind == V_FN) n->fl |= F_BROWSER;
    if (v->kind == V_LOCAL) n->loc |= (uint64_t)1 << v->level;
}

static const char *dotted(const Nd *n, char *out, size_t cap) { /* Math.max */
    if (n->k == N_ID) snprintf(out, cap, "%s", n->str);
    else if (n->k == N_MEMBER && n->a->k == N_ID) snprintf(out, cap, "%s.%s", n->a->str, n->str);
    else out[0] = '\0';
    return out;
}

/* lyn_as_int(x, 0) and lyn_obj_get_str(o, "k", "") in markup or a handler: the browser does the same */
static bool c_reader(Cx *cx, Nd *n, const char *f) {
    static const struct { const char *f, *type; bool get; } K[] = {{"lyn_as_str", "str", false}, {"lyn_as_int", "int", false}, {"lyn_as_double", "double", false}, {"lyn_as_bool", "bool", false},
        {"lyn_to_int", "int", false}, {"lyn_to_double", "double", false}, {"lyn_is_truthy", "bool", false}, {"lyn_obj_get", NULL, true}, {"lyn_obj_get_str", "str", true},
        {"lyn_obj_get_int", "int", true}, {"lyn_obj_get_double", "double", true}, {"lyn_obj_get_bool", "bool", true}, {"lyn_arr_get", NULL, true}, {"lyn_arr_len", "int", false}, {NULL, NULL, false}};
    for (int i = 0; K[i].f; i++) {
        if (strcmp(K[i].f, f) != 0) continue;
        int need = K[i].get ? 2 : 1;
        if (n->n < need || n->n > need + (K[i].type != NULL)) return false;
        Nd *v = n->v[0], *fb = n->n > need ? n->v[need] : i == 6 || i == 3 || i == 11 ? lyn_nd(cx->mem, N_FALSE, n->s, n->e) : mk_num(cx, n->s, n->e, 0);
        if (i == 0 && n->n == 1) fb = mk_str(cx, n->s, n->e, "");
        if (K[i].get) v = mk(cx, N_INDEX, n->s, n->e, "", v, n->v[1]);
        if (i == 13) { v = mk(cx, N_MEMBER, n->s, n->e, "", v, NULL); v->str = "length"; }
        Nd *x = K[i].type ? mk_cast(cx, K[i].type, v, fb) : v;
        Nd copy = *x;
        *n = copy;
        return true;
    }
    return false;
}

static void res_call(Res *r, Nd *n, bool awaited) {
    Cx *cx = r->cx;
    char name[160];
    Nd *f = n->a;
    int min, max;
    if (r->handler) n->fl |= F_BROWSER;
    dotted(f, name, sizeof(name));
    Var *v = f->k == N_ID ? lookup(r->sc, f->str) : f->k == N_MEMBER && f->a->k == N_ID ? lookup(r->sc, f->a->str) : NULL;
    if (v) name[0] = '\0';
    if (strcmp(name, "Page.path") == 0) { n->mode = 3; n->fl |= r->handler ? 0 : 0; if (cx->reg) cx->reg->nav = true; else cx->hnav = true; return; }
    if (strncmp(name, "Page.", 5) == 0 && r->handler) {
        if (strcmp(name, "Page.title") && strcmp(name, "Page.redirect")) err(cx, n->s, "CALL", "In a handler there are Page.path(), Page.title(text) and Page.redirect(url)");
        n->mode = 4; n->str = name[5] == 't' ? "title" : "redirect";
        for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); }
        return;
    }
    if ((strcmp(name, "isAllowed") == 0 || strcmp(name, "is_allowed") == 0) && n->n == 1 && n->v[0]->k == N_STR) {
        n->k = N_SERVER; n->opt = true;
        n->str = fm(cx, "is_allowed(%s)", cq(cx, n->v[0]->str));
        return;
    }
    if (strcmp(name, "navigate") == 0 && r->handler) { n->mode = 5; for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); } return; }
    if (*name && lyn_js_known_fn(name, &min, &max)) {
        if (n->n < min || (n->n > max && !r->handler)) err(cx, n->s, "CALL", "%s takes %d value%s", name, min, min == 1 ? "" : "s");
        n->mode = 2; n->str = fm(cx, "%s", name);
        for (int i = 0; i < n->n; i++) { if (n->v[i]->k == N_SPREAD && !r->handler) err(cx, n->v[i]->s, "SYNTAX", "... can't stand here"); res(r, n->v[i]); take_fl(n, n->v[i]); }
        return;
    }
    if (f->k == N_ID && !v && c_reader(cx, n, f->str)) { res(r, n); return; }
    if (f->k == N_ID && !v) {
        if (r->handler && server_call(r, n, f->str, awaited)) { n->mode = 6; for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); } return; }
        if (r->handler) {
            if (!has(BROWSER, f->str) && !cx->m->pr->alone) {
                err(cx, f->s, "NAME", "There is no function %s here", f->str);
                return;
            }
            f->mode = 1;
            for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); }
            return;
        }
        /* markup: a function of C */
        n->mode = 7; n->str = f->str;
        for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); }
        if (n->fl & F_STATE)
            err(cx, n->s, "CALL", "%s() runs on the server only, and what it is given here follows the state. Call it in a handler, as a function with // @Public, // @Auth or // @Permission(\"...\")", f->str);
        else if (n->loc && cx->in_block) { /* reported when the place is drawn by the browser */ }
        return;
    }
    if (f->k == N_ID && v && v->kind == V_FN) {
        if (!r->handler) { err(cx, n->s, "CALL", "%s is a fn: it runs in the browser, in handlers", v->name); return; }
        n->mode = 8;
        f->var = v;
        if (v->async_ && !awaited && n->opt) err(cx, n->s, "CALL", "%s waits for the server, so its result comes later: write await %s(...)", v->name, v->name);
        if (awaited) n->fl |= F_AWAIT;
        if (n->n > v->st->fn->n) err(cx, n->s, "CALL", "%s takes %d value%s, and here are %d", v->name, v->st->fn->n, v->st->fn->n == 1 ? "" : "s", n->n);
        for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); }
        return;
    }
    if (f->k == N_MEMBER && !r->handler) {
        res(r, f->a);
        take_fl(f, f->a);
        take_fl(n, f->a);
        if (!lyn_js_known_method(f->str, &min, &max)) {
            const char *near = lyn_nearest(f->str, lyn_js_methods(), 34);
            err(cx, f->s, "CALL", "Markup has no .%s().%s%s%s", f->str, near ? " Did you mean ." : "", near ? near : "", near ? "()?" : "");
            return;
        }
        if (n->n < min || n->n > max) err(cx, n->s, "CALL", ".%s() takes %d value%s", f->str, min, min == 1 ? "" : "s");
        static const char *const FNS[] = {"map", "filter", "find", "findIndex", "some", "every", "reduce", "flatMap", "sort", NULL};
        for (int i = 0; i < n->n; i++) {
            Nd *a = n->v[i];
            if (i == 0 && has(FNS, f->str)) {
                if (a->k == N_ID && !lookup(r->sc, a->str) && lyn_js_known_fn(a->str, &min, &max)) { /* .filter(Boolean) */
                    Nd *w = lyn_nd(cx->mem, N_ARROW, a->s, a->e), *p = lyn_nd(cx->mem, N_ID, a->s, a->e), *q = lyn_nd(cx->mem, N_ID, a->s, a->e), *c = lyn_nd(cx->mem, N_CALL, a->s, a->e);
                    p->str = q->str = "x";
                    lyn_nd_add(cx->mem, w, p);
                    lyn_nd_add(cx->mem, c, q);
                    c->a = a; w->a = c;
                    n->v[i] = a = w;
                }
                if (a->k != N_ARROW) { err(cx, a->s, "CALL", ".%s() takes a function: .%s((item) => ...)", f->str, f->str); return; }
                if (a->b) {
                    if (a->b->n == 1 && a->b->v[0]->k == S_RETURN && a->b->v[0]->a) { a->a = a->b->v[0]->a; a->b = NULL; }
                    else { err(cx, a->s, "CALL", "In markup an arrow function gives one value: (item) => value"); return; }
                }
                if (a->async_) { err(cx, a->s, "CALL", "Markup can't wait"); return; }
                res_arrow(r, a, f->a, f->str);
            } else res(r, a);
            take_fl(n, a);
        }
        return;
    }
    if (!r->handler) { err(cx, n->s, "CALL", "This can't be called in markup"); return; }
    res(r, f);
    take_fl(n, f);
    for (int i = 0; i < n->n; i++) {
        if (n->v[i]->k == N_ARROW && f->k == N_MEMBER) { res_arrow(r, n->v[i], f->a, f->str); }
        else res(r, n->v[i]);
        take_fl(n, n->v[i]);
    }
}

static bool boolish(const Nd *n) {
    if (n->k == N_TRUE || n->k == N_FALSE || n->k == N_NOT) return true;
    if (n->k == N_BIN) return strchr("=!<>i", n->op[0]) != NULL;
    if (n->k == N_SERVER) return n->opt;
    if (n->k == N_CAST) return *n->str == 'B' || *n->str == 'b';
    if (n->k == N_AND || n->k == N_OR) return boolish(n->a) && boolish(n->b);
    return n->k == N_ID && n->var && ((Var *)n->var)->is_bool;
}

/* show == true is show, show != true is !show */
static void plain_bool(Nd *n) {
    if (n->k != N_BIN || (n->op[0] != '=' && n->op[0] != '!')) return;
    for (int i = 0; i < 2; i++) {
        Nd *lit = i ? n->a : n->b, *x = i ? n->b : n->a;
        bool yes = lit->k == N_TRUE || (lit->k == N_NUM && lit->num == 1), no = lit->k == N_FALSE || (lit->k == N_NUM && lit->num == 0);
        if ((!yes && !no) || !boolish(x) || x->k == N_TRUE || x->k == N_FALSE) continue;
        if (lit->k == N_NUM && n->op[2]) continue;
        bool same = (n->op[0] == '=') == yes;
        if (same) { Nd *inner = (Nd *)x; Nd copy = *inner; *n = copy; }
        else { n->k = N_NOT; n->a = x; n->b = NULL; n->op = "!"; }
        return;
    }
}

static void res(Res *r, Nd *n) {
    if (!n || r->cx->failed) return;
    Cx *cx = r->cx;
    if (r->handler && (n->k == N_CALL || n->k == N_NEW || n->k == N_REGEX || n->k == N_AWAIT || n->k == N_ASSIGN || n->k == N_PRE || n->k == N_POST || n->k == N_DELETE
                       || n->k == N_VOID || n->k == N_ARROW || n->k == N_SEQ || n->k >= S_BLOCK)) n->fl |= F_BROWSER;
    if (n->k == S_EXPR) wait_for(r, n);
    switch (n->k) {
        case N_ID: res_id(r, n); return;
        case N_CALL: res_call(r, n, false); return;
        case N_AWAIT:
            if (!r->handler) { err(cx, n->s, "SYNTAX", "Markup can't wait for something: do it in a handler, or on the server"); return; }
            if (n->a->k == N_CALL) res_call(r, n->a, true); else res(r, n->a);
            take_fl(n, n->a);
            n->fl |= F_AWAIT;
            return;
        case N_ARROW:
            if (!r->handler) { err(cx, n->s, "SYNTAX", "A function can't stand here"); return; }
            res_arrow(r, n, NULL, NULL);
            return;
        case N_ASSIGN: case N_PRE: case N_POST: case N_DELETE: {
            if (!r->handler) { err(cx, n->s, "SYNTAX", "Markup shows values, it can't change them. Do that in a handler: onClick={() => { ... }}"); return; }
            Nd *to = n->a;
            while (to->k == N_MEMBER || to->k == N_INDEX) to = to->a;
            if (to->k == N_ID) {
                Var *v = lookup(r->sc, to->str);
                if (!v && !has(BROWSER, to->str)) { err(cx, to->s, "NAME", "There is no %s here. A value that changes is LynVal *%s = state(...);", to->str, to->str); return; }
                if (v && v->kind != V_STATE && v->kind != V_LOCAL) {
                    err(cx, to->s, "STATE", v->kind == V_DERIVED ? "%s follows the state by itself: change the state it comes from" : "%s can't change in the browser. For that it has to be state: LynVal *%s = state(...);", v->name, v->name);
                    return;
                }
                if (v && v->kind == V_LOCAL && v->konst && n->a->k == N_ID) { err(cx, to->s, "SYNTAX", "%s is a const: write let %s = ...", v->name, v->name); return; }
            }
            res(r, n->a); res(r, n->b);
            take_fl(n, n->a); take_fl(n, n->b);
            return;
        }
        case N_NEW:
            if (!r->handler) { err(cx, n->s, "SYNTAX", "new %s(...) can't stand in markup. Work the value out on the server, or in a handler", n->str); return; }
            if (!has(BROWSER, n->str) && !lookup(r->sc, n->str)) { err(cx, n->s, "NAME", "There is no %s here", n->str); return; }
            for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); }
            return;
        case N_REGEX: if (!r->handler) err(cx, n->s, "SYNTAX", "/.../ can't stand in markup. Use .includes(), .startsWith() and the like"); return;
        case N_JSX: {
            n->fl = F_MARK;
            bool comp = isupper((unsigned char)n->str[0]);
            if (comp) n->fl |= F_COMP;
            Nd *perm = NULL;
            for (int i = 0; i < n->nattr; i++) {
                Nd *a = n->attr[i];
                if (is_event_attr(a)) {
                    if (comp) { err(cx, a->s, "EVENT", "%s: a component can't be given a function. Put the handler inside <%s>", a->str, n->str); return; }
                    if (!a->a) { err(cx, a->s, "EVENT", "%s needs a handler: %s={() => { ... }}", a->str, a->str); return; }
                    n->fl |= F_EVENT;
                    Res h = {cx, r->sc, true, false};
                    if (a->a->k == N_ID) { Var *v = lookup(r->sc, a->a->str); if (!v) { if (lyn_find_decl(cx->m, a->a->str, false, a->s, true)) err(cx, a->a->s, "EVENT", "%s runs on the server: write %s={() => %s(...)}", a->a->str, a->str, a->a->str); else err(cx, a->a->s, "NAME", "There is no fn %s here", a->a->str); return; }
                        if (v->kind != V_FN) { err(cx, a->a->s, "EVENT", "%s needs a function: %s={() => { ... }}", a->str, a->str); return; } a->a->var = v; continue; }
                    if (a->a->k != N_ARROW) { err(cx, a->a->s, "EVENT", "%s needs a function: %s={() => { ... }}", a->str, a->str); return; }
                    res_arrow(&h, a->a, NULL, NULL);
                    n->loc |= a->a->loc;
                    continue;
                }
                if (strcmp(a->str, "permission") == 0 && !comp) {
                    if (!a->a || a->a->k != N_STR) { err(cx, a->s, "SYNTAX", "permission takes text: permission=\"loans.approve\""); return; }
                    perm = a;
                    continue;
                }
                if (a->a) { res(r, a->a); if (a->a->fl & F_MARK) { err(cx, a->a->s, "SYNTAX", "Markup can't be the value of an attribute. Put it between the tags"); return; } take_fl(a, a->a); n->fl |= a->fl; n->loc |= a->loc; }
                if (!comp && a->a && a->a->k == N_STR) { char *u = lyn_safe_attr_url(a->str, a->a->str); static const char *const U[] = {"href", "src", "action", "formaction", "poster", "srcset", NULL};
                    if (has(U, a->str) && strcmp(u, a->a->str) != 0) err(cx, a->s, "URL", "%s can't go to this address: it would run as code", a->str);
                    free(u); }
            }
            static const char *const RAW[] = {"script", "style", "textarea", "title", NULL};
            for (int i = 0; i < n->n; i++) {
                if (has(RAW, n->str) && n->v[i]->k != N_TEXT) {
                    Nd *x = n->v[i]->k == N_HOLE ? n->v[i]->a : n->v[i];
                    if (x->k != N_STR) { err(cx, n->v[i]->s, "SYNTAX", strcmp(n->str, "textarea") == 0 ? "The text of a <textarea> is its value: <textarea value={...}></textarea>" : "In <%s> stands plain text only", n->str); return; }
                }
                res(r, n->v[i]);
                take_fl(n, n->v[i]);
            }
            if (comp) {
                LynDecl *d = lyn_find_decl(cx->m, n->str, true, n->s, cx->m->pr->alone);
                if (!d && !cx->m->pr->alone) { cx->failed = true; return; }
                n->var = d;
            }
            if (perm) { /* shown to who may, and only that is decided on the server */
                Nd *el = lyn_nd(cx->mem, N_NULL, 0, 0), *c = lyn_nd(cx->mem, N_SERVER, perm->s, perm->e);
                *el = *n;
                c->str = fm(cx, "is_allowed(%s)", cq(cx, perm->a->str));
                c->opt = true;
                Nd *no = lyn_nd(cx->mem, N_NULL, perm->s, perm->e);
                int fl = n->fl; uint64_t loc = n->loc;
                for (int i = 0, k = 0; i < el->nattr; i++) { if (el->attr[i] != perm) { el->attr[k++] = el->attr[i]; } if (i == el->nattr - 1) { el->nattr = k; break; } }
                Nd z = {.k = N_COND, .s = n->s, .e = n->e, .str = "", .op = "", .a = c, .b = el, .c = no, .id = -1, .fl = fl, .loc = loc};
                *n = z;
            }
            return;
        }
        case N_FRAG: n->fl = F_MARK; break;
        case N_OBJ:
            for (int i = 0; i < n->n; i++) { if (n->v[i]->b) { res(r, n->v[i]->b); take_fl(n, n->v[i]->b); } res(r, n->v[i]->a); take_fl(n, n->v[i]->a); if ((n->v[i]->a->fl | (n->v[i]->b ? n->v[i]->b->fl : 0)) & F_MARK) { err(cx, n->v[i]->s, "SYNTAX", "Markup can't stand in { }"); return; } }
            return;
        case S_VAR: {
            for (int i = 0; i < n->n; i++) {
                Nd *d = n->v[i];
                res(r, d->b);
                take_fl(n, d->b);
                Var *v = new_var(cx, d->a->str, V_LOCAL, d->s);
                v->level = cx->level;
                v->konst = n->str[0] == 'c';
                v->from = d->b;
                d->a->var = v;
                r->sc = bind(cx, r->sc, v);
                if (d->b && d->b->k == N_CALL && d->b->mode == 8) { Var *f = (Var *)d->b->a->var; if (f->async_) err(cx, d->b->s, "CALL", "%s waits for the server, so its result comes later: write await %s(...)", f->name, f->name); }
            }
            return;
        }
        case S_BLOCK: case S_FOR: case S_FOROF: case S_TRY: case S_CASE: case S_SWITCH: {
            Scope *sc = r->sc;
            if (n->k == S_FOROF) {
                res(r, n->b);
                Var *v = new_var(cx, n->a->str, V_LOCAL, n->a->s);
                v->level = cx->level; v->from = n->b; v->seg = "[]"; v->konst = n->str[0] == 'c';
                n->a->var = v;
                r->sc = bind(cx, r->sc, v);
                res(r, n->c);
                take_fl(n, n->b); take_fl(n, n->c);
            } else if (n->k == S_TRY) {
                res(r, n->a);
                take_fl(n, n->a);
                if (n->b) {
                    if (*n->str) { Var *v = new_var(cx, n->str, V_LOCAL, n->s); v->level = cx->level; n->var = v; r->sc = bind(cx, r->sc, v); }
                    res(r, n->b);
                    take_fl(n, n->b);
                    r->sc = sc;
                }
                res(r, n->c);
                take_fl(n, n->c);
            } else {
                Nd *k[4] = {n->a, n->b, n->c, n->d};
                for (int i = 0; i < 4; i++) { res(r, k[i]); take_fl(n, k[i]); }
                for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); }
            }
            r->sc = sc;
            return;
        }
        default: break;
    }
    Nd *k[4] = {n->a, n->b, n->c, n->d};
    for (int i = 0; i < 4; i++) { res(r, k[i]); take_fl(n, k[i]); }
    for (int i = 0; i < n->n; i++) { res(r, n->v[i]); take_fl(n, n->v[i]); }
    if (r->handler && (n->k == S_EXPR ? 0 : 1)) /* the result of a fn that waits is used at once */
        for (int i = 0; i < 4; i++) if (k[i] && k[i]->k == N_CALL && k[i]->mode == 8 && ((Var *)k[i]->a->var)->async_ && n->k != N_AWAIT && n->k != S_RETURN)
            err(cx, k[i]->s, "CALL", "%s waits for the server, so its result comes later: write await %s(...)", ((Var *)k[i]->a->var)->name, ((Var *)k[i]->a->var)->name);
    if (n->k == N_BIN) {
        if ((n->a->fl | n->b->fl) & F_MARK) err(cx, n->s, "SYNTAX", "Markup can't be compared or calculated with");
        plain_bool(n);
    }
}

/* ================= Values and drawing, in C ================= */

static bool pure(const Nd *n) { return !(n->fl & (F_STATE | F_EVENT | F_MARK | F_COMP | F_HTML | F_BROWSER)) && !n->loc; }
static bool literal(const Nd *n) { return n->k == N_NUM || n->k == N_STR || n->k == N_TRUE || n->k == N_FALSE || n->k == N_NULL || n->k == N_UNDEF; }
static bool sent(const Nd *n) { return pure(n) && !literal(n) && !(n->k == N_ID && n->mode == 1) && !(n->k == N_CALL && n->mode == 3); } /* the browser gets the result */

static const char *tmp(Cx *cx) { return fm(cx, "__t%d", ++cx->tmp); }
static const char *val(Cx *cx, Nd *n);
static void draw(Cx *cx, Nd *n, bool places);

static const char *method_val(Cx *cx, Nd *n) {
    const char *o = val(cx, n->a->a), *m = n->a->str, *r = tmp(cx);
    static const char *const LOOP[] = {"map", "filter", "find", "findIndex", "some", "every", "reduce", "flatMap", NULL};
    bool sort = strcmp(m, "sort") == 0 && n->n;
    if (!has(LOOP, m) && !sort) {
        const char *a[8];
        for (int i = 0; i < n->n && i < 8; i++) a[i] = val(cx, n->v[i]);
        OUT("LynVal *%s=lyn_js_call(%s,\"%s\",%d,", r, o, m, n->n);
        if (!n->n) OUT("NULL);");
        else { OUT("(LynVal*[]){"); for (int i = 0; i < n->n && i < 8; i++) OUT("%s%s", i ? "," : "", a[i]); OUT("});"); }
        return r;
    }
    Nd *f = n->v[0];
    int p0 = strcmp(m, "reduce") == 0;
    const char *i = tmp(cx);
#define PARAM(k) (k < f->n ? ((Var *)f->v[k]->var)->js : NULL)
    /* names of arrow functions are C variables with the same name as in the browser */
    if (sort) {
        const char *j = tmp(cx), *x = tmp(cx);
        OUT("LynVal *%s=lyn_js_list();lyn_js_spread(%s,%s);for(size_t %s=1;%s<lyn_arr_len(%s);%s++){LynVal *%s=%s->u.a.items[%s];size_t %s=%s;while(%s>0){", r, r, o, i, i, r, i, x, r, i, j, i, j);
        if (PARAM(0)) OUT("LynVal *%s=%s->u.a.items[%s-1];(void)%s;", PARAM(0), r, j, PARAM(0));
        if (PARAM(1)) OUT("LynVal *%s=%s;(void)%s;", PARAM(1), x, PARAM(1));
        const char *c = val(cx, f->a);
        OUT("if(!(lyn_js_num(%s)>0))break;%s->u.a.items[%s]=%s->u.a.items[%s-1];%s--;}%s->u.a.items[%s]=%s;}", c, r, j, r, j, j, r, j, x);
        return r;
    }
    const char *init = p0 ? val(cx, n->v[1]) : NULL;
    if (p0) OUT("LynVal *%s=%s;", r, init);
    else if (strcmp(m, "map") == 0 || strcmp(m, "filter") == 0 || strcmp(m, "flatMap") == 0) OUT("LynVal *%s=lyn_js_list();", r);
    else if (strcmp(m, "findIndex") == 0) OUT("LynVal *%s=lyn_v_int(-1);", r);
    else if (strcmp(m, "find") == 0) OUT("LynVal *%s=NULL;", r);
    else OUT("LynVal *%s=lyn_v_bool(%d);", r, *m == 'e');
    OUT("for(size_t %s=0;%s&&%s->type==LYN_ARR&&%s<%s->u.a.len;%s++){", i, o, o, i, o, i);
    if (p0 && PARAM(0)) OUT("LynVal *%s=%s;(void)%s;", PARAM(0), r, PARAM(0));
    if (PARAM(p0)) OUT("LynVal *%s=%s->u.a.items[%s];(void)%s;", PARAM(p0), o, i, PARAM(p0));
    if (PARAM(p0 + 1)) OUT("LynVal *%s=lyn_v_int((int64_t)%s);(void)%s;", PARAM(p0 + 1), i, PARAM(p0 + 1));
    if (PARAM(p0 + 2)) OUT("LynVal *%s=%s;(void)%s;", PARAM(p0 + 2), o, PARAM(p0 + 2));
    const char *x = val(cx, f->a);
    if (p0) OUT("%s=%s;", r, x);
    else if (strcmp(m, "map") == 0) OUT("lyn_js_push(%s,%s);", r, x);
    else if (strcmp(m, "flatMap") == 0) OUT("if(%s&&%s->type==LYN_ARR)lyn_js_spread(%s,%s);else lyn_js_push(%s,%s);", x, x, r, x, r, x);
    else if (strcmp(m, "filter") == 0) OUT("if(lyn_js_true(%s))lyn_js_push(%s,%s->u.a.items[%s]);", x, r, o, i);
    else if (strcmp(m, "find") == 0) OUT("if(lyn_js_true(%s)){%s=%s->u.a.items[%s];break;}", x, r, o, i);
    else if (strcmp(m, "findIndex") == 0) OUT("if(lyn_js_true(%s)){%s=lyn_v_int((int64_t)%s);break;}", x, r, i);
    else OUT("if(%slyn_js_true(%s)){%s=lyn_v_bool(%d);break;}", *m == 'e' ? "!" : "", x, r, *m != 'e');
    OUT("}");
    return r;
}

static const char *val(Cx *cx, Nd *n) {
    if (cx->failed || !n) return "NULL";
    if (n->tmp) return n->tmp;
    const char *r = tmp(cx);
    switch (n->k) {
        case N_NUM: {
            char t[40];
            lyn_js_number_text(n->num, t);
            if (n->num == floor(n->num) && fabs(n->num) < 9e15) OUT("LynVal *%s=lyn_v_int(%s);", r, t);
            else OUT("LynVal *%s=lyn_v_dbl(%.17g);", r, n->num);
            return r;
        }
        case N_STR: OUT("LynVal *%s=lyn_v_str(", r); cstr(cx->c, n->str); OUT(");"); return r;
        case N_TRUE: case N_FALSE: OUT("LynVal *%s=lyn_v_bool(%d);", r, n->k == N_TRUE); return r;
        case N_NULL: OUT("LynVal *%s=lyn_v_val(NULL);", r); return r;
        case N_UNDEF: return "NULL";
        case N_SERVER: line(cx, n->s); OUT("LynVal *%s=LYN_V(%s);", r, n->str); return r;
        case N_ID: {
            Var *v = (Var *)n->var;
            if (!v) { OUT("LynVal *%s=lyn_v_dbl(%s);", r, n->str[0] == 'N' ? "NAN" : "INFINITY"); return r; }
            if (v->kind == V_LOCAL) return v->js;
            if (v->kind == V_FN) { err(cx, n->s, "CALL", "%s is a fn: it runs in the browser, in handlers", v->name); return "NULL"; }
            if (v->kind == V_CHILDREN || v->node) { err(cx, n->s, "SYNTAX", "%s is markup: it can only be shown, as {%s}", v->name, v->name); return "NULL"; }
            line(cx, n->s);
            OUT("LynVal *%s=LYN_V(%s);", r, v->name);
            return r;
        }
        case N_TPL: case N_ARR: {
            const char **a = (const char **)lyn_mem(cx->mem, (size_t)(n->n + 1) * sizeof(char *));
            for (int i = 0; i < n->n; i++) a[i] = val(cx, n->v[i]->k == N_SPREAD ? n->v[i]->a : n->v[i]);
            if (n->k == N_ARR) {
                OUT("LynVal *%s=lyn_js_list();", r);
                for (int i = 0; i < n->n; i++) OUT("%s(%s,%s);", n->v[i]->k == N_SPREAD ? "lyn_js_spread" : "lyn_js_push", r, a[i]);
            } else {
                OUT("LynVal *%s=lyn_v_str(\"\");", r);
                for (int i = 0; i < n->n; i++) OUT("%s=lyn_js_op(\"+\",%s,%s);", r, r, a[i]);
            }
            return r;
        }
        case N_OBJ: {
            const char **a = (const char **)lyn_mem(cx->mem, (size_t)(n->n + 1) * sizeof(char *));
            const char **k = (const char **)lyn_mem(cx->mem, (size_t)(n->n + 1) * sizeof(char *));
            for (int i = 0; i < n->n; i++) { k[i] = n->v[i]->k == N_SPREAD ? NULL : n->v[i]->b ? fm(cx, "lyn_js_text(%s)", val(cx, n->v[i]->b)) : cq(cx, n->v[i]->str); a[i] = val(cx, n->v[i]->a); }
            OUT("LynVal *%s=lyn_js_object();", r);
            for (int i = 0; i < n->n; i++) { if (n->v[i]->k == N_SPREAD) OUT("lyn_js_spread(%s,%s);", r, a[i]); else OUT("lyn_js_set(%s,%s,%s);", r, k[i], a[i]); }
            return r;
        }
        case N_MEMBER: { const char *a = val(cx, n->a); OUT("LynVal *%s=lyn_js_get(%s,%s);", r, a, cq(cx, n->str)); return r; }
        case N_INDEX: { const char *a = val(cx, n->a), *b = val(cx, n->b); OUT("LynVal *%s=lyn_js_at(%s,%s);", r, a, b); return r; }
        case N_NOT: case N_NEG: case N_POS: case N_TYPEOF: { const char *a = val(cx, n->a); OUT("LynVal *%s=lyn_js_un(\"%s\",%s);", r, n->op, a); return r; }
        case N_BIN: { const char *a = val(cx, n->a), *b = val(cx, n->b); OUT("LynVal *%s=lyn_js_op(\"%s\",%s,%s);", r, n->op, a, b); return r; }
        case N_CAST: {
            const char *a = val(cx, n->a), *b = n->b ? val(cx, n->b) : "NULL";
            OUT("LynVal *%s=lyn_js_cast(\"%s\",%s,%s);", r, n->str, a, b);
            return r;
        }
        case N_AND: case N_OR: case N_NULLISH: {
            const char *a = val(cx, n->a);
            OUT("LynVal *%s=%s;if(", r, a);
            OUT(n->k == N_AND ? "lyn_js_true(%s)" : n->k == N_OR ? "!lyn_js_true(%s)" : "!%s||%s->type==LYN_NULL", a, a);
            OUT("){");
            const char *b = val(cx, n->b);
            OUT("%s=%s;}", r, b);
            return r;
        }
        case N_COND: {
            const char *c = val(cx, n->a);
            OUT("LynVal *%s;if(lyn_js_true(%s)){", r, c);
            const char *b = val(cx, n->b);
            OUT("%s=%s;}else{", r, b);
            b = val(cx, n->c);
            OUT("%s=%s;}", r, b);
            return r;
        }
        case N_CALL: {
            if (n->mode == 3) { OUT("LynVal *%s=lyn_v_str(Page_path());", r); return r; }
            if (n->mode == 2) {
                const char *a[8];
                for (int i = 0; i < n->n && i < 8; i++) a[i] = val(cx, n->v[i]);
                OUT("LynVal *%s=lyn_js_fn(\"%s\",%d,(LynVal*[]){", r, n->str, n->n);
                for (int i = 0; i < n->n && i < 8; i++) OUT("%s%s", i ? "," : "", a[i]);
                OUT("});");
                return r;
            }
            if (n->mode == 7) {
                const LynDecl *own = lyn_find_decl(cx->m, n->str, false, n->s, true);
                const LynProto *p = own && own->kind == D_FN ? &own->proto : lyn_find_proto(cx->m->pr, n->str);
                if (!p) { err(cx, n->s, "NAME", "There is no function %s. Declare it in a header of the app and include that", n->str); return "NULL"; }
                if (n->n < p->nparams || (n->n > p->nparams && !p->varargs)) { err(cx, n->s, "CALL", "%s takes %d value%s, and here %s %d", n->str, p->nparams, p->nparams == 1 ? "" : "s", n->n == 1 ? "is" : "are", n->n); return "NULL"; }
                const char **a = (const char **)lyn_mem(cx->mem, (size_t)(n->n + 1) * sizeof(char *));
                for (int i = 0; i < n->n; i++) {
                    const char *v = val(cx, n->v[i]);
                    a[i] = i < p->nparams ? lyn_arg_from_val(cx->mem, p->params[i].type, v) : NULL;
                    if (!a[i]) { err(cx, n->v[i]->s, "CALL", "%s takes a %s here, and markup can't give that. Call it above return and use the result", n->str, i < p->nparams ? p->params[i].type : "value of C"); return "NULL"; }
                }
                line(cx, n->s);
                if (strncmp(p->ret, "void", 4) == 0 && !strchr(p->ret, '*')) { err(cx, n->s, "CALL", "%s gives no value", n->str); return "NULL"; }
                OUT("LynVal *%s=LYN_V(%s(", r, n->str);
                for (int i = 0; i < n->n; i++) OUT("%s%s", i ? "," : "", a[i]);
                OUT("));");
                return r;
            }
            if (n->a->k == N_MEMBER) return method_val(cx, n);
            break;
        }
        case N_HOLE: return val(cx, n->a);
        default: break;
    }
    err(cx, n->s, "SYNTAX", n->fl & F_MARK ? "Markup can't stand here: show it as {...} between tags" : "This can't stand in markup");
    return "NULL";
}

/* ================= What the browser needs ================= */

static const char *key_of(Cx *cx, Nd *n) {
    Var *v = n->k == N_ID ? (Var *)n->var : NULL;
    if (v && !v->multi && v->kind == V_SERVER) return v->js;
    if (n->id < 0 || n->k == N_JSX) n->id = ++cx->id;
    return fm(cx, "$k%d", n->id);
}
static const char *cond_key(Cx *cx, Nd *n) { if (n->id < 0) n->id = ++cx->id; return fm(cx, "$c%d", n->id); }

static const char *const YES = "1", *const NO = "0";
static void cap(Cx *cx, Nd *n, const char *path, const char *bag);
static void cap_cond(Cx *cx, Nd *n, const char *bag, const char **t, const char **f);

static void cap_fn(Cx *cx, Var *v, const char *bag) { OUT("lyn_rt_dep(__rt,%s,%s__b);", bag, v->js); }

static const char *rest_of(const char *p) { return strncmp(p, "[]", 2) == 0 ? p + 2 : strcmp(p, "*") == 0 || strcmp(p, "~") == 0 ? p : ""; }
/* "~" at the end of a path: what is read of the state elsewhere. rows = rows.filter(...) needs no more of the rows than
 * the markup shows, so that alone sends nothing. Where the value doesn't come from the same state in the same shape, it is all. */
static const char *all_of(Cx *cx, const char *p) { size_t n = strlen(p); return n && p[n - 1] == '~' ? fm(cx, "%.*s*", (int)n - 1, p) : p; }
static const char *own_path(Cx *cx, const Var *v, const char *p) { size_t n = strlen(p); return n && p[n - 1] == '~' && v == cx->self ? fm(cx, "%.*s", (int)n - 1, p) : all_of(cx, p); }

static void cap_handler(Cx *cx, Nd *f, const char *bag) {
    if (!f) return;
    if (f->k == N_ID) { cap_fn(cx, (Var *)f->var, bag); return; }
    cap(cx, f->a, "*", bag);
    cap(cx, f->b, "*", bag);
}

static bool leaves(const Nd *n) { return n->k == S_RETURN || n->k == S_THROW || (n->k == S_BLOCK && n->n && leaves(n->v[n->n - 1])); }
static const char *cap_if(Cx *cx, Nd *n, const char *bag) {
    const char *t, *f;
    cap_cond(cx, n->a, bag, &t, &f);
    if (t != NO) { OUT("if(%s){", t); cap(cx, n->b, "*", bag); OUT("}"); }
    if (f != NO && n->c) { OUT("if(%s){", f); cap(cx, n->c, "*", bag); OUT("}"); }
    return f;
}

static void cap(Cx *cx, Nd *n, const char *path, const char *bag) {
    if (!n || cx->failed || literal(n) || n->k == N_TEXT) return;
    if (n->k < S_BLOCK && n->k != N_ARROW && n->k != N_HOLE && n->k != N_ATTR && n->k != N_PROP && n->k != N_SPREAD && sent(n)) {
        Var *v = n->k == N_ID ? (Var *)n->var : NULL;
        if (v && v->kind == V_PROPS && n->k == N_ID && !*path) path = "";
        const char *x = val(cx, n);
        OUT("lyn_rt_cap(__rt,%s,\"%s\",%s%s%s,\"%s\");", bag, key_of(cx, n), v && v->multi ? "lyn_p(lyn_clone(" : "", x, v && v->multi ? "))" : "", all_of(cx, path));
        return;
    }
    switch (n->k) {
        case N_ID: {
            Var *v = (Var *)n->var;
            if (!v) return;
            if (v->kind == V_STATE) OUT("lyn_rt_cap_state(__rt,%s,\"%s\",\"%s\");", bag, v->js, own_path(cx, v, path));
            else if (v->kind == V_DERIVED) OUT("lyn_rt_dep(__rt,%s,%s__b);", bag, v->name);
            else if (v->kind == V_FN) cap_fn(cx, v, bag);
            else if (v->kind == V_LOCAL && v->from) { const char *p = fm(cx, "%s%s", v->seg, path); Nd *from = v->from; v->from = NULL; cap(cx, from, p, bag); v->from = from; }
            return;
        }
        case N_MEMBER: cap(cx, n->a, strcmp(n->str, "length") == 0 ? "#" : is_ident(n->str) ? fm(cx, ".%s%s", n->str, all_of(cx, path)) : "*", bag); return;
        case N_INDEX:
            if (n->b->k == N_STR && is_ident(n->b->str)) { cap(cx, n->a, fm(cx, ".%s%s", n->b->str, all_of(cx, path)), bag); return; }
            cap(cx, n->a, fm(cx, "[]%s", all_of(cx, path)), bag);
            cap(cx, n->b, "*", bag);
            return;
        case N_AND: case N_OR: {
            const char *t, *f;
            cap_cond(cx, n->a, bag, &t, &f);
            const char *again = n->k == N_AND ? f : t;
            if (again != NO && !(n->k == N_AND && boolish(n->a))) { OUT("if(%s){", again); cap(cx, n->a, n->k == N_AND ? "" : path, bag); OUT("}"); }
            const char *on = n->k == N_AND ? t : f;
            if (on != NO) { OUT("if(%s){", on); cap(cx, n->b, path, bag); OUT("}"); }
            return;
        }
        case N_COND: {
            const char *t, *f;
            cap_cond(cx, n->a, bag, &t, &f);
            if (t != NO) { OUT("if(%s){", t); cap(cx, n->b, path, bag); OUT("}"); }
            if (f != NO) { OUT("if(%s){", f); cap(cx, n->c, path, bag); OUT("}"); }
            return;
        }
        case N_NOT: { const char *t, *f; cap_cond(cx, n->a, bag, &t, &f); return; }
        case N_NULLISH: cap(cx, n->a, path, bag); cap(cx, n->b, path, bag); return;
        case N_ARR: for (int i = 0; i < n->n; i++) { if (n->v[i]->k == N_SPREAD) cap(cx, n->v[i]->a, path, bag); else cap(cx, n->v[i], rest_of(path), bag); } return;
        case N_OBJ: for (int i = 0; i < n->n; i++) { if (n->v[i]->b) cap(cx, n->v[i]->b, "*", bag); if (n->v[i]->k == N_SPREAD) cap(cx, n->v[i]->a, *path == '[' ? "*" : path, bag); else cap(cx, n->v[i]->a, "*", bag); } return;
        case N_CAST: cap(cx, n->a, "*", bag); if (n->b) cap(cx, n->b, "*", bag); return;
        case N_CALL: {
            if (n->mode == 2) {
                const char *f = n->str;
                const char *p = strcmp(f, "Object.values") == 0 ? fm(cx, "[]%s", rest_of(path)) : strcmp(f, "Object.keys") == 0 ? "@" : strcmp(f, "Array.isArray") == 0 || strcmp(f, "Boolean") == 0 ? "" : "*";
                for (int i = 0; i < n->n; i++) cap(cx, n->v[i], p, bag);
                return;
            }
            if (n->mode == 7) {
                err(cx, n->s, "CALL", "%s() runs on the server only, and this part is drawn in the browser. Put the result into the data the part shows", n->str);
                return;
            }
            if (n->mode >= 3 && n->mode <= 6) { for (int i = 0; i < n->n; i++) cap(cx, n->v[i], "*", bag); return; }
            if (n->mode == 8) { cap_fn(cx, (Var *)n->a->var, bag); for (int i = 0; i < n->n; i++) cap(cx, n->v[i], "*", bag); return; }
            if (n->a && n->a->k == N_MEMBER) {
                Nd *o = n->a->a;
                const char *m = n->a->str;
                static const char *const SAME[] = {"filter", "sort", "reverse", "slice", "concat", NULL}, *const ONE[] = {"find", "at", NULL}, *const TEST[] = {"findIndex", "some", "every", NULL};
                bool arrow = n->n && n->v[0]->k == N_ARROW;
                static const char *const MUT[] = {"push", "unshift", "pop", "shift", "splice", NULL};
                const char *p = has(MUT, m) ? "" : strcmp(m, "map") == 0 || strcmp(m, "flatMap") == 0 || strcmp(m, "forEach") == 0 || has(TEST, m) || (strcmp(m, "reduce") == 0 && arrow) ? "[]"
                              : has(SAME, m) ? (*path == '#' ? (arrow ? "[]" : "#") : *path ? path : "[]") : has(ONE, m) ? fm(cx, "[]%s", path) : "*";
                cap(cx, o, p, bag);
                for (int i = 0; i < n->n; i++) {
                    if (n->v[i]->k != N_ARROW) { cap(cx, n->v[i], has(SAME, m) ? path : "*", bag); continue; }
                    Nd *f = n->v[i];
                    const char *bp = strcmp(m, "map") == 0 ? rest_of(path) : strcmp(m, "flatMap") == 0 ? path : "*";
                    if (strcmp(m, "filter") == 0 || strcmp(m, "find") == 0 || has(TEST, m)) bp = "";
                    cap(cx, f->a, bp, bag);
                    cap(cx, f->b, "*", bag);
                }
                return;
            }
            cap(cx, n->a, "*", bag);
            for (int i = 0; i < n->n; i++) cap(cx, n->v[i], "*", bag);
            return;
        }
        case N_JSX:
            if (n->fl & F_COMP && isupper((unsigned char)n->str[0])) {
                err(cx, n->s, "BROWSER", "<%s> is a component: it is drawn on the server, and this part is drawn in the browser, because it follows the state. Put the markup itself here, or show <%s> always and the condition inside it", n->str, n->str);
                return;
            }
            for (int i = 0; i < n->nattr; i++) { if (is_event_attr(n->attr[i])) cap_handler(cx, n->attr[i]->a, bag); else cap(cx, n->attr[i]->a, "*", bag); }
            for (int i = 0; i < n->n; i++) cap(cx, n->v[i], "*", bag);
            return;
        case N_FRAG: for (int i = 0; i < n->n; i++) cap(cx, n->v[i], "*", bag); return;
        case N_HOLE: cap(cx, n->a, "*", bag); return;
        case N_ASSIGN: if (n->a->k != N_ID) cap(cx, n->a->a, "", bag); if (n->a->k == N_INDEX) cap(cx, n->a->b, "*", bag); if (n->op[1]) cap(cx, n->a, "*", bag);
            if (n->a->k == N_ID && !n->op[1] && n->a->var && ((Var *)n->a->var)->kind == V_STATE) { const Var *was = cx->self; cx->self = (Var *)n->a->var; cap(cx, n->b, "~", bag); cx->self = was; }
            else cap(cx, n->b, "*", bag);
            if (n->a->k == N_ID && n->a->var && ((Var *)n->a->var)->kind == V_STATE) OUT("lyn_rt_cap_state(__rt,%s,\"%s\",\"\");", bag, ((Var *)n->a->var)->js);
            return;
        case S_VAR: for (int i = 0; i < n->n; i++) cap(cx, n->v[i]->b, "", bag); return;
        case S_IF: cap_if(cx, n, bag); return;
        case S_BLOCK: {
            int open = 0;
            for (int i = 0; i < n->n; i++) {
                if (n->v[i]->k != S_IF) { cap(cx, n->v[i], "*", bag); continue; }
                const char *f = cap_if(cx, n->v[i], bag);
                if (f != YES && n->v[i]->b && leaves(n->v[i]->b) && !n->v[i]->c) { OUT("if(%s){", f); open++; } /* if (!admin) return; */
            }
            while (open--) OUT("}");
            return;
        }
        case S_FOROF: cap(cx, n->b, "[]", bag); cap(cx, n->c, "*", bag); return;
        default: break;
    }
    if (n->fl & F_HTML && n->k == N_ID) return;
    Nd *k[4] = {n->a, n->b, n->c, n->d};
    for (int i = 0; i < 4; i++) cap(cx, k[i], "*", bag);
    for (int i = 0; i < n->n; i++) cap(cx, n->v[i], "*", bag);
}

/* A condition: what it needs, and whether it can be so and not so from now on */
static void cap_cond(Cx *cx, Nd *n, const char *bag, const char **t, const char **f) {
    *t = *f = YES;
    if (!n || cx->failed) return;
    if (n->k == N_TRUE) { *f = NO; return; }
    if (n->k == N_FALSE || n->k == N_NULL || n->k == N_UNDEF) { *t = NO; return; }
    if (literal(n)) { const char *c = tmp(cx), *v = val(cx, n); OUT("bool %s=lyn_js_true(%s);", c, v); *t = c; *f = fm(cx, "!%s", c); return; }
    if (sent(n)) {
        const char *c = tmp(cx), *v = val(cx, n);
        OUT("bool %s=lyn_js_true(%s);lyn_rt_cap(__rt,%s,\"%s\",lyn_v_bool(%s),\"*\");", c, v, bag, cond_key(cx, n), c);
        *t = c; *f = fm(cx, "!%s", c);
        return;
    }
    const char *t1, *f1, *t2, *f2;
    switch (n->k) {
        case N_NOT: cap_cond(cx, n->a, bag, f, t); return;
        case N_AND: case N_OR: {
            bool and_ = n->k == N_AND;
            cap_cond(cx, n->a, bag, &t1, &f1);
            const char *rt = tmp(cx), *rf = tmp(cx), *go = and_ ? t1 : f1;
            OUT("bool %s=%s,%s=%s;(void)%s;(void)%s;if(%s){", rt, and_ ? "0" : t1, rf, and_ ? f1 : "0", rt, rf, go);
            cap_cond(cx, n->b, bag, &t2, &f2);
            OUT("if(%s)%s=1;if(%s)%s=1;}", t2, rt, f2, rf);
            *t = rt; *f = rf;
            return;
        }
        case N_COND: {
            cap_cond(cx, n->a, bag, &t1, &f1);
            const char *rt = tmp(cx), *rf = tmp(cx);
            OUT("bool %s=0,%s=0;(void)%s;(void)%s;if(%s){", rt, rf, rt, rf, t1);
            cap_cond(cx, n->b, bag, &t2, &f2);
            OUT("if(%s)%s=1;if(%s)%s=1;}if(%s){", t2, rt, f2, rf, f1);
            cap_cond(cx, n->c, bag, &t2, &f2);
            OUT("if(%s)%s=1;if(%s)%s=1;}", t2, rt, f2, rf);
            *t = rt; *f = rf;
            return;
        }
        case N_CAST: if (*n->str == 'B' || (*n->str == 'b' && n->b && n->b->k == N_FALSE)) { cap_cond(cx, n->a, bag, t, f); return; } break;
        case N_ID: {
            Var *v = (Var *)n->var;
            if (v && v->kind == V_DERIVED) { cap(cx, n, "", bag); *t = fm(cx, "%s__y", v->name); *f = fm(cx, "%s__n", v->name); return; }
            break;
        }
        default: break;
    }
    cap(cx, n, "", bag);
}

/* ================= Browser code ================= */

static void js(Cx *cx, Nd *n, LynBuf *b);
static void js_cond(Cx *cx, Nd *n, LynBuf *b);

static void js_args(Cx *cx, Nd *n, int from, LynBuf *b) {
    for (int i = from; i < n->n; i++) {
        if (i > from) lynbuf_putc(b, ',');
        if (n->v[i]->k == N_SPREAD) { lynbuf_puts(b, "..."); js(cx, n->v[i]->a, b); } else js(cx, n->v[i], b);
    }
}

static void js_arrow(Cx *cx, Nd *n, LynBuf *b) {
    if (n->async_ || (cx->in_handler && ((n->a ? n->a->fl : 0) | (n->b ? n->b->fl : 0)) & F_AWAIT)) lynbuf_puts(b, "async ");
    lynbuf_putc(b, '(');
    for (int i = 0; i < n->n; i++) lynbuf_appendf(b, "%s%s", i ? "," : "", ((Var *)n->v[i]->var)->js);
    lynbuf_puts(b, ")=>");
    if (n->b) { js(cx, n->b, b); return; }
    bool o = n->a->k == N_OBJ;
    if (o) lynbuf_putc(b, '(');
    js(cx, n->a, b);
    if (o) lynbuf_putc(b, ')');
}

static const char *event_name(Cx *cx, const char *a) {
    char *t = lyn_mem_text(cx->mem, a + 2, strlen(a + 2));
    for (char *p = t; *p; p++) *p = (char)tolower((unsigned char)*p);
    return strcmp(t, "doubleclick") == 0 ? "dblclick" : t;
}

static void js_event(Cx *cx, Nd *f, LynBuf *b) {
    if (f->k == N_ID) { Var *v = (Var *)f->var; lynbuf_appendf(b, "function($s,$p,$e){return f$%s($s,$p,$e)}", v->js); return; }
    bool h = cx->in_handler;
    cx->in_handler = true;
    bool aw = ((f->a ? f->a->fl : 0) | (f->b ? f->b->fl : 0)) & F_AWAIT;
    lynbuf_appendf(b, "%sfunction($s,$p%s%s){", aw || f->async_ ? "async " : "", f->n ? "," : "", f->n ? ((Var *)f->v[0]->var)->js : "");
    if (f->b) for (int i = 0; i < f->b->n; i++) js(cx, f->b->v[i], b);
    else { js(cx, f->a, b); lynbuf_putc(b, ';'); }
    lynbuf_putc(b, '}');
    cx->in_handler = h;
}

static const char *attr_js(const char *n) { return n; }

static void js_vnode(Cx *cx, Nd *n, LynBuf *b) {
    lynbuf_puts(b, n->k == N_FRAG ? "__pe.frag(" : "__pe.h(");
    if (n->k != N_FRAG) {
        jstr(b, n->str);
        lynbuf_puts(b, ",");
        if (!n->nattr) lynbuf_puts(b, "null");
        else {
            lynbuf_putc(b, '{');
            for (int i = 0; i < n->nattr; i++) {
                Nd *a = n->attr[i];
                if (i) lynbuf_putc(b, ',');
                jstr(b, attr_js(a->str));
                lynbuf_putc(b, ':');
                if (is_event_attr(a)) js_event(cx, a->a, b);
                else if (!a->a) lynbuf_puts(b, "true");
                else if (a->a->k == N_STR) jstr(b, a->a->str);
                else if (strcmp(a->str, "key") == 0) js(cx, a->a, b);
                else { lynbuf_puts(b, "$c.a("); js(cx, a->a, b); lynbuf_putc(b, ')'); }
            }
            lynbuf_putc(b, '}');
        }
    }
    for (int i = 0; i < n->n; i++) {
        if (i || n->k != N_FRAG) lynbuf_putc(b, ',');
        Nd *x = n->v[i];
        if (x->k == N_TEXT) jstr(b, x->str);
        else js(cx, x, b);
    }
    lynbuf_putc(b, ')');
}

static void js_stmt(Cx *cx, Nd *n, LynBuf *b) { if (n->k == S_BLOCK) js(cx, n, b); else { lynbuf_putc(b, '{'); js(cx, n, b); lynbuf_putc(b, '}'); } }

/* what stands between tags, or is drawn */
static void js_show(Cx *cx, Nd *n, LynBuf *b) {
    if (n->fl & F_MARK) {
        if (n->k == N_COND) { lynbuf_putc(b, '('); js_cond(cx, n->a, b); lynbuf_putc(b, '?'); js_show(cx, n->b, b); lynbuf_putc(b, ':'); js_show(cx, n->c, b); lynbuf_putc(b, ')'); return; }
        if (n->k == N_AND) { lynbuf_putc(b, '('); js_cond(cx, n->a, b); lynbuf_putc(b, '?'); js_show(cx, n->b, b); lynbuf_putc(b, ':'); if (boolish(n->a)) lynbuf_puts(b, "null"); else js_show(cx, n->a, b); lynbuf_putc(b, ')'); return; }
        js(cx, n, b);
        return;
    }
    if (n->k == N_STR) { jstr(b, n->str); return; }
    lynbuf_puts(b, "$c.x(");
    js(cx, n, b);
    lynbuf_putc(b, ')');
}

static void js(Cx *cx, Nd *n, LynBuf *b) {
    if (!n || cx->failed) return;
    if (n->k < N_JSX && n->k != N_ARROW && sent(n)) { lynbuf_appendf(b, "$p.%s", key_of(cx, n)); return; }
    static const char *const UN[] = {"!", "-", "+", "typeof ", "void ", "delete ", "await "};
    bool h = cx->in_handler;
    switch (n->k) {
        case N_NUM: { char t[40]; lyn_js_number_text(n->num, t); lynbuf_puts(b, t); return; }
        case N_STR: jstr(b, n->str); return;
        case N_TEXT: jstr(b, n->str); return;
        case N_TRUE: lynbuf_puts(b, "true"); return;
        case N_FALSE: lynbuf_puts(b, "false"); return;
        case N_NULL: lynbuf_puts(b, "null"); return;
        case N_UNDEF: lynbuf_puts(b, "undefined"); return;
        case N_REGEX: lynbuf_puts(b, n->str); return;
        case N_TPL:
            lynbuf_puts(b, "(\"\"");
            for (int i = 0; i < n->n; i++) { lynbuf_putc(b, '+'); if (n->v[i]->k == N_STR) jstr(b, n->v[i]->str); else { lynbuf_puts(b, "$c.t("); js(cx, n->v[i], b); lynbuf_putc(b, ')'); } }
            lynbuf_putc(b, ')');
            return;
        case N_ID: {
            Var *v = (Var *)n->var;
            if (!v) { lynbuf_puts(b, n->str); return; }
            if (v->kind == V_STATE) lynbuf_appendf(b, "$s.%s", v->js);
            else if (v->kind == V_DERIVED) { cx->uses_d = true; if (cx->reg) cx->reg->d = true; lynbuf_appendf(b, h ? "D($s,$p).%s" : "$d.%s", v->js); }
            else if (v->kind == V_FN) lynbuf_appendf(b, "((...a)=>f$%s($s,$p,...a))", v->js);
            else if (v->kind == V_LOCAL) lynbuf_puts(b, v->js);
            else if (v->kind == V_CHILDREN || v->node) err(cx, n->s, "BROWSER", "{%s} is drawn on the server, and this part is drawn in the browser, because it follows the state. Put {%s} outside of it", v->name, v->name);
            return;
        }
        case N_ARR: lynbuf_putc(b, '['); js_args(cx, n, 0, b); lynbuf_putc(b, ']'); return;
        case N_OBJ:
            lynbuf_putc(b, '{');
            for (int i = 0; i < n->n; i++) {
                if (i) lynbuf_putc(b, ',');
                if (n->v[i]->k == N_SPREAD) lynbuf_puts(b, "..."); else { if (n->v[i]->b) { lynbuf_putc(b, '['); js(cx, n->v[i]->b, b); lynbuf_putc(b, ']'); } else if (strcmp(n->v[i]->str, "__proto__") == 0) lynbuf_puts(b, "[\"__proto__\"]"); else jstr(b, n->v[i]->str); lynbuf_putc(b, ':'); }
                js(cx, n->v[i]->a, b);
            }
            lynbuf_putc(b, '}');
            return;
        case N_MEMBER: js(cx, n->a, b); lynbuf_appendf(b, "%s%s", h && !n->opt ? "." : "?.", n->str); return;
        case N_INDEX: js(cx, n->a, b); lynbuf_puts(b, h && !n->opt ? "[" : "?.["); js(cx, n->b, b); lynbuf_putc(b, ']'); return;
        case N_NOT: lynbuf_puts(b, "!("); js_cond(cx, n->a, b); lynbuf_putc(b, ')'); return;
        case N_NEG: case N_POS: case N_TYPEOF: case N_VOID: case N_DELETE: case N_AWAIT:
            lynbuf_putc(b, '(');
            lynbuf_puts(b, UN[n->k - N_NOT]);
            js(cx, n->a, b);
            lynbuf_putc(b, ')');
            return;
        case N_PRE: lynbuf_appendf(b, "(%s", n->op); js(cx, n->a, b); lynbuf_putc(b, ')'); return;
        case N_POST: lynbuf_putc(b, '('); js(cx, n->a, b); lynbuf_appendf(b, "%s)", n->op); return;
        case N_BIN: {
            bool nothing = n->a->k == N_NULL || n->a->k == N_UNDEF || n->b->k == N_NULL || n->b->k == N_UNDEF;
            const char *op = nothing && n->op[1] == '=' && n->op[2] ? (n->op[0] == '=' ? "==" : "!=") : n->op; /* a field that isn't there is null on the server */
            lynbuf_putc(b, '('); js(cx, n->a, b); lynbuf_appendf(b, " %s ", op); js(cx, n->b, b); lynbuf_putc(b, ')');
            return;
        }
        case N_AND: lynbuf_putc(b, '('); js_cond(cx, n->a, b); lynbuf_putc(b, '?'); js(cx, n->b, b); lynbuf_putc(b, ':'); if (boolish(n->a)) lynbuf_puts(b, "false"); else js(cx, n->a, b); lynbuf_putc(b, ')'); return;
        case N_OR: lynbuf_putc(b, '('); js_cond(cx, n->a, b); lynbuf_putc(b, '?'); js(cx, n->a, b); lynbuf_putc(b, ':'); js(cx, n->b, b); lynbuf_putc(b, ')'); return;
        case N_NULLISH: lynbuf_putc(b, '('); js(cx, n->a, b); lynbuf_puts(b, "??"); js(cx, n->b, b); lynbuf_putc(b, ')'); return;
        case N_COND: lynbuf_putc(b, '('); js_cond(cx, n->a, b); lynbuf_putc(b, '?'); js(cx, n->b, b); lynbuf_putc(b, ':'); js(cx, n->c, b); lynbuf_putc(b, ')'); return;
        case N_CAST: lynbuf_appendf(b, "$c.as(\"%s\",", n->str); js(cx, n->a, b); if (n->b) { lynbuf_putc(b, ','); js(cx, n->b, b); } lynbuf_putc(b, ')'); return;
        case N_ASSIGN: lynbuf_putc(b, '('); js(cx, n->a, b); lynbuf_puts(b, n->op); js(cx, n->b, b); lynbuf_putc(b, ')'); return;
        case N_ARROW: js_arrow(cx, n, b); return;
        case N_SEQ: lynbuf_putc(b, '('); js_args(cx, n, 0, b); lynbuf_putc(b, ')'); return;
        case N_NEW: lynbuf_appendf(b, "(new %s(", n->str); js_args(cx, n, 0, b); lynbuf_puts(b, "))"); return;
        case N_CALL:
            switch (n->mode) {
                case 2: {
                    static const char *const OWN[] = {"Object.keys", "Object.values", "Object.entries", "fmtMoney", "fmtPhp", NULL};
                    const char *dot = strchr(n->str, '.');
                    if (has(OWN, n->str)) lynbuf_appendf(b, "$c.%s(", dot ? dot + 1 : n->str); else lynbuf_appendf(b, "%s(", n->str);
                    js_args(cx, n, 0, b);
                    lynbuf_putc(b, ')');
                    return;
                }
                case 3: lynbuf_puts(b, "location.pathname"); return;
                case 4: lynbuf_appendf(b, "$c.%s(", n->str); js_args(cx, n, 0, b); lynbuf_putc(b, ')'); return;
                case 5: lynbuf_puts(b, "__lyn.navigate("); js_args(cx, n, 0, b); lynbuf_putc(b, ')'); return;
                case 6: lynbuf_puts(b, "__lyn.callServer("); jstr(b, n->str); lynbuf_puts(b, ",["); js_args(cx, n, 0, b); lynbuf_puts(b, "])"); return;
                case 8: lynbuf_appendf(b, "f$%s($s,$p%s", ((Var *)n->a->var)->js, n->n ? "," : ""); js_args(cx, n, 0, b); lynbuf_putc(b, ')'); return;
                default: break;
            }
            if (!h && n->a->k == N_MEMBER && (strcmp(n->a->str, "sort") == 0 || strcmp(n->a->str, "reverse") == 0)) {
                lynbuf_appendf(b, "$c.%s(", n->a->str); js(cx, n->a->a, b); if (n->n) lynbuf_putc(b, ','); js_args(cx, n, 0, b); lynbuf_putc(b, ')');
                return;
            }
            if (n->a->k == N_ID && !n->a->var) lynbuf_puts(b, n->a->str);
            else if (n->a->k == N_MEMBER) { js(cx, n->a->a, b); lynbuf_appendf(b, "%s%s", h && !n->a->opt ? "." : "?.", n->a->str); } /* a method of a value from the server: the value is sent, not the method */
            else js(cx, n->a, b);
            lynbuf_puts(b, h && !n->opt ? "(" : "?.(");
            js_args(cx, n, 0, b);
            lynbuf_putc(b, ')');
            return;
        case N_JSX: case N_FRAG: js_vnode(cx, n, b); return;
        case N_HOLE: js_show(cx, n->a, b); return;
        case S_BLOCK: lynbuf_putc(b, '{'); for (int i = 0; i < n->n; i++) js(cx, n->v[i], b); lynbuf_putc(b, '}'); return;
        case S_VAR:
            lynbuf_appendf(b, "%s ", n->str);
            for (int i = 0; i < n->n; i++) { lynbuf_appendf(b, "%s%s", i ? "," : "", ((Var *)n->v[i]->a->var)->js); if (n->v[i]->b) { lynbuf_putc(b, '='); js(cx, n->v[i]->b, b); } }
            lynbuf_putc(b, ';');
            return;
        case S_IF: lynbuf_puts(b, "if("); js_cond(cx, n->a, b); lynbuf_putc(b, ')'); js_stmt(cx, n->b, b); if (n->c) { lynbuf_puts(b, "else"); js_stmt(cx, n->c, b); } return;
        case S_FOR:
            lynbuf_puts(b, "for(");
            js(cx, n->a, b); /* with its ; */
            if (n->b) js(cx, n->b, b);
            lynbuf_putc(b, ';');
            if (n->c) js(cx, n->c, b);
            lynbuf_putc(b, ')');
            js_stmt(cx, n->d, b);
            return;
        case S_FOROF: lynbuf_appendf(b, "for(%s %s of ", n->str, ((Var *)n->a->var)->js); js(cx, n->b, b); lynbuf_putc(b, ')'); js_stmt(cx, n->c, b); return;
        case S_WHILE: lynbuf_puts(b, "while("); js_cond(cx, n->a, b); lynbuf_putc(b, ')'); js_stmt(cx, n->b, b); return;
        case S_DO: lynbuf_puts(b, "do"); js_stmt(cx, n->b, b); lynbuf_puts(b, "while("); js_cond(cx, n->a, b); lynbuf_puts(b, ");"); return;
        case S_RETURN: lynbuf_puts(b, "return"); if (n->a) { lynbuf_putc(b, ' '); js(cx, n->a, b); } lynbuf_putc(b, ';'); return;
        case S_BREAK: lynbuf_puts(b, "break;"); return;
        case S_CONTINUE: lynbuf_puts(b, "continue;"); return;
        case S_THROW: lynbuf_puts(b, "throw "); js(cx, n->a, b); lynbuf_putc(b, ';'); return;
        case S_TRY:
            lynbuf_puts(b, "try");
            js(cx, n->a, b);
            if (n->b) { lynbuf_puts(b, "catch"); if (n->var) lynbuf_appendf(b, "(%s)", ((Var *)n->var)->js); js(cx, n->b, b); }
            if (n->c) { lynbuf_puts(b, "finally"); js(cx, n->c, b); }
            return;
        case S_EXPR: js(cx, n->a, b); lynbuf_putc(b, ';'); return;
        case S_SWITCH: lynbuf_puts(b, "switch("); js(cx, n->a, b); lynbuf_puts(b, "){"); for (int i = 0; i < n->n; i++) js(cx, n->v[i], b); lynbuf_putc(b, '}'); return;
        case S_CASE: if (n->a) { lynbuf_puts(b, "case "); js(cx, n->a, b); } else lynbuf_puts(b, "default"); lynbuf_putc(b, ':'); for (int i = 0; i < n->n; i++) js(cx, n->v[i], b); return;
        case S_EMPTY: lynbuf_putc(b, ';'); return;
        default: err(cx, n->s, "SYNTAX", "This can't run in the browser"); return;
    }
}

static void js_cond(Cx *cx, Nd *n, LynBuf *b) {
    if (!n || cx->failed) return;
    if (n->k < N_JSX && sent(n)) { lynbuf_appendf(b, "$p.%s", cond_key(cx, n)); return; }
    if (n->k == N_AND || n->k == N_OR) { lynbuf_putc(b, '('); js_cond(cx, n->a, b); lynbuf_puts(b, n->k == N_AND ? "&&" : "||"); js_cond(cx, n->b, b); lynbuf_putc(b, ')'); return; }
    if (n->k == N_COND) { lynbuf_putc(b, '('); js_cond(cx, n->a, b); lynbuf_putc(b, '?'); js_cond(cx, n->b, b); lynbuf_putc(b, ':'); js_cond(cx, n->c, b); lynbuf_putc(b, ')'); return; }
    js(cx, n, b);
}

static const char *const D_VAR = "var $d=D($s,$p);";

/* function($s,$p){return ...} of one place; how: x text, a attribute, v markup */
static void place_fn(Cx *cx, Nd *n, char how, LynBuf *b) {
    LynBuf in; lynbuf_init(&in);
    lynbuf_puts(&in, "");
    bool was = cx->reg->d;
    cx->reg->d = false;
    if (how == 'a') { lynbuf_puts(&in, "$c.a("); js(cx, n, &in); lynbuf_putc(&in, ')'); }
    else js_show(cx, n, &in);
    lynbuf_appendf(b, "function($s,$p){%sreturn %s}", strstr(in.data, "$d.") ? D_VAR : "", in.data);
    cx->reg->d |= was;
    lynbuf_free(&in);
}

/* ================= Drawing ================= */

static void text_out(Cx *cx, const char *s) { OUT("lynbuf_puts(%s,", cx->buf); cstr(cx->c, s); OUT(");"); }
static void html_out(Cx *cx, const char *s) { char *h = lyn_html_escape(s); text_out(cx, h); free(h); }

static void draw_component(Cx *cx, Nd *n, bool places) {
    LynDecl *d = (LynDecl *)n->var;
    const char *pr = tmp(cx), *kids = tmp(cx);
    if (n->n && (d && d->reactive) && places)
        for (int i = 0; i < n->n; i++) if (n->v[i]->fl & (F_STATE | F_EVENT)) {
            err(cx, n->v[i]->s, "BROWSER", "What stands between <%s> and </%s> can't have state or handlers of its own here, because %s has state too. Make a component of it", n->str, n->str, n->str);
            return;
        }
    OUT("{LynVal *%s=lyn_js_object();", pr);
    for (int i = 0; i < n->nattr; i++) {
        Nd *a = n->attr[i];
        if (strcmp(a->str, "key") == 0) continue;
        if (a->a && a->a->fl & F_STATE) {
            err(cx, a->s, "BROWSER", "<%s> is drawn once, on the server: %s follows the state here, and <%s> would keep the first value. Share it with context(\"...\"), or put the markup here", n->str, a->str, n->str);
            return;
        }
        if (a->a) { const char *v = val(cx, a->a); OUT("lyn_js_set(%s,%s,%s);", pr, cq(cx, a->str), v); }
        else OUT("lyn_js_set(%s,%s,lyn_v_bool(1));", pr, cq(cx, a->str));
    }
    OUT("LynBuf %s;lynbuf_init(&%s);lynbuf_puts(&%s,\"\");", kids, kids, kids);
    const char *was = cx->buf;
    cx->buf = fm(cx, "(&%s)", kids);
    for (int i = 0; i < n->n; i++) draw(cx, n->v[i], places);
    cx->buf = was;
    OUT("lyn_draw_component(__rc,%s,\"%s\",%s,%s.data);lynbuf_free(&%s);}", cx->buf, d ? d->qname : n->str, pr, kids, kids);
}

static void draw_element(Cx *cx, Nd *n, bool places) {
    static const char *const URL[] = {NULL};
    (void)URL;
    int el = 0;
    Nd *value = NULL, *html = NULL;
    bool select = strcmp(n->str, "select") == 0, area = strcmp(n->str, "textarea") == 0;
    text_out(cx, fm(cx, "<%s", n->str));
    if (n->mode == 9) OUT("lyn_rt_root(__rt,%s);", cx->buf);
    for (int i = 0; places && i < n->nattr; i++) if (is_event_attr(n->attr[i]) || (n->attr[i]->a && n->attr[i]->a->fl & F_STATE)) el = -1;
    if (el) {
        el = ++cx->el;
        text_out(cx, fm(cx, " data-pe-e=\"%d\"", el));
        OUT("lyn_rt_mark(__rt);");
        cx->reg->any = true;
    }
    for (int i = 0; i < n->nattr; i++) {
        Nd *a = n->attr[i];
        if (strcmp(a->str, "key") == 0) continue;
        if (is_event_attr(a)) {
            if (!places) continue;
            LynBuf *b = &cx->reg->events;
            OUT("{");
            cap_handler(cx, a->a, "0");
            OUT("}");
            lynbuf_appendf(b, "%s{el:%d,event:\"%s\",fn:", b->len ? ",\n" : "", el, event_name(cx, a->str));
            js_event(cx, a->a, b);
            lynbuf_putc(b, '}');
            continue;
        }
        if (places && a->a && a->a->fl & F_STATE) {
            LynBuf *b = &cx->reg->attrs;
            OUT("{");
            cap(cx, a->a, "*", "0");
            OUT("}");
            lynbuf_appendf(b, "%s{el:%d,attr:", b->len ? ",\n" : "", el);
            jstr(b, a->str);
            lynbuf_puts(b, ",fn:");
            place_fn(cx, a->a, 'a', b);
            lynbuf_putc(b, '}');
        }
        if (strcmp(a->str, "html") == 0 && a->a) { html = a->a; text_out(cx, " data-pe-html=\"\""); continue; }
        if ((select || area) && strcmp(a->str, "value") == 0 && a->a) { value = a->a; continue; }
        if (!a->a) { text_out(cx, fm(cx, " %s%s", a->str, lyn_html_is_bool_attr(a->str) ? "" : "=\"\"")); continue; }
        if (a->a->k == N_STR && !lyn_html_is_bool_attr(a->str)) { char *h = lyn_html_escape(a->a->str); text_out(cx, fm(cx, " %s=\"%s\"", a->str, h)); free(h); continue; }
        OUT("{");
        const char *v = val(cx, a->a);
        OUT("lyn_draw_attr(%s,%s,%s);}", cx->buf, cq(cx, a->str), v);
    }
    if (lyn_is_void_element(n->str)) { text_out(cx, " />"); return; }
    text_out(cx, ">");
    if (html) { OUT("{"); const char *v = val(cx, html); OUT("lynbuf_puts(%s,lyn_js_html(%s));}", cx->buf, v); }
    else if (area && value) { OUT("{"); const char *v = val(cx, value); OUT("lyn_draw_textarea(%s,%s);}", cx->buf, v); }
    else if (strcmp(n->str, "script") == 0 || strcmp(n->str, "style") == 0) {
        for (int i = 0; i < n->n; i++) { Nd *x = n->v[i]->k == N_HOLE ? n->v[i]->a : n->v[i]; if (strstr(x->str, "</")) err(cx, x->s, "SYNTAX", "</ can't stand in <%s>", n->str); text_out(cx, x->str); }
    } else {
        const char *from = NULL, *want = NULL;
        if (select && value) { OUT("{"); want = val(cx, value); from = tmp(cx); OUT("size_t %s=%s->len;", from, cx->buf); }
        const Nd *first = !area || !n->n ? NULL : n->v[0]->k == N_HOLE ? n->v[0]->a : n->v[0];
        if (first && first->str && *first->str == '\n') text_out(cx, "\n"); /* the parser drops one */
        for (int i = 0; i < n->n; i++) draw(cx, n->v[i], places);
        if (from) OUT("lyn_draw_select(%s,%s,%s);}", cx->buf, from, want);
    }
    text_out(cx, fm(cx, "</%s>", n->str));
}

/* Something between tags. places: the browser keeps single places of it up to date; otherwise it is part of a
 * piece that the browser draws as a whole, or it never changes. */
static void draw(Cx *cx, Nd *n, bool places) {
    if (!n || cx->failed) return;
    if (n->k == N_HOLE) n = n->a;
    if (n->k == N_TEXT) { html_out(cx, n->str); return; }
    if (n->k == N_STR) { html_out(cx, n->str); return; }
    if (n->k == N_FRAG) { for (int i = 0; i < n->n; i++) draw(cx, n->v[i], places); return; }
    if (n->k == N_JSX) { if (isupper((unsigned char)n->str[0])) draw_component(cx, n, places); else draw_element(cx, n, places); return; }
    if (n->k == N_ID && n->var && n->fl & (F_HTML | F_MARK) && !(places && n->fl & F_STATE)) {
        Var *v = (Var *)n->var;
        OUT("lynbuf_puts(%s,%s?%s:\"\");", cx->buf, v->name, v->name);
        return;
    }
    if (literal(n) && n->k != N_NUM) return;
    bool live = places && n->fl & (F_STATE | F_EVENT);
    bool by_server = n->k == N_COND || n->k == N_AND || n->k == N_OR ? !(n->a->fl & F_STATE) : false;
    if (live && !by_server) {
        cx->reg->any = true;
        int id = ++cx->place;
        bool text = !(n->fl & (F_MARK | F_EVENT));
        OUT("{lyn_rt_mark(__rt);");
        cap(cx, n, "*", "0");
        OUT("}");
        text_out(cx, fm(cx, "<!--pe:%c:%d-->", text ? 't' : 'b', id));
        LynBuf *b = text ? &cx->reg->texts : &cx->reg->blocks;
        lynbuf_appendf(b, "%s\"%d\":", b->len ? ",\n" : "", id);
        place_fn(cx, n, text ? 'x' : 'v', b);
        draw(cx, n, false);
        text_out(cx, text ? "<!--/pe:t-->" : fm(cx, "<!--/pe:b:%d-->", id));
        return;
    }
    if (live || n->fl & (F_MARK | F_HTML | F_COMP)) { /* live: {admin ? n : "-"}, which side is for the server to say, and n follows the state */
        if (n->k == N_COND || n->k == N_AND || n->k == N_OR || n->k == N_NULLISH) {
            if (n->k == N_OR || n->k == N_NULLISH) { if (n->a->fl & F_MARK) { err(cx, n->s, "SYNTAX", "Markup is never nothing: write condition ? <a/> : <b/>"); return; } }
            OUT("{");
            const char *c = val(cx, n->a);
            OUT(n->k == N_NULLISH ? "if(%s&&%s->type!=LYN_NULL){" : "if(lyn_js_true(%s)){", c, c);
            if (n->k == N_COND || n->k == N_AND) draw(cx, n->b, places); else OUT("lyn_draw_text(%s,%s);", cx->buf, c);
            OUT("}else{");
            if (n->k == N_COND) draw(cx, n->c, places); else if (n->k == N_AND) { if (!boolish(n->a)) OUT("lyn_draw_text(%s,%s);", cx->buf, c); } else draw(cx, n->b, places);
            OUT("}}");
            return;
        }
        if (n->k == N_ARR) { for (int i = 0; i < n->n; i++) draw(cx, n->v[i], places); return; }
        if (n->k == N_CALL && n->a && n->a->k == N_MEMBER && strcmp(n->a->str, "map") == 0) {
            Nd *f = n->v[0];
            OUT("{");
            const char *o = val(cx, n->a->a), *i = tmp(cx);
            OUT("for(size_t %s=0;%s&&%s->type==LYN_ARR&&%s<%s->u.a.len;%s++){", i, o, o, i, o, i);
            if (PARAM(0)) OUT("LynVal *%s=%s->u.a.items[%s];(void)%s;", PARAM(0), o, i, PARAM(0));
            if (PARAM(1)) OUT("LynVal *%s=lyn_v_int((int64_t)%s);(void)%s;", PARAM(1), i, PARAM(1));
            if (PARAM(2)) OUT("LynVal *%s=%s;(void)%s;", PARAM(2), o, PARAM(2));
            draw(cx, f->a, places);
            OUT("}}");
            return;
        }
        err(cx, n->s, "SYNTAX", "Markup can't stand here. It can stand in a ? b : c, in a && b and in list.map((item) => ...)");
        return;
    }
    OUT("{");
    const char *v = val(cx, n);
    OUT("lyn_draw_text(%s,%s);}", cx->buf, v);
}

/* ================= The statements, in C and for the browser ================= */

typedef struct {
    const char *on;        /* C condition: these statements count now; NULL: always */
    const char *reach;     /* C variable that says whether the end is reached; NULL: not needed */
    bool        pending;   /* a return that hangs on state stands before this */
    bool        raw;
} Flow;

static void emit_list(Cx *cx, Stmt *list, int from, Flow fl);

static const char *active(Cx *cx, const Flow *fl) { return cx->pending_any ? (fl->on ? fm(cx, "(%s&&!__over)", fl->on) : "!__over") : fl->on ? fl->on : "1"; }

/* A LynVal * back into the type of a variable */
static const char *to_type(Cx *cx, Var *v, const char *x) {
    if (v->is_bool) return fm(cx, "lyn_js_true(%s)", x);
    if (strstr(v->type, "LynVal")) return fm(cx, "(LynVal *)(%s)", x);
    char *a = lyn_arg_from_val(cx->mem, v->type, x);
    return a;
}

static Nd *as_declared(Cx *cx, Var *v, Nd *x) {
    if (v->node || literal(x)) return x;
    if (v->is_bool && !boolish(x)) { Nd *n = mk_cast(cx, "Bool", x, NULL); take_fl(n, x); return n; }
    if (v->is_int && !intish(x)) { Nd *n = mk_cast(cx, "trunc", x, NULL); take_fl(n, x); return n; }
    return x;
}

static Nd *flow_expr(Cx *cx, size_t s, size_t e, Scope *sc, bool *soft) {
    cx->why = NULL;
    Nd *x = cexpr(cx, s, e, sc);
    if (!x) {
        if (soft && !cx->failed) { *soft = true; return NULL; }
        if (!cx->failed) err(cx, cx->why_at ? cx->why_at : s, "STATE", "%s", cx->why ? cx->why : "This can't follow the state");
        return NULL;
    }
    Res r = {cx, sc, false, false};
    res(&r, x);
    return cx->failed ? NULL : x;
}

/* markup in a variable, or what else a LynNode can be: as HTML in a new LynBuf */
static const char *node_html(Cx *cx, Nd *x) {
    const char *b = tmp(cx), *was = cx->buf;
    OUT("LynBuf %s;lynbuf_init(&%s);lynbuf_puts(&%s,\"\");", b, b, b);
    cx->buf = fm(cx, "(&%s)", b);
    draw(cx, x, false);
    cx->buf = was;
    return fm(cx, "lyn_pstr(lynbuf_steal(&%s))", b);
}

static void put_value(Cx *cx, Stmt *x, Flow *fl) {
    Var *v = x->var;
    bool decl = x->k == ST_DECL;
    bool soft = false;
    const char *on = active(cx, fl);
    if (v->kind != V_DERIVED) {
        bool mark = v->node && x->has_x && holds_markup(cx, x->xs, x->xe);
        if (mark) {
            Nd *n = flow_expr(cx, x->xs, x->xe, x->sc, NULL);
            if (!n) return;
            if (decl) OUT("%s%s=NULL;", v->type, v->name);
            OUT("{");
            const char *h = node_html(cx, n);
            OUT("%s=%s;}", v->name, h);
            return;
        }
        line(cx, x->s);
        if (decl) OUT("%s %s%s%s;(void)%s;", x->type, v->name, x->has_x ? " = " : "", x->has_x ? cut(cx, x->xs, x->xe) : "", v->name);
        else if (v->bad && x->depth > v->depth) OUT("if(%s){%s}", on, cut(cx, x->s, x->e));
        else OUT("%s", cut(cx, x->s, x->e));
        return;
    }
    if (v->bad) { /* its value can't follow; that is an error only where browser code reads it */
        line(cx, x->s);
        if (decl) OUT("%s %s%s%s;(void)%s;bool %s__y=1,%s__n=1;int %s__b=0;(void)%s__y;(void)%s__n;(void)%s__b;", x->type, v->name, x->has_x ? " = " : "", x->has_x ? cut(cx, x->xs, x->xe) : "", v->name, v->name, v->name, v->name, v->name, v->name, v->name);
        else OUT("if(%s){%s}", on, cut(cx, x->s, x->e));
        return;
    }
    Nd *n;
    if (!x->has_x && decl) n = lyn_nd(cx->mem, N_NULL, x->s, x->e);
    else {
        Nd *self = lyn_nd(cx->mem, N_ID, x->s, x->e);
        self->str = v->name;
        n = x->has_x ? flow_expr(cx, x->xs, x->xe, x->sc, &soft) : mk_num(cx, x->s, x->e, 1);
        if (soft) {
            v->bad = true; v->bad_at = x->s;
            v->bad_why = fm(cx, "from state in a way the browser can't repeat: %s", cx->why);
            put_value(cx, x, fl);
            return;
        }
        if (!n) return;
        if (strcmp(x->op, "=") != 0 && *x->op) { /* x += y */
            Res r = {cx, x->sc, false, false};
            res(&r, self);
            n = mk(cx, N_BIN, x->s, x->e, x->op[0] == '+' ? "+" : x->op[0] == '-' ? "-" : x->op[0] == '*' ? "*" : x->op[0] == '/' ? "/" : "%", self, n);
            take_fl(n, n->a); take_fl(n, n->b);
        }
        n = as_declared(cx, v, n);
    }
    if (decl) {
        line(cx, x->s);
        if (v->node) OUT("%s%s=NULL;", "LynNode ", v->name);
        else OUT("%s %s=0;", x->type, v->name);
        OUT("bool %s__y=0,%s__n=0;int %s__b=0;(void)%s__y;(void)%s__n;(void)%s__b;", v->name, v->name, v->name, v->name, v->name, v->name);
    }
    OUT("{int __b=lyn_rt_bag(__rt);");
    const char *t = YES, *f = YES;
    if (v->is_bool) cap_cond(cx, n, "__b", &t, &f);
    cap(cx, n, "*", "__b");
    bool now = x->depth <= v->depth; /* not under a condition since the declaration */
    OUT("%s__y=%s;%s__n=%s;%s__b=__b;", v->name, t, v->name, f, v->name);
    if (!now || cx->pending_any) OUT("if(%s){", on);
    if (v->node) { const char *h = node_html(cx, n); OUT("%s=%s;", v->name, h); }
    else {
        const char *r = val(cx, n), *c = to_type(cx, v, r);
        if (!c) { err(cx, x->s, "STATE", "%s follows the state: its type has to be a number, bool, const char * or LynVal *", v->name); return; }
        line(cx, x->s);
        OUT("%s=%s;", v->name, c);
    }
    if (!now || cx->pending_any) OUT("}");
    OUT("}");
    bool d = cx->in_d;
    cx->in_d = true;
    lynbuf_appendf(cx->d, "$d.%s=", v->js);
    if (v->node) js_show(cx, n, cx->d); else js(cx, n, cx->d);
    lynbuf_puts(cx->d, ";\n");
    cx->in_d = d;
}

static bool is_nothing(const Nd *x) { return x->k == N_NULL || (x->k == N_SERVER && strncmp(x->str, "lyn_empty", 9) == 0); }

static void open_reg(Cx *cx, Reg *g) { memset(g, 0, sizeof(*g)); g->ctx = lyn_obj(); lynbuf_init(&g->texts); lynbuf_init(&g->attrs); lynbuf_init(&g->events); lynbuf_init(&g->blocks); cx->reg = g; }
static void drop_reg(Cx *cx, Reg *g) { lyn_free(g->ctx); lynbuf_free(&g->texts); lynbuf_free(&g->attrs); lynbuf_free(&g->events); lynbuf_free(&g->blocks); cx->reg = NULL; }

static const char *ctx_names(Cx *cx, const LynVal *c) {
    LynBuf b; lynbuf_init(&b);
    lynbuf_puts(&b, "");
    for (size_t i = 0; i < c->u.o.len; i++) lynbuf_appendf(&b, "%s%s", i ? "," : "", c->u.o.entries[i].key);
    const char *r = lyn_mem_text(cx->mem, b.data, b.len);
    lynbuf_free(&b);
    return r;
}

static bool page_js(Cx *cx, LynBuf *b) {
    static const char *const K[] = {"title", "head", "redirect"};
    bool any = false;
    for (int i = 0; i < 3; i++) if (cx->page_any[i]) { lynbuf_appendf(b, "%s{kind:\"%s\",fn:function($s,$p){return D($s,$p).$%s}}", any ? "," : "", K[i], K[i]); any = true; }
    if (any) cx->uses_d = true;
    return any;
}

static void close_reg(Cx *cx, Reg *g, const char *name) {
    LynBuf pg; lynbuf_init(&pg);
    lynbuf_puts(&pg, "");
    bool page = page_js(cx, &pg);
    if (g->texts.len || g->attrs.len || g->events.len || g->blocks.len || page) {
        LynBuf *b = &cx->regs;
        lynbuf_puts(b, "__lyn.register(");
        jstr(b, name);
        lynbuf_puts(b, ",{");
        if (g->nav || cx->hnav) lynbuf_puts(b, "nav:true,");
        for (size_t i = 0; i < cx->hctx->u.o.len; i++) lyn_obj_set(g->ctx, cx->hctx->u.o.entries[i].key, lyn_clone(cx->hctx->u.o.entries[i].val));
        if (g->ctx->u.o.len) { char *j = lyn_json_stringify_safe(g->ctx); lynbuf_appendf(b, "context:%s,", j); free(j); cx->context = true; }
        lynbuf_appendf(b, "texts:{%s},\nattrs:[%s],\nevents:[%s],\nblocks:{%s}", g->texts.data ? g->texts.data : "", g->attrs.data ? g->attrs.data : "", g->events.data ? g->events.data : "", g->blocks.data ? g->blocks.data : "");
        if (page) lynbuf_appendf(b, ",\npage:[%s]", pg.data);
        lynbuf_puts(b, "});\n");
        cx->server = cx->server || g->server || cx->hserver;
        cx->blocks = cx->blocks || g->blocks.len;
        cx->live = cx->live || g->is_live || cx->hlive;
    }
    lynbuf_free(&pg);
    drop_reg(cx, g);
}

static void fn_caps(Cx *cx, const Scope *sc) {
    for (const Scope *x = sc; x; x = x->up) {
        Var *v = x->v;
        if (v->kind != V_FN) continue;
        OUT("{int __b=%s__b;", v->js);
        cap(cx, v->st->fn->b, "*", "__b");
        OUT("}");
    }
}

static void give(Cx *cx, Nd *x, Stmt *st, Flow *fl, const char *text) {
    Reg g;
    if (fl->pending || (st && st->depth)) { /* the browser chooses among these returns */
        int id = ++cx->nret;
        cx->root_used = true;
        const char *on = active(cx, fl);
        open_reg(cx, &g);
        if (x) {
            Res r = {cx, st->sc, false, false};
            res(&r, x);
            if (cx->failed) { drop_reg(cx, &g); return; }
            fn_caps(cx, st->sc);
            OUT("{");
            cap(cx, x, "*", "0");
            OUT("}if(%s){", on);
            const char *was = cx->buf;
            cx->buf = "(&__rt->b)";
            draw(cx, x, false);
            cx->buf = was;
            OUT("}");
            lynbuf_appendf(&cx->root, "$d.$r===%d?", id);
            js_show(cx, x, &cx->root);
            lynbuf_putc(&cx->root, ':');
        }
        cx->server = cx->server || g.server; cx->live = cx->live || g.is_live; cx->hnav = cx->hnav || g.nav;
        for (size_t i = 0; i < g.ctx->u.o.len; i++) lyn_obj_set(cx->hctx, g.ctx->u.o.entries[i].key, lyn_clone(g.ctx->u.o.entries[i].val));
        OUT("if(%s)__over=1;", on);
        if (fl->reach) OUT("%s=0;", fl->reach);
        lynbuf_appendf(cx->d, "$d.$r=%d;return $d;\n", id);
        drop_reg(cx, &g);
        return;
    }
    if (text) { line(cx, st ? st->s : 0); OUT("return lyn_rt_html(__rt,%s);", text); lynbuf_puts(cx->d, "return $d;\n"); return; }
    if (!x) { OUT("lyn_rt_drop(__rt);return lyn_strdup(\"\");"); lynbuf_puts(cx->d, "return $d;\n"); return; }
    open_reg(cx, &g);
    Res r = {cx, st->sc, false, false};
    res(&r, x);
    if (cx->failed) { drop_reg(cx, &g); return; }
    int id = ++cx->nret;
    const char *name = id == 1 ? cx->decl->qname : fm(cx, "%s~%d", cx->decl->qname, id);
    bool wrap = x->k != N_JSX || isupper((unsigned char)x->str[0]);
    if (!wrap) x->mode = 9;
    fn_caps(cx, st->sc);
    cx->buf = "(&__rt->b)";
    bool page = cx->page_any[0] || cx->page_any[1] || cx->page_any[2];
    if (page) OUT("lyn_rt_mark(__rt);");
    if (wrap) OUT("lyn_rt_open(__rt);");
    draw(cx, x, true);
    if (wrap) OUT("lyn_rt_close(__rt);");
    for (size_t i = 0; i < cx->hctx->u.o.len; i++) lyn_obj_set(g.ctx, cx->hctx->u.o.entries[i].key, lyn_clone(cx->hctx->u.o.entries[i].val));
    OUT("return lyn_rt_finish(__rt,\"%s\",\"%s\");", name, ctx_names(cx, g.ctx));
    close_reg(cx, &g, name);
    lynbuf_puts(cx->d, "return $d;\n");
}

static void emit_return(Cx *cx, Stmt *x, Flow *fl) {
    if (!x->has_x) { err(cx, x->s, "SYNTAX", "return needs markup here: return <p>...</p>; or return lyn_empty();"); return; }
    Nd *n = NULL;
    cx->why = NULL;
    n = cexpr(cx, x->xs, x->xe, x->sc);
    if (!n) { if (!cx->failed) err(cx, cx->why_at, "STATE", "%s", cx->why ? cx->why : "This can't be returned"); return; }
    if (is_nothing(n)) { give(cx, NULL, x, fl, NULL); return; }
    if (n->k == N_SERVER) { /* HTML that C made */
        if (fl->pending || x->depth) { err(cx, x->s, "STATE", "Which return is drawn follows the state here, so each one gives markup, not the result of C"); return; }
        give(cx, NULL, x, fl, n->str);
        return;
    }
    give(cx, n, x, fl, NULL);
}

/* C as it is, with its returns of markup */
static void emit_raw(Cx *cx, Stmt *x, Flow *fl) {
    const char *t = cx->t;
    bool is_decl = x->var != NULL;
    bool under = fl->on && !is_decl && t[x->s] != '#';
    const char *on = active(cx, fl);
    if (under || (cx->pending_any && fl->pending && !is_decl && t[x->s] != '#')) OUT("if(%s){", on); else under = false;
    bool braces = under || (cx->pending_any && fl->pending && !is_decl && t[x->s] != '#');
    if (strcmp(x->op, "loop") == 0 && t[x->s] != '#') {
        size_t i = x->s, from = x->s;
        while (i < x->e && !cx->failed) {
            size_t j = lyn_c_skip(t, i, x->e);
            if (j != i) { i = j; continue; }
            if (!lyn_word_char(t[i])) { i++; continue; }
            size_t we = word_end(t, i, x->e);
            if (!word_is(t, i, x->e, "return")) { i = we; continue; }
            if (x->depth || fl->pending || follows(cx, x->sc, x->s, x->e)) { err(cx, i, "STATE", "A return in a loop or switch can't follow the state. Use if (...) return ...; for it"); return; }
            line(cx, from);
            OUT("%s", cut(cx, from, i));
            size_t semi = until(cx, we, x->e, ";");
            Stmt r = {.k = ST_RETURN, .s = i, .e = semi + 1, .xs = lyn_c_space(t, we, semi), .xe = semi, .sc = x->sc, .has_x = true, .op = "", .type = ""};
            OUT("{");
            LynBuf *d = cx->d, none; /* what is drawn in a loop has no part in D: it is decided on the server */
            lynbuf_init(&none);
            cx->d = &none;
            emit_return(cx, &r, fl);
            cx->d = d;
            lynbuf_free(&none);
            OUT("}");
            i = from = semi + 1;
        }
        line(cx, from < x->e ? from : x->s);
        OUT("%s", cut(cx, from, x->e));
    } else {
        line(cx, x->s);
        OUT("%s\n", cut(cx, x->s, x->e));
        if (is_decl) OUT("(void)%s;", x->var->name);
    }
    if (braces) OUT("}");
}

static void emit_page(Cx *cx, Stmt *x, Flow *fl) {
    static const char *const K[] = {"title", "head", "redirect"};
    int k = page_kind(x->op);
    if (!cx->page_any[k]) { line(cx, x->s); OUT("%s", cut(cx, x->s, x->e)); return; }
    Nd *n = flow_expr(cx, x->xs, x->xe, x->sc, NULL);
    if (!n) return;
    OUT("{");
    cap(cx, n, "*", "0");
    const char *on = active(cx, fl);
    OUT("if(%s){", on);
    const char *v = val(cx, n);
    OUT("%s(lyn_js_html(%s));}lyn_rt_mark(__rt);}", x->op, v);
    lynbuf_appendf(cx->d, "$d.$%s%s", K[k], k == 1 ? "+=$c.t(" : "=");
    js(cx, n, cx->d);
    lynbuf_puts(cx->d, k == 1 ? ");\n" : ";\n");
    cx->uses_d = true;
}

static void emit_hook(Cx *cx, Stmt *x) {
    Var *v = x->var;
    size_t a[4][2];
    int n = split_args(cx, x->xs, x->xe, a, 4);
    if (x->depth) { err(cx, x->s, "STATE", "%s = %s(...) can't stand under a condition on state", v->name, x->op); return; }
    int at = *x->op == 's' ? 0 : 1;
    if (*x->op == 's' ? n != 1 : *x->op == 'c' ? n < 1 || n > 2 : n < 2 || n > 4) {
        err(cx, x->s, "STATE", *x->op == 's' ? "state takes its first value: state(0), state(\"\"), state(lyn_arr())" : *x->op == 'c' ? "context takes its name and its first value: context(\"cart\", lyn_obj())"
            : "live takes a channel, the first value, and the function that loads it again: live(\"tasks\", list, \"load_tasks\", lyn_arr())");
        return;
    }
    for (int i = 0; i < n; i++) if (follows(cx, x->sc, a[i][0], a[i][1])) { err(cx, a[i][0], "STATE", "The first value of %s can't come from other state: give both the same value, or work %s out in the markup", v->name, v->name); return; }
    const char *t[4] = {"", "", "", ""};
    for (int i = 0; i < n; i++) t[i] = cut(cx, a[i][0], a[i][1]);
    const char *first = n > at ? t[at] : "NULL";
    if (strcmp(first, "true") == 0 || strcmp(first, "false") == 0) first = fm(cx, "(bool)%s", first);
    line(cx, x->s);
    if (strcmp(first, "NULL") == 0) first = "(LynVal *)NULL";
    if (*x->op == 's') OUT("LynVal *%s=lyn_rt_state(__rt,\"%s\",LYN_V(%s));", v->name, v->js, first);
    else if (*x->op == 'c') {
        Nd *k = leaf(cx, a[0][0], a[0][1], x->sc);
        if (k->k != N_STR) { err(cx, a[0][0], "STATE", "The name of a context is text in quotes: context(\"cart\", lyn_obj())"); return; }
        v->key = k->str;
        OUT("LynVal *%s=lyn_rt_context(__rt,\"%s\",%s,LYN_V(%s));", v->name, v->js, cq(cx, k->str), first);
    } else {
        const char *wire = "NULL";
        if (n > 2) {
            Nd *k = leaf(cx, a[2][0], a[2][1], x->sc);
            if (k->k != N_STR) { err(cx, a[2][0], "STATE", "The function that loads %s again is named in quotes", v->name); return; }
            LynDecl *d = lyn_find_decl(cx->m, k->str, false, a[2][0], true);
            if (!d && !cx->m->pr->alone) { err(cx, a[2][0], "NAME", "There is no function %s", k->str); return; }
            if (d && !callable(d)) { err(cx, a[2][0], "CALL", "%s can't be called from the browser. Above it, say who may: // @Public (everybody), // @Auth (who is signed in) or // @Permission(\"...\")", k->str); return; }
            if (d) called_from(cx, d);
            wire = cq(cx, d ? d->wire : k->str);
        }
        OUT("LynVal *%s=lyn_rt_live(__rt,\"%s\",%s,LYN_V(%s),%s,%s);", v->name, v->js, t[0], first, wire, n > 3 ? t[3] : "NULL");
    }
    OUT("(void)%s;", v->name);
}

/* context() names are needed before the functions of fn are read */
static void context_keys(Cx *cx, Stmt *x) {
    if (!x) return;
    if (x->k == ST_HOOK && *x->op == 'c') { size_t a[4][2]; if (split_args(cx, x->xs, x->xe, a, 4) > 0) { Nd *k = leaf(cx, a[0][0], a[0][1], x->sc); x->var->key = k->k == N_STR ? k->str : x->var->name; } }
    context_keys(cx, x->a); context_keys(cx, x->b);
    for (int i = 0; i < x->n; i++) context_keys(cx, x->v[i]);
}

/* The names around fn also see the fn below it */
static bool body_waits(const Nd *n) {
    if (!n) return false;
    if (n->k == N_AWAIT) return true;
    if (n->k == N_ARROW) return false;
    if (body_waits(n->a) || body_waits(n->b) || body_waits(n->c) || body_waits(n->d)) return true;
    for (int i = 0; i < n->n; i++) if (body_waits(n->v[i])) return true;
    return false;
}
static void mark_async(Stmt *x) {
    if (!x) return;
    if (x->k == ST_FN) x->var->async_ = body_waits(x->fn->b);
    mark_async(x->a); mark_async(x->b);
    for (int i = 0; i < x->n; i++) mark_async(x->v[i]);
}

static void emit_fn(Cx *cx, Stmt *x) {
    Var *v = x->var;
    Nd *f = x->fn;
    Scope *sc = bind(cx, x->sc, v); /* it can call itself */
    cx->level++;
    for (int i = 0; i < f->n; i++) { Var *p = new_var(cx, f->v[i]->str, V_LOCAL, f->v[i]->s); p->level = cx->level; f->v[i]->var = p; sc = bind(cx, sc, p); }
    Res r = {cx, sc, true, false};
    Reg *was = cx->reg;
    cx->reg = NULL;
    res(&r, f->b);
    cx->level--;
    if (!cx->failed) {
        bool h = cx->in_handler;
        cx->in_handler = true;
        lynbuf_appendf(&cx->fns, "%sfunction f$%s($s,$p", v->async_ || f->b->fl & F_AWAIT ? "async " : "", v->js);
        for (int i = 0; i < f->n; i++) lynbuf_appendf(&cx->fns, ",%s", ((Var *)f->v[i]->var)->js);
        lynbuf_puts(&cx->fns, "){");
        for (int i = 0; i < f->b->n; i++) js(cx, f->b->v[i], &cx->fns);
        lynbuf_puts(&cx->fns, "}\n");
        cx->in_handler = h;
    }
    cx->reg = was;
    OUT("int %s__b=lyn_rt_bag(__rt);(void)%s__b;", v->js, v->js);
}

static bool hangs(Cx *cx, const Stmt *x) { /* does a return in it hang on state? */
    if (!x) return false;
    if (x->k == ST_RETURN) return x->depth > 0;
    if (x->k == ST_IF && follows(cx, x->sc, x->xs, x->xe) && (has_return(x->a) || has_return(x->b))) return true;
    if (hangs(cx, x->a) || hangs(cx, x->b)) return true;
    for (int i = 0; i < x->n; i++) if (hangs(cx, x->v[i])) return true;
    return false;
}

/* variables of outside that a branch changes: their companions are kept for each way and put together after */
static void changed_in(Cx *cx, const Stmt *x, int depth, Var **out, int *n, int max) {
    if (!x) return;
    if (x->k == ST_ASSIGN && x->var->kind == V_DERIVED && !x->var->bad && x->var->depth <= depth) { for (int i = 0; i < *n; i++) if (out[i] == x->var) return; if (*n < max) out[(*n)++] = x->var; }
    changed_in(cx, x->a, depth, out, n, max); changed_in(cx, x->b, depth, out, n, max);
    for (int i = 0; i < x->n; i++) changed_in(cx, x->v[i], depth, out, n, max);
}
static bool in_scope(const Scope *sc, const Var *v) { for (; sc; sc = sc->up) if (sc->v == v) return true; return false; }

static void emit_if(Cx *cx, Stmt *x, Flow *fl, const char *reach) {
    cx->why = NULL;
    Nd *c = cexpr(cx, x->xs, x->xe, x->sc);
    if (!c) { if (!cx->failed) err(cx, cx->why_at, "STATE", "%s", cx->why); return; }
    Res r = {cx, x->sc, false, false};
    res(&r, c);
    if (cx->failed) return;
    LynBuf da, db, *d = cx->d;
    lynbuf_init(&da); lynbuf_init(&db);
    Flow in = *fl;
    in.reach = reach;
    if (pure(c) || c->k == N_SERVER) {
        const char *q = tmp(cx);
        bool c_text = c->k == N_SERVER || c->k == N_ID;
        if (c_text) { line(cx, x->xs); OUT("bool %s=(%s)?1:0;", q, cut(cx, x->xs, x->xe)); }
        else { OUT("bool %s;{", q); const char *v = val(cx, c); OUT("%s=lyn_js_true(%s);}", q, v); }
        OUT("if(%s){", q);
        cx->d = &da;
        emit_list(cx, x->a, 0, in);
        OUT("}");
        if (x->b) { OUT("else{"); cx->d = &db; emit_list(cx, x->b, 0, in); OUT("}"); }
        cx->d = d;
        if (da.len || db.len) {
            const char *k = cond_key(cx, c);
            OUT("lyn_rt_cap(__rt,-1,\"%s\",lyn_v_bool(%s),\"*\");", k, q);
            lynbuf_appendf(d, "if($p.%s){%s}", k, da.data ? da.data : "");
            if (db.len) lynbuf_appendf(d, "else{%s}", db.data);
            lynbuf_puts(d, "\n");
        }
        /* the answer goes along with everything that D makes after it: the bag of the flow */
        lynbuf_free(&da); lynbuf_free(&db);
        return;
    }
    const char *bag = tmp(cx), *on = tmp(cx), *off = tmp(cx), *pt = tmp(cx), *pf = tmp(cx), *t, *f;
    const char *act = active(cx, fl);
    OUT("int %s=lyn_rt_bag(__rt);bool %s,%s,%s,%s;{", bag, on, off, pt, pf);
    cap_cond(cx, c, bag, &t, &f);
    OUT("%s=%s;%s=%s;", pt, t, pf, f);
    const char *v = val(cx, c);
    OUT("%s=%s&&lyn_js_true(%s);%s=%s&&!lyn_js_true(%s);}(void)%s;(void)%s;", on, act, v, off, act, v, on, off);
    if (has_return(x->a) || has_return(x->b)) OUT("lyn_rt_dep(__rt,0,%s);", bag);
    Var *ch[64];
    int nch = 0;
    changed_in(cx, x->a, x->depth, ch, &nch, 64);
    changed_in(cx, x->b, x->depth, ch, &nch, 64);
    int k = 0;
    for (int i = 0; i < nch; i++) if (in_scope(x->sc, ch[i])) ch[k++] = ch[i];
    nch = k;
    const char *sv = tmp(cx);
    for (int i = 0; i < nch; i++) OUT("bool %s_y%d=%s__y,%s_n%d=%s__n,%s_Y%d=0,%s_N%d=0;int %s_b%d=%s__b,%s_m%d=lyn_rt_bag(__rt);lyn_rt_dep(__rt,%s_m%d,%s);", sv, i, ch[i]->name, sv, i, ch[i]->name, sv, i, sv, i, sv, i, ch[i]->name, sv, i, sv, i, bag);
    const char *r1 = tmp(cx), *r2 = tmp(cx);
    OUT("bool %s=1,%s=1;", r1, r2);
    for (int w = 0; w < 2; w++) {
        in.on = w ? off : on;
        in.reach = w ? r2 : r1;
        OUT("if(%s){", w ? pf : pt);
        cx->d = w ? &db : &da;
        Stmt *b = w ? x->b : x->a;
        if (b) emit_list(cx, b, 0, in);
        OUT("if(%s){", in.reach);
        for (int i = 0; i < nch; i++) OUT("%s_Y%d|=%s__y;%s_N%d|=%s__n;lyn_rt_dep(__rt,%s_m%d,%s__b);", sv, i, ch[i]->name, sv, i, ch[i]->name, sv, i, ch[i]->name);
        OUT("}}else %s=0;", in.reach);
        for (int i = 0; !w && i < nch; i++) OUT("%s__y=%s_y%d;%s__n=%s_n%d;%s__b=%s_b%d;", ch[i]->name, sv, i, ch[i]->name, sv, i, ch[i]->name, sv, i);
    }
    for (int i = 0; i < nch; i++) OUT("%s__y=%s_Y%d;%s__n=%s_N%d;%s__b=%s_m%d;", ch[i]->name, sv, i, ch[i]->name, sv, i, ch[i]->name, sv, i);
    if (reach) OUT("%s=%s||%s;", reach, r1, r2); else OUT("(void)%s;(void)%s;", r1, r2);
    cx->d = d;
    if (da.len || db.len) {
        bool in_d = cx->in_d;
        cx->in_d = true;
        lynbuf_puts(d, "if(");
        js_cond(cx, c, d);
        lynbuf_appendf(d, "){%s}", da.data ? da.data : "");
        if (db.len) lynbuf_appendf(d, "else{%s}", db.data);
        lynbuf_puts(d, "\n");
        cx->in_d = in_d;
    }
    lynbuf_free(&da); lynbuf_free(&db);
}

static void emit_list(Cx *cx, Stmt *list, int from, Flow fl) {
    if (list->k != ST_BLOCK) { Stmt l = {.k = ST_BLOCK, .n = 1, .cap = 1, .op = "", .type = ""}; Stmt *one[1] = {list}; l.v = one; emit_list(cx, &l, 0, fl); return; }
    if (list->a) { emit_list(cx, list->a, 0, fl); return; }
    for (int i = from; i < list->n && !cx->failed; i++) {
        Stmt *x = list->v[i];
        switch (x->k) {
            case ST_RAW: emit_raw(cx, x, &fl); break;
            case ST_DECL: case ST_ASSIGN: put_value(cx, x, &fl); break;
            case ST_HOOK: emit_hook(cx, x); break;
            case ST_FN: emit_fn(cx, x); break;
            case ST_PAGE: emit_page(cx, x, &fl); break;
            case ST_RETURN: emit_return(cx, x, &fl); return;
            case ST_IF: case ST_BLOCK: {
                bool hang = hangs(cx, x);
                const char *reach = hang ? tmp(cx) : NULL;
                if (reach) OUT("bool %s=1;", reach);
                Flow in = fl;
                in.reach = reach;
                if (x->k == ST_IF) emit_if(cx, x, &fl, reach);
                else { OUT("{"); emit_list(cx, x, 0, in); OUT("}"); }
                if (!hang) break;
                /* what follows runs only when it can be reached at all */
                OUT("if(%s){", reach);
                Flow rest = fl;
                rest.pending = true;
                emit_list(cx, list, i + 1, rest);
                OUT("}");
                if (fl.reach) OUT("else %s=0;", fl.reach);
                return;
            }
        }
    }
}

/* ================= One component ================= */

static bool reacts(const LynVal *unused, const char *t, size_t s, size_t e) {
    (void)unused;
    for (size_t i = s; i < e; i++) {
        if (i && lyn_word_char(t[i - 1])) continue;
        static const char *const H[] = {"state", "context", "live", NULL};
        for (int k = 0; H[k]; k++) if (word_is(t, i, e, H[k])) { size_t j = i + strlen(H[k]); while (j < e && isspace((unsigned char)t[j])) j++; if (j < e && t[j] == '(') return true; }
        if (t[i] == 'o' && t[i + 1] == 'n' && isupper((unsigned char)t[i + 2])) { size_t j = word_end(t, i, e); while (j < e && isspace((unsigned char)t[j])) j++; if (j < e && t[j] == '=') return true; }
    }
    return false;
}
bool lyn_component_reacts(LynModule *m, const LynDecl *d) { return reacts(NULL, m->src.text, d->body, d->e); }

bool lyn_compile_component(LynModule *m, LynDecl *d, LynCompOut *out) {
    LynBuf c, dj;
    lynbuf_init(&c); lynbuf_init(&dj);
    Cx cxs = {.m = m, .decl = d, .mem = m->src.mem, .t = m->src.text, .c = &c, .d = &dj, .buf = "(&__rt->b)", .hctx = lyn_obj()};
    Cx *cx = &cxs;
    lynbuf_init(&cx->fns); lynbuf_init(&cx->regs); lynbuf_init(&cx->root);
    memset(out, 0, sizeof(*out));

    Scope *sc = NULL;
    const char *props = NULL, *children = NULL, *req = NULL;
    for (int i = 0; i < d->proto.nparams; i++) {
        const LynParam *p = &d->proto.params[i];
        if (strstr(p->type, "LynReqCtx")) { err(cx, d->name_at, "SYNTAX", "A component takes (LynVal *props) or (LynVal *props, const char *children)"); break; }
        bool is_req = strstr(p->type, "LynReq") != NULL, is_val = strstr(p->type, "LynVal") != NULL, is_str = strstr(p->type, "char") != NULL;
        if ((!is_req && !is_val && !is_str) || (is_str ? children != NULL : props || req)) { err(cx, d->name_at, "SYNTAX", "A component takes (LynVal *props) or (LynVal *props, const char *children)"); break; }
        Var *v = new_var(cx, p->name, is_str ? V_CHILDREN : is_req ? V_SERVER : V_SERVER, d->name_at);
        v->type = p->type;
        if (is_str) children = p->name; else if (is_req) req = p->name; else props = p->name;
        sc = bind(cx, sc, v);
    }
    if (!children && !cx->failed && strstr(cut(cx, d->body, d->e), "{children}")) { /* also without the parameter */
        children = "children";
        Var *v = new_var(cx, children, V_CHILDREN, d->name_at);
        v->type = "const char *";
        sc = bind(cx, sc, v);
    }
    size_t i = d->body + 1;
    Stmt *body = cx->failed ? NULL : statements(cx, &i, d->e - 1, &sc);
    if (!cx->failed) {
        while (spread(cx, body, 0)) { }
        raws(cx, body);
        while (spread(cx, body, 0)) { }
        raws(cx, body);
        context_keys(cx, body);
        mark_async(body);
    }
    if (!cx->failed) {
        OUT("char *__lyn_comp_%s(LynReqCtx *__rc,const LynVal *__props,const char *__children){LynRt __r,*__rt=&__r;lyn_rt_begin(__rt,__rc,\"%s\");bool __over=0;(void)__over;(void)__props;(void)__children;", d->cname, d->qname);
        if (props) OUT("LynVal *%s=__props?(LynVal *)__props:lyn_p(lyn_obj());(void)%s;", props, props);
        if (req) OUT("LynReq *%s=__rc?__rc->req:NULL;(void)%s;", req, req);
        if (children) OUT("const char *%s=__children?__children:\"\";(void)%s;", children, children);
        Flow fl = {0};
        emit_list(cx, body, 0, fl);
        if (cx->root_used) {
            Reg g;
            open_reg(cx, &g);
            lynbuf_appendf(&g.blocks, "\"root\":function($s,$p){%sreturn %snull}", D_VAR, cx->root.data ? cx->root.data : "");
            cx->uses_d = true;
            g.nav = cx->hnav;
            const char *name = fm(cx, "%s~r", d->qname);
            OUT("return lyn_rt_finish_root(__rt,\"%s\",\"%s\");", name, ctx_names(cx, cx->hctx));
            close_reg(cx, &g, name);
        } else if (!ends_by_return(body)) OUT("lyn_rt_drop(__rt);return lyn_strdup(\"\");");
        OUT("}\n");
    }
    lyn_free(cx->hctx);
    if (!cx->failed && cx->regs.len) {
        LynBuf o; lynbuf_init(&o);
        lynbuf_puts(&o, "(function(){\"use strict\";var $c=__lc;\n");
        if (cx->fns.data) lynbuf_puts(&o, cx->fns.data);
        if (cx->uses_d || strstr(cx->regs.data, "D($s")) lynbuf_appendf(&o, "function D($s,$p){var $d={$title:null,$head:\"\",$redirect:null};\n%sreturn $d}\n", dj.data ? dj.data : "");
        lynbuf_puts(&o, cx->regs.data);
        lynbuf_puts(&o, "})();\n");
        out->js = lynbuf_steal(&o);
    } else out->js = lyn_strdup("");
    out->c = cx->failed ? lyn_strdup("") : lynbuf_steal(&c);
    out->blocks = cx->blocks; out->context = cx->context; out->server = cx->server; out->live = cx->live;
    lynbuf_free(&c); lynbuf_free(&dj); lynbuf_free(&cx->fns); lynbuf_free(&cx->regs); lynbuf_free(&cx->root);
    return !cx->failed;
}

/* ================= The component graph of Studio ================= */

/* What one component uses, read with the parser of the compiler: the props it reads, the component tags of its
 * markup, the context() it declares and whether a handler changes it, and the request values of the server. */
typedef struct {
    Cx         *cx;
    const char *props;          /* name of its LynVal *props parameter, or NULL */
    LynVal     *out;            /* { props: [], renders: [], hooks: [], server: [], assigned: {} } */
    bool        writes_only;    /* in a fn: only what it changes counts */
} Gr;

static const char *g_text(Gr *g, const Nd *n) { return n ? cut(g->cx, n->s, n->e) : NULL; }

static void g_prop(Gr *g, const char *name, const char *type, const char *dflt) {
    LynVal *ps = lyn_obj_get(g->out, "props");
    for (size_t i = 0; i < lyn_arr_len(ps); i++) {
        LynVal *p = lyn_arr_get(ps, i);
        if (strcmp(lyn_obj_get_str(p, "name", ""), name) != 0) continue;
        if (!*lyn_obj_get_str(p, "type", "") && *type) lyn_obj_set_str(p, "type", type);
        if (lyn_obj_get(p, "default")->type == LYN_NULL && dflt) lyn_obj_set_str(p, "default", dflt);
        return;
    }
    LynVal *p = lyn_obj();
    lyn_obj_set_str(p, "name", name);
    lyn_obj_set_str(p, "type", type);
    lyn_obj_set_bool(p, "required", false);
    lyn_obj_set(p, "default", dflt ? lyn_str(dflt) : lyn_null());
    lyn_arr_push(ps, p);
}

static void g_server(Gr *g, const char *key, bool write) {
    LynVal *list = lyn_obj_get(g->out, "server");
    const char *access = write ? "write" : "read";
    for (size_t i = 0; i < lyn_arr_len(list); i++) {
        const LynVal *x = lyn_arr_get(list, i);
        if (strcmp(lyn_obj_get_str(x, "key", ""), key) == 0 && strcmp(lyn_obj_get_str(x, "access", ""), access) == 0) return;
    }
    LynVal *x = lyn_obj();
    lyn_obj_set_str(x, "key", key);
    lyn_obj_set_str(x, "access", access);
    lyn_arr_push(list, x);
}

/* The prop helpers of lyn_runtime.h and the type each gives */
static const char *g_prop_type(const char *f) {
    static const char *const H[][2] = {{"lyn_prop", "LynVal *"}, {"lyn_prop_str", "const char *"}, {"lyn_prop_int", "int64_t"}, {"lyn_prop_bool", "bool"}, {NULL, NULL}};
    for (int i = 0; H[i][0]; i++) if (strcmp(H[i][0], f) == 0) return H[i][1];
    return NULL;
}

static void g_walk(Gr *g, Nd *n, const Nd *up) {
    if (!n) return;
    switch (n->k) {
        case N_JSX:
            if (!g->writes_only && n->str && isupper((unsigned char)n->str[0])) {
                LynDecl *d = lyn_find_decl(g->cx->m, n->str, true, n->s, true);
                LynVal *r = lyn_obj(), *ps = lyn_arr();
                for (int i = 0; i < n->nattr; i++) lyn_arr_push(ps, lyn_str(n->attr[i]->str));
                if (n->n) lyn_arr_push(ps, lyn_str("children"));
                lyn_obj_set(r, "component", d && d->kind == D_COMP ? lyn_str(d->qname) : lyn_null());
                lyn_obj_set_str(r, "tag", n->str);
                lyn_obj_set(r, "props", ps);
                lyn_obj_set_int(r, "line", lyn_src_line(&g->cx->m->src, n->s));
                lyn_arr_push(lyn_obj_get(g->out, "renders"), r);
            }
            break;
        case N_ASSIGN: case N_PRE: case N_POST: case N_DELETE: {
            const Nd *to = n->a;
            while (to && (to->k == N_MEMBER || to->k == N_INDEX)) to = to->a;
            if (to && to->k == N_ID) lyn_obj_set_bool(lyn_obj_get(g->out, "assigned"), to->str, true);
            break;
        }
        case N_MEMBER:
            if (!g->writes_only && g->props && n->a && n->a->k == N_ID && strcmp(n->a->str, g->props) == 0)
                g_prop(g, n->str, "", up && up->k == N_NULLISH && up->a == n ? g_text(g, up->b) : NULL);
            break;
        case N_INDEX:
            if (!g->writes_only && g->props && n->a && n->a->k == N_ID && strcmp(n->a->str, g->props) == 0 && n->b && n->b->k == N_STR)
                g_prop(g, n->b->str, "", up && up->k == N_NULLISH && up->a == n ? g_text(g, up->b) : NULL);
            break;
        case N_CALL:
            if (!g->writes_only && n->a && n->a->k == N_ID) {
                const char *f = n->a->str, *type = g_prop_type(f);
                if (type && g->props && n->n >= 2 && n->v[0]->k == N_ID && strcmp(n->v[0]->str, g->props) == 0 && n->v[1]->k == N_STR)
                    g_prop(g, n->v[1]->str, type, n->n > 2 ? g_text(g, n->v[2]) : NULL);
                else if ((strcmp(f, "context_get_val") == 0 || strcmp(f, "context_set_val") == 0) && n->n >= 1 && n->v[0]->k == N_STR)
                    g_server(g, n->v[0]->str, f[8] == 's');
            }
            break;
        default: break;
    }
    g_walk(g, n->a, n); g_walk(g, n->b, n); g_walk(g, n->c, n); g_walk(g, n->d, n);
    for (int i = 0; i < n->n; i++) g_walk(g, n->v[i], n);
    for (int i = 0; i < n->nattr; i++) g_walk(g, n->attr[i], n);
}

/* Text in quotes at [s, e), or NULL */
static const char *g_literal(Cx *cx, size_t s, size_t e) {
    if (s >= e || cx->t[s] != '"' || lyn_c_skip(cx->t, s, e) != e) return NULL;
    LynParser p = {.src = &cx->m->src, .pos = s, .end = e, .quiet = true};
    Nd *x = lyn_parse_whole_expr(&p);
    return x && x->k == N_STR ? x->str : NULL;
}

/* The C between the markup: calls of the prop helpers and of context_get_val / context_set_val. The markup is read
 * by the parser of the compiler and walked. false: some markup can't be read (the parser has said why). */
static bool g_scan(Gr *g, size_t s, size_t e, LynVal *errors) {
    Cx *cx = g->cx;
    const char *t = cx->t;
    size_t i = s;
    while (i < e) {
        if (t[i] == '<' && lyn_starts_markup(t, i, e, s)) {
            LynParser p = {.src = &cx->m->src, .pos = i, .end = e, .quiet = true};
            Nd *n = lyn_parse_markup(&p);
            if (!n) {
                LynVal *was = cx->m->src.errors;
                cx->m->src.errors = errors;
                LynParser q = {.src = &cx->m->src, .pos = i, .end = e};
                lyn_parse_markup(&q);
                cx->m->src.errors = was;
                return false;
            }
            g_walk(g, n, NULL);
            i = p.pos;
            continue;
        }
        size_t j = lyn_c_skip(t, i, e);
        if (j != i) { i = j; continue; }
        if (lyn_word_char(t[i]) && (i == s || !lyn_word_char(t[i - 1])) && !isdigit((unsigned char)t[i])) {
            size_t we = word_end(t, i, e), o = lyn_c_space(t, we, e);
            const char *w = cut(cx, i, we), *type = g_prop_type(w);
            bool server = strcmp(w, "context_get_val") == 0 || strcmp(w, "context_set_val") == 0;
            if ((type || server) && o < e && t[o] == '(') {
                size_t c = lyn_c_match(t, o, e), a[3][2];
                int na = c < e ? split_args(cx, o + 1, c, a, 3) : 0;
                if (server && na >= 1) { const char *k = g_literal(cx, a[0][0], a[0][1]); if (k) g_server(g, k, w[8] == 's'); }
                if (type && g->props && na >= 2 && strcmp(cut(cx, a[0][0], a[0][1]), g->props) == 0) {
                    const char *k = g_literal(cx, a[1][0], a[1][1]);
                    if (k) g_prop(g, k, type, na > 2 ? cut(cx, a[2][0], a[2][1]) : NULL);
                }
            }
            i = we;
            continue;
        }
        i++;
    }
    return true;
}

/* context(...) of the component, and the fn whose changes count as writes */
static void g_statements(Gr *g, Stmt *x) {
    if (!x) return;
    if (x->k == ST_HOOK && strcmp(x->op, "context") == 0 && x->var) {
        size_t a[4][2];
        int n = split_args(g->cx, x->xs, x->xe, a, 4);
        const char *key = n > 0 ? g_literal(g->cx, a[0][0], a[0][1]) : NULL;
        if (key) {
            LynVal *h = lyn_obj();
            lyn_obj_set_str(h, "key", key);
            lyn_obj_set_str(h, "variable", x->var->name);
            lyn_obj_set(h, "default", n > 1 ? lyn_str(cut(g->cx, a[1][0], a[1][1])) : lyn_null());
            lyn_arr_push(lyn_obj_get(g->out, "hooks"), h);
        }
    }
    if (x->k == ST_FN && x->fn) { g->writes_only = true; g_walk(g, x->fn, NULL); g->writes_only = false; }
    g_statements(g, x->a); g_statements(g, x->b);
    for (int i = 0; i < x->n; i++) g_statements(g, x->v[i]);
}

LynVal *lyn_component_graph(LynModule *m, LynDecl *d, LynVal *errors) {
    LynBuf c, dj;
    lynbuf_init(&c); lynbuf_init(&dj);
    Cx cxs = {.m = m, .decl = d, .mem = m->src.mem, .t = m->src.text, .c = &c, .d = &dj, .buf = "(&__rt->b)", .hctx = lyn_obj()};
    Cx *cx = &cxs;
    Gr g = {.cx = cx, .out = lyn_obj()};
    static const char *const LISTS[] = {"props", "renders", "hooks", "server", NULL};
    for (int i = 0; LISTS[i]; i++) lyn_obj_set(g.out, LISTS[i], lyn_arr());
    lyn_obj_set(g.out, "assigned", lyn_obj());
    bool children = strstr(cut(cx, d->body, d->e), "{children}") != NULL;
    Scope *sc = NULL;
    for (int i = 0; i < d->proto.nparams; i++) {
        const LynParam *p = &d->proto.params[i];
        if (strstr(p->type, "char")) children = true;
        else if (strstr(p->type, "LynVal") && !g.props) g.props = p->name;
        sc = bind(cx, sc, new_var(cx, p->name, V_SERVER, d->name_at));
    }
    g_scan(&g, d->body + 1, d->e > d->body + 1 ? d->e - 1 : d->body + 1, errors);
    /* The statements, for context(...) and fn: what they report is for lync check, not for the graph */
    LynVal *was = m->src.errors, *quiet = lyn_arr();
    m->src.errors = quiet;
    size_t i = d->body + 1;
    Stmt *body = statements(cx, &i, d->e - 1, &sc);
    m->src.errors = was;
    lyn_free(quiet);
    g_statements(&g, body);
    if (children) g_prop(&g, "children", "const char *", NULL);
    lyn_free(cx->hctx);
    lynbuf_free(&c); lynbuf_free(&dj);
    return g.out;
}

/* [key, read|write] of each context_get_val / context_set_val with a key in quotes, in C text */
LynVal *lyn_server_context_uses(LynModule *m, size_t s, size_t e) {
    LynBuf c, dj;
    lynbuf_init(&c); lynbuf_init(&dj);
    Cx cxs = {.m = m, .mem = m->src.mem, .t = m->src.text, .c = &c, .d = &dj, .hctx = lyn_obj()};
    Gr g = {.cx = &cxs, .out = lyn_obj()};
    lyn_obj_set(g.out, "server", lyn_arr());
    lyn_obj_set(g.out, "props", lyn_arr());
    lyn_obj_set(g.out, "renders", lyn_arr());
    lyn_obj_set(g.out, "assigned", lyn_obj());
    LynVal *quiet = lyn_arr();
    g_scan(&g, s, e, quiet);
    lyn_free(quiet);
    LynVal *out = lyn_clone(lyn_obj_get(g.out, "server"));
    lyn_free(g.out);
    lyn_free(cxs.hctx);
    lynbuf_free(&c); lynbuf_free(&dj);
    return out;
}
