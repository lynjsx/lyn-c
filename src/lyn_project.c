#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "lyn_project.h"
#include "lyn_core.h"
#include "lyn_crypto.h"
#include "lyn_runtime.h"
#include "lyn_runtime_files.h"

#include <ctype.h>
#include <dirent.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* =========================================================================
 * File Discovery
 * ========================================================================= */

static void scan_ext_files(const char *dir, const char *ext, LynVal *out_paths) {
    DIR *dp = opendir(dir);
    if (!dp) return;
    size_t el = strlen(ext);
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char full[PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, de->d_name) >= (int)sizeof(full)) continue;
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode) && (stat(full, &st) != 0 || S_ISDIR(st.st_mode))) continue;
        if (S_ISDIR(st.st_mode)) {
            if (strcmp(de->d_name, "node_modules") == 0 || strcmp(de->d_name, ".lyn-cache") == 0 ||
                strcmp(de->d_name, "build") == 0 || strcmp(de->d_name, "data") == 0 ||
                strcmp(de->d_name, "public") == 0 || strcmp(de->d_name, "tests") == 0) continue;
            scan_ext_files(full, ext, out_paths);
        } else if (S_ISREG(st.st_mode)) {
            size_t nl = strlen(de->d_name);
            if (nl > el && strcmp(de->d_name + nl - el, ext) == 0) {
                lyn_arr_push(out_paths, lyn_str(full));
            }
        }
    }
    closedir(dp);
}

static int cmp_str_ptr(const void *a, const void *b) {
    const LynVal *va = *(const LynVal *const *)a;
    const LynVal *vb = *(const LynVal *const *)b;
    return strcmp(lyn_as_str(va, ""), lyn_as_str(vb, ""));
}

void lyn_source_files(const char *dir, LynVal *out_paths) {
    scan_ext_files(dir, ".lync", out_paths);
    if (out_paths && out_paths->type == LYN_ARR && out_paths->u.a.len > 1) {
        qsort(out_paths->u.a.items, out_paths->u.a.len, sizeof(LynVal *), cmp_str_ptr);
    }
}

void lyn_c_helper_files(const char *dir, LynVal *out_paths) {
    /* Include root bootstrap.c plus any .c under src/ or ui/ */
    char boot[PATH_MAX];
    snprintf(boot, sizeof(boot), "%s/bootstrap.c", dir);
    if (access(boot, R_OK) == 0) lyn_arr_push(out_paths, lyn_str(boot));
    const char *subs[] = {"src", "ui", "lib", NULL};
    for (int i = 0; subs[i]; i++) {
        char sub[PATH_MAX];
        snprintf(sub, sizeof(sub), "%s/%s", dir, subs[i]);
        scan_ext_files(sub, ".c", out_paths);
    }
    if (out_paths && out_paths->type == LYN_ARR && out_paths->u.a.len > 1) {
        qsort(out_paths->u.a.items, out_paths->u.a.len, sizeof(LynVal *), cmp_str_ptr);
    }
}

/* =========================================================================
 * Route Discovery & Helpers
 * ========================================================================= */

static void file_to_route(const char *pages_dir, const char *filepath, char *out, size_t cap) {
    size_t plen = strlen(pages_dir);
    const char *rel = filepath + plen;
    while (*rel == '/') rel++;
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", rel);
    size_t bl = strlen(buf);
    if (bl > 5 && strcmp(buf + bl - 5, ".lync") == 0) buf[bl - 5] = '\0';

    LynBuf rb; lynbuf_init(&rb);
    char *p = buf;
    while (p && *p) {
        char *sl = strchr(p, '/');
        if (sl) *sl = '\0';
        if (lyn_strcasecmp(p, "index") != 0) {
            lynbuf_putc(&rb, '/');
            if (p[0] == '[' || p[0] == '{') lynbuf_puts(&rb, p);
            else for (char *q = p; *q; q++) lynbuf_putc(&rb, (char)tolower((unsigned char)*q));
        }
        p = sl ? sl + 1 : NULL;
    }
    if (rb.len == 0) lynbuf_putc(&rb, '/');
    snprintf(out, cap, "%s", rb.data);
    lynbuf_free(&rb);
}

static bool route_is_dynamic(const char *path) {
    return strchr(path, ':') != NULL || strchr(path, '[') != NULL || strchr(path, '{') != NULL;
}

static int route_priority_cmp(const void *a, const void *b) {
    const LynVal *ra = *(const LynVal *const *)a;
    const LynVal *rb = *(const LynVal *const *)b;
    const char *pa = lyn_obj_get_str(ra, "path", "");
    const char *pb = lyn_obj_get_str(rb, "path", "");
    bool da = route_is_dynamic(pa), db = route_is_dynamic(pb);
    if (da != db) return da ? 1 : -1;
    return strcmp(pa, pb);
}

static void db_table_live_hook(const char *table, bool is_write, void *ud) {
    LynApp *app = (LynApp *)ud;
    if (is_write && app) {
        char ch[96];
        snprintf(ch, sizeof(ch), "table:%s", table);
        LynVal *ev = lyn_obj();
        lyn_obj_set_str(ev, "table", table);
        lyn_live_emit(&app->live, ch, ev);
        lyn_free(ev);
    }
}

static void add_error(LynVal *errors, const char *code, const char *file, int64_t line, const char *msg) {
    LynVal *e = lyn_obj();
    lyn_obj_set_str(e, "code", code);
    if (file && *file) { lyn_obj_set_str(e, "file", file); lyn_obj_set_int(e, "line", line); }
    lyn_obj_set_str(e, "message", msg);
    lyn_arr_push(errors, e);
}

#if defined(__APPLE__)
#define LIB_EXT "dylib"
#else
#define LIB_EXT "so"
#endif

/* lyn.json: "cc": ["-lcurl"] adds to what the C compiler gets */
static bool build_native_bundle(LynApp *app, const char *const *c_files, size_t n_c,
                                const char *hash, char *out_path, size_t cap, LynVal *errors) {
    char dir[PATH_MAX], tmp[PATH_MAX + 64], inc1[PATH_MAX + 32], inc3[PATH_MAX + 16], inc4[PATH_MAX + 16];
    if (snprintf(dir, sizeof(dir), "%s/.lyn-cache/bin", app->root_dir) >= (int)sizeof(dir)) return false;
    lyn_mkdir_p(dir);
    snprintf(out_path, cap, "%s/app_%.16s." LIB_EXT, dir, hash);
    if (access(out_path, R_OK) == 0) return true;

    snprintf(tmp, sizeof(tmp), "%s/new_%d_%.16s." LIB_EXT, dir, (int)getpid(), hash);
    snprintf(inc1, sizeof(inc1), "-I%s/.lyn-cache/sdk", app->root_dir);
    snprintf(inc3, sizeof(inc3), "-I%s", app->root_dir);
    const LynVal *more = lyn_obj_get(app->config, "cc");
    static const char *const FLAGS[] = {"-O1", "-std=gnu11", "-fPIC", "-Wno-unused", "-Werror=implicit-function-declaration", "-Werror=int-conversion",
        "-Werror=incompatible-pointer-types", "-Werror=return-type", "-Werror=implicit-int", NULL};

    char **argv = (char **)calloc(n_c * 2 + lyn_arr_len(more) + 40, sizeof(char *));
    size_t a = 0;
    argv[a++] = (char *)lyn_cc_bin();
    for (int i = 0; FLAGS[i]; i++) argv[a++] = (char *)FLAGS[i];
    argv[a++] = inc1;
    argv[a++] = inc3;
#if defined(__APPLE__)
    /* Names of lyn.h come from this program. Without the loader a library of the system that has the name too would
     * win: macOS has a cache_get of its own. */
    char self[PATH_MAX];
    uint32_t room = sizeof(self);
    argv[a++] = "-bundle";
    if (_NSGetExecutablePath(self, &room) == 0) { argv[a++] = "-bundle_loader"; argv[a++] = self; }
    argv[a++] = "-undefined";
    argv[a++] = "dynamic_lookup";
    if (access("/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/include/sqlite3.h", R_OK) == 0) { /* for a compiler that isn't Apple's */
        snprintf(inc4, sizeof(inc4), "-idirafter/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/include");
        argv[a++] = inc4;
    }
#else
    (void)inc4;
    argv[a++] = "-shared";
    argv[a++] = "-Wl,-Bsymbolic"; /* the functions of the app before those of a library with the same name */
#endif
    argv[a++] = "-o";
    argv[a++] = tmp;
    for (size_t i = 0; i < n_c; i++) argv[a++] = (char *)c_files[i];
    for (size_t i = 0; i < lyn_arr_len(more); i++) argv[a++] = (char *)lyn_as_str(lyn_arr_get(more, i), "");

    LynBuf out; lynbuf_init(&out);
    lynbuf_puts(&out, "");
    bool ok = lyn_run_cc(argv, &out);
    free(argv);
    if (ok && rename(tmp, out_path) != 0) { ok = false; lynbuf_appendf(&out, "\n%s can't be written", out_path); }
    if (!ok) {
        if (!lyn_cc_errors(out.data, errors)) add_error(errors, "C", NULL, 0, out.data);
        unlink(tmp);
    }
    lynbuf_free(&out);
    return ok;
}

/* Old builds and files that a killed process left; the newest ones stay */
static void clean_cache(const char *root) {
    char dir[PATH_MAX];
    if (snprintf(dir, sizeof(dir), "%s/.lyn-cache/bin", root) >= (int)sizeof(dir)) return;
    DIR *dp = opendir(dir);
    if (!dp) return;
    time_t now = time(NULL);
    struct dirent *de;
    while ((de = readdir(dp))) {
        if (strncmp(de->d_name, "app_", 4) != 0 && strncmp(de->d_name, "new_", 4) != 0) continue;
        char p[PATH_MAX + 300];
        struct stat st;
        snprintf(p, sizeof(p), "%s/%s", dir, de->d_name);
        if (lstat(p, &st) == 0 && S_ISREG(st.st_mode) && now - st.st_mtime > 7 * 86400) unlink(p);
    }
    closedir(dp);
}

static void hash_files(LynBuf *b, const LynVal *paths) {
    for (size_t i = 0; i < lyn_arr_len(paths); i++) {
        const char *p = lyn_as_str(lyn_arr_get(paths, i), "");
        size_t n = 0;
        char *t = lyn_read_file_alloc(p, &n);
        lynbuf_puts(b, p);
        lynbuf_putc(b, '\0');
        if (t) lynbuf_append(b, t, n);
        lynbuf_putc(b, '\0');
        free(t);
    }
}

static bool under(const char *dir, const char *path) { size_t n = strlen(dir); return strncmp(path, dir, n) == 0 && path[n] == '/'; }

static void add_route(LynApp *app, const LynVal *comp, const char *path, LynVal *errors) {
    for (size_t i = 0; i < lyn_arr_len(app->routes); i++) {
        const LynVal *r = lyn_arr_get(app->routes, i);
        if (strcmp(lyn_obj_get_str(r, "path", ""), path) != 0) continue;
        char msg[1200];
        snprintf(msg, sizeof(msg), "%s already answers at %s", lyn_obj_get_str(r, "component", ""), path);
        add_error(errors, "DUPLICATE", lyn_obj_get_str(comp, "file", ""), lyn_obj_get_int(comp, "line", 1), msg);
        return;
    }
    LynVal *r = lyn_obj();
    lyn_obj_set_str(r, "path", path);
    lyn_obj_set_str(r, "component", lyn_obj_get_str(comp, "name", ""));
    lyn_obj_set_str(r, "file", lyn_obj_get_str(comp, "file", ""));
    lyn_arr_push(app->routes, r);
}

static void one_only(char **slot, const LynVal *comp, const char *what, LynVal *errors) {
    const char *name = lyn_obj_get_str(comp, "name", "");
    if (*slot && strcmp(*slot, name) != 0) {
        char msg[1200];
        snprintf(msg, sizeof(msg), "%s and %s are both the %s of this app. There can be one", *slot, name, what);
        add_error(errors, "DUPLICATE", lyn_obj_get_str(comp, "file", ""), lyn_obj_get_int(comp, "line", 1), msg);
        return;
    }
    free(*slot);
    *slot = lyn_strdup(name);
}

/* Which address, layout and "not found" page the components of one file are */
static void find_pages(LynApp *app, const char *pages_dir, const char *file, const LynVal *comps, LynVal *errors) {
    const char *base = strrchr(file, '/');
    base = base ? base + 1 : file;
    bool routed = false;
    for (size_t k = 0; k < lyn_arr_len(comps); k++) routed = routed || lyn_obj_has(lyn_obj_get(lyn_arr_get(comps, k), "annotations"), "Route");
    for (size_t k = 0; k < lyn_arr_len(comps); k++) {
        const LynVal *cm = lyn_arr_get(comps, k), *anns = lyn_obj_get(cm, "annotations");
        const char *name = lyn_obj_get_str(cm, "short", "");
        bool page = under(pages_dir, file) && k == 0;
        if (lyn_obj_has(anns, "Layout") || lyn_strcasecmp(name, "Layout") == 0 || (page && lyn_strcasecmp(base, "layout.lync") == 0)) one_only(&app->layout_comp, cm, "layout", errors);
        else if (lyn_obj_has(anns, "NotFound") || lyn_strcasecmp(name, "NotFound") == 0 || (page && (lyn_strcasecmp(base, "notfound.lync") == 0 || lyn_strcasecmp(base, "not_found.lync") == 0)))
            one_only(&app->notfound_comp, cm, "page for wrong addresses", errors);
        else if (lyn_obj_has(anns, "Route")) add_route(app, cm, lyn_as_str(lyn_arr_get(lyn_obj_get(lyn_obj_get(anns, "Route"), "_args"), 0), "/"), errors);
        else if (page && !routed) {
            char path[512];
            file_to_route(pages_dir, file, path, sizeof(path));
            add_route(app, cm, path, errors);
        }
    }
}

/* The folder of the pages: "pages" of lyn.json, ui/pages, or one of the other usual places */
static void find_pages_dir(const char *root, const LynVal *config, char *out, size_t cap) {
    snprintf(out, cap, "%s/%s", root, lyn_obj_get_str(config, "pages", "ui/pages"));
    static const char *const OTHER[] = {"ui/Pages", "src/pages", NULL};
    for (int i = 0; access(out, F_OK) != 0 && OTHER[i]; i++) {
        char alt[PATH_MAX + 300];
        snprintf(alt, sizeof(alt), "%s/%s", root, OTHER[i]);
        if (access(alt, F_OK) == 0) snprintf(out, cap, "%s", alt);
    }
}

static int by_file_line(const void *a, const void *b) {
    const LynVal *x = *(const LynVal *const *)a, *y = *(const LynVal *const *)b;
    int c = strcmp(lyn_obj_get_str(x, "file", ""), lyn_obj_get_str(y, "file", ""));
    return c ? c : (int)(lyn_obj_get_int(x, "line", 0) - lyn_obj_get_int(y, "line", 0));
}
static int by_id(const void *a, const void *b) {
    return strcmp(lyn_obj_get_str(*(const LynVal *const *)a, "id", ""), lyn_obj_get_str(*(const LynVal *const *)b, "id", ""));
}

LynVal *lyn_app_graph(const char *root_dir, const LynVal *config) {
    LynVal *lync = lyn_arr(), *helpers = lyn_arr();
    lyn_source_files(root_dir, lync);
    lyn_c_helper_files(root_dir, helpers);
    size_t n = lyn_arr_len(lync), nh = lyn_arr_len(helpers);
    const char **paths = (const char **)calloc(n + 1, sizeof(char *)), **hp = (const char **)calloc(nh + 1, sizeof(char *));
    for (size_t i = 0; i < n; i++) paths[i] = lyn_as_str(lyn_arr_get(lync, i), "");
    for (size_t i = 0; i < nh; i++) hp[i] = lyn_as_str(lyn_arr_get(helpers, i), "");
    LynVal *g = lyn_graph_files(root_dir, paths, n, hp, nh);
    const LynVal *files = lyn_obj_get(g, "files");

    /* Pages, the layout and the page for wrong addresses, found as the app finds them when it starts */
    char pages_dir[PATH_MAX + 300];
    find_pages_dir(root_dir, config, pages_dir, sizeof(pages_dir));
    LynApp app;
    memset(&app, 0, sizeof(app));
    app.routes = lyn_arr();
    LynVal *ignored = lyn_arr();
    for (size_t i = 0; i < n; i++) { /* as in the compiled app: name is the name with its namespace */
        const LynVal *list = lyn_arr_get(files, i);
        LynVal *as = lyn_arr();
        for (size_t k = 0; k < lyn_arr_len(list); k++) {
            const LynVal *c = lyn_arr_get(list, k);
            LynVal *x = lyn_obj();
            lyn_obj_set_str(x, "name", lyn_obj_get_str(c, "id", ""));
            lyn_obj_set_str(x, "short", lyn_obj_get_str(c, "name", ""));
            lyn_obj_set_str(x, "file", paths[i]);
            lyn_obj_set_int(x, "line", lyn_obj_get_int(c, "line", 0));
            lyn_obj_set(x, "annotations", lyn_clone(lyn_obj_get(c, "annotations")));
            lyn_arr_push(as, x);
        }
        find_pages(&app, pages_dir, paths[i], as, ignored);
        lyn_free(as);
    }
    LynVal *route_of = lyn_obj();
    for (size_t i = 0; i < lyn_arr_len(app.routes); i++) {
        const LynVal *r = lyn_arr_get(app.routes, i);
        lyn_obj_set_str(route_of, lyn_obj_get_str(r, "component", ""), lyn_obj_get_str(r, "path", "/"));
    }

    LynVal *comps = lyn_arr();
    for (size_t i = 0; i < n; i++) {
        const LynVal *list = lyn_arr_get(files, i);
        for (size_t k = 0; k < lyn_arr_len(list); k++) {
            LynVal *c = lyn_clone(lyn_arr_get(list, k));
            const char *id = lyn_obj_get_str(c, "id", "");
            bool layout = app.layout_comp && strcmp(id, app.layout_comp) == 0;
            bool notfound = app.notfound_comp && strcmp(id, app.notfound_comp) == 0;
            bool page = lyn_obj_has(route_of, id) || notfound;
            lyn_obj_set_str(c, "kind", layout ? "layout" : page ? "page" : "component");
            if (lyn_obj_has(route_of, id)) lyn_obj_set_str(c, "route", lyn_obj_get_str(route_of, id, "/"));
            if (page && app.layout_comp && !lyn_obj_has(lyn_obj_get(c, "annotations"), "NoLayout")) {
                LynVal *ls = lyn_arr();
                lyn_arr_push(ls, lyn_str(app.layout_comp));
                lyn_obj_set(c, "layouts", ls);
            }
            lyn_obj_del(c, "annotations");
            lyn_arr_push(comps, c);
        }
    }
    if (comps->u.a.len > 1) qsort(comps->u.a.items, comps->u.a.len, sizeof(LynVal *), by_file_line);
    LynVal *ctxs = lyn_arr();
    const LynVal *by = lyn_obj_get(g, "contexts");
    for (size_t i = 0; by && i < by->u.o.len; i++) lyn_arr_push(ctxs, lyn_clone(by->u.o.entries[i].val));
    if (ctxs->u.a.len > 1) qsort(ctxs->u.a.items, ctxs->u.a.len, sizeof(LynVal *), by_id);

    LynVal *out = lyn_obj();
    lyn_obj_set(out, "components", comps);
    lyn_obj_set(out, "contexts", ctxs);
    lyn_obj_set(out, "problems", lyn_clone(lyn_obj_get(g, "problems")));
    lyn_free(g); lyn_free(route_of); lyn_free(ignored); lyn_free(app.routes);
    free(app.layout_comp); free(app.notfound_comp);
    free(paths); free(hp); lyn_free(lync); lyn_free(helpers);
    return out;
}

static void write_if_new(const char *path, const char *text) {
    size_t n = 0, len = strlen(text);
    char *old = lyn_read_file_alloc(path, &n);
    if (!old || n != len || memcmp(old, text, len) != 0) lyn_write_file_atomic(path, text, len, 0644);
    free(old);
}

/* The headers of Lyn are in the binary, so it needs nothing beside it. The C compiler gets them as files. */
static void write_sdk(const char *root, LynBuf *hash) {
    char path[PATH_MAX + 128];
    snprintf(path, sizeof(path), "%s/.lyn-cache/sdk", root);
    lyn_mkdir_p(path);
    for (const LynRuntimeFile *f = lyn_runtime_files; f->name; f++) {
        size_t n = strlen(f->name);
        if (n < 3 || strcmp(f->name + n - 2, ".h") != 0) continue;
        snprintf(path, sizeof(path), "%s/.lyn-cache/sdk/%s", root, strrchr(f->name, '/') + 1);
        write_if_new(path, (const char *)f->data);
        lynbuf_append(hash, (const char *)f->data, f->len);
    }
}

/* The function that starts the app: 1 with a parameter, 2 without, 0 when the file has none, and
 * -1 when it has one that looks like it: another name, or a LynApp. Comments, strings and a mere declaration don't count. */
static int bootstrap_in(const char *t) {
    static const char NAME[] = "lyn_app_bootstrap";
    int like = 0;
    for (const char *p = t; p && *p;) {
        if (p[0] == '/' && p[1] == '/') { p += strcspn(p, "\n"); continue; }
        if (p[0] == '/' && p[1] == '*') { p = strstr(p + 2, "*/"); if (!p) return like; p += 2; continue; }
        if (*p == '"' || *p == '\'') { char q = *p++; while (*p && *p != q && *p != '\n') p += *p == '\\' && p[1] ? 2 : 1; if (*p) p++; continue; }
        if (!isalpha((unsigned char)*p) && *p != '_') { p++; continue; }
        const char *word = p;
        while (isalnum((unsigned char)*p) || *p == '_') p++;
        const char *a = p + strspn(p, " \t\r\n");
        if (*a != '(') continue;
        if ((size_t)(p - word) != sizeof(NAME) - 1 || strncmp(word, NAME, sizeof(NAME) - 1) != 0) {
            const char *b = strstr(word, "bootstrap"), *end = strchr(a, ')'), *given = strstr(a, "LynApp");
            if ((b && b < p) || (end && given && given < end)) like = -1;
            continue;
        }
        a++;
        const char *z = strchr(a, ')');
        if (!z) return like;
        const char *after = z + 1 + strspn(z + 1, " \t\r\n");
        if (*after != '{') { p = z; continue; }
        a += strspn(a, " \t\r\n");
        return a == z || (strncmp(a, "void", 4) == 0 && a + 4 + strspn(a + 4, " \t\r\n") == z) ? 2 : 1;
    }
    return like;
}

static bool compile_and_load(LynApp *app, bool load_runtime, LynVal *errors) {
    char gen_dir[PATH_MAX];
    if (strlen(app->root_dir) > PATH_MAX - 200) { add_error(errors, "FILE", NULL, 0, "The path of this folder is too long"); return false; }
    snprintf(gen_dir, sizeof(gen_dir), "%s/.lyn-cache/gen", app->root_dir);
    lyn_mkdir_p(gen_dir);
    clean_cache(app->root_dir);

    LynVal *lync = lyn_arr(), *helpers = lyn_arr(), *headers = lyn_arr();
    lyn_source_files(app->root_dir, lync);
    lyn_c_helper_files(app->root_dir, helpers);
    scan_ext_files(app->root_dir, ".h", headers);
    if (headers->u.a.len > 1) qsort(headers->u.a.items, headers->u.a.len, sizeof(LynVal *), cmp_str_ptr);
    size_t n = lyn_arr_len(lync), nh = lyn_arr_len(helpers);

    const char **paths = (const char **)calloc(n + 1, sizeof(char *)), **hp = (const char **)calloc(nh + 1, sizeof(char *));
    for (size_t i = 0; i < n; i++) paths[i] = lyn_as_str(lyn_arr_get(lync, i), "");
    for (size_t i = 0; i < nh; i++) hp[i] = lyn_as_str(lyn_arr_get(helpers, i), "");
    app->files = lyn_compile_files(app->root_dir, paths, NULL, n, hp, nh);
    app->file_count = n;

    char pages_dir[PATH_MAX + 300];
    find_pages_dir(app->root_dir, app->config, pages_dir, sizeof(pages_dir));

    LynBuf man, reg, code;
    lynbuf_init(&man); lynbuf_init(&reg); lynbuf_init(&code);
    lynbuf_puts(&man, "/* Made by lync: what is in this app */\n#include \"lyn.h\"\n\n");
    lynbuf_puts(&reg, "void lyn_module_register(LynApp *app) {\n");

    char **all_c = (char **)calloc(n + nh + 2, sizeof(char *));
    size_t nc = 0;
    int boot = 0;
    for (size_t i = 0; i < nh; i++) {
        all_c[nc++] = lyn_strdup(hp[i]);
        char *t = lyn_read_file_alloc(hp[i], NULL);
        int found = bootstrap_in(t);
        const char *file = strrchr(hp[i], '/');
        if (found > 0) boot = found;
        else if (found < 0 && file && strcmp(file, "/bootstrap.c") == 0) add_error(errors, "BOOTSTRAP", hp[i], 1, "This file has no void lyn_app_bootstrap(LynApp *app) { ... }, so nothing in it runs when the app starts");
        free(t);
    }
    if (boot) {
        lynbuf_puts(&man, boot == 2 ? "void lyn_app_bootstrap(void);\nstatic void bootstrap(LynApp *app) { (void)app; lyn_app_bootstrap(); }\n"
                                    : "void lyn_app_bootstrap(LynApp *app);\n");
        lynbuf_puts(&reg, boot == 2 ? "    lyn_app_register_init(app, \"lyn_app_bootstrap\", bootstrap);\n"
                                    : "    lyn_app_register_init(app, \"lyn_app_bootstrap\", lyn_app_bootstrap);\n");
    }
#define EACH(list) for (size_t k = 0; k < lyn_arr_len(list); k++)
#define S(o, key) lyn_obj_get_str(o, key, "")
    for (size_t i = 0; i < n; i++) {
        LynCompileResult *cr = app->files[i];
        EACH(cr->errors) lyn_arr_push(errors, lyn_clone(lyn_arr_get(cr->errors, k)));
        char cpath[PATH_MAX + 64];
        snprintf(cpath, sizeof(cpath), "%s/mod_%zu.c", gen_dir, i);
        if (cr->ok) write_if_new(cpath, cr->c_src);
        lynbuf_puts(&code, cr->c_src ? cr->c_src : "");
        all_c[nc++] = lyn_strdup(cpath);

        LynVal *comps = lyn_obj_get(cr->ast, "components"), *fns = lyn_obj_get(cr->ast, "functions"), *eps = lyn_obj_get(cr->ast, "endpoints");
        EACH(comps) {
            LynVal *c = lyn_arr_get(comps, k);
            lyn_obj_set(app->components, S(c, "name"), lyn_clone(c));
            if (lyn_obj_get_bool(c, "is_reactive", false)) lyn_obj_set(app->comp_js, S(c, "name"), lyn_clone(c));
            lynbuf_appendf(&man, "char *__lyn_comp_%s(LynReqCtx *, const LynVal *, const char *);\n", S(c, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_comp(app, \"%s\", __lyn_comp_%s);\n", S(c, "name"), S(c, "sym"));
        }
        find_pages(app, pages_dir, paths[i], comps, errors);
        EACH(fns) {
            LynVal *f = lyn_arr_get(fns, k);
            lyn_obj_set(app->functions, S(f, "name"), lyn_clone(f));
            if (lyn_obj_get_bool(f, "browser", false)) lyn_obj_set_str(app->rpc, S(f, "wire"), S(f, "name"));
            lynbuf_appendf(&man, "LynVal *__lyn_rpc_%s(LynReqCtx *, const LynVal *);\n", S(f, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_rpc(app, \"%s\", __lyn_rpc_%s);\n", S(f, "name"), S(f, "sym"));
            const LynVal *sv = lyn_obj_get(lyn_obj_get(f, "annotations"), "Service");
            if (sv) {
                LynVal *so = lyn_obj();
                lyn_obj_set_str(so, "service", lyn_as_str(lyn_arr_get(lyn_obj_get(sv, "_args"), 0), "default"));
                lyn_obj_set_str(so, "fn", S(f, "name"));
                lyn_obj_set_str(so, "file", S(f, "file"));
                lyn_arr_push(app->services, so);
            }
        }
        EACH(eps) {
            LynVal *e = lyn_arr_get(eps, k);
            lyn_arr_push(app->endpoints, lyn_clone(e));
            lynbuf_appendf(&man, "LynVal *__lyn_ep_%s(LynReqCtx *);\n", S(e, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_endpoint(app, \"%s\", __lyn_ep_%s);\n", S(e, "fn"), S(e, "sym"));
        }
        LynVal *l = lyn_obj_get(cr->ast, "inits");
        EACH(l) {
            const LynVal *x = lyn_arr_get(l, k);
            lynbuf_appendf(&man, "void __lyn_init_%s(LynApp *);\n", S(x, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_init(app, \"%s\", __lyn_init_%s);\n", S(x, "name"), S(x, "sym"));
        }
        l = lyn_obj_get(cr->ast, "jobs");
        EACH(l) {
            const LynVal *x = lyn_arr_get(l, k);
            lyn_obj_set_str(app->jobs, S(x, "type"), S(x, "fn"));
            lynbuf_appendf(&man, "LynVal *__lyn_job_%s(LynReqCtx *, const LynVal *, int64_t, const char *);\n", S(x, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_job(app, \"%s\", __lyn_job_%s);\n", S(x, "fn"), S(x, "sym"));
        }
        l = lyn_obj_get(cr->ast, "scheduled");
        EACH(l) lyn_schedule_add(&app->schedule, S(lyn_arr_get(l, k), "fn"), S(lyn_arr_get(l, k), "cron"));
        l = lyn_obj_get(cr->ast, "admin");
        EACH(l) lyn_arr_push(app->admin_items, lyn_clone(lyn_arr_get(l, k)));
        l = lyn_obj_get(cr->ast, "permissions");
        EACH(l) {
            const LynVal *x = lyn_arr_get(l, k);
            const char *key = lyn_as_str(lyn_arr_get(lyn_obj_get(x, "_args"), 0), "");
            if (*key && app->perms) lyn_perms_define_perm(app->perms, key, lyn_obj_get_str(x, "group", "General"), lyn_obj_get_str(x, "label", key));
        }
    }
    if (app->routes->u.a.len > 1) qsort(app->routes->u.a.items, app->routes->u.a.len, sizeof(LynVal *), route_priority_cmp);
    lynbuf_puts(&reg, "}\n");
    lynbuf_putc(&man, '\n');
    lynbuf_append(&man, reg.data, reg.len);

    /* The name of the library says what went into it: the app, the version of Lyn and its headers */
    LynBuf in; lynbuf_init(&in);
    lynbuf_puts(&in, LYN_C_VERSION "\n");
    lynbuf_puts(&in, lyn_cc_bin());
    hash_files(&in, lync);
    hash_files(&in, helpers);
    hash_files(&in, headers);
    write_sdk(app->root_dir, &in);
    lynbuf_append(&in, code.data ? code.data : "", code.len);
    lynbuf_append(&in, man.data, man.len);
    char *cfg = lyn_json_stringify(lyn_obj_get(app->config, "cc"));
    lynbuf_puts(&in, cfg ? cfg : "");
    free(cfg);
    char hash[65];
    lyn_sha256_hex((const uint8_t *)in.data, in.len, hash);
    lynbuf_free(&in);
    memcpy(app->code_version, hash, 16);
    app->code_version[16] = '\0';

    bool ok = lyn_arr_len(errors) == 0;
    char mpath[PATH_MAX + 64], lib[PATH_MAX + 64];
    snprintf(mpath, sizeof(mpath), "%s/lyn_manifest.c", gen_dir);
    if (ok) {
        write_if_new(mpath, man.data);
        all_c[nc++] = lyn_strdup(mpath);
        ok = build_native_bundle(app, (const char *const *)all_c, nc, hash, lib, sizeof(lib), errors);
    }
    if (ok) {
        app->native_dl = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
        if (!app->native_dl) {
            const char *why = dlerror(), *sym = why ? strstr(why, "not found in flat namespace '_") : NULL, *und = why ? strstr(why, "undefined symbol: ") : NULL;
            char msg[700];
            sym = sym ? sym + 30 : und ? und + 18 : NULL;
            if (sym) snprintf(msg, sizeof(msg), "There is no function %.*s: it is declared, but no file of the app has it", (int)strcspn(sym, "' \n,"), sym);
            else snprintf(msg, sizeof(msg), "%s", why ? why : "the compiled app can't be loaded");
            add_error(errors, "LINK", NULL, 0, msg);
            unlink(lib);
            ok = false;
        } else if (load_runtime) {
            LynModuleRegisterFn fn = (LynModuleRegisterFn)dlsym(app->native_dl, "lyn_module_register");
            if (fn) fn(app);
        }
    }
    lynbuf_free(&man); lynbuf_free(&reg); lynbuf_free(&code);
    for (size_t i = 0; i < nc; i++) free(all_c[i]);
    free(all_c);
    free(paths);
    free(hp);
    lyn_free(lync); lyn_free(helpers); lyn_free(headers);
    return ok;
}

static void open_mailer(LynApp *app) {
    const char *driver = lyn_env_get(&app->env, "MAIL_DRIVER", lyn_env_is_prod(&app->env) ? "none" : "log");
    char path[PATH_MAX];
    if (strcmp(driver, "smtp") == 0)
        lyn_mailer_init_smtp(&app->mailer, lyn_env_get(&app->env, "SMTP_HOST", "127.0.0.1"), atoi(lyn_env_get(&app->env, "SMTP_PORT", "25")));
    else if (strcmp(driver, "log") == 0) {
        snprintf(path, sizeof(path), "%s/data/mail.log", app->root_dir);
        lyn_mailer_init_log(&app->mailer, path);
    } else {
        if (strcmp(driver, "none") != 0) fprintf(stderr, "[lyn] MAIL_DRIVER=%s isn't log, smtp or none: no mail is sent\n", driver);
        lyn_mailer_init_none(&app->mailer);
    }
}

static void open_cache(LynApp *app) {
    const char *driver = lyn_env_get(&app->env, "CACHE_DRIVER", "memory");
    char path[PATH_MAX];
    if (strcmp(driver, "file") == 0) {
        snprintf(path, sizeof(path), "%s/data/cache", app->root_dir);
        lyn_cache_init_file(&app->cache, path);
    } else if (strcmp(driver, "redis") == 0)
        lyn_cache_init_redis(&app->cache, lyn_env_get(&app->env, "REDIS_HOST", "127.0.0.1"), atoi(lyn_env_get(&app->env, "REDIS_PORT", "6379")));
    else {
        if (strcmp(driver, "memory") != 0) fprintf(stderr, "[lyn] CACHE_DRIVER=%s isn't memory, file or redis: memory is used\n", driver);
        lyn_cache_init_mem(&app->cache);
    }
}

/* check: only compile; no database is opened, nothing of the app runs */
static LynApp *new_app(const char *root_dir, bool check, LynVal *errors) {
    LynApp *app = (LynApp *)calloc(1, sizeof(LynApp));
    char path[PATH_MAX + 64];
    app->root_dir = realpath(root_dir, path) ? lyn_strdup(path) : lyn_strdup(root_dir);
    lyn_env_init(&app->env, app->root_dir);
    char why[256] = "";
    if (!check && !lyn_env_validate_app_key(&app->env, why, sizeof(why))) add_error(errors, "H-05", NULL, 0, why);

    snprintf(path, sizeof(path), "%.*s/lyn.json", PATH_MAX - 16, app->root_dir);
    char *raw = lyn_read_file_alloc(path, NULL);
    if (raw) {
        why[0] = '\0';
        app->config = lyn_json_parse(raw, why, sizeof(why));
        if (!app->config || app->config->type != LYN_OBJ) add_error(errors, "CONFIG", path, 1, *why ? why : "lyn.json must hold an object {...}");
        free(raw);
    }
    if (!app->config || app->config->type != LYN_OBJ) { lyn_free(app->config); app->config = lyn_obj(); }

    /* "database" in lyn.json, else one in memory: sessions and the queue need one */
    const char *db = check ? "" : lyn_obj_get_str(app->config, "database", lyn_obj_get_str(app->config, "db", ""));
    if (!check && (!*db || strcmp(db, ":memory:") == 0)) app->db = lyn_db_open(":memory:");
    else if (!check) {
        if (*db == '/') snprintf(path, sizeof(path), "%s", db);
        else snprintf(path, sizeof(path), "%s/%s", app->root_dir, db);
        char *sl = strrchr(path, '/');
        if (sl && sl != path) { *sl = '\0'; lyn_mkdir_p(path); *sl = '/'; }
        app->db = lyn_db_open(path);
        if (!app->db) {
            char msg[sizeof(path) + 64];
            snprintf(msg, sizeof(msg), "The database %s can't be opened", path);
            add_error(errors, "DB", NULL, 0, msg);
        }
    }
    if (app->db) {
        app->db->log_queries = !lyn_env_is_prod(&app->env);
        lyn_session_ensure_schema(app->db);
        lyn_db_set_hook(app->db, db_table_live_hook, app);
    }
    app->perms = lyn_perms_create(app->db);
    lyn_rl_init(&app->rl);
    open_cache(app);
    if (!check) {
        snprintf(path, sizeof(path), "%s/data/storage", app->root_dir);
        lyn_disk_init(&app->disk, path, lyn_env_app_key(&app->env));
    }
    open_mailer(app);
    lyn_live_init(&app->live);
    lyn_queue_init(&app->queue, app->db, &app->live);
    lyn_schedule_init(&app->schedule);
    lyn_replay_init(&app->replay);

    app->components    = lyn_obj();
    app->comp_js       = lyn_obj();
    app->functions     = lyn_obj();
    app->rpc           = lyn_obj();
    app->jobs          = lyn_obj();
    app->routes        = lyn_arr();
    app->endpoints     = lyn_arr();
    app->admin_items   = lyn_arr();
    app->services      = lyn_arr();
    app->profiler_reqs = lyn_arr();
    return app;
}

LynApp *lyn_app_load(const char *root_dir, LynVal **errors_out) {
    LynVal *errors = lyn_arr();
    LynApp *app = new_app(root_dir, false, errors);
    if (!compile_and_load(app, true, errors)) {
        if (errors_out) *errors_out = errors; else lyn_free(errors);
        lyn_app_free(app);
        return NULL;
    }

    /* Run all registered @Init / lyn_app_bootstrap hooks */
    LynReqCtx rc; /* so that db_exec(), lyn_fmt() and the like work there too */
    LynVal *none = lyn_obj();
    lyn_req_init(&rc, app, none);
    LynReqCtx *prev = lyn_cur_rc();
    lyn_set_cur_rc(&rc);
    for (size_t i = 0; i < app->init_sym_count; i++) {
        LynInitFn fn = (LynInitFn)app->init_syms[i].fn;
        if (fn) fn(app);
    }
    lyn_set_cur_rc(prev);
    lyn_req_free(&rc);
    lyn_free(none);

    if (errors_out) *errors_out = errors; else lyn_free(errors);
    return app;
}

bool lyn_app_build(const char *root_dir, LynVal **errors_out) {
    LynVal *errors = lyn_arr();
    LynApp *app = new_app(root_dir, true, errors);
    bool ok = compile_and_load(app, false, errors);
    lyn_app_free(app);
    if (errors_out) *errors_out = errors; else lyn_free(errors);
    return ok;
}

/* Development: an app that doesn't compile. Every page shows the errors, and reloads when a file changes. */
LynApp *lyn_app_broken(const char *root_dir, const LynVal *errors) {
    LynVal *known = lyn_arr();
    LynApp *app = new_app(root_dir, true, known);
    lyn_free(known);
    LynBuf b;
    lynbuf_init(&b);
    lynbuf_puts(&b, "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\" /><title>This app doesn't compile</title>"
                    "<meta name=\"lyn-hmr\" content=\"/_lyn/hmr\" /></head><body style=\"font-family:system-ui;margin:40px\">"
                    "<h1>This app doesn't compile</h1><pre style=\"white-space:pre-wrap\">");
    for (size_t i = 0; i < lyn_arr_len(errors); i++) {
        const LynVal *e = lyn_arr_get(errors, i);
        const char *file = lyn_obj_get_str(e, "file", "");
        LynBuf line;
        lynbuf_init(&line);
        if (*file) lynbuf_appendf(&line, "%s:%lld: ", file, (long long)lyn_obj_get_int(e, "line", 1));
        lynbuf_appendf(&line, "%s\n", lyn_obj_get_str(e, "message", ""));
        lyn_html_escape_into(line.data, line.len, &b);
        lynbuf_free(&line);
    }
    lynbuf_puts(&b, "</pre>");
    static const char *const JS[] = {"lyn.js", "nav.js", "hmr.js", NULL};
    for (int i = 0; JS[i]; i++) lynbuf_appendf(&b, "<script src=\"/_lyn/assets/%s?v=%s\" data-lyn-runtime></script>", JS[i], lyn_runtime_version());
    lynbuf_puts(&b, "</body></html>\n");
    char hash[65];
    lyn_sha256_hex((const uint8_t *)b.data, b.len, hash);
    memcpy(app->code_version, hash, 16);
    app->error_page = lynbuf_steal(&b);
    return app;
}

static void free_syms(LynNativeSym *arr, size_t n) {
    for (size_t i = 0; i < n; i++) free(arr[i].name);
    free(arr);
}

void lyn_app_free(LynApp *app) {
    if (!app) return;
    if (app->files) {
        for (size_t i = 0; i < app->file_count; i++) lyn_compile_free(app->files[i]);
        free(app->files);
    }
    if (app->native_dl) dlclose(app->native_dl);
    free_syms(app->comp_syms, app->comp_sym_count);
    free_syms(app->rpc_syms, app->rpc_sym_count);
    free_syms(app->ep_syms, app->ep_sym_count);
    free_syms(app->job_syms, app->job_sym_count);
    free_syms(app->init_syms, app->init_sym_count);
    lyn_queue_free(&app->queue);
    lyn_perms_free(app->perms);
    lyn_db_close(app->db);
    lyn_env_free(&app->env);
    lyn_rl_free(&app->rl);
    lyn_cache_free(&app->cache);
    lyn_disk_free(&app->disk);
    lyn_mailer_free(&app->mailer);
    lyn_live_free(&app->live);
    lyn_schedule_free(&app->schedule);
    lyn_replay_free(&app->replay);
    lyn_free(app->config);
    lyn_free(app->components);
    lyn_free(app->comp_js);
    lyn_free(app->functions);
    lyn_free(app->rpc);
    lyn_free(app->jobs);
    lyn_free(app->routes);
    lyn_free(app->endpoints);
    lyn_free(app->admin_items);
    lyn_free(app->services);
    lyn_free(app->profiler_reqs);
    free(app->layout_comp);
    free(app->notfound_comp);
    free(app->error_page);
    free(app->root_dir);
    free(app);
}

static bool delete_tree(const char *path, int depth) {
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    DIR *dp = depth < 20 ? opendir(path) : NULL;
    if (!dp) return false;
    bool ok = true;
    struct dirent *de;
    while ((de = readdir(dp))) {
        char p[PATH_MAX];
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        ok = snprintf(p, sizeof(p), "%s/%s", path, de->d_name) < (int)sizeof(p) && delete_tree(p, depth + 1) && ok;
    }
    closedir(dp);
    return rmdir(path) == 0 && ok;
}
bool lyn_app_clear(const char *root_dir) {
    char p[PATH_MAX];
    return snprintf(p, sizeof(p), "%s/.lyn-cache", root_dir) < (int)sizeof(p) && delete_tree(p, 0);
}

bool lyn_app_scaffold_new(const char *target_dir, char *err, size_t cap) {
    char p[PATH_MAX];
    if (!target_dir || !*target_dir) { snprintf(err, cap, "Where to? lync new <dir>"); return false; }
    for (int writing = 0; writing < 2; writing++) { /* first look, so nothing half-made stays behind */
        for (const LynRuntimeFile *f = lyn_runtime_files; f->name; f++) {
            if (strncmp(f->name, "new/", 4) != 0) continue;
            const char *name = strcmp(f->name, "new/gitignore") == 0 ? ".gitignore" : f->name + 4;
            if (snprintf(p, sizeof(p), "%s/%s", target_dir, name) >= (int)sizeof(p)) { snprintf(err, cap, "The path is too long"); return false; }
            if (!writing && access(p, F_OK) == 0) { snprintf(err, cap, "%s is already there", p); return false; }
            char *sl = strrchr(p, '/');
            if (writing) { *sl = '\0'; lyn_mkdir_p(p); *sl = '/'; }
            if (writing && !lyn_write_file_atomic(p, f->data, f->len, 0644)) { snprintf(err, cap, "%s can't be written", p); return false; }
        }
    }
    return true;
}
