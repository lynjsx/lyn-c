#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "lyn.h"
#include "lyn_compiler.h"
#include "lyn_project.h"
#include "lyn_http.h"
#include "lyn_lsp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_pass = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); exit(1); } \
    g_pass++; \
} while (0)

static LynVal *mk_req(const char *method, const char *path) {
    LynVal *r = lyn_obj();
    lyn_obj_set_str(r, "method", method);
    lyn_obj_set_str(r, "path", path);
    lyn_obj_set_str(r, "ip", "127.0.0.1");
    lyn_obj_set_str(r, "peer", "127.0.0.1");
    LynVal *hdrs = lyn_obj();
    lyn_obj_set_str(hdrs, "Host", "127.0.0.1:8080");
    lyn_obj_set(r, "headers", hdrs);
    lyn_obj_set(r, "query", lyn_obj());
    lyn_obj_set(r, "cookies", lyn_obj());
    lyn_obj_set(r, "params", lyn_obj());
    return r;
}

int main(void) {
    printf("=== Lyn-C Compiler, Native Bundle, HTTP, Studio, Admin & LSP Tests ===\n");

    /* 1. Static component -> 0 bytes of JS */
    const char *static_src =
        "// @Route(\"/about\")\n"
        "LynNode About(LynReq *req) {\n"
        "    Page_title(\"About Tea Shop\");\n"
        "    const char *msg = \"Zero JavaScript shipped\";\n"
        "    return (<section class=\"about\"><h1>{msg}</h1></section>);\n"
        "}\n";
    LynCompileResult *cr = lyn_compile_source(static_src, "about.lync");
    CHECK(cr->ok, "Static .lync compiles cleanly");
    CHECK(cr->js_src[0] == '\0', "Static component emits 0 bytes of JS");
    CHECK(strstr(cr->c_src, "__lyn_comp_About") != NULL, "Emits native C11 component");
    lyn_compile_free(cr);

    /* 2. Reactive component -> emits __lyn.register with state/texts/blocks/events */
    const char *react_src =
        "// @Route(\"/counter\")\n"
        "LynNode Counter(LynReq *req) {\n"
        "    LynVal *count = state(lyn_int(3));\n"
        "    return (\n"
        "        <div class=\"box\">\n"
        "            <span>{count}</span>\n"
        "            {count > 0 ? <p>Positive</p> : <p>Zero</p>}\n"
        "            <button type=\"button\" onClick={() => count = count + 1}>Inc</button>\n"
        "        </div>\n"
        "    );\n"
        "}\n";
    cr = lyn_compile_source(react_src, "counter.lync");
    CHECK(cr->ok, "Reactive .lync compiles cleanly");
    CHECK(strstr(cr->js_src, "__lyn.register(\"Counter\"") != NULL, "Emits __lyn.register");
    CHECK(strstr(cr->js_src, "s.count") != NULL, "Rewrites state variable to s.count");
    CHECK(strstr(cr->js_src, "__pe.h(\"p\"") != NULL, "Compiles block JSX to __pe.h");
    lyn_compile_free(cr);

    /* 3. Static JSX validation & H-02 javascript: URL check */
    cr = lyn_compile_source("LynNode Bad() { return (<div><span>oops</div>); }\n", "bad.lync");
    CHECK(!cr->ok && lyn_arr_len(cr->errors) > 0, "Mismatched JSX tag caught");
    lyn_compile_free(cr);

    cr = lyn_compile_source("LynNode Xss() { return (<a href=\"javascript:alert(1)\">bad</a>); }\n", "xss.lync");
    CHECK(!cr->ok && lyn_arr_len(cr->errors) > 0, "Unsafe javascript: href caught statically");
    lyn_compile_free(cr);

    /* 4. Full scaffold -> native cc compile -> dlopen -> HTTP SSR + Studio + Admin + Assets */
    const char *tmp = getenv("TMPDIR");
    char tmpdir[512];
    snprintf(tmpdir, sizeof(tmpdir), "%s/lyn-c-test-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(mkdtemp(tmpdir) != NULL, "Create temp project dir");
    char err[256] = "";
    CHECK(lyn_app_scaffold_new(tmpdir, NULL, NULL, err, sizeof(err)), "Scaffold starter app");

    LynVal *errors = NULL;
    LynApp *app = lyn_app_load(tmpdir, &errors);
    if (!app) {
        for (size_t i = 0; i < lyn_arr_len(errors); i++) {
            fprintf(stderr, "LOAD ERR: %s\n", lyn_obj_get_str(lyn_arr_get(errors, i), "message", ""));
        }
    }
    CHECK(app != NULL, "Compile & dlopen native C11 starter app");
    lyn_free(errors);

    LynVal *req = mk_req("GET", "/");
    LynHttpResponse resp; lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200, "GET / returns 200");
    CHECK(resp.body && strstr(resp.body, "<h1>It works</h1>") != NULL, "SSR HTML contains heading");
    CHECK(strstr(resp.body, "data-pe-comp=\"app.components.Tickets\"") != NULL, "Reactive island marker present");
    CHECK(strstr(resp.body, "/_lyn/assets/lyn.js") != NULL, "lyn.js runtime tag emitted");
    CHECK(strcmp(lyn_obj_get_str(resp.headers, "X-Frame-Options", ""), "DENY") == 0, "H-01 X-Frame-Options header");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/assets/lyn.js");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && resp.body_len > 10000, "Embedded lyn.js served");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/studio");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "Lyn Studio") != NULL, "Studio HTML loads");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/studio/api/overview");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "\".lync\"") != NULL, "Studio overview JSON");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/studio");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(strstr(resp.body, "data-tab=\"graph\">Components</button>") != NULL, "Studio has the Components tab");
    CHECK(strstr(resp.body, "window.LynGraph") != NULL && strstr(resp.body, "LynGraph.mount(box, data)") != NULL, "Studio carries the graph view and mounts it");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/studio/api/graph");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "\"components\"") && strstr(resp.body, "\"app.components.Tickets\""), "Studio graph JSON");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/admin");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "Application Admin Console</title>") != NULL, "Admin Console HTML loads");
    lyn_http_resp_free(&resp); lyn_free(req);

    lyn_app_free(app);
    char rm[512]; snprintf(rm, sizeof(rm), "rm -rf \"%s\"", tmpdir);
    (void)system(rm);

    /* 5. The component graph of Studio: props, what renders what, pages and layouts, contexts, files that can't be read */
    snprintf(tmpdir, sizeof(tmpdir), "%s/lyn-c-graph-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(mkdtemp(tmpdir) != NULL, "Create temp graph project dir");
    static const char *const GRAPH[][2] = {
        {"ui/pages/layout.lync", "#include \"lyn.h\"\nLynNode Layout(LynVal *props, const char *children) {\n    LynVal *theme = context(\"theme\", \"light\");\n    return <div class={theme}>{children}</div>;\n}\n"},
        {"ui/pages/index.lync",
         "#include \"lyn.h\"\n"
         "LynNode Index(void) {\n"
         "    LynVal *names = lyn_json(\"[\\\"Ann\\\"]\");\n"
         "    LynVal *user = context_get_val(\"user\", lyn_null());\n"
         "    return (\n"
         "        <main>\n"
         "            <Card title=\"Hi\" count={2}><p>{user}</p></Card>\n"
         "            {names.map((n) => <Card title={n} />)}\n"
         "            <BasketBadge /><BasketButton /><Missing />\n"
         "        </main>\n"
         "    );\n"
         "}\n"},
        {"ui/components/card.lync",
         "#include \"lyn.h\"\n"
         "LynNode Card(LynVal *props, const char *children) {\n"
         "    const char *title = lyn_prop_str(props, \"title\", \"Untitled\");\n"
         "    int64_t count = lyn_prop_int(props, \"count\", 0);\n"
         "    return <section class={\"level-\" + (props.level ?? 1)}><h2>{title} {count}</h2>{children}</section>;\n"
         "}\n"},
        {"ui/components/basket.lync",
         "#include \"lyn.h\"\n"
         "LynNode BasketButton(void) {\n"
         "    LynVal *packs = context(\"basket\", 0);\n"
         "    fn add(by) { packs = packs + by; }\n"
         "    return <button onClick={() => add(1)}>Add</button>;\n"
         "}\n"
         "LynNode BasketBadge(void) {\n"
         "    LynVal *packs = context(\"basket\", 0);\n"
         "    return <span>{packs} in the basket</span>;\n"
         "}\n"},
        {"ui/components/broken.lync", "#include \"lyn.h\"\nLynNode Fine(void) { return <p>ok</p>; }\nLynNode Broken(void) { return <div><p>never closed</div>; }\n"},
        {"app/boot.c", "#include \"lyn.h\"\nvoid lyn_app_bootstrap(LynApp *app) { (void)app; context_set_val(\"user\", lyn_str(\"Ann\")); }\n"},
        {NULL, NULL}};
    for (int i = 0; GRAPH[i][0]; i++) {
        char path[700], dir[700];
        snprintf(path, sizeof(path), "%s/%s", tmpdir, GRAPH[i][0]);
        snprintf(dir, sizeof(dir), "%s", path);
        *strrchr(dir, '/') = '\0';
        char mk[800]; snprintf(mk, sizeof(mk), "mkdir -p \"%s\"", dir);
        (void)system(mk);
        FILE *f = fopen(path, "w");
        CHECK(f != NULL, "Write a file of the graph project");
        fputs(GRAPH[i][1], f);
        fclose(f);
    }
    LynVal *graph = lyn_app_graph(tmpdir, NULL);
    const LynVal *gcs = lyn_obj_get(graph, "components");
    const LynVal *card = NULL, *index = NULL, *layout = NULL, *button = NULL, *badge = NULL, *fine = NULL;
    for (size_t i = 0; i < lyn_arr_len(gcs); i++) {
        const LynVal *c = lyn_arr_get(gcs, i);
        const char *id = lyn_obj_get_str(c, "id", "");
        if (strcmp(id, "Card") == 0) card = c;
        if (strcmp(id, "Index") == 0) index = c;
        if (strcmp(id, "Layout") == 0) layout = c;
        if (strcmp(id, "BasketButton") == 0) button = c;
        if (strcmp(id, "BasketBadge") == 0) badge = c;
        if (strcmp(id, "Fine") == 0) fine = c;
    }
    CHECK(card && index && layout && button && badge && fine, "Graph has every component that can be read");
    CHECK(strcmp(lyn_obj_get_str(lyn_arr_get(gcs, 0), "file", ""), "ui/components/basket.lync") == 0 && lyn_obj_get_int(lyn_arr_get(gcs, 0), "line", 0) == 2, "Graph: sorted by file and line, files shown from the app root");
    char *cj = lyn_json_stringify(lyn_obj_get(card, "props"));
    CHECK(strcmp(cj, "[{\"name\":\"title\",\"type\":\"const char *\",\"required\":false,\"default\":\"\\\"Untitled\\\"\"},{\"name\":\"count\",\"type\":\"int64_t\",\"required\":false,\"default\":\"0\"},"
                     "{\"name\":\"level\",\"type\":\"\",\"required\":false,\"default\":\"1\"},{\"name\":\"children\",\"type\":\"const char *\",\"required\":false,\"default\":null}]") == 0, cj);
    free(cj);
    CHECK(strcmp(lyn_obj_get_str(index, "kind", ""), "page") == 0 && strcmp(lyn_obj_get_str(index, "route", ""), "/") == 0, "Graph: Index is the page at /");
    CHECK(strcmp(lyn_as_str(lyn_arr_get(lyn_obj_get(index, "layouts"), 0), ""), "Layout") == 0 && strcmp(lyn_obj_get_str(layout, "kind", ""), "layout") == 0, "Graph: the layout wraps the page");
    CHECK(strcmp(lyn_obj_get_str(card, "kind", ""), "component") == 0 && lyn_obj_get(card, "route")->type == LYN_NULL, "Graph: Card is a component");
    char *rj = lyn_json_stringify(lyn_obj_get(index, "renders"));
    CHECK(strcmp(rj, "[{\"component\":\"Card\",\"tag\":\"Card\",\"props\":[\"title\",\"count\",\"children\"],\"line\":7},{\"component\":\"Card\",\"tag\":\"Card\",\"props\":[\"title\"],\"line\":8},"
                     "{\"component\":\"BasketBadge\",\"tag\":\"BasketBadge\",\"props\":[],\"line\":9},{\"component\":\"BasketButton\",\"tag\":\"BasketButton\",\"props\":[],\"line\":9},{\"component\":null,\"tag\":\"Missing\",\"props\":[],\"line\":9}]") == 0, rj);
    free(rj);
    CHECK(strcmp(lyn_obj_get_str(lyn_arr_get(lyn_obj_get(button, "contexts"), 0), "access", ""), "write") == 0, "Graph: a fn that changes the context writes it");
    CHECK(strcmp(lyn_obj_get_str(lyn_arr_get(lyn_obj_get(badge, "contexts"), 0), "access", ""), "read") == 0
          && strcmp(lyn_obj_get_str(lyn_arr_get(lyn_obj_get(badge, "contexts"), 0), "variable", ""), "packs") == 0, "Graph: a component that only shows it reads it");
    CHECK(strcmp(lyn_obj_get_str(lyn_arr_get(lyn_obj_get(index, "contexts"), 0), "id", ""), "server:user") == 0, "Graph: context_get_val is a request value read");
    char *xj = lyn_json_stringify(lyn_obj_get(graph, "contexts"));
    CHECK(strcmp(xj, "[{\"id\":\"client:basket\",\"key\":\"basket\",\"kind\":\"client\",\"default\":\"0\",\"readers\":[\"BasketButton\",\"BasketBadge\"],\"writers\":[\"BasketButton\"]},"
                     "{\"id\":\"client:theme\",\"key\":\"theme\",\"kind\":\"client\",\"default\":\"\\\"light\\\"\",\"readers\":[\"Layout\"],\"writers\":[]},"
                     "{\"id\":\"server:user\",\"key\":\"user\",\"kind\":\"server\",\"default\":null,\"readers\":[\"Index\"],\"writers\":[\"app/boot.c\"]}]") == 0, xj);
    free(xj);
    const LynVal *probs = lyn_obj_get(graph, "problems");
    CHECK(lyn_arr_len(probs) == 1 && strcmp(lyn_obj_get_str(lyn_arr_get(probs, 0), "file", ""), "ui/components/broken.lync") == 0 && lyn_obj_get_int(lyn_arr_get(probs, 0), "line", 0) == 3, "Graph: the markup that can't be read is a problem, the rest is drawn");
    lyn_free(graph);
    snprintf(rm, sizeof(rm), "rm -rf \"%s\"", tmpdir);
    (void)system(rm);

    /* 6. LSP 3.17 protocol handshake + diagnostics + symbols + completion */
    LynVal *init_msg = lyn_obj();
    lyn_obj_set_str(init_msg, "jsonrpc", "2.0"); lyn_obj_set_int(init_msg, "id", 1); lyn_obj_set_str(init_msg, "method", "initialize");
    LynVal *notif = NULL;
    LynVal *init_res = lyn_lsp_handle_message(init_msg, &notif);
    CHECK(init_res && strstr(lyn_obj_get_str(lyn_obj_get(lyn_obj_get(init_res, "result"), "serverInfo"), "name", ""), "lyn-c-lsp") != NULL, "LSP initialize");
    lyn_free(init_msg); lyn_free(init_res); lyn_free(notif);

    LynVal *open_msg = lyn_obj(), *op = lyn_obj(), *td = lyn_obj();
    lyn_obj_set_str(open_msg, "jsonrpc", "2.0"); lyn_obj_set_str(open_msg, "method", "textDocument/didOpen");
    lyn_obj_set_str(td, "uri", "file:///tmp/test.lync"); lyn_obj_set_str(td, "text", static_src);
    lyn_obj_set(op, "textDocument", td); lyn_obj_set(open_msg, "params", op);
    LynVal *open_res = lyn_lsp_handle_message(open_msg, &notif);
    CHECK(notif && lyn_arr_len(lyn_obj_get(lyn_obj_get(notif, "params"), "diagnostics")) == 0, "LSP clean diagnostics on valid .lync");
    lyn_free(open_msg); lyn_free(open_res); lyn_free(notif);

    LynVal *sym_msg = lyn_obj(), *sp = lyn_obj(), *std = lyn_obj();
    lyn_obj_set_str(sym_msg, "jsonrpc", "2.0"); lyn_obj_set_int(sym_msg, "id", 2); lyn_obj_set_str(sym_msg, "method", "textDocument/documentSymbol");
    lyn_obj_set_str(std, "uri", "file:///tmp/test.lync"); lyn_obj_set(sp, "textDocument", std); lyn_obj_set(sym_msg, "params", sp);
    LynVal *sym_res = lyn_lsp_handle_message(sym_msg, &notif);
    CHECK(sym_res && lyn_arr_len(lyn_obj_get(sym_res, "result")) == 1, "LSP documentSymbol finds About");
    lyn_free(sym_msg); lyn_free(sym_res); lyn_free(notif);

    LynVal *odd_msg = lyn_obj();
    lyn_obj_set_int(odd_msg, "id", 3); lyn_obj_set_str(odd_msg, "method", "textDocument/unheardOf");
    LynVal *odd_res = lyn_lsp_handle_message(odd_msg, &notif);
    CHECK(lyn_obj_get_int(lyn_obj_get(odd_res, "error"), "code", 0) == -32601, "LSP answers a request it doesn't know");
    lyn_obj_set_str(odd_msg, "method", "textDocument/completion"); lyn_free(odd_res);
    odd_res = lyn_lsp_handle_message(odd_msg, &notif);
    char *offered = lyn_json_stringify(odd_res);
    CHECK(strstr(offered, "@Auth") && !strstr(offered, "@Server"), "LSP offers no annotation that is a mistake");
    free(offered); lyn_free(odd_msg); lyn_free(odd_res);

    printf("PASS: %d/%d compiler, native bundle, HTTP & LSP checks passed!\n", g_pass, g_pass);
    return 0;
}
