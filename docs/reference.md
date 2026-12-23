# Every call

These C functions are there in every `.lync` file, and in `.c` files with `#include "lyn.h"`. Values they give belong to the
request: don't free them. `NULL` is fine where a `LynVal *` is taken.

## Pages

[Guide](pages.md)

| | |
|---|---|
| `Page_title(text)` | the title |
| `Page_stylesheet(address)` | a stylesheet |
| `Page_head(html)` | HTML in the `<head>`, as it is |
| `Page_path()` | the address without its query |
| `Page_redirect(address)` | go to another address of this app |
| `Page_notFound()` | answer 404 with the `NotFound` page |
| `Page_status(201)` | another status |
| `Page_raw(status, type, data, length)` | answer with anything |
| `Page_csv(filename, rows)` | answer with a CSV file |
| `lyn_empty()` | `return lyn_empty();` draws nothing |

## Components

[Guide](components.md)

| | |
|---|---|
| `state(first)` | a value the browser may change |
| `context(name, first)` | the same, [shared on the page](context.md) |
| `live(channel, first)`, `live(channel, first, "function")` | a value that [follows the server](live.md) |
| `lyn_prop(props, name)` | a value from the tag, or `NULL` |
| `lyn_prop_str(props, name, fallback)` `lyn_prop_int` `lyn_prop_bool` | the same in C |
| `context_get_val(name, fallback)`, `context_set_val(name, value)` | a value for the components that are drawn later |

## The request

[Guide](endpoints.md)

| | |
|---|---|
| `req_param(name)` | a part of the address; `""` when it isn't there |
| `req_query(name)` | a value after the `?` |
| `req_header(name)` | a header |
| `req_method()`, `req_path()` | `GET`, `/teas` |
| `req_body()` | JSON, or the fields of a form |
| `req_files()` | [files of a form](forms.md#files) |
| `lyn_throw(status, message)` | fail; write `return` after it. With 500 or more the terminal names the file and the line |
| `lyn_throw_at(status, message, file, line)` | the same, with a place that you name: that of a helper's caller |
| `lyn_throw_invalid(checked)` | fail with 422 and what `lyn_validate` found; the Admin Console shows each message beside its field |
| `is_dev()` | a request from this computer while developing, [not through a tunnel](security.md#while-developing) |

## Database

[Guide](database.md)

| | |
|---|---|
| `db_query(sql, values)` | all rows |
| `db_query_one(sql, values)` | the first row, or `NULL` |
| `db_exec(sql, values)` | how many rows changed, or -1 |
| `db_last_id()` | the `id` of the last `INSERT` |
| `db_begin()` `db_commit()` `db_rollback()` | a transaction |

## Accounts

[Guide](auth.md)

| | |
|---|---|
| `auth_user()` | the account, or `NULL` |
| `auth_login(account)`, `auth_logout()` | sign in, sign out |
| `auth_hash(password)` | what to store |
| `auth_verify(password, hash)` | is it right? Without a hash it is false, and takes as long |
| `auth_end_sessions(id)` | sign an account out everywhere |
| `is_allowed("loans.approve")` | has this account the permission? |
| `session_get(name)`, `session_set(name, value)`, `session_del(name)` | small things about a visitor |
| `csrf_token()` | the token of the session, for pages that post in a way of their own |
| `lyn_perms_define_role(app->perms, role, text)` | a role |
| `lyn_perms_define_perm(app->perms, permission, group, text)` | a text for a permission, for the Admin Console |
| `lyn_perms_grant_role(app->perms, role, permission)` | a role may |
| `lyn_perms_deny_role(app->perms, role, permission)` | a role may not, whatever else it has |
| `lyn_perms_assign_user_role(app->perms, id, role)` | an account has a role |
| `lyn_perms_unassign_user_role(app->perms, id, role)` | and no longer |

Outside `@Init`, `app` is `lyn_cur_rc()->app`.

## Live values, jobs

[Live](live.md), [Jobs](queue-and-schedule.md)

| | |
|---|---|
| `live_allow(channel, who)` | `"public"`, `"auth"`, `"role:staff"`, `"owner"` |
| `live_emit(channel, value)` | send to the open pages |
| `queue_push(job, values, priority, owner)` | do it later; gives the job's number |
| `queue_progress(job, lease, percent, text)` | how far it is |
| `queue_get(job)` | a job of this account |

## Cache, mail, files, dates

[Cache](cache.md), [Mail](mail.md), [Files](storage.md), [Dates and money](json-dates-money.md)

| | |
|---|---|
| `cache_get(key)`, `cache_set(key, value, seconds)`, `cache_del(key)` | `cache_get` is `NULL` when it isn't there |
| `mail_send(to, subject, text)` | was it sent? |
| `storage_put(path, data, length)`, `storage_get(path, &length)`, `storage_del(path)` | files in `storage/` |
| `storage_url(path, seconds)` | an address that works for so long |
| `date_today()`, `date_add(date, days)` | `2026-12-30` |
| `lyn_fmt_money_sym(4.5, "$")`, `lyn_fmt_php(4.5)` | `$4.50`, `₱4.50` |
| `lyn_fmt_money_cents(450, text, size)` | `4.50`, from cents |

## Admin Console

[Guide](admin.md#tabs)

| | |
|---|---|
| `admin_group(name, icon, order, description)` | how a tab looks |
| `admin_register((LynAdminItem){ .id = "...", .run = function })` | a plain C function in the console |

## Values

[Guide](json-dates-money.md)

| | |
|---|---|
| `lyn_null()` `lyn_bool(b)` `lyn_int(n)` `lyn_double(d)` `lyn_str(text)` `lyn_strn(text, length)` | a value |
| `lyn_arr()` `lyn_obj()` | an empty list, an empty object |
| `lyn_arr1(a)` `lyn_arr2(a, b)` `lyn_arr3` `lyn_arr4` `lyn_arr5` `lyn_arr6` `lyn_arr7` `lyn_arr8` | a list of so many values |
| `lyn_arr_push(list, value)` `lyn_arr_get(list, i)` `lyn_arr_len(list)` | a list |
| `lyn_obj_set(o, name, value)` `lyn_obj_set_str` `lyn_obj_set_int` `lyn_obj_set_double` `lyn_obj_set_bool` `lyn_obj_del(o, name)` | fields |
| `lyn_obj_get(o, name)` `lyn_obj_has(o, name)` `lyn_obj_get_str(o, name, fallback)` `lyn_obj_get_int` `lyn_obj_get_double` `lyn_obj_get_bool` | read them |
| `lyn_as_str(v, fallback)` `lyn_as_int` `lyn_as_double` `lyn_as_bool` | a value in C |
| `lyn_json(text)`, `lyn_json_stringify(v)` | from and to JSON; `lyn_pstr` frees the text |
| `lyn_fmt(format, ...)` | `printf` into new text |
| `lyn_validate(values, rules)` | [check values](validation.md) |
| `lyn_csv_from_rows(rows)` | CSV as text; `lyn_pstr` frees it |
| `lyn_clone(v)` | a copy |
| `lyn_keep(v)` | a copy that stays after the request, for a `static` variable |
| `lyn_p(v)`, `lyn_pstr(text)` | let a value or text of `malloc` go with the request |
| `lyn_cur_rc()` | the request and, in `->app`, the app |

Everything else is in the headers in `src/`, with a comment where the name doesn't say it.

## Annotations

In a `//` comment of their own, above the function:

| | |
|---|---|
| `@Public` `@Auth` `@Auth("admin")` `@Permission("a.b")` `@RateLimit(10, 60)` | [who may](security.md) |
| `@Route("/teas/{sku}")` `@Layout` `@NoLayout` `@NotFound` | [pages](pages.md) |
| `@Endpoint("GET", "/api/teas")` | [endpoints](endpoints.md) |
| `@Rpc("name")` | another name for a [server function](server-functions.md) |
| `@Init` | runs at the start |
| `@Job("name")` `@Scheduled("0 2 * * *")` | [jobs](queue-and-schedule.md) |
| `@Admin(title="...", type="table", group="...")` | [Admin Console](admin.md) |
| `@Service("name")` | [splitting an app](microservices.md) |
| `@Namespace("shop.cart")` `@Use("shop.cart.Badge")` | [for the whole file](components.md#namespaces), at its top |
