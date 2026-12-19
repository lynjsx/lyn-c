// Every header of the core can be used from C++. The values of lyn.h that belong to a request are macros for C only.
#include "lyn_val.h"
#include "lyn_core.h"
#include "lyn_crypto.h"
#include "lyn_db.h"
#include "lyn_auth.h"
#include "lyn_html.h"
#include "lyn_batteries.h"
#include "lyn_cron.h"
#include "lyn_compiler.h"
#include "lyn_eval.h"
#include "lyn_runtime.h"
#include "lyn_rt.h"
#include "lyn_ops.h"
#include "lyn_http.h"
#include "lyn_serve.h"
#include "lyn_worker.h"
#include "lyn_project.h"
#include "lyn_lsp.h"
#include "lyn_runtime_files.h"

#include <cstdio>

int main() { // one function of each, so that a missing extern "C" shows when linking
    const void *const all[] = {(void *)lyn_free, (void *)lyn_rt_lock, (void *)lyn_sha256, (void *)lyn_db_open, (void *)lyn_session_init, (void *)lyn_page_init, (void *)lyn_cache_get, (void *)lyn_cron_valid,
        (void *)lyn_compile_file, (void *)lyn_call_function, (void *)db_query, (void *)lyn_rt_begin, (void *)lyn_js_op, (void *)lyn_http_handle, (void *)lyn_serve, (void *)lyn_worker_start,
        (void *)lyn_app_load, (void *)lyn_lsp_run_stdio, (void *)lyn_runtime_file};
    for (const void *f : all) if (!f) return 1;
    std::puts("Headers: usable from C++");
    return 0;
}
