#ifndef LYN_PARSE_H
#define LYN_PARSE_H

/* Reads what stands between the braces of markup and in event handlers: markup itself, and the part of
 * JavaScript that Lyn takes. Everything comes back as a tree of Nd; the C code around it is read by
 * lyn_compiler.c and lyn_component.c. Positions count in the file. */

#include "lyn_val.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    /* values */
    N_NUM, N_STR, N_TPL, N_ID, N_TRUE, N_FALSE, N_NULL, N_UNDEF, N_REGEX, N_ARR, N_OBJ, N_PROP, N_SPREAD,
    N_MEMBER, N_INDEX, N_CALL, N_NEW, N_NOT, N_NEG, N_POS, N_TYPEOF, N_VOID, N_DELETE, N_AWAIT, N_PRE, N_POST,
    N_BIN, N_AND, N_OR, N_NULLISH, N_COND, N_ASSIGN, N_ARROW, N_SEQ,
    /* C that only the server works out: str is its text, num its number */
    N_SERVER,
    /* a C conversion: str is int, double, str or bool */
    N_CAST,
    /* markup */
    N_JSX, N_FRAG, N_TEXT, N_HOLE, N_ATTR,
    /* statements of a handler */
    S_BLOCK, S_VAR, S_IF, S_FOR, S_FOROF, S_WHILE, S_DO, S_RETURN, S_BREAK, S_CONTINUE, S_THROW, S_TRY, S_EXPR, S_SWITCH, S_CASE, S_EMPTY
} NdKind;

typedef struct Nd Nd;
struct Nd {
    NdKind      k;
    size_t      s, e;      /* where it stands */
    const char *str;       /* name, text, tag, attribute */
    const char *op;        /* operator */
    double      num;
    Nd         *a, *b, *c, *d;
    Nd        **v;         /* items, arguments, children, parameters */
    int         n, cap;
    Nd        **attr;      /* markup: attributes */
    int         nattr, cattr;
    void       *var;       /* N_ID: what the name means (lyn_component.c) */
    int         id;        /* markup: number of the place in the page */
    int         mode;      /* markup: how the place is drawn */
    int         fl;        /* what it reads and holds (lyn_component.c) */
    uint64_t    loc;       /* names of arrow functions around it that it reads, one bit for each level */
    const char *tmp;       /* C variable that holds it */
    bool        opt;       /* a?.b */
    bool        async_, paren;
};

/* Memory of one compilation: all of it goes at the end */
typedef struct LynMem { struct LynMem *next; size_t used, size; char data[]; } LynMem;
void *lyn_mem(LynMem **m, size_t n);
char *lyn_mem_text(LynMem **m, const char *s, size_t n);
void  lyn_mem_free(LynMem **m);

typedef struct {
    const char *path;
    const char *text;
    size_t      len;
    LynVal     *errors;    /* array of { file, line, col, code, message } */
    LynMem    **mem;
} LynSrc;

int  lyn_src_line(const LynSrc *s, size_t pos);
void lyn_src_verror(const LynSrc *s, size_t pos, const char *code, const char *fmt, va_list ap);
void lyn_src_error(const LynSrc *s, size_t pos, const char *code, const char *fmt, ...);

typedef struct {
    const LynSrc *src;
    size_t        pos, end;
    int           depth;
    bool          quiet;
    bool          bad;     /* something couldn't be read; reading has stopped */
} LynParser;

Nd *lyn_nd(LynMem **m, NdKind k, size_t s, size_t e);
void lyn_nd_add(LynMem **m, Nd *n, Nd *item);

/* Each gives NULL after an error (already reported). Whole: up to `end`, nothing may follow. */
Nd *lyn_parse_markup(LynParser *p);               /* at '<': one element */
Nd *lyn_parse_whole_expr(LynParser *p);
Nd *lyn_parse_whole_body(LynParser *p);           /* statements of a handler */

/* C text: strings, characters and comments are skipped. All give a position <= end. */
size_t lyn_c_skip(const char *t, size_t i, size_t end);          /* behind a string/char/comment at i, or i */
size_t lyn_c_space(const char *t, size_t i, size_t end);         /* behind white space and comments */
size_t lyn_c_match(const char *t, size_t i, size_t end);         /* at ( [ {: its partner, or end */
/* As lyn_c_match at '{', with markup inside: text like "don't" and {'`'} are no strings of C there */
size_t lyn_markup_match(const LynSrc *s, size_t i, size_t end);
bool   lyn_starts_markup(const char *t, size_t i, size_t end, size_t from);   /* is the < at i the start of a tag? */

int         lyn_edit_distance(const char *a, const char *b);
const char *lyn_nearest(const char *word, const char *const *names, size_t n);
bool        lyn_word_char(char c);

#endif
