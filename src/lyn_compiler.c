/* A .lync file is C with markup in the components. This file reads what stands outside of the bodies: functions,
 * components, annotations (// @Auth), namespaces; it finds out what each name means across the files of an app,
 * and writes the C file. Components are the work of lyn_component.c. The C compiler gets the lines of the .lync
 * file through #line, so its messages point there. */
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE /* realpath, in glibc */
#define _POSIX_C_SOURCE 200809L
#include "lyn_compiler.h"
#include "lyn_sandbox.h"
#include "lyn_cron.h"
#include "lyn_html.h"
#include "lyn_module.h"
#include "lyn_project.h"
#include "lyn_runtime_files.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* ================= The C compiler ================= */

const char *lyn_cc_bin(void) {
    const char *env = getenv("LYN_CC");
    if (env && *env) return env;
    env = getenv("CC");
    if (env && *env) return env;
    return "cc";
}

/* Without a shell in between; everything it says goes to out */
static const char *g_reads_only;
void lyn_cc_reads_only(const char *dir) { g_reads_only = dir; }

bool lyn_run_cc(char *const argv[], LynBuf *out) {
    int fd[2];
    if (pipe(fd) != 0) return false;
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return false; }
    if (pid == 0) {
        setenv("LC_ALL", "C", 1);
        close(fd[0]);
        dup2(fd[1], STDOUT_FILENO);
        dup2(fd[1], STDERR_FILENO);
        close(fd[1]);
        char why[300] = "";
        if (g_reads_only && !lyn_sandbox_compiler(g_reads_only, argv[0], why, sizeof(why))) {
            fprintf(stderr, "The compiler wasn't started: it can't be kept from other files (%s)\n", why);
            _exit(127);
        }
        execvp(argv[0], argv);
        fprintf(stderr, "%s can't be started. Install a C compiler, or name one in LYN_CC\n", argv[0]);
        _exit(127);
    }
    close(fd[1]);
    char buf[4096];
    ssize_t n;
    while ((n = read(fd[0], buf, sizeof(buf))) > 0 || (n < 0 && errno == EINTR)) if (n > 0 && out) lynbuf_append(out, buf, (size_t)n);
    close(fd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* ================= Annotations ================= */

enum { A_COMP = 1, A_FN = 2, A_FILE = 4 };
typedef struct {
    const char *name;
    int         on, min, max;   /* values in brackets */
    char        arg;            /* 's' text, 'i' whole numbers above 0, 'e' GET, "/path" */
    const char *keys;           /* key="text" that it takes, between blanks */
    const char *example;
} AnnSpec;

static const AnnSpec ANN[] = {
    {"Namespace", A_FILE, 1, 1, 's', NULL, "@Namespace(\"shop.products\")"},
    {"Use", A_FILE, 1, 1, 's', NULL, "@Use(\"shop.components.DeliveryQuote\")"},
    {"Route", A_COMP, 1, 1, 's', NULL, "@Route(\"/products/{sku}\")"},
    {"Layout", A_COMP, 0, 0, 0, NULL, "@Layout"},
    {"NoLayout", A_COMP, 0, 0, 0, NULL, "@NoLayout"},
    {"NotFound", A_COMP, 0, 0, 0, NULL, "@NotFound"},
    {"Public", A_FN, 0, 0, 0, NULL, "@Public"},
    {"Auth", A_COMP | A_FN, 0, 16, 's', NULL, "@Auth or @Auth(\"admin\")"},
    {"Permission", A_COMP | A_FN, 1, 1, 's', " group label ", "@Permission(\"loans.approve\")"},
    {"RateLimit", A_COMP | A_FN, 2, 2, 'i', NULL, "@RateLimit(10, 60): 10 times in 60 seconds"},
    {"Rpc", A_FN, 1, 1, 's', NULL, "@Rpc(\"signIn\")"},
    {"Admin", A_FN, 0, 0, 0, " group type renderer kind title label description icon order groupOrder confirm danger submitLabel ability columns fields autoLoad hidden ", "@Admin(title=\"Members\", type=\"table\", group=\"People\")"},
    {"Scheduled", A_FN, 1, 1, 's', NULL, "@Scheduled(\"30 8 * * 1-5\")"},
    {"Job", A_FN, 1, 1, 's', NULL, "@Job(\"send_digest\")"},
    {"Service", A_FN, 0, 1, 's', NULL, "@Service"},
    {"Endpoint", A_FN, 2, 2, 'e', NULL, "@Endpoint(\"GET\", \"/api/health\")"},
    {"Init", A_FN, 0, 0, 0, NULL, "@Init"},
    {NULL, 0, 0, 0, 0, NULL, NULL}};

static const AnnSpec *ann_spec(const char *name) {
    for (int i = 0; ANN[i].name; i++) if (strcmp(ANN[i].name, name) == 0) return &ANN[i];
    return NULL;
}

static const char *ann_near(const char *name) {
    static const char *const other[][2] = {
        {"Server", "Public, @Auth or @Permission"}, {"Guard", "Auth"}, {"Authenticated", "Auth"}, {"Login", "Auth"},
        {"Role", "Auth"}, {"Roles", "Auth"}, {"Can", "Permission"}, {"Throttle", "RateLimit"}, {"Middleware", "Auth or @Permission"},
        {"Cron", "Scheduled"}, {NULL, NULL}};
    for (int i = 0; other[i][0]; i++) if (lyn_strcasecmp(other[i][0], name) == 0) return other[i][1];
    const char *best = NULL;
    int d = strlen(name) <= 4 ? 2 : 3;
    for (int i = 0; ANN[i].name; i++) {
        int x = lyn_edit_distance(name, ANN[i].name);
        if (x < d) { d = x; best = ANN[i].name; }
    }
    return best;
}

/* words of documentation comments, which aren't ours */
static bool doc_word(const char *w) {
    static const char *const D[] = {"param", "return", "returns", "brief", "file", "note", "see", "todo", "author", "since", "deprecated", "example", "code", "endcode", "link", "version", "date", "warning", "details", NULL};
    for (int i = 0; D[i]; i++) if (strcmp(D[i], w) == 0) return true;
    return false;
}

static bool name_at(const char *t, size_t i, size_t e, char *out, size_t cap) {
    if (t[i] != '@' || (i && (lyn_word_char(t[i - 1]) || t[i - 1] == '.'))) return false;
    size_t j = i + 1;
    while (j < e && t[j] == ' ') j++;
    size_t st = j;
    while (j < e && lyn_word_char(t[j])) j++;
    if (j == st || j - st >= cap || (j + 1 < e && t[j] == '.' && isalpha((unsigned char)t[j + 1]))) return false;
    memcpy(out, t + st, j - st);
    out[j - st] = '\0';
    return true;
}

typedef struct { const LynSrc *s; size_t p, e; } Cur;
static void ws(Cur *c) { while (c->p < c->e && isspace((unsigned char)c->s->text[c->p])) c->p++; }
static char at(Cur *c) { return c->p < c->e ? c->s->text[c->p] : '\0'; }

static LynVal *ann_value(Cur *c, bool *quoted) {
    ws(c);
    *quoted = at(c) == '"' || at(c) == '\'';
    size_t st = c->p;
    if (*quoted) {
        char q = at(c);
        st = ++c->p;
        while (c->p < c->e && at(c) != q) c->p++;
        if (at(c) != q) return NULL;
        return lyn_strn(c->s->text + st, c->p++ - st);
    }
    while (c->p < c->e && (lyn_word_char(at(c)) || at(c) == '-')) c->p++;
    if (c->p == st) return NULL;
    char *w = lyn_strndup(c->s->text + st, c->p - st), *end;
    long long n = strtoll(w, &end, 10);
    LynVal *v = !*end && strlen(w) < 18 ? lyn_int(n) : strcmp(w, "true") == 0 || strcmp(w, "false") == 0 ? lyn_bool(*w == 't') : lyn_str(w);
    free(w);
    return v;
}

static LynVal *ann_args(Cur *c, const AnnSpec *a, char *why, size_t cap) {
    LynVal *val = lyn_obj(), *args = lyn_arr();
    lyn_obj_set(val, "_args", args);
    c->p++;
    ws(c);
    while (at(c) && at(c) != ')') {
        size_t st = c->p, e = st;
        while (e < c->e && lyn_word_char(c->s->text[e])) e++;
        size_t eq = e;
        while (eq < c->e && c->s->text[eq] == ' ') eq++;
        bool quoted;
        if (e > st && eq < c->e && c->s->text[eq] == '=') {
            char k[40], look[44];
            snprintf(k, sizeof(k), "%.*s", (int)(e - st < 38 ? e - st : 38), c->s->text + st);
            snprintf(look, sizeof(look), " %s ", k);
            if (!a->keys || !strstr(a->keys, look)) { snprintf(why, cap, "it has no %s=", k); goto bad; }
            if (lyn_obj_has(val, k)) { snprintf(why, cap, "%s= is here twice", k); goto bad; }
            c->p = eq + 1;
            LynVal *v = ann_value(c, &quoted);
            bool num = strcmp(k, "order") == 0 || strcmp(k, "groupOrder") == 0;
            bool yes = strcmp(k, "danger") == 0 || strcmp(k, "autoLoad") == 0 || strcmp(k, "hidden") == 0;
            if (!v || (num ? v->type != LYN_INT : yes ? v->type != LYN_BOOL : !quoted)) { lyn_free(v); snprintf(why, cap, num ? "%s= takes a whole number" : yes ? "%s= takes true or false" : "%s= takes text in quotes", k); goto bad; }
            if (strcmp(k, "type") == 0 || strcmp(k, "renderer") == 0 || strcmp(k, "kind") == 0) {
                static const char *const R[] = {"stats", "table", "chart", "log", "detail", "form", "action", "import", "custom", "cards", "timeline", "kv", "json", "markdown", "html", NULL};
                bool ok = false;
                for (int i = 0; R[i]; i++) ok = ok || strcmp(R[i], lyn_as_str(v, "")) == 0;
                if (!ok) { snprintf(why, cap, "there is no %s \"%s\"", k, lyn_as_str(v, "")); lyn_free(v); goto bad; }
            }
            if (strcmp(k, "fields") == 0) { /* fields='{"role": {"options": ["admin", "member"]}}' */
                LynVal *f = lyn_json_parse(lyn_as_str(v, ""), NULL, 0);
                bool ok = f && f->type == LYN_OBJ;
                for (size_t i = 0; ok && i < f->u.o.len; i++) ok = f->u.o.entries[i].val->type == LYN_OBJ;
                lyn_free(v);
                if (!ok) { lyn_free(f); snprintf(why, cap, "fields= takes JSON in single quotes: fields='{\"role\": {\"label\": \"Role\"}}'"); goto bad; }
                v = f;
            }
            lyn_obj_set(val, k, v);
        } else {
            LynVal *v = ann_value(c, &quoted);
            bool ok = v && (a->arg == 'i' ? v->type == LYN_INT && v->u.i > 0 && v->u.i < 1000000000 : v->type == LYN_STR && v->u.s.len > 0 && (quoted || a->arg == 'e'));
            if (!ok) { lyn_free(v); snprintf(why, cap, !a->max ? "it takes no such value" : a->arg == 'i' ? "it takes whole numbers above 0" : "its value isn't text in quotes"); goto bad; }
            lyn_arr_push(args, v);
        }
        ws(c);
        if (at(c) != ',') break;
        c->p++;
        ws(c);
    }
    if (at(c) != ')') { snprintf(why, cap, "the closing bracket is missing"); goto bad; }
    c->p++;
    int n = (int)lyn_arr_len(args);
    if (n < a->min || n > a->max) { snprintf(why, cap, "it takes %d value%s", a->min, a->min == 1 ? "" : "s"); goto bad; }
    const char *a0 = lyn_as_str(lyn_arr_get(args, 0), "");
    if (a->arg == 'e') {
        static const char *const M[] = {"GET", "POST", "PUT", "PATCH", "DELETE", NULL};
        bool ok = false;
        for (int i = 0; M[i]; i++) ok = ok || strcmp(M[i], a0) == 0;
        if (!ok || lyn_as_str(lyn_arr_get(args, 1), "")[0] != '/') { snprintf(why, cap, "it takes a method and a path that starts with /"); goto bad; }
    }
    if (strcmp(a->name, "Route") == 0 && *a0 != '/') { snprintf(why, cap, "the path starts with /"); goto bad; }
    if ((strcmp(a->name, "Namespace") == 0 || strcmp(a->name, "Use") == 0)) {
        bool ok = !isdigit((unsigned char)*a0) && *a0 != '.';
        for (const char *p = a0; *p; p++) ok = ok && ((lyn_word_char(*p) && *p != '$') || (*p == '.' && lyn_word_char(p[1]) && !isdigit((unsigned char)p[1])));
        if (!ok) { snprintf(why, cap, "a namespace is words with points between them"); goto bad; }
    }
    return val;
bad:
    lyn_free(val);
    return NULL;
}

/* Annotations between other words: they do nothing, and a page that lost its @Auth would be open */
static void annotations_in_text(const LynSrc *src, size_t s, size_t e) {
    char name[64];
    for (size_t i = s; i < e; i++) {
        if (!name_at(src->text, i, e, name, sizeof(name)) || doc_word(name)) continue;
        if (ann_spec(name)) { lyn_src_error(src, i, "ANNOTATION", "@%s in the middle of a comment does nothing. Put it in a comment of its own (// @%s), or write it without the @", name, name); return; }
    }
}

/* The text of one comment. into: what the annotations are for. */
static void read_annotations(LynModule *m, size_t s, size_t e, bool file_level, LynVal *into) {
    const LynSrc *src = &m->src;
    Cur c = {src, s, e};
    while (c.p < c.e && (at(&c) == '*' || at(&c) == '/' || isspace((unsigned char)at(&c)))) c.p++;
    char name[64];
    if (at(&c) != '@') {
        annotations_in_text(src, s, e);
        return;
    }
    while (at(&c) == '@') {
        size_t pos = c.p;
        if (!name_at(src->text, c.p, e, name, sizeof(name))) { lyn_src_error(src, pos, "ANNOTATION", "This annotation can't be read. Write it as // @Name or // @Name(\"value\")"); return; }
        if (doc_word(name)) { annotations_in_text(src, pos, e); return; } /* @brief ... and what else is in it */
        c.p++;
        if (at(&c) == ' ') { lyn_src_error(src, pos, "ANNOTATION", "Write @%s without a space after the @", name); return; }
        c.p += strlen(name);
        const AnnSpec *a = ann_spec(name);
        if (!a) {
            const char *near = ann_near(name);
            lyn_src_error(src, pos, "ANNOTATION", "There is no annotation @%s%s%s%s", name, near ? ". Did you mean @" : "", near ? near : "", near ? "?" : "");
            return;
        }
        size_t save = c.p;
        ws(&c);
        char why[200] = "";
        LynVal *val = NULL;
        if (at(&c) == '(') { if (a->max || a->keys) val = ann_args(&c, a, why, sizeof(why)); else snprintf(why, sizeof(why), "it takes no values"); }
        else {
            c.p = save;
            if (a->min) snprintf(why, sizeof(why), "it needs a value");
            else { val = lyn_obj(); lyn_obj_set(val, "_args", lyn_arr()); }
        }
        if (!val) { lyn_src_error(src, pos, "ANNOTATION", "@%s: %s. Example: %s", name, why, a->example); return; }
        if (!into) { lyn_src_error(src, pos, "ANNOTATION", "@%s does nothing here. It goes in a comment above the function it is for", name); lyn_free(val); return; }
        lyn_obj_set_int(val, "_pos", (int64_t)pos);
        if (a->on == A_FILE) {
            if (!file_level) { lyn_src_error(src, pos, "ANNOTATION", "@%s is for the whole file: put it above the first function", name); lyn_free(val); return; }
            if (strcmp(name, "Use") == 0) {
                const char **u = (const char **)lyn_mem(src->mem, (size_t)(m->nuses + 1) * sizeof(char *));
                size_t *w = (size_t *)lyn_mem(src->mem, (size_t)(m->nuses + 1) * sizeof(size_t));
                if (m->nuses) { memcpy(u, m->uses, (size_t)m->nuses * sizeof(char *)); memcpy(w, m->use_at, (size_t)m->nuses * sizeof(size_t)); }
                const char *t = lyn_as_str(lyn_arr_get(lyn_obj_get(val, "_args"), 0), "");
                u[m->nuses] = lyn_mem_text(src->mem, t, strlen(t));
                w[m->nuses++] = pos;
                m->uses = u; m->use_at = w;
            } else if (*m->ns) lyn_src_error(src, pos, "ANNOTATION", "@%s is here twice", name);
            else { const char *t = lyn_as_str(lyn_arr_get(lyn_obj_get(val, "_args"), 0), ""); m->ns = lyn_mem_text(src->mem, t, strlen(t)); }
            lyn_free(val);
        } else if (lyn_obj_has(into, name)) { lyn_src_error(src, pos, "ANNOTATION", "@%s is here twice", name); lyn_free(val); return; }
        else lyn_obj_set(into, name, val);
        while (at(&c) == ',' || at(&c) == '*' || isspace((unsigned char)at(&c))) c.p++;
    }
    if (at(&c) && at(&c) != '/') lyn_src_error(src, c.p, "ANNOTATION", "Only annotations can be in this comment. Put the text in a comment of its own");
}

/* Comments in a body: an annotation there does nothing, and that is worth an error */
static void annotations_in_body(LynModule *m, size_t s, size_t e) {
    const char *t = m->src.text;
    for (size_t i = s; i < e;) {
        size_t j = lyn_c_skip(t, i, e);
        bool html = j == i && e - i > 4 && memcmp(t + i, "<!--", 4) == 0;
        if (html) { while (j < e && memcmp(t + j, "-->", 3) != 0) j++; }
        if (j == i) { i++; continue; }
        if (t[i] == '/' || html) {
            size_t k = i + (html ? 4 : 2);
            while (k < j && (t[k] == ' ' || t[k] == '*')) k++;
            char name[64];
            if (k < j && name_at(t, k, j, name, sizeof(name)) && ann_spec(name)) lyn_src_error(&m->src, k, "ANNOTATION", "@%s does nothing here. It goes in a comment above the function it is for", name);
        }
        i = j;
    }
}

/* ================= Functions of C ================= */

static const char *trim(LynMem **mem, const char *t, size_t s, size_t e) {
    while (s < e && isspace((unsigned char)t[s])) s++;
    while (e > s && isspace((unsigned char)t[e - 1])) e--;
    char *o = lyn_mem_text(mem, t + s, e - s);
    for (char *p = o; *p; p++) if (isspace((unsigned char)*p)) *p = ' ';
    return o;
}

/* "LynVal *add(int a, const char *b)" in [s, e) */
static bool read_proto(LynMem **mem, const char *t, size_t s, size_t e, LynProto *p, size_t *name_at_, bool *is_static) {
    size_t o = s;
    while (o < e && t[o] != '(') { size_t j = lyn_c_skip(t, o, e); if (j == o && (t[o] == '=' || t[o] == '[')) return false; o = j == o ? o + 1 : j; }
    if (o >= e) return false;
    size_t c = lyn_c_match(t, o, e), ne = o;
    if (c >= e) return false;
    while (ne > s && isspace((unsigned char)t[ne - 1])) ne--;
    size_t ns = ne;
    while (ns > s && lyn_word_char(t[ns - 1])) ns--;
    if (ns == ne || isdigit((unsigned char)t[ns])) return false;
    memset(p, 0, sizeof(*p));
    p->name = lyn_mem_text(mem, t + ns, ne - ns);
    const char *ret = trim(mem, t, s, ns);
    if (is_static) *is_static = false;
    for (;;) {
        static const char *const W[] = {"static ", "inline ", "extern ", "_Noreturn ", NULL};
        bool hit = false;
        for (int i = 0; W[i]; i++) if (strncmp(ret, W[i], strlen(W[i])) == 0) { if (i == 0 && is_static) *is_static = true; ret += strlen(W[i]); hit = true; }
        if (!hit) break;
    }
    if (!*ret || strncmp(ret, "typedef", 7) == 0 || strncmp(ret, "return", 6) == 0) return false;
    p->ret = ret;
    if (name_at_) *name_at_ = ns;
    size_t i = o + 1;
    p->params = (LynParam *)lyn_mem(mem, 40 * sizeof(LynParam));
    while (lyn_c_space(t, i, c) < c) {
        size_t x = i;
        while (x < c && t[x] != ',') { size_t j = lyn_c_skip(t, x, c); x = j != x ? j : strchr("([{", t[x]) ? lyn_c_match(t, x, c) + 1 : x + 1; }
        if (x > c) x = c;
        const char *one = trim(mem, t, lyn_c_space(t, i, x), x);
        i = x + 1;
        if (strcmp(one, "void") == 0) break;
        if (strcmp(one, "...") == 0) { p->varargs = true; break; }
        size_t n = strlen(one), w;
        bool arr = false;
        while (n && (one[n - 1] == ']' || one[n - 1] == '[' || isdigit((unsigned char)one[n - 1])) && strchr(one, '[')) { arr = true; n--; }
        w = n;
        while (w && lyn_word_char(one[w - 1])) w--;
        if (p->nparams == 40) return false;
        LynParam *q = &p->params[p->nparams++];
        const char *type = trim(mem, one, 0, w);
        q->name = *type ? lyn_mem_text(mem, one + w, n - w) : "";
        q->type = *type ? type : one;
        if (arr) { char *b = (char *)lyn_mem(mem, strlen(q->type) + 3); sprintf(b, "%s *", q->type); q->type = b; }
    }
    return true;
}

static void add_proto(LynProject *pr, LynProto p) {
    if (pr->nprotos == pr->cprotos) {
        pr->cprotos = pr->cprotos ? pr->cprotos * 2 : 256;
        LynProto *n = (LynProto *)lyn_mem(&pr->mem, (size_t)pr->cprotos * sizeof(LynProto));
        if (pr->nprotos) memcpy(n, pr->protos, (size_t)pr->nprotos * sizeof(LynProto));
        pr->protos = n;
    }
    pr->protos[pr->nprotos++] = p;
}

static size_t directive_end(const char *t, size_t i, size_t e) { while (i < e && t[i] != '\n') i += t[i] == '\\' && i + 1 < e ? 2 : 1; return i < e ? i : e; }

static void read_header(LynProject *pr, const char *path, bool sdk);

static void local_includes(LynProject *pr, const char *t, size_t s, size_t e, const char *dir, const char *root) {
    while (s < e && (isspace((unsigned char)t[s]) || t[s] == '#')) s++;
    if (strncmp(t + s, "include", 7) != 0) return;
    s = lyn_c_space(t, s + 7, e);
    if (s >= e || t[s] != '"') return;
    size_t q = s + 1;
    while (q < e && t[q] != '"') q++;
    char path[PATH_MAX];
    for (int k = 0; k < 2; k++) {
        if (snprintf(path, sizeof(path), "%s/%.*s", k ? root : dir, (int)(q - s - 1), t + s + 1) >= (int)sizeof(path)) continue;
        if (access(path, R_OK) == 0) { read_header(pr, path, false); return; }
    }
}

static const char *g_root; /* folder of the app while its files are read */

static void read_header(LynProject *pr, const char *path, bool sdk) {
    char real[PATH_MAX], dir[PATH_MAX], *t;
    size_t n = 0;
    if (sdk) { /* from the binary */
        const LynRuntimeFile *f = lyn_runtime_file(path);
        t = f ? lyn_strndup((const char *)f->data, f->len) : NULL;
    } else {
        if (!realpath(path, real) || lyn_obj_has(pr->seen, real)) return;
        lyn_obj_set_bool(pr->seen, real, true);
        t = lyn_read_file_alloc(path, &n);
    }
    if (!t) return;
    n = strlen(t);
    snprintf(dir, sizeof(dir), "%s", path);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = '\0';
    for (size_t i = 0; i < n;) {
        i = lyn_c_space(t, i, n);
        if (i >= n) break;
        if (t[i] == '#') { size_t e = directive_end(t, i, n); if (!sdk) local_includes(pr, t, i, e, dir, g_root ? g_root : dir); i = e; continue; }
        if (strncmp(t + i, "extern \"C\"", 10) == 0) { i = lyn_c_space(t, i + 10, n); if (i < n && t[i] == '{') i++; continue; }
        if (t[i] == '}') { i++; continue; }
        size_t s = i;
        while (i < n && t[i] != ';' && t[i] != '{') { size_t j = lyn_c_skip(t, i, n); i = j == i ? i + 1 : j; }
        LynProto p;
        if (read_proto(&pr->mem, t, s, i, &p, NULL, NULL)) { p.sdk = sdk; add_proto(pr, p); }
        if (i < n && t[i] == '{') i = lyn_c_match(t, i, n);
        if (i < n) i++;
    }
    free(t);
}

/* What the standard headers have that is useful between braces */
static const char *const STD = "size_t strlen(const char *s);int strcmp(const char *a, const char *b);long long strtoll(const char *s, char **e, int b);int atoi(const char *s);double atof(const char *s);"
    "char *strchr(const char *s, int c);char *strstr(const char *a, const char *b);int abs(int x);double fabs(double x);double floor(double x);double ceil(double x);double round(double x);";
static void std_protos(LynProject *pr) {
    for (size_t i = 0, n = strlen(STD); i < n;) {
        size_t e = i + strcspn(STD + i, ";");
        LynProto p;
        if (read_proto(&pr->mem, STD, i, e, &p, NULL, NULL)) { p.sdk = true; add_proto(pr, p); }
        i = e + 1;
    }
}

const LynProto *lyn_find_proto(const LynProject *p, const char *name) {
    for (int i = 0; i < p->nprotos; i++) if (strcmp(p->protos[i].name, name) == 0) return &p->protos[i];
    return NULL;
}

/* 's' text, 'b' bool, 'i' whole number, 'd' number, 'v' LynVal *, 'r' LynReq *, 'c' LynReqCtx *, 'a' LynApp *, 0 something else */
static char type_kind(const char *t) {
    bool ptr = strchr(t, '*') != NULL;
    if (strstr(t, "LynReqCtx")) return ptr ? 'c' : 0;
    if (strstr(t, "LynReq")) return ptr ? 'r' : 0;
    if (strstr(t, "LynApp")) return ptr ? 'a' : 0;
    if (strstr(t, "LynVal")) return ptr && strchr(t, '*') == strrchr(t, '*') ? 'v' : 0;
    if (ptr) return strstr(t, "char") && strchr(t, '*') == strrchr(t, '*') && !strstr(t, "signed") ? 's' : 0;
    if (strstr(t, "bool") || strstr(t, "_Bool")) return 'b';
    if (strstr(t, "double") || strstr(t, "float")) return 'd';
    static const char *const I[] = {"int", "long", "short", "size_t", "unsigned", "time_t", NULL};
    for (int i = 0; I[i]; i++) if (strstr(t, I[i])) return strstr(t, "enum") || strstr(t, "struct") ? 0 : 'i';
    return 0;
}
static const char *plain_type(const char *t) { return strncmp(t, "const ", 6) == 0 ? t + 6 : t; }

char *lyn_arg_from_val(LynMem **mem, const char *ctype, const char *val) {
    char b[900];
    switch (type_kind(ctype)) {
        case 'v': snprintf(b, sizeof(b), "(LynVal *)(%s)", val); break;
        case 's': snprintf(b, sizeof(b), "%slyn_js_text(%s)", strncmp(ctype, "const", 5) == 0 ? "" : "(char *)", val); break;
        case 'b': snprintf(b, sizeof(b), "lyn_js_true(%s)", val); break;
        case 'd': snprintf(b, sizeof(b), "(%s)lyn_js_num(%s)", plain_type(ctype), val); break;
        case 'i': snprintf(b, sizeof(b), "(%s)lyn_js_whole(%s)", plain_type(ctype), val); break;
        default: return NULL;
    }
    return lyn_mem_text(mem, b, strlen(b));
}

/* ================= Reading one file ================= */

static const char *join(LynMem **mem, const char *a, const char *sep, const char *b) {
    size_t n = strlen(a) + strlen(sep) + strlen(b) + 1;
    char *o = (char *)lyn_mem(mem, n);
    snprintf(o, n, "%s%s%s", a, sep, b);
    return o;
}

static LynDecl *new_decl(LynModule *m, int kind, size_t s, int *cap) {
    if (m->nd == *cap) {
        *cap = *cap ? *cap * 2 : 16;
        LynDecl *d = (LynDecl *)lyn_mem(m->src.mem, (size_t)*cap * sizeof(LynDecl));
        if (m->nd) memcpy(d, m->d, (size_t)m->nd * sizeof(LynDecl));
        m->d = d;
    }
    LynDecl *d = &m->d[m->nd++];
    memset(d, 0, sizeof(*d));
    d->kind = kind; d->s = s; d->name = d->qname = d->cname = d->wire = d->doc = "";
    return d;
}

static bool returns_markup(const char *t, size_t s, size_t e) {
    while (s < e) {
        size_t j = lyn_c_skip(t, s, e);
        if (j != s) { s = j; continue; }
        if (strncmp(t + s, "return", 6) == 0 && !lyn_word_char(t[s + 6]) && (!s || !lyn_word_char(t[s - 1]))) {
            s = lyn_c_space(t, s + 6, e);
            if (s < e && t[s] == '(') s = lyn_c_space(t, s + 1, e);
            if (s < e && t[s] == '<') return true;
            continue;
        }
        s++;
    }
    return false;
}

/* Annotations that aren't above a function */
static LynVal *unused(LynModule *m, LynVal *anns, const char *why) {
    for (size_t k = 0; k < anns->u.o.len; k++)
        lyn_src_error(&m->src, (size_t)lyn_obj_get_int(anns->u.o.entries[k].val, "_pos", 0), "ANNOTATION", "@%s does nothing here%s", anns->u.o.entries[k].key, why);
    lyn_free(anns);
    return lyn_obj();
}
static const char *const NOT_ABOVE = ". It goes in a comment above the function it is for";

/* The first line of text in the comment [s, e), or "" for one with annotations */
static const char *doc_line(LynModule *m, size_t s, size_t e) {
    const char *t = m->src.text;
    while (s < e && (t[s] == '*' || t[s] == '/' || t[s] == '-' || t[s] == '=' || isspace((unsigned char)t[s]))) s++;
    if (s >= e || t[s] == '@') return "";
    size_t end = s;
    while (end < e && t[end] != '\n' && t[end] != '\r') end++;
    while (end > s && (isspace((unsigned char)t[end - 1]) || t[end - 1] == '*' || t[end - 1] == '-' || t[end - 1] == '=')) end--;
    return lyn_mem_text(m->src.mem, t + s, end - s);
}

static void read_module(LynModule *m) {
    const char *t = m->src.text;
    size_t n = m->src.len, i = 0;
    int cap = 0;
    bool first = true;
    LynVal *anns = lyn_obj();
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s", m->src.path);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = '\0'; else strcpy(dir, ".");
    m->anns = lyn_obj();
    m->ns = "";
    if (n >= 3 && memcmp(t, "\xEF\xBB\xBF", 3) == 0) i = 3;
    const char *doc = "";
    for (;;) {
        int lines = 0;
        while (i < n && isspace((unsigned char)t[i])) lines += t[i++] == '\n';
        if (lines > 1) doc = ""; /* an empty line: that comment isn't about what comes now */
        if (i >= n) break;
        if (t[i] == '/' && (t[i + 1] == '/' || t[i + 1] == '*')) {
            size_t e = lyn_c_skip(t, i, n);
            if (!*doc) doc = doc_line(m, i + 2, t[i + 1] == '*' && e >= i + 4 ? e - 2 : e);
            read_annotations(m, i + 2, t[i + 1] == '*' && e >= i + 4 ? e - 2 : e, first, anns);
            i = e > i ? e : n;
            continue;
        }
        if (t[i] == '#') {
            size_t e = directive_end(t, i, n);
            LynDecl *d = new_decl(m, D_RAW, i, &cap);
            d->e = e;
            size_t k = i + 1;
            while (k < e && t[k] == ' ') k++;
            static const char *const DIR[] = {"include", "define", "undef", "if", "ifdef", "ifndef", "elif", "else", "endif", "pragma", "error", "warning", "line", NULL};
            bool known = k >= e;
            for (int w = 0; DIR[w]; w++) { size_t l = strlen(DIR[w]); known = known || (e - k >= l && memcmp(t + k, DIR[w], l) == 0 && (k + l == e || !lyn_word_char(t[k + l]))); }
            if (!known) lyn_src_error(&m->src, i, "SYNTAX", "C has no such # line. A comment starts with //");
            anns = unused(m, anns, NOT_ABOVE);
            if (strncmp(t + k, "include", 7) == 0) { if (first) m->after_includes = e; local_includes(m->pr, t, i, e, dir, g_root ? g_root : dir); }
            i = e;
            doc = "";
            continue;
        }
        size_t s = i;
        while (i < n && t[i] != ';' && t[i] != '{') {
            size_t j = lyn_c_skip(t, i, n);
            if (j != i) { i = j; continue; }
            if (t[i] == '(' || t[i] == '[') { j = lyn_c_match(t, i, n); if (j >= n) { lyn_src_error(&m->src, i, "SYNTAX", "This %c is never closed", t[i]); lyn_free(anns); return; } i = j; }
            i++;
        }
        LynProto p;
        size_t at_ = 0;
        bool is_static = false, fn = read_proto(m->src.mem, t, s, i, &p, &at_, &is_static);
        bool comp = fn && strcmp(p.ret, "LynNode") == 0;
        if (i < n && t[i] == '{' && fn) {
            size_t e = comp ? lyn_markup_match(&m->src, i, n) : lyn_c_match(t, i, n);
            if (e >= n) { if (!lyn_arr_len(m->src.errors)) lyn_src_error(&m->src, i, "SYNTAX", "The { of %s is never closed", p.name); lyn_free(anns); return; }
            bool mark = returns_markup(t, i + 1, e);
            LynDecl *d = new_decl(m, comp && (mark || isupper((unsigned char)*p.name)) ? D_COMP : D_FN, s, &cap);
            d->body = i; d->e = e + 1; d->name_at = at_; d->name = p.name; d->is_static = is_static; d->proto = p;
            d->anns = anns;
            anns = lyn_obj();
            d->doc = doc;
            doc = "";
            if (mark && !comp) lyn_src_error(&m->src, at_, "SYNTAX", "%s returns markup, so its type is LynNode: LynNode %s(...)", p.name, p.name);
            else if (mark && !isupper((unsigned char)*p.name)) lyn_src_error(&m->src, at_, "SYNTAX", "The name of a component starts with a capital letter: %c%s", toupper((unsigned char)*p.name), p.name + 1);
            annotations_in_body(m, i + 1, e);
            if (d->kind == D_FN) add_proto(m->pr, p);
            i = e + 1;
            first = false;
            continue;
        }
        while (i < n && t[i] != ';') { /* struct x { ... } y; */
            size_t j = lyn_c_skip(t, i, n);
            if (j != i) { i = j; continue; }
            if (strchr("([{", t[i])) { j = lyn_c_match(t, i, n); if (j >= n) { lyn_src_error(&m->src, i, "SYNTAX", "This %c is never closed", t[i]); lyn_free(anns); return; } i = j; }
            i++;
        }
        LynDecl *d = new_decl(m, D_RAW, s, &cap);
        d->e = i < n ? i + 1 : n;
        if (i >= n) lyn_src_error(&m->src, s, "SYNTAX", "What starts here has no ; or { } at its end");
        if (fn) add_proto(m->pr, p);
        anns = unused(m, anns, NOT_ABOVE);
        i = d->e;
        first = false;
        doc = "";
    }
    lyn_free(unused(m, anns, ": nothing follows it"));
}

/* (const LynVal *args) alone takes whatever comes */
static bool takes_all(const LynProto *p) {
    int take = 0, at = -1;
    for (int i = 0; i < p->nparams; i++) if (type_kind(p->params[i].type) != 'r' && type_kind(p->params[i].type) != 'c') { take++; at = i; }
    return take == 1 && type_kind(p->params[at].type) == 'v' && strcmp(p->params[at].name, "args") == 0;
}

static void name_decls(LynModule *m) {
    LynMem **mem = m->src.mem;
    char *c = lyn_mem_text(mem, m->ns, strlen(m->ns));
    for (char *p = c; *p; p++) if (*p == '.') *p = '_';
    for (int i = 0; i < m->nd; i++) {
        LynDecl *d = &m->d[i];
        if (d->kind == D_RAW) continue;
        d->qname = *m->ns ? join(mem, m->ns, ".", d->name) : d->name;
        d->cname = *m->ns ? join(mem, c, "__", d->name) : d->name;
        const char *w = lyn_as_str(lyn_arr_get(lyn_obj_get(lyn_obj_get(d->anns, "Rpc"), "_args"), 0), d->qname);
        d->wire = lyn_mem_text(mem, w, strlen(w));
        bool ep = lyn_obj_has(d->anns, "Endpoint");
        d->guarded = d->kind == D_FN && !ep && (lyn_obj_has(d->anns, "Public") || lyn_obj_has(d->anns, "Auth") || lyn_obj_has(d->anns, "Permission"));
        d->called = d->guarded && lyn_obj_has(d->anns, "Rpc");
        if (d->kind == D_COMP) d->reactive = lyn_component_reacts(m, d);
        for (size_t k = 0; k < d->anns->u.o.len; k++) {
            const char *an = d->anns->u.o.entries[k].key;
            const AnnSpec *a = ann_spec(an);
            size_t pos = (size_t)lyn_obj_get_int(d->anns->u.o.entries[k].val, "_pos", 0);
            if (a && !(a->on & (d->kind == D_COMP ? A_COMP : A_FN)))
                lyn_src_error(&m->src, pos, "ANNOTATION", "@%s does nothing for %s: that is %s. Example: %s", an, d->name, d->kind == D_COMP ? "a component" : "a function without markup", a->example);
        }
        size_t pos = d->name_at;
        if (lyn_obj_has(d->anns, "Public") && (lyn_obj_has(d->anns, "Auth") || lyn_obj_has(d->anns, "Permission"))) lyn_src_error(&m->src, pos, "GUARD", "@Public lets everybody in, and @%s doesn't. Take one of them away", lyn_obj_has(d->anns, "Auth") ? "Auth" : "Permission");
        if (lyn_obj_has(d->anns, "Rpc") && !d->guarded) lyn_src_error(&m->src, pos, "GUARD", "%s can be called from the browser. Say who may: // @Public (everybody), // @Auth (who is signed in) or // @Permission(\"...\")", d->name);
        if (d->is_static && d->kind == D_FN && d->anns->u.o.len) lyn_src_error(&m->src, pos, "ANNOTATION", "%s has annotations, so other files need it: take static away", d->name);
        if (d->kind != D_FN || !d->anns->u.o.len) continue;
        bool init = lyn_obj_has(d->anns, "Init"), job = lyn_obj_has(d->anns, "Job");
        for (int k = 0; k < d->proto.nparams; k++) {
            const LynParam *q = &d->proto.params[k];
            char ty = type_kind(q->type);
            if (!ty || (ty == 'a') != init || (ep && ty != 'c' && ty != 'r') || (lyn_obj_has(d->anns, "Scheduled") && ty != 'c'))
                lyn_src_error(&m->src, pos, "SYNTAX", init ? "@Init functions take (LynApp *app) or nothing" : ep ? "%s takes (LynReq *req) or nothing. What is in the address comes from req_param(\"id\") and req_query(\"page\")"
                    : lyn_obj_has(d->anns, "Scheduled") ? "%s is started by the clock: it takes nothing" : "%s can't be given a %s. It can take LynVal *, const char *, bool, whole numbers and double", d->name, q->type);
            if (job && ty != 'v' && ty != 'i' && ty != 's' && ty != 'c') lyn_src_error(&m->src, pos, "SYNTAX", "A job takes (const LynVal *payload, int64_t job_id, const char *lease)");
        }
        const LynVal *ad = lyn_obj_get(d->anns, "Admin"), *fl = lyn_obj_get(ad, "fields");
        for (size_t k = 0; fl && !ep && k < fl->u.o.len; k++) {
            bool there = takes_all(&d->proto);
            for (int q = 0; q < d->proto.nparams && !there; q++) there = strcmp(d->proto.params[q].name, fl->u.o.entries[k].key) == 0;
            if (!there) lyn_src_error(&m->src, (size_t)lyn_obj_get_int(ad, "_pos", 0), "ANNOTATION", "@Admin: fields= describes \"%s\", but %s has no such parameter", fl->u.o.entries[k].key, d->name);
        }
        char rt = type_kind(d->proto.ret);
        if (!init && !rt && strcmp(d->proto.ret, "void") != 0) lyn_src_error(&m->src, pos, "SYNTAX", "%s returns a %s, and that can't be sent. It can return LynVal *, text, bool, a number or nothing", d->name, d->proto.ret);
    }
}

/* ================= Names across the files ================= */

static LynDecl *in_module(LynModule *m, const char *name) {
    for (int i = 0; i < m->nd; i++) if (m->d[i].kind != D_RAW && strcmp(m->d[i].name, name) == 0) return &m->d[i];
    return NULL;
}
static LynDecl *in_space(LynProject *pr, const char *ns, const char *name) {
    for (int i = 0; i < pr->n; i++) {
        if (strcmp(pr->m[i].ns, ns) != 0) continue;
        LynDecl *d = in_module(&pr->m[i], name);
        if (d && !d->is_static) return d;
    }
    return NULL;
}

/* Its own file, its namespace, @Use of exactly this name, @Use of a namespace, then names without a namespace */
LynDecl *lyn_find_decl(LynModule *m, const char *name, bool comp, size_t pos, bool quiet) {
    LynProject *pr = m->pr;
    LynDecl *d = in_module(m, name);
    if (!d) d = in_space(pr, m->ns, name);
    for (int i = 0; !d && i < m->nuses; i++) {
        const char *last = strrchr(m->uses[i], '.');
        if (!last || strcmp(last + 1, name) != 0) continue;
        d = in_space(pr, lyn_mem_text(&pr->mem, m->uses[i], (size_t)(last - m->uses[i])), name);
    }
    LynDecl *f = NULL;
    for (int i = 0; !d && i < m->nuses; i++) {
        LynDecl *h = in_space(pr, m->uses[i], name);
        if (h && f && h != f) { lyn_src_error(&m->src, pos, "NAMESPACE", "%s is in two of the namespaces this file uses. Name the one you want: // @Use(\"%s\")", name, f->qname); return f; }
        if (h) f = h;
    }
    if (!d) d = f;
    if (!d) d = in_space(pr, "", name);
    if (d || quiet) return d;
    const char *names[512], *elsewhere = NULL;
    size_t n = 0;
    for (int i = 0; i < pr->n; i++) for (int k = 0; k < pr->m[i].nd; k++) {
        LynDecl *x = &pr->m[i].d[k];
        if (x->kind != (comp ? D_COMP : D_FN)) continue;
        if (n < 512) names[n++] = x->name;
        if (strcmp(x->name, name) == 0) elsewhere = x->qname;
    }
    const char *near = lyn_nearest(name, names, n);
    if (elsewhere) lyn_src_error(&m->src, pos, "NAMESPACE", "%s is in another namespace. Add a line // @Use(\"%s\") at the top of this file", name, elsewhere);
    else lyn_src_error(&m->src, pos, comp ? "COMPONENT" : "NAME", "There is no %s %s%s%s%s", comp ? "component" : "function", name, near ? ". Did you mean " : "", near ? near : "", near ? "?" : "");
    return NULL;
}

static void check_names(LynProject *pr, LynVal *where) {
    LynVal *names = lyn_obj(), *wires = lyn_obj(), *addr = lyn_obj(), *jobs = lyn_obj();
    for (int i = 0; i < pr->n; i++) for (int k = 0; k < pr->m[i].nd; k++) {
        LynModule *m = &pr->m[i];
        LynDecl *d = &m->d[k];
        if (d->kind == D_RAW) continue;
        char key[700], here[PATH_MAX + 32];
        snprintf(here, sizeof(here), "%s:%d", m->src.path, lyn_src_line(&m->src, d->name_at));
        for (int j = 0; j < k; j++) if (m->d[j].kind != D_RAW && strcmp(m->d[j].name, d->name) == 0) {
            lyn_src_error(&m->src, d->name_at, "DUPLICATE", "There is already a %s in this file, on line %d", d->name, lyn_src_line(&m->src, m->d[j].name_at));
            goto next;
        }
        if (!d->is_static) {
            if (lyn_obj_has(names, d->cname)) lyn_src_error(&m->src, d->name_at, "DUPLICATE", "There is already a %s in %s. Rename one, or give this file its own // @Namespace(\"...\")", d->qname, lyn_obj_get_str(names, d->cname, ""));
            else lyn_obj_set_str(names, d->cname, here);
        }
        if (d->guarded) {
            if (lyn_obj_has(wires, d->wire)) lyn_src_error(&m->src, d->name_at, "DUPLICATE", "The browser already calls %s by the name %s. Give one of the two another name: // @Rpc(\"...\")", lyn_obj_get_str(wires, d->wire, ""), d->wire);
            else lyn_obj_set_str(wires, d->wire, d->qname);
        }
        const LynVal *ep = lyn_obj_get(lyn_obj_get(d->anns, "Endpoint"), "_args"), *rt = lyn_obj_get(lyn_obj_get(d->anns, "Route"), "_args"), *jb = lyn_obj_get(lyn_obj_get(d->anns, "Job"), "_args");
        if (ep || rt) {
            snprintf(key, sizeof(key), "%s %s", ep ? lyn_as_str(lyn_arr_get(ep, 0), "") : "page", lyn_as_str(lyn_arr_get(ep ? ep : rt, ep ? 1 : 0), ""));
            if (lyn_obj_has(addr, key)) lyn_src_error(&m->src, d->name_at, "DUPLICATE", "%s already answers at this address", lyn_obj_get_str(addr, key, ""));
            else lyn_obj_set_str(addr, key, d->qname);
        }
        if (jb) {
            const char *j = lyn_as_str(lyn_arr_get(jb, 0), "");
            if (lyn_obj_has(jobs, j)) lyn_src_error(&m->src, d->name_at, "DUPLICATE", "%s already does the job \"%s\"", lyn_obj_get_str(jobs, j, ""), j);
            else lyn_obj_set_str(jobs, j, d->qname);
        }
    next:;
    }
    (void)where;
    lyn_free(names); lyn_free(wires); lyn_free(addr); lyn_free(jobs);
    for (int i = 0; !pr->alone && i < pr->n; i++) for (int u = 0; u < pr->m[i].nuses; u++) {
        const char *use = pr->m[i].uses[u], *names2[256];
        bool hit = false;
        size_t n = 0;
        for (int j = 0; j < pr->n && !hit; j++) {
            hit = strcmp(pr->m[j].ns, use) == 0;
            if (n < 256 && *pr->m[j].ns) names2[n++] = pr->m[j].ns;
            for (int k = 0; k < pr->m[j].nd && !hit; k++) hit = pr->m[j].d[k].kind != D_RAW && strcmp(pr->m[j].d[k].qname, use) == 0;
        }
        if (hit) continue;
        const char *near = lyn_nearest(use, names2, n);
        lyn_src_error(&pr->m[i].src, pr->m[i].use_at[u], "NAMESPACE", "No file has the namespace or the name %s%s%s%s", use, near ? ". Did you mean " : "", near ? near : "", near ? "?" : "");
    }
}

/* ================= Permissions ================= */

/* Every text in quotes in the C code of the app: roles get their permissions there (lyn_perms_grant_role) */
static void texts_of(LynVal *into, const char *t, size_t s, size_t e) {
    while (s < e) {
        size_t j = lyn_c_skip(t, s, e);
        if (j == s) { s++; continue; }
        if (t[s] == '"' && j - s > 2 && j - s < 100) {
            size_t b = s;
            while (b && isspace((unsigned char)t[b - 1])) b--;
            bool asks = b >= 11 && strncmp(t + b - 11, "is_allowed(", 11) == 0;
            char *w = lyn_strndup(t + s + 1, j - s - 2);
            if (!asks) lyn_obj_set_bool(into, w, true);
            free(w);
        }
        s = j;
    }
}

static void check_permission(LynModule *m, const LynVal *texts, const char *perm, size_t pos) {
    for (const char *p = perm;;) { /* "a.b|c.d": one of them is enough */
        size_t n = strcspn(p, "|");
        char one[200];
        snprintf(one, sizeof(one), "%.*s", (int)(n < 199 ? n : 199), p);
        for (size_t i = 0; i < texts->u.o.len; i++) {
            const char *g = texts->u.o.entries[i].key;
            size_t gl = strlen(g);
            if (strcmp(g, one) == 0 || (gl > 2 && g[gl - 1] == '*' && strncmp(g, one, gl - 1) == 0)) return;
        }
        if (!p[n]) break;
        p += n + 1;
    }
    const char *names[1024];
    size_t n = 0;
    for (size_t i = 0; i < texts->u.o.len && n < 1024; i++) { const char *g = texts->u.o.entries[i].key; if (strchr(g, '.') && !strpbrk(g, " /%<")) names[n++] = g; }
    const char *near = lyn_nearest(perm, names, n);
    if (!near && lyn_obj_has(texts, "*")) return; /* a role that may do everything */
    lyn_src_error(&m->src, pos, "GUARD", "No role has the permission \"%s\", so nobody gets past this. Give it with lyn_perms_grant_role%s%s%s", perm, near ? ", or did you mean \"" : "", near ? near : "", near ? "\"?" : "");
}

/* Where markup of a component begins: behind "return" */
static size_t markup_at(const char *t, size_t s, size_t e) {
    while (s < e) {
        size_t j = lyn_c_skip(t, s, e);
        if (j != s) { s = j; continue; }
        if (strncmp(t + s, "return", 6) == 0 && !lyn_word_char(t[s + 6]) && (!s || !lyn_word_char(t[s - 1]))) {
            size_t k = lyn_c_space(t, s + 6, e);
            if (k < e && t[k] == '(') k = lyn_c_space(t, k + 1, e);
            if (k < e && t[k] == '<') return s;
        }
        s++;
    }
    return e;
}

/* For Access Control: {key, kind, tag, component, file, line} of each place that names a permission ("a|b" is two) */
static void permission_use(LynVal *into, const LynModule *m, const LynDecl *d, const char *keys, const char *kind, const char *tag, size_t pos) {
    for (const char *p = keys; *p;) {
        size_t n = strcspn(p, "|"), b = 0, e = n;
        while (b < e && p[b] == ' ') b++;
        while (e > b && p[e - 1] == ' ') e--;
        if (e > b) {
            LynVal *o = lyn_obj();
            lyn_obj_set(o, "key", lyn_strn(p + b, e - b));
            lyn_obj_set_str(o, "kind", kind);
            lyn_obj_set_str(o, "tag", tag);
            lyn_obj_set_str(o, "component", d->name);
            lyn_obj_set_str(o, "file", m->src.path);
            lyn_obj_set_int(o, "line", lyn_src_line(&m->src, pos));
            lyn_arr_push(into, o);
        }
        p += p[n] ? n + 1 : n;
    }
}

/* <Name ... permission="...">: the tag around pos, "" when there is none */
static void tag_around(const char *t, size_t from, size_t pos, char *out, size_t cap) {
    out[0] = '\0';
    size_t i = pos;
    while (i > from && !(t[i] == '<' && isalpha((unsigned char)t[i + 1]))) i--;
    if (t[i] != '<') return;
    size_t n = 1;
    while (lyn_word_char(t[i + n]) || t[i + n] == '-' || t[i + n] == '.') n++;
    snprintf(out, cap, "%.*s", (int)(n - 1 < 80 ? n - 1 : 80), t + i + 1);
}

static void check_permissions(LynProject *pr, LynVal *texts, LynCompileResult **out) {
    for (int i = 0; i < pr->n; i++) for (int k = 0; k < pr->m[i].nd; k++) if (pr->m[i].d[k].kind == D_FN) texts_of(texts, pr->m[i].src.text, pr->m[i].d[k].body, pr->m[i].d[k].e);
    for (int i = 0; i < pr->n; i++) for (int k = 0; k < pr->m[i].nd; k++) {
        LynModule *m = &pr->m[i];
        LynDecl *d = &m->d[k];
        if (d->kind == D_RAW) continue;
        LynVal *uses = lyn_obj_get(out[i]->ast, "permissionUses");
        const LynVal *a = lyn_obj_get(d->anns, "Permission");
        if (a) {
            const char *key = lyn_as_str(lyn_arr_get(lyn_obj_get(a, "_args"), 0), "");
            check_permission(m, texts, key, (size_t)lyn_obj_get_int(a, "_pos", 0));
            permission_use(uses, m, d, key, d->kind == D_COMP ? "component_attr" : "function_attr", "// @Permission", d->name_at);
        }
        const char *t = m->src.text;
        size_t markup = d->kind == D_COMP ? markup_at(t, d->body, d->e) : d->e;
        for (size_t j = d->body; j < d->e; j++) {
            bool call = strncmp(t + j, "is_allowed(\"", 12) == 0 || strncmp(t + j, "isAllowed(\"", 11) == 0, attr = d->kind == D_COMP && strncmp(t + j, "permission=\"", 12) == 0;
            if ((!call && !attr) || lyn_word_char(t[j - 1])) continue;
            size_t s = j + strcspn(t + j, "\"") + 1, q = s + strcspn(t + s, "\"");
            char *w = lyn_strndup(t + s, q - s), tag[96], shown_as[120];
            check_permission(m, texts, w, j);
            if (attr) {
                tag_around(t, d->body, j, tag, sizeof(tag));
                snprintf(shown_as, sizeof(shown_as), "<%s permission>", tag);
                permission_use(uses, m, d, w, isupper((unsigned char)*tag) ? "jsx_component" : "jsx_tag", shown_as, j);
            } else permission_use(uses, m, d, w, j > markup ? "jsx_flow" : "component_body", t[j + 2] == '_' ? "is_allowed()" : "isAllowed()", j);
            free(w);
        }
    }
}

/* ================= Writing ================= */

static void c_line(LynBuf *b, const LynSrc *s, size_t pos) {
    lynbuf_appendf(b, "\n#line %d \"", lyn_src_line(s, pos));
    for (const char *p = s->path; *p; p++) { if (*p == '"' || *p == '\\') lynbuf_putc(b, '\\'); lynbuf_putc(b, *p); }
    lynbuf_puts(b, "\"\n");
}

static bool well_known(const char *t) { /* a type that lyn.h has */
    static const char *const W[] = {"const", "char", "int", "long", "short", "unsigned", "signed", "double", "float", "bool", "void", "size_t", "int64_t", "int32_t", "uint64_t", "uint32_t", "LynVal", "LynReq", "LynReqCtx", "LynApp", NULL};
    while (*t) {
        if (!lyn_word_char(*t)) { t++; continue; }
        size_t n = 0;
        while (lyn_word_char(t[n])) n++;
        bool hit = false;
        for (int i = 0; W[i]; i++) hit = hit || (strlen(W[i]) == n && strncmp(W[i], t, n) == 0);
        if (!hit) return false;
        t += n;
    }
    return true;
}

static void prototype(const LynDecl *d, LynBuf *b) {
    const LynProto *p = &d->proto;
    bool ok = well_known(p->ret);
    for (int a = 0; a < p->nparams; a++) ok = ok && well_known(p->params[a].type);
    if (!ok) return;
    lynbuf_appendf(b, "%s %s(", p->ret, d->name);
    for (int a = 0; a < p->nparams; a++) lynbuf_appendf(b, "%s%s", a ? ", " : "", p->params[a].type);
    lynbuf_puts(b, p->varargs ? ", ...);\n" : p->nparams ? ");\n" : "void);\n");
}

static void names_of_others(LynModule *m, LynBuf *b) {
    LynProject *pr = m->pr;
    for (int i = 0; i < m->nd; i++) {
        if (m->d[i].kind != D_FN || m->d[i].is_static) continue;
        if (*m->ns) lynbuf_appendf(b, "#define %s %s\n", m->d[i].name, m->d[i].cname);
        prototype(&m->d[i], b); /* so that it can stand below what uses it */
    }
    for (int i = 0; i < pr->n; i++) {
        if (&pr->m[i] == m) continue;
        for (int k = 0; k < pr->m[i].nd; k++) {
            LynDecl *d = &pr->m[i].d[k];
            if (d->kind != D_FN || d->is_static || in_module(m, d->name) || lyn_find_decl(m, d->name, false, 0, true) != d) continue;
            if (strcmp(d->cname, d->name) != 0) lynbuf_appendf(b, "#define %s %s\n", d->name, d->cname);
            prototype(d, b);
        }
    }
}

/* The result of a function for the browser: always its own value, whatever the function gave */
static void give_back(LynBuf *b, const LynDecl *d, const char *call) {
    char k = type_kind(d->proto.ret);
    if (!k) lynbuf_appendf(b, "%s;return lyn_rt_result(NULL);", call);
    else lynbuf_appendf(b, "return lyn_rt_result(LYN_V(%s));", call);
}

static void write_wrappers(const LynDecl *d, LynBuf *b) {
    const LynProto *p = &d->proto;
    LynBuf call;
    lynbuf_init(&call);
    bool ep = lyn_obj_has(d->anns, "Endpoint"), job = lyn_obj_has(d->anns, "Job"), init = lyn_obj_has(d->anns, "Init");
    if (init) lynbuf_appendf(b, "void __lyn_init_%s(LynApp *app){(void)app;%s(%s);}\n", d->cname, d->name, p->nparams ? "app" : "");
    lynbuf_appendf(&call, "%s(", d->name);
    if (job) { /* by what they are, in any order */
        for (int i = 0; i < p->nparams; i++) {
            char k = type_kind(p->params[i].type);
            lynbuf_appendf(&call, "%s%s%s", i ? "," : "", k == 'v' ? "(LynVal *)" : k == 's' && strncmp(p->params[i].type, "const", 5) != 0 ? "(char *)" : "", k == 'c' ? "rc" : k == 'v' ? "payload" : k == 'i' ? "id" : "lease");
        }
        lynbuf_putc(&call, ')');
        lynbuf_appendf(b, "LynVal *__lyn_job_%s(LynReqCtx *rc,const LynVal *payload,int64_t id,const char *lease){(void)rc;(void)payload;(void)id;(void)lease;", d->cname);
        give_back(b, d, call.data);
        lynbuf_puts(b, "}\n");
        lynbuf_free(&call);
        return;
    }
    int n = 0;
    bool raw = takes_all(p);
    for (int i = 0; i < p->nparams; i++) {
        char k = type_kind(p->params[i].type);
        if (i) lynbuf_putc(&call, ',');
        if (k == 'c') lynbuf_puts(&call, "rc");
        else if (k == 'r') lynbuf_puts(&call, "rc->req");
        else if (raw) lynbuf_puts(&call, "(LynVal *)args");
        else if (k == 'i') lynbuf_appendf(&call, "(%s)lyn_as_int(lyn_arr_get(args,%d),0)", plain_type(p->params[i].type), n++);
        else if (k == 'd') lynbuf_appendf(&call, "(%s)lyn_as_double(lyn_arr_get(args,%d),0)", plain_type(p->params[i].type), n++);
        else if (k == 'b') lynbuf_appendf(&call, "lyn_as_bool(lyn_arr_get(args,%d),false)", n++);
        else if (k == 's') lynbuf_appendf(&call, "(char *)lyn_as_str(lyn_arr_get(args,%d),\"\")", n++);
        else lynbuf_appendf(&call, "lyn_arr_get(args,%d)", n++);
    }
    lynbuf_putc(&call, ')');
    if (ep) {
        lynbuf_appendf(b, "LynVal *__lyn_ep_%s(LynReqCtx *rc){(void)rc;", d->cname);
        give_back(b, d, call.data);
        lynbuf_puts(b, "}\n");
    }
    if (!init && d->anns->u.o.len) {
        lynbuf_appendf(b, "LynVal *__lyn_rpc_%s(LynReqCtx *rc,const LynVal *args){(void)rc;(void)args;", d->cname);
        give_back(b, d, call.data);
        lynbuf_puts(b, "}\n");
    }
    lynbuf_free(&call);
}

static LynVal *params_of(const LynProto *p) {
    LynVal *out = lyn_arr();
    if (takes_all(p)) return out;
    for (int i = 0; i < p->nparams; i++) {
        char k = type_kind(p->params[i].type);
        if (k == 'r' || k == 'c' || k == 'a') continue;
        LynVal *o = lyn_obj();
        const char *t = p->params[i].type;
        lyn_obj_set_str(o, "name", p->params[i].name);
        lyn_obj_set_str(o, "type", k == 'i' ? "int" : k == 'd' ? "float" : k == 'b' ? "bool" : k == 's' ? "string" : "any");
        if (k == 'i') {
            bool big = strstr(t, "64") || strstr(t, "long") || strstr(t, "size_t") || strstr(t, "time_t");
            lyn_obj_set_int(o, "bits", big ? 64 : strstr(t, "16") || strstr(t, "short") ? 16 : strstr(t, "8") ? 8 : 32);
            lyn_obj_set_bool(o, "unsigned", strstr(t, "unsigned") || strstr(t, "uint") || strcmp(plain_type(t), "size_t") == 0);
        }
        lyn_obj_set_bool(o, "optional", false);
        lyn_arr_push(out, o);
    }
    return out;
}

static LynVal *base_of(const LynModule *m, const LynDecl *d) {
    LynVal *o = lyn_obj(), *anns = lyn_clone(d->anns);
    for (size_t i = 0; i < anns->u.o.len; i++) lyn_obj_del(anns->u.o.entries[i].val, "_pos");
    lyn_obj_set_str(o, "name", d->qname);
    lyn_obj_set_str(o, "short", d->name);
    lyn_obj_set_str(o, "sym", d->cname);
    lyn_obj_set_str(o, "file", m->src.path);
    lyn_obj_set_int(o, "line", lyn_src_line(&m->src, d->name_at));
    lyn_obj_set_str(o, "doc", d->doc);
    lyn_obj_set(o, "annotations", anns);
    return o;
}

/* "LynVal *order_tickets(int quantity)" */
static LynVal *signature_of(const LynProto *p) {
    LynBuf b;
    lynbuf_init(&b);
    size_t n = strlen(p->ret);
    lynbuf_appendf(&b, "%s%s%s(", p->ret, n && p->ret[n - 1] == '*' ? "" : " ", p->name);
    for (int i = 0; i < p->nparams; i++) {
        size_t t = strlen(p->params[i].type);
        lynbuf_appendf(&b, "%s%s%s%s", i ? ", " : "", p->params[i].type, t && p->params[i].type[t - 1] == '*' ? "" : " ", p->params[i].name);
    }
    lynbuf_puts(&b, p->nparams ? ")" : "void)");
    LynVal *v = lyn_strn(b.data, b.len);
    lynbuf_free(&b);
    return v;
}

static void describe_fn(const LynModule *m, const LynDecl *d, LynVal *ast) {
    const LynVal *an = d->anns, *ep = lyn_obj_get(lyn_obj_get(an, "Endpoint"), "_args"), *ad = lyn_obj_get(an, "Admin"), *pm = lyn_obj_get(an, "Permission");
    LynVal *params = params_of(&d->proto);
    if (lyn_obj_has(an, "Init")) { LynVal *o = base_of(m, d); lyn_arr_push(lyn_obj_get(ast, "inits"), o); }
    if (lyn_obj_has(an, "Job")) {
        LynVal *o = base_of(m, d);
        lyn_obj_set_str(o, "type", lyn_as_str(lyn_arr_get(lyn_obj_get(lyn_obj_get(an, "Job"), "_args"), 0), ""));
        lyn_obj_set_str(o, "fn", d->qname);
        lyn_arr_push(lyn_obj_get(ast, "jobs"), o);
    }
    if (lyn_obj_has(an, "Scheduled")) {
        LynVal *o = base_of(m, d);
        const LynVal *when = lyn_obj_get(an, "Scheduled");
        const char *cron = lyn_as_str(lyn_arr_get(lyn_obj_get(when, "_args"), 0), "");
        lyn_obj_set_str(o, "cron", cron);
        if (!lyn_cron_valid(cron)) { /* no error: the app starts, and the other tasks run */
            char why[400];
            snprintf(why, sizeof(why), "@Scheduled(\"%.100s\") isn't a time: minute hour day month weekday. %.200s doesn't run", cron, d->name);
            lyn_obj_set_int(o, "line", lyn_src_line(&m->src, (size_t)lyn_obj_get_int(when, "_pos", (int64_t)d->name_at)));
            lyn_obj_set_str(o, "problem", why);
        }
        lyn_obj_set_str(o, "fn", d->qname);
        lyn_arr_push(lyn_obj_get(ast, "scheduled"), o);
    }
    if (pm && (lyn_obj_has(pm, "label") || lyn_obj_has(pm, "group"))) { LynVal *c = lyn_clone(pm); lyn_obj_del(c, "_pos"); lyn_arr_push(lyn_obj_get(ast, "permissions"), c); }
    if (ep) {
        LynVal *o = base_of(m, d);
        lyn_obj_set_str(o, "method", lyn_as_str(lyn_arr_get(ep, 0), "GET"));
        lyn_obj_set_str(o, "path", lyn_as_str(lyn_arr_get(ep, 1), "/"));
        lyn_obj_set_str(o, "fn", d->qname);
        lyn_obj_set(o, "params", lyn_clone(params));
        lyn_arr_push(lyn_obj_get(ast, "endpoints"), o);
    }
    if (d->guarded || ad || lyn_obj_has(an, "Scheduled") || lyn_obj_has(an, "Service")) {
        LynVal *o = base_of(m, d);
        lyn_obj_set_str(o, "wire", d->wire);
        lyn_obj_set_bool(o, "browser", d->guarded && d->called);
        lyn_obj_set(o, "signature", signature_of(&d->proto));
        lyn_obj_set(o, "params", lyn_clone(params));
        lyn_obj_set_bool(o, "takesAll", takes_all(&d->proto));
        lyn_arr_push(lyn_obj_get(ast, "functions"), o);
    }
    if (ad) {
        LynVal *o = base_of(m, d);
        static const char *const COPY[] = {"confirm", "submitLabel", "groupOrder", NULL};
        const char *title = lyn_obj_get_str(ad, "title", lyn_obj_get_str(ad, "label", d->name));
        const char *type = lyn_obj_get_str(ad, "type", lyn_obj_get_str(ad, "renderer", lyn_obj_get_str(ad, "kind", "table")));
        lyn_obj_set_str(o, "fn", d->qname);
        lyn_obj_set_str(o, "group", lyn_obj_get_str(ad, "group", "General"));
        lyn_obj_set_str(o, "label", title);
        lyn_obj_set_str(o, "title", title);
        lyn_obj_set_str(o, "description", lyn_obj_get_str(ad, "description", d->doc));
        lyn_obj_set_str(o, "renderer", type);
        lyn_obj_set_str(o, "type", type);
        lyn_obj_set_str(o, "icon", lyn_obj_get_str(ad, "icon", ""));
        lyn_obj_set_int(o, "order", lyn_obj_get_int(ad, "order", 100));
        lyn_obj_set_bool(o, "danger", lyn_obj_get_bool(ad, "danger", false));
        for (int i = 0; COPY[i]; i++) if (lyn_obj_has(ad, COPY[i])) lyn_obj_set(o, COPY[i], lyn_clone(lyn_obj_get(ad, COPY[i])));
        lyn_obj_set_str(o, "kind", ep ? "endpoint" : d->guarded ? "rpc" : "admin_rpc");
        lyn_obj_set_str(o, "method", ep ? lyn_as_str(lyn_arr_get(ep, 0), "GET") : "POST");
        if (ep) lyn_obj_set_str(o, "path", lyn_as_str(lyn_arr_get(ep, 1), "/"));
        lyn_obj_set(o, "params", lyn_clone(params));
        lyn_arr_push(lyn_obj_get(ast, "admin"), o);
    }
    lyn_free(params);
}

static void write_module(LynModule *m, LynCompileResult *res) {
    LynBuf c, js, others;
    lynbuf_init(&c); lynbuf_init(&js); lynbuf_init(&others);
    lynbuf_puts(&js, "");
    lynbuf_puts(&others, "");
    names_of_others(m, &others);
    lynbuf_puts(&c, "/* Made by lync from the .lync file below */\n#include \"lyn.h\"\n#include \"lyn_rt.h\"\n#include <ctype.h>\n#include <math.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <time.h>\n");
    bool said = false;
    for (int i = 0; i < m->nd; i++) {
        LynDecl *d = &m->d[i];
        /* not lines of the .lync file: the C compiler names them so, and the next #line goes back to the file */
        if (!said && d->s >= m->after_includes) { if (*others.data) { lynbuf_puts(&c, "\n#line 1 \"names of other files\"\n"); lynbuf_puts(&c, others.data); } said = true; }
        if (d->kind != D_COMP) {
            c_line(&c, &m->src, d->s);
            lynbuf_append(&c, m->src.text + d->s, d->e - d->s);
            lynbuf_putc(&c, '\n');
            if (d->kind == D_FN && d->anns->u.o.len) { write_wrappers(d, &c); describe_fn(m, d, res->ast); }
            continue;
        }
        LynCompOut o;
        lyn_compile_component(m, d, &o);
        lynbuf_puts(&c, o.c);
        lynbuf_putc(&c, '\n');
        lynbuf_puts(&js, o.js);
        LynVal *cm = base_of(m, d);
        lyn_obj_set_bool(cm, "is_reactive", *o.js != '\0');
        lyn_obj_set_str(cm, "js", o.js);
        lyn_obj_set_bool(cm, "needs_blocks", o.blocks);
        lyn_obj_set_bool(cm, "needs_context", o.context);
        lyn_obj_set_bool(cm, "needs_server", o.server);
        lyn_obj_set_bool(cm, "needs_live", o.live);
        lyn_arr_push(lyn_obj_get(res->ast, "components"), cm);
        const LynVal *pm = lyn_obj_get(d->anns, "Permission");
        if (pm && (lyn_obj_has(pm, "label") || lyn_obj_has(pm, "group"))) { LynVal *x = lyn_clone(pm); lyn_obj_del(x, "_pos"); lyn_arr_push(lyn_obj_get(res->ast, "permissions"), x); }
        free(o.c);
        free(o.js);
    }
    res->c_src = lynbuf_steal(&c);
    res->js_src = lynbuf_steal(&js);
    lynbuf_free(&others);
}

static LynCompileResult **compile_all(const char *root, const char *const *paths, const char *const *sources, size_t n, const char *const *helpers, size_t nh, bool alone) {
    LynCompileResult **out = (LynCompileResult **)calloc(n + 1, sizeof(*out));
    LynProject pr = {.alone = alone, .n = (int)n, .seen = lyn_obj()};
    pr.m = (LynModule *)calloc(n + 1, sizeof(LynModule));
    char **texts = (char **)calloc(n + 1, sizeof(char *)), path[64];
    g_root = root;
    static const char *const SDK[] = {"lyn_val", "lyn_core", "lyn_crypto", "lyn_db", "lyn_auth", "lyn_html", "lyn_batteries", "lyn_eval", "lyn_runtime", NULL};
    for (int i = 0; SDK[i]; i++) { snprintf(path, sizeof(path), "src/%s.h", SDK[i]); read_header(&pr, path, true); }
    std_protos(&pr);
    static const char *const LISTS[] = {"components", "functions", "endpoints", "inits", "jobs", "scheduled", "permissions", "permissionUses", "admin", NULL};
    for (size_t i = 0; i < n; i++) {
        LynModule *m = &pr.m[i];
        out[i] = (LynCompileResult *)calloc(1, sizeof(LynCompileResult));
        out[i]->errors = lyn_arr();
        out[i]->ast = lyn_obj();
        for (int k = 0; LISTS[k]; k++) lyn_obj_set(out[i]->ast, LISTS[k], lyn_arr());
        size_t len = 0;
        texts[i] = sources && sources[i] ? lyn_strdup(sources[i]) : lyn_read_file_alloc(paths[i], &len);
        bool missing = !texts[i];
        if (missing) texts[i] = lyn_strdup("");
        size_t whole = sources && sources[i] ? strlen(texts[i]) : missing ? 0 : len;
        m->pr = &pr;
        m->ns = "";
        m->src = (LynSrc){.path = paths[i], .text = texts[i], .len = strlen(texts[i]), .errors = out[i]->errors, .mem = &pr.mem};
        if (missing) lyn_src_error(&m->src, 0, "FILE", "This file can't be read");
        else if (whole != m->src.len) lyn_src_error(&m->src, m->src.len, "SYNTAX", "There is a character with the number 0 here. A source file is text");
        else read_module(m);
    }
    for (size_t i = 0; i < n; i++) name_decls(&pr.m[i]);
    check_names(&pr, NULL);
    if (!alone) {
        LynVal *said = lyn_obj();
        for (size_t i = 0; i < nh; i++) { char *t = lyn_read_file_alloc(helpers[i], NULL); if (t) texts_of(said, t, 0, strlen(t)); free(t); }
        check_permissions(&pr, said, out);
        lyn_free(said);
    }
    /* components first: they say which functions the browser calls */
    for (size_t i = 0; i < n; i++) write_module(&pr.m[i], out[i]);
    for (size_t i = 0; i < n; i++) {
        LynVal *fns = lyn_obj_get(out[i]->ast, "functions");
        for (size_t k = 0; k < lyn_arr_len(fns); k++) {
            LynVal *f = lyn_arr_get(fns, k);
            const LynDecl *d = in_module(&pr.m[i], lyn_obj_get_str(f, "short", ""));
            lyn_obj_set_bool(f, "browser", d && d->guarded && d->called);
            lyn_obj_set(f, "callers", d && d->callers ? lyn_clone(d->callers) : lyn_arr());
        }
        lyn_obj_set_str(out[i]->ast, "file", paths[i]);
        lyn_obj_set_str(out[i]->ast, "namespace", pr.m[i].ns);
        out[i]->ok = lyn_arr_len(out[i]->errors) == 0;
    }
    for (size_t i = 0; i < n; i++) { for (int k = 0; k < pr.m[i].nd; k++) { lyn_free(pr.m[i].d[k].anns); lyn_free(pr.m[i].d[k].callers); } lyn_free(pr.m[i].anns); free(texts[i]); }
    free(texts);
    free(pr.m);
    lyn_free(pr.seen);
    lyn_mem_free(&pr.mem);
    g_root = NULL;
    return out;
}

LynCompileResult **lyn_compile_files(const char *root, const char *const *paths, const char *const *sources, size_t n, const char *const *helpers, size_t nh) {
    return compile_all(root, paths, sources, n, helpers, nh, false);
}

/* ================= The component graph of Studio ================= */

static const char *shown(const char *root, const char *path) {
    size_t n = root ? strlen(root) : 0;
    while (n > 1 && root[n - 1] == '/') n--;
    return n && strncmp(path, root, n) == 0 && path[n] == '/' ? path + n + 1 : path;
}

static void graph_use(LynVal *contexts, const char *kind, const char *key, const char *who, bool write, const LynVal *dflt) {
    char id[600];
    snprintf(id, sizeof(id), "%s:%s", kind, key);
    LynVal *x = lyn_obj_get(contexts, id);
    if (!x) {
        x = lyn_obj();
        lyn_obj_set_str(x, "id", id);
        lyn_obj_set_str(x, "key", key);
        lyn_obj_set_str(x, "kind", kind);
        lyn_obj_set(x, "default", lyn_null());
        lyn_obj_set(x, "readers", lyn_arr());
        lyn_obj_set(x, "writers", lyn_arr());
        lyn_obj_set(contexts, id, x);
        x = lyn_obj_get(contexts, id);
    }
    if (dflt && dflt->type != LYN_NULL && lyn_obj_get(x, "default")->type == LYN_NULL) lyn_obj_set(x, "default", lyn_clone(dflt));
    LynVal *list = lyn_obj_get(x, write ? "writers" : "readers");
    for (size_t i = 0; i < lyn_arr_len(list); i++) if (strcmp(lyn_as_str(lyn_arr_get(list, i), ""), who) == 0) return;
    lyn_arr_push(list, lyn_str(who));
}

static void graph_problems(LynVal *problems, const LynVal *errors, size_t from, const char *root) {
    for (size_t i = from; i < lyn_arr_len(errors); i++) {
        const LynVal *e = lyn_arr_get(errors, i);
        const char *code = lyn_obj_get_str(e, "code", "");
        if (strcmp(code, "SYNTAX") != 0 && strcmp(code, "FILE") != 0) continue;
        LynVal *p = lyn_obj();
        lyn_obj_set_str(p, "file", shown(root, lyn_obj_get_str(e, "file", "")));
        lyn_obj_set_int(p, "line", lyn_obj_get_int(e, "line", 0));
        lyn_obj_set_str(p, "message", lyn_obj_get_str(e, "message", ""));
        lyn_arr_push(problems, p);
    }
}

LynVal *lyn_graph_files(const char *root, const char *const *paths, size_t n, const char *const *helpers, size_t nh) {
    LynProject pr = {.n = (int)n, .seen = lyn_obj()};
    pr.m = (LynModule *)calloc(n + 1, sizeof(LynModule));
    char **texts = (char **)calloc(n + 1, sizeof(char *));
    LynVal **errs = (LynVal **)calloc(n + 1, sizeof(LynVal *));
    LynVal *out = lyn_obj(), *files = lyn_arr(), *contexts = lyn_obj(), *problems = lyn_arr();
    g_root = root;
    for (size_t i = 0; i < n; i++) {
        LynModule *m = &pr.m[i];
        size_t len = 0;
        errs[i] = lyn_arr();
        texts[i] = lyn_read_file_alloc(paths[i], &len);
        bool missing = !texts[i];
        if (missing) texts[i] = lyn_strdup("");
        m->pr = &pr;
        m->ns = "";
        m->src = (LynSrc){.path = paths[i], .text = texts[i], .len = strlen(texts[i]), .errors = errs[i], .mem = &pr.mem};
        if (missing) lyn_src_error(&m->src, 0, "FILE", "This file can't be read");
        else if (len != m->src.len) lyn_src_error(&m->src, m->src.len, "SYNTAX", "There is a character with the number 0 here. A source file is text");
        else read_module(m);
    }
    for (size_t i = 0; i < n; i++) name_decls(&pr.m[i]);
    for (size_t i = 0; i < n; i++) {
        LynModule *m = &pr.m[i];
        const char *file = shown(root, paths[i]);
        graph_problems(problems, errs[i], 0, root);
        size_t said = lyn_arr_len(errs[i]);
        LynVal *comps = lyn_arr();
        for (int k = 0; k < m->nd; k++) {
            LynDecl *d = &m->d[k];
            if (d->kind == D_RAW) continue;
            if (d->kind == D_FN) { /* any function may read or set a request value */
                LynVal *uses = lyn_server_context_uses(m, d->body, d->e);
                for (size_t u = 0; u < lyn_arr_len(uses); u++) {
                    const LynVal *x = lyn_arr_get(uses, u);
                    graph_use(contexts, "server", lyn_obj_get_str(x, "key", ""), d->qname, strcmp(lyn_obj_get_str(x, "access", ""), "write") == 0, NULL);
                }
                lyn_free(uses);
                continue;
            }
            LynVal *g = lyn_component_graph(m, d, errs[i]), *uses = lyn_arr();
            const LynVal *hooks = lyn_obj_get(g, "hooks"), *assigned = lyn_obj_get(g, "assigned"), *server = lyn_obj_get(g, "server");
            for (size_t h = 0; h < lyn_arr_len(hooks); h++) {
                const LynVal *x = lyn_arr_get(hooks, h);
                const char *key = lyn_obj_get_str(x, "key", ""), *var = lyn_obj_get_str(x, "variable", "");
                bool write = lyn_obj_has(assigned, var);
                graph_use(contexts, "client", key, d->qname, false, lyn_obj_get(x, "default"));
                if (write) graph_use(contexts, "client", key, d->qname, true, NULL);
                LynVal *u = lyn_obj();
                char id[600];
                snprintf(id, sizeof(id), "client:%s", key);
                lyn_obj_set_str(u, "id", id);
                lyn_obj_set_str(u, "key", key);
                lyn_obj_set_str(u, "kind", "client");
                lyn_obj_set_str(u, "access", write ? "write" : "read");
                lyn_obj_set_str(u, "variable", var);
                lyn_arr_push(uses, u);
            }
            for (size_t s = 0; s < lyn_arr_len(server); s++) {
                const LynVal *x = lyn_arr_get(server, s);
                const char *key = lyn_obj_get_str(x, "key", ""), *access = lyn_obj_get_str(x, "access", "read");
                graph_use(contexts, "server", key, d->qname, strcmp(access, "write") == 0, NULL);
                LynVal *u = lyn_obj();
                char id[600];
                snprintf(id, sizeof(id), "server:%s", key);
                lyn_obj_set_str(u, "id", id);
                lyn_obj_set_str(u, "key", key);
                lyn_obj_set_str(u, "kind", "server");
                lyn_obj_set_str(u, "access", access);
                lyn_arr_push(uses, u);
            }
            LynVal *c = lyn_obj(), *anns = lyn_clone(d->anns);
            for (size_t a = 0; a < anns->u.o.len; a++) lyn_obj_del(anns->u.o.entries[a].val, "_pos");
            lyn_obj_set_str(c, "id", d->qname);
            lyn_obj_set_str(c, "name", d->name);
            lyn_obj_set_str(c, "file", file);
            lyn_obj_set_int(c, "line", lyn_src_line(&m->src, d->name_at));
            lyn_obj_set_str(c, "kind", "component");
            lyn_obj_set(c, "route", lyn_null());
            lyn_obj_set(c, "layouts", lyn_arr());
            lyn_obj_set(c, "props", lyn_clone(lyn_obj_get(g, "props")));
            lyn_obj_set(c, "renders", lyn_clone(lyn_obj_get(g, "renders")));
            lyn_obj_set(c, "contexts", uses);
            lyn_obj_set(c, "annotations", anns);
            lyn_arr_push(comps, c);
            lyn_free(g);
        }
        graph_problems(problems, errs[i], said, root);
        lyn_arr_push(files, comps);
    }
    /* What the C files of the app (bootstrap.c and the like) set for every request */
    for (size_t i = 0; i < nh; i++) {
        size_t len = 0;
        char *t = lyn_read_file_alloc(helpers[i], &len);
        if (!t) continue;
        LynVal *quiet = lyn_arr();
        LynModule m = {.pr = &pr, .ns = "", .src = {.path = helpers[i], .text = t, .len = strlen(t), .errors = quiet, .mem = &pr.mem}};
        LynVal *uses = lyn_server_context_uses(&m, 0, m.src.len);
        for (size_t u = 0; u < lyn_arr_len(uses); u++) {
            const LynVal *x = lyn_arr_get(uses, u);
            graph_use(contexts, "server", lyn_obj_get_str(x, "key", ""), shown(root, helpers[i]), strcmp(lyn_obj_get_str(x, "access", ""), "write") == 0, NULL);
        }
        lyn_free(uses);
        lyn_free(quiet);
        free(t);
    }
    lyn_obj_set(out, "files", files);
    lyn_obj_set(out, "contexts", contexts);
    lyn_obj_set(out, "problems", problems);
    for (size_t i = 0; i < n; i++) { for (int k = 0; k < pr.m[i].nd; k++) { lyn_free(pr.m[i].d[k].anns); lyn_free(pr.m[i].d[k].callers); } lyn_free(pr.m[i].anns); free(texts[i]); lyn_free(errs[i]); }
    free(texts);
    free(errs);
    free(pr.m);
    lyn_free(pr.seen);
    lyn_mem_free(&pr.mem);
    g_root = NULL;
    return out;
}

LynCompileResult *lyn_compile_source(const char *source, const char *filename) {
    const char *f = filename ? filename : "App.lync", *s = source ? source : "";
    LynCompileResult **all = compile_all(NULL, &f, &s, 1, NULL, 0, true), *one = all[0];
    free(all);
    return one;
}

LynCompileResult *lyn_compile_file(const char *filepath) {
    LynCompileResult **all = compile_all(NULL, &filepath, NULL, 1, NULL, 0, true), *one = all[0];
    free(all);
    return one;
}

void lyn_compile_free(LynCompileResult *res) {
    if (!res) return;
    lyn_free(res->ast);
    free(res->c_src);
    free(res->js_src);
    lyn_free(res->errors);
    free(res);
}

/* ================= What the C compiler says ================= */

/* "file:line:col: error: text" -> errors; false when nothing could be read from it */
/* A name that isn't there, as clang and gcc say it -> in the words of the other messages */
static bool plain_words(LynBuf *m, const char *msg) {
    static const struct { const char *before, *after; bool fn; } W[] = {{"call to undeclared function '", "", true}, {"implicit declaration of function '", "", true},
        {"use of undeclared identifier '", "", false}, {"'", "' undeclared", false}, {NULL, NULL, false}};
    for (int i = 0; W[i].before; i++) {
        size_t n = strlen(W[i].before);
        if (strncmp(msg, W[i].before, n) != 0) continue;
        const char *e = strchr(msg + n, '\'');
        if (!e || strncmp(e, W[i].after, strlen(W[i].after)) != 0) continue;
        char name[120];
        snprintf(name, sizeof(name), "%.*s", (int)(e - msg - (ptrdiff_t)n), msg + n);
        static const char *const HOOK[] = {"state", "context", "live", NULL};
        for (int h = 0; HOOK[h]; h++) if (strcmp(name, HOOK[h]) == 0) { lynbuf_appendf(m, "%s(...) stands alone, in the body of a component: LynVal *%s = %s(...);", name, *name == 's' ? "n" : *name == 'c' ? "cart" : "rows", name); return true; }
        const char *near = strstr(e, "did you mean '"), *q = near ? strchr(near + 14, '\'') : NULL;
        lynbuf_appendf(m, W[i].fn ? "There is no function %s here. Is its header included?" : "There is no %s here", name);
        if (q && strncmp(near + 14, "__", 2) != 0) lynbuf_appendf(m, "%s Did you mean %.*s?", W[i].fn ? "" : ".", (int)(q - near - 14), near + 14);
        return true;
    }
    return false;
}

bool lyn_cc_errors(const char *said, LynVal *errors) {
    size_t before = lyn_arr_len(errors);
    for (const char *p = said; p && *p;) {
        size_t n = strcspn(p, "\n");
        char *l = lyn_strndup(p, n), *e = strstr(l, ": error: "), *fatal = strstr(l, ": fatal error: ");
        if (fatal) e = fatal;
        p += n;
        if (*p) p++;
        if (e) {
            const char *msg = e + (fatal ? 15 : 9);
            *e = '\0';
            int nums[2] = {0, 0}, k = 0;
            for (char *c; k < 2 && (c = strrchr(l, ':')) && c[1] && strspn(c + 1, "0123456789") == strlen(c + 1); k++) { nums[k] = atoi(c + 1); *c = '\0'; }
            LynVal *o = lyn_obj();
            lyn_obj_set_str(o, "file", l);
            lyn_obj_set_int(o, "line", k == 2 ? nums[1] : nums[0] ? nums[0] : 1);
            lyn_obj_set_int(o, "col", k == 2 ? nums[0] : 1);
            lyn_obj_set_str(o, "code", "C");
            LynBuf m; lynbuf_init(&m);
            if (strstr(msg, "generic") && (strstr(msg, "association") || strstr(msg, "compatible"))) {
                const char *q = strchr(msg, '\''), *r = q ? strchr(q + 1, '\'') : NULL;
                lynbuf_appendf(&m, "Markup can't show this value%s%.*s%s. It can show LynVal *, text, bool and numbers", q && r ? ": it is a " : "", q && r ? (int)(r - q - 1) : 0, q ? q + 1 : "", "");
            } else if (!plain_words(&m, msg)) lynbuf_puts(&m, msg);
            char *w = strstr(m.data, " [-W");
            if (w) *w = '\0';
            lyn_obj_set_str(o, "message", m.data);
            lynbuf_free(&m);
            bool twice = false;
            for (size_t i = before; i < lyn_arr_len(errors); i++) { const LynVal *x = lyn_arr_get(errors, i); twice = twice || (lyn_obj_get_int(x, "line", 0) == lyn_obj_get_int(o, "line", 0) && strcmp(lyn_obj_get_str(x, "message", ""), lyn_obj_get_str(o, "message", "")) == 0 && strcmp(lyn_obj_get_str(x, "file", ""), l) == 0); }
            if (twice || lyn_arr_len(errors) > 100) lyn_free(o); else lyn_arr_push(errors, o);
        }
        free(l);
    }
    return lyn_arr_len(errors) > before;
}
