#define _POSIX_C_SOURCE 200809L
#include "lyn_parse.h"
#include "lyn_html.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 200

/* ================= Memory ================= */

void *lyn_mem(LynMem **m, size_t n) {
    n = (n + 15) & ~(size_t)15;
    if (!*m || (*m)->size - (*m)->used < n) {
        size_t size = n > 32768 ? n : 65536;
        LynMem *b = (LynMem *)calloc(1, sizeof(LynMem) + size);
        if (!b) { fputs("[lyn] out of memory\n", stderr); exit(1); }
        b->size = size;
        b->next = *m;
        *m = b;
    }
    void *p = (*m)->data + (*m)->used;
    (*m)->used += n;
    return p;
}

char *lyn_mem_text(LynMem **m, const char *s, size_t n) {
    char *t = (char *)lyn_mem(m, n + 1);
    if (n) memcpy(t, s, n);
    t[n] = '\0';
    return t;
}

void lyn_mem_free(LynMem **m) {
    while (*m) { LynMem *b = *m; *m = b->next; free(b); }
}

Nd *lyn_nd(LynMem **m, NdKind k, size_t s, size_t e) {
    Nd *n = (Nd *)lyn_mem(m, sizeof(Nd));
    n->k = k; n->s = s; n->e = e; n->str = ""; n->op = ""; n->id = -1;
    return n;
}

static void add(LynMem **m, Nd ***list, int *n, int *cap, Nd *item) {
    if (*n == *cap) {
        int c = *cap ? *cap * 2 : 4;
        Nd **v = (Nd **)lyn_mem(m, (size_t)c * sizeof(Nd *));
        if (*n) memcpy(v, *list, (size_t)*n * sizeof(Nd *));
        *list = v;
        *cap = c;
    }
    (*list)[(*n)++] = item;
}
void lyn_nd_add(LynMem **m, Nd *n, Nd *item) { add(m, &n->v, &n->n, &n->cap, item); }

/* ================= Errors ================= */

int lyn_src_line(const LynSrc *s, size_t pos) {
    int ln = 1;
    for (size_t i = 0; i < pos && i < s->len; i++) if (s->text[i] == '\n') ln++;
    return ln;
}

void lyn_src_verror(const LynSrc *s, size_t pos, const char *code, const char *fmt, va_list ap) {
    char msg[600];
    if (lyn_arr_len(s->errors) >= 200) return; /* enough to go on with; more would only take time */
    vsnprintf(msg, sizeof(msg), fmt, ap);
    if (pos > s->len) pos = s->len;
    size_t ls = pos;
    while (ls && s->text[ls - 1] != '\n') ls--;
    LynVal *e = lyn_obj();
    lyn_obj_set_str(e, "file", s->path);
    lyn_obj_set_int(e, "line", lyn_src_line(s, pos));
    lyn_obj_set_int(e, "col", (int64_t)(pos - ls) + 1);
    lyn_obj_set_str(e, "code", code);
    lyn_obj_set_str(e, "message", msg);
    for (size_t i = 0; i < lyn_arr_len(s->errors); i++) if (lyn_equal(lyn_arr_get(s->errors, i), e)) { lyn_free(e); return; }
    lyn_arr_push(s->errors, e);
}

void lyn_src_error(const LynSrc *s, size_t pos, const char *code, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    lyn_src_verror(s, pos, code, fmt, ap);
    va_end(ap);
}

static Nd *fail(LynParser *p, size_t pos, const char *fmt, ...) {
    if (!p->bad && !p->quiet) {
        va_list ap;
        va_start(ap, fmt);
        lyn_src_verror(p->src, pos, "SYNTAX", fmt, ap);
        va_end(ap);
    }
    p->bad = true;
    return NULL;
}

/* ================= Characters ================= */

bool lyn_word_char(char c) { return isalnum((unsigned char)c) || c == '_' || c == '$'; }

size_t lyn_c_skip(const char *t, size_t i, size_t end) {
    if (i >= end) return end;
    char q = t[i];
    if (q == '"' || q == '\'' || q == '`') {
        for (i++; i < end && t[i] != q; i++) {
            if (t[i] == '\\') i++;
            else if (t[i] == '\n' && q != '`') return i; /* no string goes over the end of a line */
        }
        return i < end ? i + 1 : end;
    }
    if (q == '/' && i + 1 < end && t[i + 1] == '/') {
        while (i < end && t[i] != '\n') i++;
        return i;
    }
    if (q == '/' && i + 1 < end && t[i + 1] == '*') {
        for (i += 2; i + 1 < end; i++) if (t[i] == '*' && t[i + 1] == '/') return i + 2;
        return end;
    }
    return i;
}

size_t lyn_c_space(const char *t, size_t i, size_t end) {
    for (;;) {
        while (i < end && (isspace((unsigned char)t[i]) || (t[i] == '\\' && i + 1 < end && t[i + 1] == '\n'))) i++;
        if (i + 1 < end && t[i] == '/' && (t[i + 1] == '/' || t[i + 1] == '*')) { i = lyn_c_skip(t, i, end); continue; }
        return i;
    }
}

size_t lyn_c_match(const char *t, size_t i, size_t end) {
    int depth = 0;
    while (i < end) {
        size_t j = lyn_c_skip(t, i, end);
        if (j != i) { i = j; continue; }
        if (strchr("([{", t[i]) && t[i]) depth++;
        else if (strchr(")]}", t[i]) && t[i] && --depth == 0) return i;
        i++;
    }
    return end;
}

/* Is the < at i the start of markup? `prev` is the last character that isn't white space before it. */
bool lyn_starts_markup(const char *t, size_t i, size_t end, size_t from) {
    if (i + 1 >= end || t[i] != '<' || !(isalpha((unsigned char)t[i + 1]) || t[i + 1] == '>')) return false;
    size_t j = i;
    while (j > from && isspace((unsigned char)t[j - 1])) j--;
    if (j == from) return true;
    if (strchr("(,?:;=&|>{}[", t[j - 1])) return true;
    return j >= from + 6 && memcmp(t + j - 6, "return", 6) == 0 && (j == from + 6 || !lyn_word_char(t[j - 7]));
}

size_t lyn_markup_match(const LynSrc *s, size_t i, size_t end) {
    const char *t = s->text;
    size_t from = i;
    int depth = 0;
    while (i < end) {
        if (t[i] == '<' && lyn_starts_markup(t, i, end, from)) {
            LynParser p = {.src = s, .pos = i, .end = end, .quiet = true};
            if (!lyn_parse_markup(&p)) {
                LynParser q = {.src = s, .pos = i, .end = end};
                lyn_parse_markup(&q);
                return end;
            }
            i = p.pos;
            continue;
        }
        size_t j = lyn_c_skip(t, i, end);
        if (j != i) { i = j; continue; }
        if (t[i] && strchr("([{", t[i])) depth++;
        else if (t[i] && strchr(")]}", t[i]) && --depth == 0) return i;
        i++;
    }
    return end;
}

int lyn_edit_distance(const char *a, const char *b) {
    size_t n = strlen(a), m = strlen(b);
    if (n > 60 || m > 60) return 99;
    int d[62], prev, up;
    for (size_t j = 0; j <= m; j++) d[j] = (int)j;
    for (size_t i = 1; i <= n; i++) {
        prev = d[0];
        d[0] = (int)i;
        for (size_t j = 1; j <= m; j++) {
            up = d[j];
            int same = prev + (tolower((unsigned char)a[i - 1]) != tolower((unsigned char)b[j - 1]));
            int v = d[j] + 1 < d[j - 1] + 1 ? d[j] + 1 : d[j - 1] + 1;
            d[j] = same < v ? same : v;
            prev = up;
        }
    }
    return d[m];
}

const char *lyn_nearest(const char *word, const char *const *names, size_t n) {
    const char *best = NULL;
    int d = strlen(word) <= 4 ? 2 : 3;
    for (size_t i = 0; i < n; i++) {
        int x = lyn_edit_distance(word, names[i]);
        if (x < d) { d = x; best = names[i]; }
    }
    return best;
}

/* ================= Tokens of handlers and expressions ================= */

#define T(p)  ((p)->src->text)
#define MEM(p) ((p)->src->mem)

static char pk(const LynParser *p, size_t off) { return p->pos + off < p->end ? T(p)[p->pos + off] : '\0'; }
static void ws(LynParser *p) { p->pos = lyn_c_space(T(p), p->pos, p->end); }

/* Is this sign (or word) next? `not`: characters that would make it another sign */
static bool see(LynParser *p, const char *tok, const char *not_next) {
    ws(p);
    size_t n = strlen(tok);
    if (p->pos + n > p->end || memcmp(T(p) + p->pos, tok, n) != 0) return false;
    char c = pk(p, n);
    if (lyn_word_char(tok[n - 1]) && lyn_word_char(c)) return false;
    return !(not_next && c && strchr(not_next, c));
}
static bool take(LynParser *p, const char *tok, const char *not_next) {
    if (!see(p, tok, not_next)) return false;
    p->pos += strlen(tok);
    return true;
}
static bool want(LynParser *p, const char *tok, const char *after) {
    if (p->bad) return false;
    if (take(p, tok, NULL)) return true;
    ws(p);
    if (p->pos >= p->end) fail(p, p->pos, "Expected %s %s, and the text ends here", tok, after);
    else fail(p, p->pos, "Expected %s %s", tok, after);
    return false;
}

static const char *word(LynParser *p) {
    ws(p);
    char c = pk(p, 0);
    if (!(isalpha((unsigned char)c) || c == '_' || c == '$')) return NULL;
    size_t st = p->pos;
    while (lyn_word_char(pk(p, 0))) p->pos++;
    return lyn_mem_text(MEM(p), T(p) + st, p->pos - st);
}

static Nd *nd(LynParser *p, NdKind k, size_t s) { return lyn_nd(MEM(p), k, s, p->pos); }

static void put_utf8(LynBuf *b, unsigned long c) {
    if (c < 0x80) lynbuf_putc(b, (char)c);
    else if (c < 0x800) { lynbuf_putc(b, (char)(0xC0 | (c >> 6))); lynbuf_putc(b, (char)(0x80 | (c & 63))); }
    else if (c < 0x10000) { lynbuf_putc(b, (char)(0xE0 | (c >> 12))); lynbuf_putc(b, (char)(0x80 | ((c >> 6) & 63))); lynbuf_putc(b, (char)(0x80 | (c & 63))); }
    else { lynbuf_putc(b, (char)(0xF0 | (c >> 18))); lynbuf_putc(b, (char)(0x80 | ((c >> 12) & 63))); lynbuf_putc(b, (char)(0x80 | ((c >> 6) & 63))); lynbuf_putc(b, (char)(0x80 | (c & 63))); }
}

static bool hex_at(LynParser *p, int n, unsigned long *out) {
    unsigned long v = 0;
    for (int i = 0; i < n; i++) {
        char c = pk(p, (size_t)i);
        if (!isxdigit((unsigned char)c)) return false;
        v = v * 16 + (unsigned long)(isdigit((unsigned char)c) ? c - '0' : tolower((unsigned char)c) - 'a' + 10);
    }
    *out = v;
    p->pos += (size_t)n;
    return true;
}

/* One escape; p->pos stands behind the backslash */
static bool escape(LynParser *p, LynBuf *b) {
    size_t at = p->pos - 1;
    char c = pk(p, 0);
    p->pos++;
    unsigned long v = 0, w = 0;
    switch (c) {
        case 'n': lynbuf_putc(b, '\n'); return true;
        case 't': lynbuf_putc(b, '\t'); return true;
        case 'r': lynbuf_putc(b, '\r'); return true;
        case 'b': lynbuf_putc(b, '\b'); return true;
        case 'f': lynbuf_putc(b, '\f'); return true;
        case 'v': lynbuf_putc(b, '\v'); return true;
        case '\n': return true;
        case 'x': if (!hex_at(p, 2, &v)) break; goto put;
        case 'u':
            if (pk(p, 0) == '{') {
                size_t q = p->pos + 1;
                for (p->pos++; isxdigit((unsigned char)pk(p, 0)) && p->pos - q < 7; p->pos++) v = v * 16 + (unsigned long)(isdigit((unsigned char)pk(p, 0)) ? pk(p, 0) - '0' : tolower((unsigned char)pk(p, 0)) - 'a' + 10);
                if (pk(p, 0) != '}' || p->pos == q) break;
                p->pos++;
                goto put;
            }
            if (!hex_at(p, 4, &v)) break;
            if (v >= 0xD800 && v < 0xDC00 && pk(p, 0) == '\\' && pk(p, 1) == 'u') { p->pos += 2; if (!hex_at(p, 4, &w) || w < 0xDC00 || w > 0xDFFF) break; v = 0x10000 + ((v - 0xD800) << 10) + (w - 0xDC00); }
            goto put;
        default:
            if (isdigit((unsigned char)c) || !c) break;
            lynbuf_putc(b, c);
            return true;
    }
    fail(p, at, "This escape can't be read");
    return false;
put:
    if (!v || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) { fail(p, at, "This character can't be in text"); return false; }
    put_utf8(b, v);
    return true;
}

static Nd *text_lit(LynParser *p) {
    size_t st = p->pos;
    char q = pk(p, 0);
    LynBuf b; lynbuf_init(&b);
    for (p->pos++; pk(p, 0) != q;) {
        if (p->pos >= p->end || pk(p, 0) == '\n') { lynbuf_free(&b); return fail(p, st, "This text has no closing %c on its line", q); }
        if (pk(p, 0) == '\\') { p->pos++; if (!escape(p, &b)) { lynbuf_free(&b); return NULL; } continue; }
        lynbuf_putc(&b, pk(p, 0));
        p->pos++;
    }
    p->pos++;
    Nd *n = nd(p, N_STR, st);
    n->str = lyn_mem_text(MEM(p), b.data ? b.data : "", b.len);
    lynbuf_free(&b);
    return n;
}

static Nd *expr(LynParser *p);      /* with commas: only in for (;;) */
static Nd *assign(LynParser *p);
static Nd *statement(LynParser *p);
static Nd *block(LynParser *p);

static Nd *template_lit(LynParser *p) {
    size_t st = p->pos++;
    Nd *n = nd(p, N_TPL, st);
    LynBuf b; lynbuf_init(&b);
    while (!p->bad) {
        if (p->pos >= p->end) { lynbuf_free(&b); return fail(p, st, "This text has no closing `"); }
        char c = pk(p, 0);
        bool end = c == '`', hole = c == '$' && pk(p, 1) == '{';
        if (end || hole) {
            if (b.len) {
                Nd *t = nd(p, N_STR, p->pos);
                t->str = lyn_mem_text(MEM(p), b.data, b.len);
                lyn_nd_add(MEM(p), n, t);
                lynbuf_free(&b);
                lynbuf_init(&b);
            }
            if (end) { p->pos++; break; }
            p->pos += 2;
            Nd *x = assign(p);
            if (!x || !want(p, "}", "after the value")) break;
            lyn_nd_add(MEM(p), n, x);
            continue;
        }
        p->pos++;
        if (c == '\\') { if (!escape(p, &b)) break; }
        else lynbuf_putc(&b, c);
    }
    lynbuf_free(&b);
    n->e = p->pos;
    return p->bad ? NULL : n;
}

static Nd *number(LynParser *p) {
    size_t st = p->pos;
    char t[64];
    size_t n = 0;
    if (pk(p, 0) == '0' && (pk(p, 1) == 'x' || pk(p, 1) == 'X')) {
        p->pos += 2;
        double v = 0;
        size_t d = p->pos;
        while (isxdigit((unsigned char)pk(p, 0))) { char c = pk(p, 0); v = v * 16 + (isdigit((unsigned char)c) ? c - '0' : tolower((unsigned char)c) - 'a' + 10); p->pos++; }
        if (p->pos == d || lyn_word_char(pk(p, 0))) return fail(p, st, "This number can't be read");
        Nd *x = nd(p, N_NUM, st);
        x->num = v;
        return x;
    }
    bool dot = false, ex = false;
    while (n < sizeof(t) - 1) {
        char c = pk(p, 0);
        if (isdigit((unsigned char)c)) { }
        else if (c == '.' && !dot && !ex) dot = true;
        else if ((c == 'e' || c == 'E') && !ex && n) { ex = true; t[n++] = c; p->pos++; c = pk(p, 0); if (c != '+' && c != '-' && !isdigit((unsigned char)c)) return fail(p, st, "This number can't be read"); if (n >= sizeof(t) - 1) break; }
        else break;
        t[n++] = c;
        p->pos++;
    }
    t[n] = '\0';
    if (lyn_word_char(pk(p, 0)) || n >= sizeof(t) - 1 || (t[0] == '0' && isdigit((unsigned char)t[1]))) return fail(p, st, "This number can't be read. Write it as in 12 or 12.5");
    Nd *x = nd(p, N_NUM, st);
    x->num = strtod(t, NULL);
    return x;
}

static bool reserved(const char *w) {
    static const char *const R[] = {"if", "else", "for", "while", "do", "return", "break", "continue", "throw", "try", "catch", "finally", "switch", "case",
        "default", "const", "let", "var", "in", "of", "instanceof", "class", "function", "import", "export", "extends", "super", "yield", "with", "enum", "debugger", NULL};
    for (int i = 0; R[i]; i++) if (strcmp(R[i], w) == 0) return true;
    return false;
}

/* ( ... ) => or name => : looks ahead without reading anything in */
static bool arrow_ahead(LynParser *p) {
    ws(p);
    size_t i = p->pos;
    const char *t = T(p);
    if (pk(p, 0) == '(') { i = lyn_c_match(t, i, p->end); if (i >= p->end) return false; i++; }
    else { if (!(isalpha((unsigned char)pk(p, 0)) || pk(p, 0) == '_' || pk(p, 0) == '$')) return false; while (i < p->end && lyn_word_char(t[i])) i++; }
    i = lyn_c_space(t, i, p->end);
    return i + 1 < p->end && t[i] == '=' && t[i + 1] == '>';
}

static Nd *arrow(LynParser *p, size_t st, bool async_) {
    Nd *n = nd(p, N_ARROW, st);
    n->async_ = async_;
    ws(p);
    if (take(p, "(", NULL)) {
        while (!see(p, ")", NULL) && !p->bad) {
            size_t at = p->pos;
            const char *w = word(p);
            if (!w || reserved(w)) return fail(p, at, "Here goes the name of a value: (item, index) => ...");
            Nd *a = nd(p, N_ID, at);
            a->str = w;
            lyn_nd_add(MEM(p), n, a);
            if (see(p, "=", ">")) return fail(p, p->pos, "A value in the brackets can't have a default");
            if (!take(p, ",", NULL)) break;
        }
        if (!want(p, ")", "after the names")) return NULL;
    } else {
        size_t at = p->pos;
        Nd *a = NULL;
        const char *w = word(p);
        a = nd(p, N_ID, at);
        a->str = w;
        lyn_nd_add(MEM(p), n, a);
    }
    if (!want(p, "=>", "after the names")) return NULL;
    ws(p);
    if (pk(p, 0) == '{') n->b = block(p);
    else n->a = assign(p);
    n->e = p->pos;
    return p->bad ? NULL : n;
}

static bool args(LynParser *p, Nd *n, const char *close) {
    while (!see(p, close, NULL) && !p->bad) {
        size_t at = p->pos;
        Nd *x;
        if (take(p, "...", NULL)) { x = nd(p, N_SPREAD, at); x->a = assign(p); }
        else x = assign(p);
        if (!x || p->bad) return false;
        lyn_nd_add(MEM(p), n, x);
        if (!take(p, ",", NULL)) break;
    }
    return want(p, close, *close == ')' ? "after the values" : "after the items");
}

static Nd *object(LynParser *p) {
    size_t st = p->pos++;
    Nd *n = nd(p, N_OBJ, st);
    while (!see(p, "}", NULL) && !p->bad) {
        size_t at = p->pos;
        Nd *it = nd(p, N_PROP, at);
        if (take(p, "...", NULL)) { it->k = N_SPREAD; it->a = assign(p); }
        else if (take(p, "[", NULL)) { /* [sku]: 1 */
            it->b = assign(p);
            if (!it->b || !want(p, "]", "after the name of a value") || !want(p, ":", "after the name of a value")) return NULL;
            it->a = assign(p);
        }
        else {
            if (pk(p, 0) == '"' || pk(p, 0) == '\'') { Nd *k = text_lit(p); if (!k) return NULL; it->str = k->str; }
            else if (isdigit((unsigned char)pk(p, 0))) { size_t d = p->pos; if (!number(p)) return NULL; it->str = lyn_mem_text(MEM(p), T(p) + d, p->pos - d); }
            else { it->str = word(p); if (!it->str) return fail(p, at, "Here goes the name of a value: { name: ... }"); }
            if (take(p, ":", NULL)) it->a = assign(p);
            else { it->a = nd(p, N_ID, at); it->a->str = it->str; }
        }
        if (p->bad) return NULL;
        it->e = p->pos;
        lyn_nd_add(MEM(p), n, it);
        if (!take(p, ",", NULL)) break;
    }
    if (!want(p, "}", "at the end of { ... }")) return NULL;
    n->e = p->pos;
    return n;
}

static Nd *primary(LynParser *p) {
    ws(p);
    size_t st = p->pos;
    if (st >= p->end) return fail(p, st, "Here a value is missing");
    char c = pk(p, 0);
    if (c == '<') return lyn_parse_markup(p);
    if (c == '(') {
        p->pos++;
        Nd *x = assign(p);
        if (!x || !want(p, ")", "after the value")) return NULL;
        x->paren = true;
        return x;
    }
    if (c == '"' || c == '\'') return text_lit(p);
    if (c == '`') return template_lit(p);
    if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)pk(p, 1)))) return number(p);
    if (c == '[') { p->pos++; Nd *n = nd(p, N_ARR, st); if (!args(p, n, "]")) return NULL; n->e = p->pos; return n; }
    if (c == '{') return object(p);
    if (c == '/') {
        bool cls = false;
        for (p->pos++; p->pos < p->end && pk(p, 0) != '\n' && (cls || pk(p, 0) != '/'); p->pos++) {
            if (pk(p, 0) == '\\') p->pos++;
            else if (pk(p, 0) == '[') cls = true;
            else if (pk(p, 0) == ']') cls = false;
        }
        if (pk(p, 0) != '/') return fail(p, st, "Here a value is missing");
        for (p->pos++; isalpha((unsigned char)pk(p, 0)); p->pos++) { }
        Nd *n = nd(p, N_REGEX, st);
        n->str = lyn_mem_text(MEM(p), T(p) + st, p->pos - st);
        return n;
    }
    const char *w = word(p);
    if (!w) {
        if (c == '-' && pk(p, 1) == '>') return fail(p, st, "-> is C: work the value out above the RETURN and use its name here");
        return fail(p, st, "Here a value is expected, not %c", (unsigned char)c < 32 || (unsigned char)c > 126 ? '?' : c);
    }
    static const struct { const char *w; NdKind k; } LIT[] = {{"true", N_TRUE}, {"false", N_FALSE}, {"null", N_NULL}, {"NULL", N_NULL}, {"undefined", N_UNDEF}, {NULL, N_NULL}};
    for (int i = 0; LIT[i].w; i++) if (strcmp(LIT[i].w, w) == 0) return nd(p, LIT[i].k, st);
    if (strcmp(w, "this") == 0) return fail(p, st, "There is no `this` here: use the names of your values");
    if (strcmp(w, "function") == 0) return fail(p, st, "Write a function as (a, b) => { ... }");
    if (reserved(w)) return fail(p, st, "Here a value is expected, not %s", w);
    Nd *n = nd(p, N_ID, st);
    n->str = w;
    return n;
}

static Nd *postfix(LynParser *p, Nd *x) {
    while (x && !p->bad) {
        size_t before = p->pos;
        ws(p);
        bool opt = false;
        if (pk(p, 0) == '-' && pk(p, 1) == '>') return fail(p, p->pos, "-> is C: work the value out above `return` and use its name here");
        if (pk(p, 0) == '?' && pk(p, 1) == '.' && !isdigit((unsigned char)pk(p, 2))) { opt = true; p->pos += 2; }
        char c = pk(p, 0);
        if ((c == '.' && !opt && pk(p, 1) != '.') || (opt && c != '(' && c != '[')) {
            if (!opt) p->pos++;
            size_t at = p->pos;
            const char *w = word(p);
            if (!w) return fail(p, at, "Here goes a name: value.name");
            Nd *m = nd(p, N_MEMBER, x->s);
            m->a = x; m->str = w; m->opt = opt;
            x = m;
        } else if (c == '[') {
            p->pos++;
            Nd *i = assign(p);
            if (!i || !want(p, "]", "after the place in the list")) return NULL;
            Nd *m = nd(p, N_INDEX, x->s);
            m->a = x; m->b = i; m->opt = opt;
            x = m;
        } else if (c == '(') {
            p->pos++;
            Nd *m = nd(p, N_CALL, x->s);
            m->a = x; m->opt = opt;
            if (!args(p, m, ")")) return NULL;
            m->e = p->pos;
            x = m;
        } else if (c == '`') return fail(p, p->pos, "A tag in front of `text` isn't possible here");
        else if (((c == '+' && pk(p, 1) == '+') || (c == '-' && pk(p, 1) == '-')) && !memchr(T(p) + before, '\n', p->pos - before)) {
            p->pos += 2;
            Nd *m = nd(p, N_POST, x->s);
            m->a = x; m->op = c == '+' ? "++" : "--";
            x = m;
        } else { p->pos = before; break; }
    }
    return x;
}

static Nd *deeper(LynParser *p, Nd *(*read)(LynParser *)) {
    if (++p->depth > MAX_DEPTH) { p->depth--; return fail(p, p->pos, "This is nested too deeply"); }
    Nd *x = read(p);
    p->depth--;
    return x;
}

static Nd *unary(LynParser *p) {
    ws(p);
    size_t st = p->pos;
    static const struct { const char *t, *no; NdKind k; } U[] = {
        {"!", "=", N_NOT}, {"++", NULL, N_PRE}, {"--", NULL, N_PRE}, {"-", NULL, N_NEG}, {"+", NULL, N_POS},
        {"typeof", NULL, N_TYPEOF}, {"void", NULL, N_VOID}, {"delete", NULL, N_DELETE}, {"await", NULL, N_AWAIT}, {NULL, NULL, N_NOT}};
    if (see(p, "~", NULL)) return fail(p, st, "~ works on the bits of a number, and C and JavaScript don't agree on them: use a function on the server");
    for (int i = 0; U[i].t; i++) {
        if (!take(p, U[i].t, U[i].no)) continue;
        Nd *n = nd(p, U[i].k, st);
        n->op = U[i].t;
        n->a = deeper(p, unary);
        n->e = p->pos;
        return p->bad ? NULL : n;
    }
    if (take(p, "new", NULL)) {
        size_t at = p->pos;
        const char *w = word(p);
        if (!w) return fail(p, at, "Here goes a name: new Date()");
        Nd *n = nd(p, N_NEW, st);
        n->str = w;
        if (take(p, "(", NULL) && !args(p, n, ")")) return NULL;
        n->e = p->pos;
        return postfix(p, n);
    }
    return postfix(p, primary(p));
}

typedef struct { const char *t, *no; int level; NdKind k; } Bin;
static const Bin BIN[] = {
    {"??", "=", 1, N_NULLISH}, {"||", "=", 1, N_OR}, {"&&", "=", 2, N_AND},
    {"===", NULL, 4, N_BIN}, {"!==", NULL, 4, N_BIN}, {"==", NULL, 4, N_BIN}, {"!=", NULL, 4, N_BIN},
    {"<=", NULL, 5, N_BIN}, {">=", NULL, 5, N_BIN}, {"<", "<", 5, N_BIN}, {">", ">", 5, N_BIN}, {"instanceof", NULL, 5, N_BIN}, {"in", NULL, 5, N_BIN},
    {"+", "=+", 6, N_BIN}, {"-", "=->", 6, N_BIN}, {"**", "=", 8, N_BIN}, {"*", "=*", 7, N_BIN}, {"/", "=", 7, N_BIN}, {"%", "=", 7, N_BIN}, {NULL, NULL, 0, N_BIN}};

static Nd *binary(LynParser *p, int min) {
    if (++p->depth > MAX_DEPTH) { p->depth--; return fail(p, p->pos, "This is nested too deeply"); }
    Nd *l = unary(p);
    int chain = 0;
    while (l && !p->bad) {
        const Bin *b = NULL;
        size_t at = lyn_c_space(T(p), p->pos, p->end);
        for (int i = 0; BIN[i].t && !b; i++) if (see(p, BIN[i].t, BIN[i].no)) b = &BIN[i];
        if (!b) {
            static const char *const BITS[] = {"<<", ">>", "&", "|", "^", NULL};
            for (int i = 0; BITS[i]; i++)
                if (see(p, BITS[i], "=&|")) { p->depth--; return fail(p, at, "%s works on the bits of a number, and C and JavaScript don't agree on them: use a function on the server", BITS[i]); }
            break;
        }
        if (b->level < min) break;
        if (++chain > 5000) { p->depth--; return fail(p, at, "This expression is too long"); }
        p->pos += strlen(b->t);
        Nd *r = binary(p, b->level == 8 ? 8 : b->level + 1);
        if (!r) break;
        Nd *n = nd(p, b->k, l->s);
        if ((b->k == N_NULLISH && (l->k == N_OR || l->k == N_AND) && !l->paren) || (b->k == N_OR && l->k == N_NULLISH && !l->paren)) { p->depth--; return fail(p, at, "Put brackets around the part with ?? or ||"); }
        n->a = l; n->b = r; n->op = b->t;
        l = n;
    }
    p->depth--;
    return p->bad ? NULL : l;
}

static Nd *assign(LynParser *p) {
    if (p->bad) return NULL;
    if (++p->depth > MAX_DEPTH) { p->depth--; return fail(p, p->pos, "This is nested too deeply"); }
    ws(p);
    size_t st = p->pos;
    Nd *x = NULL;
    if (see(p, "async", NULL)) {
        size_t save = p->pos;
        p->pos += 5;
        if (arrow_ahead(p)) { x = arrow(p, st, true); p->depth--; return x; }
        p->pos = save;
    }
    if (arrow_ahead(p)) { x = arrow(p, st, false); p->depth--; return x; }
    x = binary(p, 1);
    if (x && see(p, "?", NULL)) {
        p->pos++;
        Nd *n = nd(p, N_COND, st);
        n->a = x;
        n->b = assign(p);
        if (n->b && want(p, ":", "of the condition (a ? b : c)")) n->c = assign(p);
        n->e = p->pos;
        p->depth--;
        return p->bad ? NULL : n;
    }
    static const char *const A[] = {"=", "+=", "-=", "*=", "/=", "%=", "&&=", "||=", "?\?=", "**=", NULL};
    for (int i = 0; x && A[i]; i++) {
        if (!see(p, A[i], i ? NULL : "=>")) continue;
        size_t at = p->pos;
        if (x->k != N_ID && x->k != N_MEMBER && x->k != N_INDEX) { p->depth--; return fail(p, at, "Nothing can be put into this. For a comparison use === "); }
        p->pos += strlen(A[i]);
        Nd *n = nd(p, N_ASSIGN, st);
        n->op = A[i];
        n->a = x;
        n->b = assign(p);
        n->e = p->pos;
        p->depth--;
        return p->bad ? NULL : n;
    }
    p->depth--;
    return p->bad ? NULL : x;
}

static Nd *expr(LynParser *p) {
    Nd *x = assign(p);
    if (!x || !see(p, ",", NULL)) return x;
    Nd *n = nd(p, N_SEQ, x->s);
    lyn_nd_add(MEM(p), n, x);
    while (take(p, ",", NULL) && (x = assign(p))) lyn_nd_add(MEM(p), n, x);
    n->e = p->pos;
    return p->bad ? NULL : n;
}

Nd *lyn_parse_whole_expr(LynParser *p) {
    Nd *x = assign(p);
    ws(p);
    if (x && p->pos < p->end) {
        if (pk(p, 0) == ';') return fail(p, p->pos, "One value goes here. For several steps write () => { ...; ... }");
        if (pk(p, 0) == ',') return fail(p, p->pos, "One value goes here, without a comma");
        return fail(p, p->pos, "This doesn't belong here");
    }
    return x;
}

/* ================= Statements of handlers ================= */

static bool end_of_statement(LynParser *p) {
    size_t from = p->pos;
    if (take(p, ";", NULL)) return true;
    if (p->pos >= p->end || pk(p, 0) == '}' || memchr(T(p) + from, '\n', p->pos - from)) return true;
    fail(p, p->pos, "Expected ; here");
    return false;
}

static Nd *block(LynParser *p) {
    ws(p);
    size_t st = p->pos;
    if (!want(p, "{", "here")) return NULL;
    Nd *n = nd(p, S_BLOCK, st);
    while (!see(p, "}", NULL) && !p->bad) {
        if (p->pos >= p->end) return fail(p, st, "This { has no closing }");
        Nd *x = deeper(p, statement);
        if (x) lyn_nd_add(MEM(p), n, x);
    }
    if (p->bad) return NULL;
    p->pos++;
    n->e = p->pos;
    return n;
}

static Nd *var_decl(LynParser *p, size_t st, const char *kind) {
    Nd *n = nd(p, S_VAR, st);
    n->str = kind;
    do {
        ws(p);
        size_t at = p->pos;
        if (pk(p, 0) == '{' || pk(p, 0) == '[') return fail(p, at, "Taking a value apart isn't possible here: write const x = value.x;");
        const char *w = word(p);
        if (!w || reserved(w)) return fail(p, at, "Here goes a name: const total = ...");
        Nd *v = nd(p, N_ASSIGN, at);
        v->a = nd(p, N_ID, at);
        v->a->str = w;
        if (take(p, "=", "=")) { v->b = assign(p); if (!v->b) return NULL; }
        v->e = p->pos;
        lyn_nd_add(MEM(p), n, v);
    } while (take(p, ",", NULL));
    n->e = p->pos;
    return n;
}

static Nd *statement(LynParser *p) {
    ws(p);
    size_t st = p->pos;
    if (pk(p, 0) == '{') return block(p);
    if (take(p, ";", NULL)) return nd(p, S_EMPTY, st);
    static const char *const VARS[] = {"const", "let", "var", NULL};
    for (int i = 0; VARS[i]; i++) if (take(p, VARS[i], NULL)) { Nd *n = var_decl(p, st, VARS[i]); return n && end_of_statement(p) ? n : NULL; }
    if (see(p, "if", NULL)) {
        p->pos += 2;
        Nd *n = nd(p, S_IF, st);
        if (!want(p, "(", "after if")) return NULL;
        n->a = expr(p);
        if (!want(p, ")", "after the condition")) return NULL;
        n->b = deeper(p, statement);
        if (n->b && take(p, "else", NULL)) n->c = deeper(p, statement);
        n->e = p->pos;
        return p->bad ? NULL : n;
    }
    if (take(p, "while", NULL)) {
        Nd *n = nd(p, S_WHILE, st);
        if (!want(p, "(", "after while")) return NULL;
        n->a = expr(p);
        if (!want(p, ")", "after the condition")) return NULL;
        n->b = deeper(p, statement);
        n->e = p->pos;
        return p->bad ? NULL : n;
    }
    if (take(p, "do", NULL)) {
        Nd *n = nd(p, S_DO, st);
        n->b = deeper(p, statement);
        if (!want(p, "while", "after the block") || !want(p, "(", "after while")) return NULL;
        n->a = expr(p);
        if (!want(p, ")", "after the condition")) return NULL;
        take(p, ";", NULL);
        n->e = p->pos;
        return n;
    }
    if (take(p, "for", NULL)) {
        if (!want(p, "(", "after for")) return NULL;
        ws(p);
        size_t at = p->pos;
        for (int i = 0; VARS[i]; i++) {
            if (!take(p, VARS[i], NULL)) continue;
            size_t save = p->pos;
            const char *w = word(p);
            if (w && take(p, "of", NULL)) {
                Nd *n = nd(p, S_FOROF, st);
                n->str = VARS[i];
                n->a = nd(p, N_ID, at);
                n->a->str = w;
                n->b = assign(p);
                if (!want(p, ")", "after the list")) return NULL;
                n->c = deeper(p, statement);
                n->e = p->pos;
                return p->bad ? NULL : n;
            }
            if (w && see(p, "in", NULL)) return fail(p, p->pos, "Write for (const key of Object.keys(value))");
            p->pos = save;
            Nd *n = nd(p, S_FOR, st);
            n->a = var_decl(p, at, VARS[i]);
            if (!n->a) return NULL;
            goto rest;
        rest:
            if (!want(p, ";", "in for (...; ...; ...)")) return NULL;
            if (!see(p, ";", NULL)) n->b = expr(p);
            if (!want(p, ";", "in for (...; ...; ...)")) return NULL;
            if (!see(p, ")", NULL)) n->c = expr(p);
            if (!want(p, ")", "at the end of for (...)")) return NULL;
            n->d = deeper(p, statement);
            n->e = p->pos;
            return p->bad ? NULL : n;
        }
        return fail(p, at, "Write for (let i = 0; i < n; i++) or for (const x of list)");
    }
    if (take(p, "return", NULL)) {
        Nd *n = nd(p, S_RETURN, st);
        size_t from = p->pos;
        ws(p);
        if (p->pos < p->end && pk(p, 0) != ';' && pk(p, 0) != '}' && !memchr(T(p) + from, '\n', p->pos - from)) n->a = assign(p);
        n->e = p->pos;
        return !p->bad && end_of_statement(p) ? n : NULL;
    }
    if (take(p, "break", NULL)) { Nd *n = nd(p, S_BREAK, st); return end_of_statement(p) ? n : NULL; }
    if (take(p, "continue", NULL)) { Nd *n = nd(p, S_CONTINUE, st); return end_of_statement(p) ? n : NULL; }
    if (take(p, "throw", NULL)) { Nd *n = nd(p, S_THROW, st); n->a = assign(p); n->e = p->pos; return !p->bad && end_of_statement(p) ? n : NULL; }
    if (take(p, "try", NULL)) {
        Nd *n = nd(p, S_TRY, st);
        n->a = block(p);
        if (n->a && take(p, "catch", NULL)) {
            n->n = 0;
            if (take(p, "(", NULL)) {
                size_t at = p->pos;
                n->str = word(p);
                if (!n->str) return fail(p, at, "Here goes a name: catch (err)");
                if (!want(p, ")", "after the name")) return NULL;
            }
            n->b = block(p);
        }
        if (!p->bad && take(p, "finally", NULL)) n->c = block(p);
        if (!p->bad && !n->b && !n->c) return fail(p, p->pos, "After try { } comes catch (err) { }");
        n->e = p->pos;
        return p->bad ? NULL : n;
    }
    if (take(p, "switch", NULL)) {
        Nd *n = nd(p, S_SWITCH, st);
        if (!want(p, "(", "after switch")) return NULL;
        n->a = expr(p);
        if (!want(p, ")", "after the value") || !want(p, "{", "after switch (...)")) return NULL;
        while (!see(p, "}", NULL) && !p->bad) {
            size_t at = p->pos;
            Nd *c = nd(p, S_CASE, at);
            if (take(p, "case", NULL)) c->a = assign(p);
            else if (!take(p, "default", NULL)) return fail(p, at, "Here goes case value: or default:");
            if (!want(p, ":", "after the value")) return NULL;
            while (!p->bad && !see(p, "case", NULL) && !see(p, "default", NULL) && !see(p, "}", NULL)) {
                if (p->pos >= p->end) return fail(p, st, "This switch has no closing }");
                Nd *x = deeper(p, statement);
                if (x) lyn_nd_add(MEM(p), c, x);
            }
            lyn_nd_add(MEM(p), n, c);
        }
        if (!want(p, "}", "at the end of switch")) return NULL;
        n->e = p->pos;
        return n;
    }
    if (see(p, "function", NULL)) return fail(p, st, "Write a function as const name = (a, b) => { ... }, or as fn name(a, b) { ... } outside the handler");
    Nd *n = nd(p, S_EXPR, st);
    n->a = expr(p);
    n->e = p->pos;
    return !p->bad && end_of_statement(p) ? n : NULL;
}

Nd *lyn_parse_whole_body(LynParser *p) {
    Nd *n = nd(p, S_BLOCK, p->pos);
    for (;;) {
        ws(p);
        if (p->bad || p->pos >= p->end) break;
        if (pk(p, 0) == '}') return fail(p, p->pos, "This } is one too many");
        Nd *x = statement(p);
        if (x) lyn_nd_add(MEM(p), n, x);
    }
    n->e = p->pos;
    return p->bad ? NULL : n;
}

/* ================= Markup ================= */

static const struct { const char *name; unsigned code; } ENT[] = {
    {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 160}, {"iexcl", 161}, {"cent", 162}, {"pound", 163}, {"yen", 165},
    {"sect", 167}, {"copy", 169}, {"laquo", 171}, {"reg", 174}, {"deg", 176}, {"plusmn", 177}, {"sup2", 178}, {"sup3", 179}, {"micro", 181}, {"para", 182},
    {"middot", 183}, {"raquo", 187}, {"frac14", 188}, {"frac12", 189}, {"frac34", 190}, {"iquest", 191}, {"times", 215}, {"divide", 247}, {"ndash", 8211}, {"mdash", 8212},
    {"lsquo", 8216}, {"rsquo", 8217}, {"sbquo", 8218}, {"ldquo", 8220}, {"rdquo", 8221}, {"bdquo", 8222}, {"bull", 8226}, {"hellip", 8230}, {"prime", 8242}, {"euro", 8364},
    {"trade", 8482}, {"larr", 8592}, {"uarr", 8593}, {"rarr", 8594}, {"darr", 8595}, {"harr", 8596}, {"minus", 8722}, {"infin", 8734}, {"asymp", 8776}, {"ne", 8800},
    {"le", 8804}, {"ge", 8805}, {"check", 10003}, {"ensp", 8194}, {"emsp", 8195}, {"thinsp", 8201}, {"zwnj", 8204}, {"zwj", 8205}, {"shy", 173}, {NULL, 0}};

/* &amp; and the like become their character; an & that starts nothing stays */
static bool entities(LynParser *p, size_t from, size_t to, LynBuf *b) {
    const char *t = T(p);
    for (size_t i = from; i < to; i++) {
        if (t[i] == '\0') { fail(p, i, "There is a character here that can't be in markup"); return false; }
        if (t[i] != '&') { lynbuf_putc(b, t[i]); continue; }
        size_t j = i + 1;
        while (j < to && j - i < 12 && (isalnum((unsigned char)t[j]) || t[j] == '#')) j++;
        if (j >= to || t[j] != ';' || j == i + 1) { lynbuf_putc(b, '&'); continue; }
        char name[16];
        snprintf(name, sizeof(name), "%.*s", (int)(j - i - 1), t + i + 1);
        unsigned long c = 0;
        char *end = NULL;
        if (name[0] == '#') { c = name[1] == 'x' || name[1] == 'X' ? strtoul(name + 2, &end, 16) : strtoul(name + 1, &end, 10); if (*end || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) c = 0; }
        else for (int k = 0; ENT[k].name; k++) if (strcmp(ENT[k].name, name) == 0) c = ENT[k].code;
        if (!c) { fail(p, i, "&%s; isn't known here. Write the character itself", name); return false; }
        put_utf8(b, c);
        i = j;
    }
    return true;
}

/* Text between tags: the line ends and the white space around them go, as in JSX everywhere */
static Nd *markup_text(LynParser *p, size_t from, size_t to) {
    const char *t = T(p);
    LynBuf out; lynbuf_init(&out);
    size_t ls = from;
    bool first = true, any = false;
    while (ls <= to) {
        size_t le = ls;
        while (le < to && t[le] != '\n') le++;
        bool last = le >= to;
        size_t a = ls, b = le;
        if (!first) while (a < b && isspace((unsigned char)t[a])) a++;
        if (!last) while (b > a && isspace((unsigned char)t[b - 1])) b--;
        if (b > a) {
            if (any) lynbuf_putc(&out, ' ');
            if (!entities(p, a, b, &out)) { lynbuf_free(&out); return NULL; }
            any = true;
        }
        first = false;
        if (last) break;
        ls = le + 1;
    }
    Nd *n = NULL;
    if (out.len) {
        n = lyn_nd(MEM(p), N_TEXT, from, to);
        n->str = lyn_mem_text(MEM(p), out.data, out.len);
    }
    lynbuf_free(&out);
    return n;
}

static const char *tag_name(LynParser *p) {
    size_t st = p->pos;
    while (lyn_word_char(pk(p, 0)) || (p->pos > st && (pk(p, 0) == '-' || pk(p, 0) == ':' || pk(p, 0) == '.'))) p->pos++;
    return lyn_mem_text(MEM(p), T(p) + st, p->pos - st);
}

/* At '{': the braces with a value in them; *empty when there is only a comment */
static Nd *braces(LynParser *p, bool *empty) {
    size_t st = p->pos++;
    ws(p);
    *empty = pk(p, 0) == '}' && p->pos < p->end;
    if (*empty) { p->pos++; return NULL; }
    if (p->pos >= p->end) return fail(p, st, "This { has no closing }");
    Nd *x = assign(p);
    if (!x) return NULL;
    ws(p);
    if (pk(p, 0) == ';') return fail(p, p->pos, "One value goes here. For several steps write () => { ...; ... }");
    if (pk(p, 0) != '}') return fail(p, p->pos < p->end ? p->pos : st, p->pos < p->end ? "This doesn't belong here: expected }" : "This { has no closing }");
    p->pos++;
    return x;
}

static bool attributes(LynParser *p, Nd *n) {
    bool comp = isupper((unsigned char)n->str[0]);
    for (;;) {
        ws(p);
        size_t at = p->pos;
        char c = pk(p, 0);
        if (p->pos >= p->end) { fail(p, n->s, "The tag <%s has no closing >", n->str); return false; }
        if (c == '>' || (c == '/' && pk(p, 1) == '>')) return true;
        if (c == '{') { fail(p, at, "Write the attributes one by one: name={value}"); return false; }
        const char *name = tag_name(p);
        if (!*name) { fail(p, at, "This doesn't belong in the tag <%s>", n->str); return false; }
        Nd *a = lyn_nd(MEM(p), N_ATTR, at, p->pos);
        a->str = strcmp(name, "className") == 0 ? "class" : strcmp(name, "htmlFor") == 0 ? "for" : name;
        if (strncmp(name, "on", 2) == 0 && islower((unsigned char)name[2]) && !comp) {
            static const char *const EV[] = {"onclick", "oninput", "onchange", "onsubmit", "onkeydown", "onkeyup", "onkeypress", "onload", "onerror", "onfocus", "onblur", "onmouseover", NULL};
            bool known = false;
            for (int i = 0; EV[i]; i++) known = known || lyn_strcasecmp(EV[i], name) == 0;
            if (known || true) { fail(p, at, "%s is an event of HTML, which runs text as code. Write on%c%s={() => ...}", name, toupper((unsigned char)name[2]), name + 3); return false; }
        }
        if (!comp && lyn_strcasecmp(name, "srcdoc") == 0) { fail(p, at, "srcdoc isn't possible: it is a whole page inside an attribute"); return false; }
        for (int i = 0; i < n->nattr; i++) if (strcmp(n->attr[i]->str, a->str) == 0) { fail(p, at, "The attribute %s is here twice", a->str); return false; }
        size_t save = p->pos;
        ws(p);
        if (pk(p, 0) != '=') p->pos = save;
        else {
            p->pos++;
            ws(p);
            char q = pk(p, 0);
            size_t vs = p->pos + 1;
            if (q == '"' || q == '\'') {
                for (p->pos++; p->pos < p->end && pk(p, 0) != q; p->pos++) { }
                if (p->pos >= p->end) { fail(p, vs - 1, "The value of %s has no closing %c", name, q); return false; }
                LynBuf b; lynbuf_init(&b);
                bool ok = entities(p, vs, p->pos, &b);
                a->a = lyn_nd(MEM(p), N_STR, vs, p->pos);
                a->a->str = lyn_mem_text(MEM(p), b.data ? b.data : "", b.len);
                lynbuf_free(&b);
                if (!ok) return false;
                p->pos++;
            } else if (q == '{') {
                bool empty = false;
                a->a = braces(p, &empty);
                if (empty) fail(p, vs - 1, "%s has no value", name);
                if (!a->a) return false;
            } else { fail(p, p->pos, "The value of %s goes in \"...\" or {...}", name); return false; }
        }
        a->e = p->pos;
        add(MEM(p), &n->attr, &n->nattr, &n->cattr, a);
    }
}

static bool children(LynParser *p, Nd *n) {
    const char *t = T(p);
    size_t ts = p->pos;
    const char *what = n->k == N_FRAG ? "" : n->str;
    bool raw = strcmp(what, "script") == 0 || strcmp(what, "style") == 0;
    for (;;) {
        while (p->pos < p->end && pk(p, 0) != '<' && pk(p, 0) != '{' && (raw || pk(p, 0) != '}')) p->pos++;
        if (p->pos < p->end && pk(p, 0) == '}') { fail(p, p->pos, "A } in text is written as {\"}\"}"); return false; }
        if (p->pos > ts) {
            Nd *x = markup_text(p, ts, p->pos);
            if (p->bad) return false;
            if (x) lyn_nd_add(MEM(p), n, x);
        }
        if (p->pos >= p->end) { fail(p, n->s, "<%s> has no closing </%s>", what, what); return false; }
        size_t at = p->pos;
        if (pk(p, 0) == '{') {
            bool empty = false;
            Nd *x = braces(p, &empty);
            if (p->bad) return false;
            if (x) {
                Nd *h = lyn_nd(MEM(p), N_HOLE, at, p->pos);
                h->a = x;
                lyn_nd_add(MEM(p), n, h);
            }
        } else if (pk(p, 1) == '/') {
            p->pos += 2;
            const char *name = tag_name(p);
            ws(p);
            if (pk(p, 0) != '>') { fail(p, at, "This closing tag has no >"); return false; }
            if (strcmp(name, what) != 0) { fail(p, at, "</%s> stands here, and <%s> of line %d is still open", name, what, lyn_src_line(p->src, n->s)); return false; }
            p->pos++;
            return true;
        } else if (p->end - p->pos >= 4 && memcmp(t + p->pos, "<!--", 4) == 0) {
            for (p->pos += 4; p->pos + 2 < p->end && memcmp(t + p->pos, "-->", 3) != 0; p->pos++) { }
            if (p->pos + 2 >= p->end) { fail(p, at, "This comment has no closing -->"); return false; }
            p->pos += 3;
        } else if (isalpha((unsigned char)pk(p, 1)) || pk(p, 1) == '>' || pk(p, 1) == '_') {
            Nd *x = deeper(p, lyn_parse_markup);
            if (!x) return false;
            lyn_nd_add(MEM(p), n, x);
        } else { fail(p, at, "A < in text is written as &lt;"); return false; }
        ts = p->pos;
    }
}

Nd *lyn_parse_markup(LynParser *p) {
    if (p->bad) return NULL;
    size_t st = p->pos;
    if (pk(p, 0) != '<') return fail(p, st, "Markup starts with <");
    p->pos++;
    Nd *n = lyn_nd(MEM(p), N_JSX, st, st);
    if (pk(p, 0) == '>') { p->pos++; n->k = N_FRAG; if (!children(p, n)) return NULL; n->e = p->pos; return n; }
    n->str = tag_name(p);
    if (!*n->str) return fail(p, st, "Here goes the name of a tag");
    if (!attributes(p, n)) return NULL;
    bool comp = isupper((unsigned char)n->str[0]);
    if (pk(p, 0) == '/') { p->pos += 2; n->e = p->pos; return n; }
    p->pos++;
    if (!comp && lyn_is_void_element(n->str)) { n->e = p->pos; return n; }
    if (!children(p, n)) return NULL;
    n->e = p->pos;
    return n;
}
