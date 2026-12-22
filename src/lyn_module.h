#ifndef LYN_MODULE_H
#define LYN_MODULE_H

/* What the compiler knows about the .lync files of an app while it works. lyn_compiler.c reads the files, the
 * annotations and the names; lyn_component.c turns the body of one component into C and browser code. */

#include "lyn_parse.h"

typedef struct { const char *type, *name; } LynParam;

/* A function of C, from a .lync file, a header of the app or a header of Lyn */
typedef struct {
    const char *name, *ret;
    LynParam   *params;
    int         nparams;
    bool        varargs, sdk;
} LynProto;

struct LynModule;
typedef struct {
    enum { D_RAW, D_FN, D_COMP } kind;
    size_t      s, e;             /* the whole text */
    size_t      name_at, body;    /* body: position of { */
    const char *name;             /* as written */
    const char *qname;            /* with its namespace: shop.cart.add */
    const char *cname;            /* in the generated C */
    const char *wire;             /* what the browser calls it */
    bool        is_static;
    bool        reactive;         /* components: has state or events */
    bool        called;           /* functions: browser code calls it */
    bool        guarded;          /* says who may call it */
    LynProto    proto;
    LynVal     *anns;
    LynVal     *callers;          /* functions: the components that call it from the browser, or NULL */
    const char *doc;              /* the first line of the comment above it, or "" */
} LynDecl;

typedef struct LynModule {
    LynSrc       src;
    const char  *ns;              /* "" without @Namespace */
    const char **uses;
    int          nuses;
    size_t      *use_at;
    LynVal      *anns;            /* of the file */
    LynDecl     *d;
    int          nd;
    size_t       after_includes;
    struct LynProject *pr;
} LynModule;

typedef struct LynProject {
    LynModule *m;
    int        n;
    LynMem    *mem;
    LynProto  *protos;
    int        nprotos, cprotos;
    LynVal    *seen;              /* header path -> true */
    bool       alone;             /* one file without its app: what other files have isn't known */
} LynProject;

/* C code and browser code of one component */
typedef struct {
    char *c;
    char *js;                     /* "" for a component without interactive parts */
    bool  blocks, context, server, live;
} LynCompOut;

bool lyn_compile_component(LynModule *m, LynDecl *d, LynCompOut *out);
/* Has the component state or events? Looks only at its text. */
bool lyn_component_reacts(LynModule *m, const LynDecl *d);
/* For the component graph of Studio: { props, renders, hooks: [{key, variable, default}], server: [{key, access}],
 * assigned: {name: true} }. Markup that can't be read is reported into errors. */
LynVal *lyn_component_graph(LynModule *m, LynDecl *d, LynVal *errors);
/* [{key, access}] of context_get_val / context_set_val in [s, e) of the file */
LynVal *lyn_server_context_uses(LynModule *m, size_t s, size_t e);

const LynProto *lyn_find_proto(const LynProject *p, const char *name);
/* The component or function a name means in this file; NULL: none (unless quiet an error is reported, with a hint) */
LynDecl *lyn_find_decl(LynModule *m, const char *name, bool comp, size_t pos, bool quiet);
char    *lyn_arg_from_val(LynMem **mem, const char *ctype, const char *val);   /* C text that turns a LynVal * into ctype, or NULL */

#endif
