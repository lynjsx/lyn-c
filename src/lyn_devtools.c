/* What differs between Lyn ports, and what Studio and the Admin Console share. The pages are runtime/ui/. */
#define _POSIX_C_SOURCE 200809L
#include "lyn_devtools.h"
#include "lyn_core.h"
#include "lyn_runtime_files.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * What differs in this port: docs/studio-api.md of lyn-php, "overview" and "schema"
 * ========================================================================= */

static LynVal *str_list(const char *const *items) {
    LynVal *a = lyn_arr();
    for (int i = 0; items[i]; i++) lyn_arr_push(a, lyn_str(items[i]));
    return a;
}

/* "C11 (clang 21.0.0)": the language and the compiler lync itself was made with */
static const char *c_version(void) {
    static char v[96];
    const char *std = __STDC_VERSION__ >= 202311L ? "C23" : __STDC_VERSION__ >= 201710L ? "C17" : "C11";
#if defined(__clang__)
    snprintf(v, sizeof(v), "%s (clang %d.%d.%d)", std, __clang_major__, __clang_minor__, __clang_patchlevel__);
#elif defined(__GNUC__)
    snprintf(v, sizeof(v), "%s (gcc %d.%d.%d)", std, __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
    snprintf(v, sizeof(v), "%s", std);
#endif
    return v;
}

LynVal *lyn_port_framework(void) {
    static const char *const K[] = {"auto", "bool", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum",
                                    "extern", "float", "for", "if", "include", "define", "inline", "int", "int64_t", "long", "return", "short",
                                    "signed", "size_t", "sizeof", "static", "struct", "switch", "typedef", "uint8_t", "union", "unsigned",
                                    "void", "while", "LynNode", "LynVal", "LynApp", "lync", NULL};
    const char *ver = LYN_C_VERSION; /* "lync 0.2.0" */
    if (strncmp(ver, "lync ", 5) == 0) ver += 5;
    LynVal *f = lyn_obj();
    lyn_obj_set_str(f, "name", "Lyn C");
    lyn_obj_set_str(f, "id", "lyn-c");
    lyn_obj_set_str(f, "lang", "c");
    lyn_obj_set_str(f, "version", ver);
    lyn_obj_set_str(f, "fileExt", ".lync");
    lyn_obj_set_str(f, "runtime", "C");
    lyn_obj_set_str(f, "runtimeVersion", c_version());
    lyn_obj_set_str(f, "componentsRepo", LYN_COMPONENTS_REPO);
    lyn_obj_set(f, "keywords", str_list(K));
    return f;
}

LynVal *lyn_port_studio_features(void) {
    static const char *const F[] = {
        "overview.summary", "overview.env", "overview.cache",
        "routes.pages", "routes.endpoints", "routes.rpc", "routes.services", "routes.playground",
        "graph",
        "auth.impersonation", "auth.matrix", "auth.global", "auth.builtin",
        "db.tables", "db.sql", "db.migrations", "db.queue",
        "ui.catalog", "ui.remote", "ui.crud", "ui.export", "ui.install",
        "profiler",
        "diagnostics", NULL};
    return str_list(F);
}

LynVal *lyn_port_admin_features(void) {
    static const char *const F[] = {"groups", "login", "devLogin", "rbac", "rbac.inspect", "docs", "csv.import", "csv.export", NULL};
    return str_list(F);
}

static LynVal *text_obj(const char *const T[][2]) {
    LynVal *o = lyn_obj();
    for (int i = 0; T[i][0]; i++) lyn_obj_set_str(o, T[i][0], T[i][1]);
    return o;
}

/* Trusted HTML written here, never user data: the pages put it in as it is (rpcPlaceholder and bundlePlaceholder
 * are escaped by the page) */
LynVal *lyn_port_studio_text(void) {
    static const char *const T[][2] = {
        {"envEmpty", "No .env variables loaded: put them in the app's <code>.env</code> file"},
        {"cacheEmpty", "Nothing is cached. Keep a slow result with <code>cache_set(\"key\", value, 600)</code> and read it with "
                       "<code>cache_get(\"key\")</code>."},
        {"servicesEmpty", "No remote microservices registered: a lyn-c app calls no other services by itself. "
                          "<code>// @Service(\"name\")</code> marks the functions that <code>lync split:plan</code> would move to a "
                          "service of their own."},
        {"rpcPlaceholder", "Server function name (e.g. app.components.order_tickets)"},
        {"middlewareEmpty", "No global middlewares: every request gets the built-in security headers and the cross-site check."},
        {"accountsEmpty", "No accounts discovered. Name the accounts table in lyn.json: <code>\"auth\": {\"table\": \"users\"}</code>, "
                          "or create a <code>users</code> table."},
        {"dbNotConnected", "No database connected. Set <code>\"database\": \"database/app.sqlite\"</code> in lyn.json."},
        {"queueEmpty", "No active or delayed jobs in queue. Push a job with <code>queue_push(\"job_name\", payload, 0, NULL)</code> and "
                       "handle it in a function with <code>// @Job(\"job_name\")</code>."},
        {"queueProgressEmpty", "No tracked progress yet. Call <code>queue_progress(job_id, lease, 50, \"Writing\")</code> inside a "
                               "<code>// @Job</code> function."},
        {"crudAuthLabel", "Protect with <code>// @Auth</code>"},
        {"bundlePlaceholder", "{\"schema\":\"lyn-ui/v1\",\"name\":\"MyCard\",\"source\":\"// @Namespace(\\\"app.components\\\")\\n#include \\\"lyn.h\\\" ...\"}"},
        {NULL, NULL}};
    return text_obj(T);
}

LynVal *lyn_port_admin_text(void) {
    static const char *const T[][2] = {
        {"emptyTitle", "Quickstart — Annotate Functions &amp; Endpoints with // @Admin"},
        {"emptyIntro", "No admin functions or endpoints were discovered yet. Write <code>// @Admin(...)</code> above any server function or "
                       "<code>// @Endpoint</code> function in a <code>.lync</code> file (or give an endpoint a path under "
                       "<code>/api/admin/</code>):"},
        {"emptyCode",
         "// @Namespace(\"app.admin\")\n"
         "#include \"lyn.h\"\n"
         "\n"
         "// @Admin(group=\"Users\", type=\"table\", title=\"All Users\")\n"
         "LynVal *admin_users(const char *search) {\n"
         "    return db_query(\"SELECT id, name, email FROM users WHERE name LIKE ?\",\n"
         "                    lyn_arr1(lyn_str(lyn_fmt(\"%%%s%%\", search))));\n"
         "}\n"
         "\n"
         "// @Admin(group=\"Users\", type=\"import\", title=\"Import Users CSV\", columns=\"name,email,role\")\n"
         "const char *admin_import_users(const LynVal *rows) {\n"
         "    for (size_t i = 0; i < lyn_arr_len(rows); i++) { ... }\n"
         "    return lyn_fmt(\"%zu rows\", lyn_arr_len(rows));\n"
         "}"},
        {"discoveryAttribute", "// @Admin"},
        {"discoveryRegistered", "admin_register()"},
        {"groupSnippet",
         "// app/boot.c: how the tab \"{name}\" looks\n"
         "admin_group({nameJson}, {iconJson}, {order}, {descriptionJson});\n"
         "\n"
         "// Another function on this tab, in any .lync file:\n"
         "// @Admin(group={nameJson}, type=\"table\", title=\"New Panel\", order={nextOrder})\n"
         "LynVal *example_{slugIdent}(void) { return db_query(\"SELECT 1 AS id\", NULL); }"},
        {"permissionAttr", "// @Permission"},
        {"rbacDbWarn", "<strong>Database not connected:</strong> Discovered Permission Objects from <code>.lync</code> files are shown "
                       "read-only. Set <code>\"database\"</code> in lyn.json to create Roles and User Groups."},
        {"rbacNoPermissions", "No permission objects match. Add <code>&lt;div permission=\"key\"&gt;</code> or <code>is_allowed(\"key\")</code> "
                              "in a <code>.lync</code> component, <code>// @Permission(\"key\")</code> above a function, or define a custom "
                              "permission object in the Permission Objects tab."},
        {NULL, NULL}};
    return text_obj(T);
}

LynVal *lyn_port_admin_docs(void) {
    const LynRuntimeFile *f = lyn_runtime_file("port/admin-docs.json");
    LynVal *d = f ? lyn_json_parse_ex((const char *)f->data, f->len, 4 * 1024 * 1024, 64, NULL, 0) : NULL;
    if (!d || d->type != LYN_OBJ) {
        lyn_free(d);
        d = lyn_obj();
        lyn_obj_set(d, "sections", lyn_arr());
    }
    return d;
}

/* Annotations as the source writes them: // @Auth("admin"), // @RateLimit(10, 60) */
LynVal *lyn_describe_annotations(const LynVal *anns) {
    LynVal *out = lyn_arr();
    for (size_t i = 0; anns && anns->type == LYN_OBJ && i < anns->u.o.len; i++) {
        const char *name = anns->u.o.entries[i].key;
        const LynVal *a = anns->u.o.entries[i].val, *args = lyn_obj_get(a, "_args");
        LynBuf b;
        lynbuf_init(&b);
        lynbuf_appendf(&b, "// @%s", name);
        bool open = false;
        for (size_t j = 0; j < lyn_arr_len(args); j++) {
            const LynVal *v = lyn_arr_get(args, j);
            lynbuf_puts(&b, open ? ", " : "(");
            open = true;
            char *js = lyn_json_stringify(v);
            lynbuf_puts(&b, js);
            free(js);
        }
        for (size_t j = 0; a && a->type == LYN_OBJ && j < a->u.o.len; j++) {
            const char *k = a->u.o.entries[j].key;
            const LynVal *v = a->u.o.entries[j].val;
            if (k[0] == '_') continue;
            lynbuf_puts(&b, open ? ", " : "(");
            open = true;
            char *js = lyn_json_stringify(v);
            lynbuf_appendf(&b, "%s=%s", k, js);
            free(js);
        }
        if (open) lynbuf_putc(&b, ')');
        lyn_arr_push(out, lyn_str(b.data));
        lynbuf_free(&b);
    }
    return out;
}

/* =========================================================================
 * The shared pages
 * ========================================================================= */

char *lyn_ui_page(const char *file, const char *const *keys, const char *const *vals, size_t n, size_t *len_out) {
    char name[128];
    snprintf(name, sizeof(name), "ui/%s", file);
    const LynRuntimeFile *f = lyn_runtime_file(name);
    if (!f) return NULL;
    const char *s = (const char *)f->data, *end = s + f->len;
    LynBuf b;
    lynbuf_init_cap(&b, f->len + 4096);
    /* one pass: a value that contains a placeholder's name stays as it is */
    while (s < end) {
        const char *hit = NULL;
        size_t which = 0;
        for (const char *p = s; p < end && !hit; p++) {
            if (*p != '_' || p + 1 >= end || p[1] != '_') continue;
            for (size_t i = 0; i < n; i++) {
                size_t kl = strlen(keys[i]);
                if ((size_t)(end - p) >= kl && memcmp(p, keys[i], kl) == 0) { hit = p; which = i; break; }
            }
        }
        if (!hit) { lynbuf_append(&b, s, (size_t)(end - s)); break; }
        lynbuf_append(&b, s, (size_t)(hit - s));
        lynbuf_puts(&b, vals[which]);
        s = hit + strlen(keys[which]);
    }
    if (len_out) *len_out = b.len;
    return b.data ? lynbuf_steal(&b) : lyn_strdup("");
}

char *lyn_script_json(const LynVal *v) {
    char *js = lyn_json_stringify(v);
    LynBuf b;
    lynbuf_init(&b);
    bool in_str = false;
    for (const char *p = js; p && *p; p++) {
        char c = *p;
        if (in_str && c == '\\') {
            if (p[1] == '"') { lynbuf_puts(&b, "\\u0022"); p++; continue; }
            lynbuf_putc(&b, c);
            if (p[1]) lynbuf_putc(&b, *++p);
            continue;
        }
        if (c == '"') { in_str = !in_str; lynbuf_putc(&b, c); continue; }
        if (c == '<') lynbuf_puts(&b, "\\u003C");
        else if (c == '>') lynbuf_puts(&b, "\\u003E");
        else if (c == '&') lynbuf_puts(&b, "\\u0026");
        else if (c == '\'') lynbuf_puts(&b, "\\u0027");
        else lynbuf_putc(&b, c);
    }
    free(js);
    return b.data ? lynbuf_steal(&b) : lyn_strdup("null");
}

/* =========================================================================
 * Host, Origin and peer
 * ========================================================================= */

void lyn_host_name(const char *host, char *out, size_t cap) {
    size_t w = 0;
    out[0] = '\0';
    if (!host) return;
    while (*host == ' ') host++;
    if (*host == '[') {
        const char *close = strchr(host, ']');
        if (!close) { snprintf(out, cap, "%s", host); return; }
        for (const char *p = host + 1; p < close && w + 1 < cap; p++) out[w++] = (char)tolower((unsigned char)*p);
    } else {
        const char *colon = strchr(host, ':');
        /* more than one ':' without brackets: an IPv6 address as it is */
        const char *stop = colon && !strchr(colon + 1, ':') ? colon : host + strlen(host);
        for (const char *p = host; p < stop && w + 1 < cap; p++) out[w++] = (char)tolower((unsigned char)*p);
    }
    while (w && (out[w - 1] == '.' || out[w - 1] == ' ')) w--;
    out[w] = '\0';
}

bool lyn_host_is_local_name(const char *name) {
    if (!*name) return false;
    size_t n = strlen(name);
    if (strcmp(name, "localhost") == 0 || (n > 10 && strcmp(name + n - 10, ".localhost") == 0)) return true;
    unsigned char buf[16];
    return inet_pton(AF_INET, name, buf) == 1 || inet_pton(AF_INET6, name, buf) == 1;
}

bool lyn_host_in_env_list(const LynApp *app, const char *env_key, const char *name) {
    const char *list = app ? lyn_env_get(&app->env, env_key, "") : getenv(env_key);
    if (!list || !*name) return false;
    char item[256];
    for (const char *p = list; *p;) {
        while (*p == ',' || *p == ' ') p++;
        size_t n = 0;
        while (p[n] && p[n] != ',') n++;
        size_t w = 0;
        for (size_t i = 0; i < n && w + 1 < sizeof(item); i++) if (p[i] != ' ') item[w++] = (char)tolower((unsigned char)p[i]);
        item[w] = '\0';
        char clean[256];
        lyn_host_name(item, clean, sizeof(clean));
        if (*clean && strcmp(clean, name) == 0) return true;
        p += n;
    }
    return false;
}

/* "http://Host:8080" -> host "host", port 8080 */
static bool split_origin(const char *origin, char *host, size_t cap, int *port) {
    const char *sep = strstr(origin, "://");
    if (!sep) return false;
    bool https = (size_t)(sep - origin) == 5 && lyn_strncasecmp(origin, "https", 5) == 0;
    bool http = (size_t)(sep - origin) == 4 && lyn_strncasecmp(origin, "http", 4) == 0;
    if (!https && !http) return false;
    const char *h = sep + 3;
    char raw[300];
    size_t n = strcspn(h, "/?#");
    if (n >= sizeof(raw)) return false;
    memcpy(raw, h, n);
    raw[n] = '\0';
    lyn_host_name(raw, host, cap);
    const char *pc = raw[0] == '[' ? strstr(raw, "]:") : strrchr(raw, ':');
    if (raw[0] == '[' && pc) pc++;
    if (pc && raw[0] != '[' && strchr(raw, ':') != pc) pc = NULL;
    *port = pc ? atoi(pc + 1) : (https ? 443 : 80);
    return *host != '\0';
}

bool lyn_origin_mismatch(const LynVal *req) {
    LynVal *hdrs = lyn_obj_get(req, "headers");
    const char *origin = lyn_http_header(hdrs, "Origin");
    if (!origin || !*origin || strcmp(origin, "null") == 0) return false;
    char oh[256], hh[256];
    int op = 0;
    if (!split_origin(origin, oh, sizeof(oh), &op)) return true;
    const char *host = lyn_http_header(hdrs, "Host");
    if (!host || !*host) return true;
    lyn_host_name(host, hh, sizeof(hh));
    const char *pc = host[0] == '[' ? strstr(host, "]:") : strrchr(host, ':');
    if (host[0] == '[' && pc) pc++;
    if (pc && host[0] != '[' && strchr(host, ':') != pc) pc = NULL;
    bool https = lyn_strncasecmp(origin, "https:", 6) == 0;
    int hp = pc ? atoi(pc + 1) : (https ? 443 : 80);
    return strcmp(oh, hh) != 0 || op != hp;
}

static bool loopback_ip(const char *ip) {
    if (!ip) return false;
    return strncmp(ip, "127.", 4) == 0 || strcmp(ip, "::1") == 0 || strncmp(ip, "::ffff:127.", 11) == 0;
}

bool lyn_peer_is_loopback(const LynVal *req) {
    LynVal *hdrs = lyn_obj_get(req, "headers");
    if (!loopback_ip(lyn_obj_get_str(req, "peer", lyn_obj_get_str(req, "ip", ""))) || !loopback_ip(lyn_obj_get_str(req, "ip", ""))) return false;
    /* through a proxy on this computer the request comes from somewhere else */
    return !(lyn_http_header(hdrs, "X-Forwarded-For") || lyn_http_header(hdrs, "Forwarded") ||
             lyn_http_header(hdrs, "X-Real-IP") || lyn_http_header(hdrs, "X-Forwarded-Host") || lyn_http_header(hdrs, "Via"));
}

/* =========================================================================
 * The app's accounts
 * ========================================================================= */

LynVal *lyn_accounts_list(const LynApp *app, int limit) {
    char tbl[97];
    if (!lyn_app_accounts_table(app, tbl)) return lyn_arr();
    const char *idc = lyn_obj_get_str(lyn_obj_get(app->config, "auth"), "id", "id");
    for (const char *p = idc; *p; p++) if (!isalnum((unsigned char)*p) && *p != '_') idc = "id";
    char sql[320];
    snprintf(sql, sizeof(sql), "SELECT * FROM \"%s\" ORDER BY \"%s\" ASC LIMIT %d", tbl, idc, limit > 0 ? limit : 50);
    LynVal *rows = lyn_db_query(app->db, sql, NULL);
    lyn_db_drop_secrets(rows);
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        LynVal *r = lyn_arr_get(rows, i);
        if (strcmp(idc, "id") != 0 && !lyn_obj_has(r, "id")) lyn_obj_set(r, "id", lyn_clone(lyn_obj_get(r, idc)));
        if (!lyn_obj_has(r, "name")) {
            if (lyn_obj_has(r, "full_name")) lyn_obj_set(r, "name", lyn_clone(lyn_obj_get(r, "full_name")));
            else if (lyn_obj_has(r, "username")) lyn_obj_set(r, "name", lyn_clone(lyn_obj_get(r, "username")));
            else if (lyn_obj_has(r, "email")) lyn_obj_set(r, "name", lyn_clone(lyn_obj_get(r, "email")));
        }
    }
    return rows;
}
