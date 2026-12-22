#ifndef LYN_COMPILER_H
#define LYN_COMPILER_H

#include "lyn_val.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    LynVal *ast;       /* { file, namespace, components[], functions[], endpoints[], inits[], jobs[], scheduled[], permissions[], admin[] } */
    char   *c_src;     /* generated C11 source */
    char   *js_src;    /* generated reactive JS (empty for static-only files) */
    bool    ok;
    LynVal *errors;    /* array of { file, line, col, code, message } */
} LynCompileResult;

/* One file alone: what is in other files isn't known, so unknown names are no error */
LynCompileResult *lyn_compile_source(const char *source, const char *filename);
LynCompileResult *lyn_compile_file(const char *filepath);
void              lyn_compile_free(LynCompileResult *res);

/* All .lync files of an app together: names, permissions and who calls what are checked across them. sources may be
 * NULL (read from disk); helpers: the .c files of the app, for the permissions its roles get. */
LynCompileResult **lyn_compile_files(const char *root, const char *const *paths, const char *const *sources, size_t n,
                                     const char *const *helpers, size_t nh);

/* The component graph of Lyn Studio, from the compiler's own reading of the files: { files: [[component, ...] for each
 * path], contexts: {id: {id, key, kind, default, readers, writers}}, problems: [{file, line, message}] }. A component is
 * { id, name, file, line, kind: "component", route: null, layouts: [], props, renders, contexts, annotations }.
 * Files are shown relative to root; helpers (.c files) are read for context_set_val / context_get_val. */
LynVal *lyn_graph_files(const char *root, const char *const *paths, size_t n, const char *const *helpers, size_t nh);

/* Invoke C compiler (cc) without a shell; captures stdout/stderr in out */
const char *lyn_cc_bin(void);
bool        lyn_run_cc(char *const argv[], LynBuf *out);
void        lyn_cc_reads_only(const char *dir); /* the compiler reads dir, the system's folders and its own (NULL: as this process) */
bool        lyn_cc_errors(const char *said, LynVal *errors);

#ifdef __cplusplus
}
#endif

#endif /* LYN_COMPILER_H */
