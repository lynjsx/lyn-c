#ifndef LYN_SDK_H
#define LYN_SDK_H

/* For .lync files (they get it by themselves) and for the .c files of an app. */

#include <stdlib.h>
#include <string.h>
#include "lyn_val.h"
#include "lyn_core.h"
#include "lyn_crypto.h"
#include "lyn_db.h"
#include "lyn_auth.h"
#include "lyn_html.h"
#include "lyn_batteries.h"
#include "lyn_eval.h"
#include "lyn_runtime.h"

/* What a component returns */
typedef char *LynNode;
typedef LynVal LynReq;

/* In an app nobody frees values: what is made while a request is answered goes when the answer is out. lyn_free()
 * on such a value does nothing. lyn_keep(v) gives a copy that stays, for a static variable. */
#define lyn_null()            lyn_p(lyn_null())
#define lyn_bool(b)           lyn_p(lyn_bool(b))
#define lyn_int(i)            lyn_p(lyn_int(i))
#define lyn_double(d)         lyn_p(lyn_double(d))
#define lyn_str(s)            lyn_p(lyn_str(s))
#define lyn_strn(s, n)        lyn_p(lyn_strn(s, n))
#define lyn_arr()             lyn_p(lyn_arr())
#define lyn_obj()             lyn_p(lyn_obj())
#define lyn_clone(v)          lyn_p(lyn_clone(v))
#define lyn_json_parse(t, e, n) lyn_p(lyn_json_parse(t, e, n))
/* Text of JSON -> value; NULL when it isn't JSON */
#define lyn_json(t)           lyn_p((lyn_json_parse)(t, NULL, 0))
#define lyn_validate(d, r)    lyn_p(lyn_validate(d, r))
#define lyn_db_query(d, q, p)     lyn_p(lyn_db_query(d, q, p))
#define lyn_db_query_one(d, q, p) lyn_p(lyn_db_query_one(d, q, p))

#endif
