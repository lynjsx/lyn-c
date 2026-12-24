# Admin Console

`/_lyn/admin` is a site for the people who run the app. It lists functions and endpoints, draws what they answer, and makes a
form for what they take. It is there in development and in production, and looks the same in every Lyn port.

```c
// @Auth("admin")
// @Admin(title="Members", type="table", group="People", columns="id,name,role")
LynVal *admin_members(void) { return db_query("SELECT id, name, role FROM users", NULL); }

// @Auth("admin")
// @Admin(title="Today", type="stats", group="Shop", order=1)
LynVal *admin_today(void) { return db_query_one("SELECT COUNT(*) AS teas, SUM(stock) AS packs FROM teas", NULL); }

// @Auth("admin")
// @Admin(title="Stock", type="chart", group="Shop", order=2)
LynVal *admin_stock(void) { return db_query("SELECT name AS label, stock AS value FROM teas ORDER BY stock DESC LIMIT 10", NULL); }
```

Such a function has no address: only the console calls it. The console's own **Documentation** (at the left) has more
examples, and tells for every item of your app why it is there.

| `type` | shows |
|---|---|
| `table` | a list of rows, to search, sort and save as CSV |
| `stats` | `{"members": 7}`: a figure for each field |
| `detail` | one row, or an object: a line for each field |
| `chart` | `[{"label": "Mon", "value": 5}]` |
| `log` | rows as lines |
| `form` | a field for every value the function takes, and a button |
| `action` | a button |
| `import` | a CSV file, given to the function as a list of rows |
| `custom` | the answer as it is, as JSON |

Without `type` the name decides: `list_...` is a table, `import_...` an import, `delete_...` an action. Any of them can take values:
a table with `const char *role` has a field `role` above it.

## Forms, actions and imports

```c
// @Auth("admin")
// @Admin(title="Add a tea", type="form", group="Shop", submitLabel="Add", fields='{"kind": {"options": ["black", "green"]}, "price": {"min": 0, "step": 0.1}}')
const char *admin_add_tea(const char *sku, const char *name, const char *kind, double price) {
    LynVal *tea = lyn_obj();
    lyn_obj_set_str(tea, "sku", sku);
    lyn_obj_set_str(tea, "name", name);
    LynVal *checked = lyn_validate(tea, lyn_json("{\"sku\": \"required|max:20\", \"name\": \"required\"}"));
    if (!lyn_obj_get_bool(checked, "valid", false)) { lyn_throw_invalid(checked); return NULL; } // each message beside its field
    db_exec("INSERT INTO teas (sku, name, price) VALUES (?, ?, ?)", lyn_arr3(lyn_str(sku), lyn_str(name), lyn_double(price)));
    return lyn_fmt("Added a %s tea", kind);
}

// @Auth("admin")
// @Admin(title="Delete all notes", type="action", group="Shop", confirm="Really delete them all?", danger=true)
const char *admin_wipe_notes(void) {
    db_exec("DELETE FROM notes", NULL);
    return "Deleted";
}

// @Auth("admin")
// @Admin(title="New prices", type="import", group="Shop", columns="sku,price")
const char *admin_prices(const LynVal *rows) {
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        const LynVal *r = lyn_arr_get(rows, i);
        db_exec("UPDATE teas SET price = ? WHERE sku = ?", lyn_arr2(lyn_double(atof(lyn_obj_get_str(r, "price", "0"))), lyn_str(lyn_obj_get_str(r, "sku", ""))));
    }
    return lyn_fmt("%zu rows", lyn_arr_len(rows));
}
```

`int`, `double` and `bool` make a number field and a checkbox.

## What @Admin takes

| | |
|---|---|
| `title`, `description`, `icon` | the heading, a line under it, a [picture](#tabs) |
| `group`, `order`, `groupOrder` | the tab, the place in it, the place of the tab |
| `type` | see above |
| `fields='{"role": {...}}'` | JSON for a field: `label`, `type`, `options`, `placeholder`, `help`, `default`, `required`, `min`, `max`, `step`, `rows` |
| `columns="id,name"` | which columns of a table come first; the columns of an import's example file |
| `confirm`, `danger`, `submitLabel` | ask first, a red button, its text |
| `autoLoad=false` | don't load it before somebody asks |
| `ability="shop.prices"` | who may see and run it: a permission, or a role |
| `hidden=true` | leave it out |

## Endpoints

An endpoint takes no C values, so `fields` names what it reads. `{id}` in the address is a field by itself:

```c
// @Endpoint("GET", "/api/admin/teas/{sku}/notes")
// @Auth("admin")
// @Admin(title="Notes of a tea", type="log", group="Shop", fields='{"limit": {"type": "number", "default": 20}}')
LynVal *api_admin_tea_notes(void) {
    return db_query("SELECT title FROM notes WHERE title LIKE ? LIMIT ?", lyn_arr2(lyn_str(lyn_fmt("%%%s%%", req_param("sku"))), lyn_int(atoi(req_query("limit")))));
}
```

Some are there without `@Admin`: endpoints below `/api/admin` or `/admin`, functions that a page calls whose name begins with
`admin_`, and those with `@Auth("admin")`. A plain function never is. In `lyn.json`:

```json
{ "admin": { "title": "Tea shop office", "permission": "shop.manage", "autoDiscover": false, "includeAll": false } }
```

| | |
|---|---|
| `title` | the console's name; else the app's `name` with "Admin" after it |
| `permission` | who may come in beside administrators; else `admin.access` |
| `autoDiscover` | `false`: only what has `@Admin` |
| `includeAll` | `true`: every endpoint and every function a page calls |

## Tabs

```c
#include "lyn.h"

static LynVal *forget(const LynVal *args) {
    const char *name = lyn_obj_get_str(args, "name", "");
    if (!lyn_obj_get_bool(args, "dry_run", false)) cache_del(name);
    return lyn_str(lyn_fmt("Forgot %s", name));
}

// @Init
void shop_admin(void) {
    admin_group("Shop", "database", 1, "Teas, prices and notes"); // name, icon, order, description
    admin_group("People", "users", 2, "Members and staff");
    admin_register((LynAdminItem){ .id = "forget", .title = "Forget a cached value", .group = "Shop", .type = "action",
                                   .params = "name, dry_run:bool", .run = forget });
}
```

`admin_group` says how a tab looks. `admin_register` puts a plain C function in the console, for example one of a library; it
gets its values as an object. Its other fields are those of `@Admin`: `.description`, `.icon`, `.fields`, `.columns`, `.ability`,
`.confirm`, `.submit_label`, `.order`, `.danger`. Both also work in `app/boot.c`.

The console's documentation shows all icons and copies their names.

## Who gets in

Somebody signs in at `/_lyn/admin` with an account of the app (`auth.table` in `lyn.json`, see [Signing in](auth.md)), or is
signed in to the app already. It has to be:

- an account with the role `admin`, `super`, `superadmin`, `super_admin` or `owner`, or
- one with the permission `admin.access` (or the one of `lyn.json`).

An app without accounts, or a second way in, has one name and password in `.env`:

| | |
|---|---|
| `LYN_ADMIN_PASSWORD_HASH` | what `auth_hash` gives for the password |
| `LYN_ADMIN_PASSWORD` | or the password itself |
| `LYN_ADMIN_EMAIL`, `LYN_ADMIN_USER` | the name; else `admin` |
| `LYN_ADMIN_TOKEN` | for scripts: requests with it in the header `X-Lyn-Admin-Token` count as an administrator's; 32 characters or more |
| `LYN_ADMIN_HOSTS` | names the console answers to, `office.example.com`; without it, every name on a live site, and while developing only `localhost`, `*.localhost` and IP addresses (without a password only this computer's) |

While a password is set there, the sign-in page takes only that one.

**In development, an app that has neither accounts nor a password in `.env` is open to a browser on this computer.** Every other
app asks, also in development and at this computer: a password there lets nobody in without it, you neither.

When the database can't be read, nobody can tell whether the app has accounts: the console stays closed for everybody then, and
says so (403, its API 503). `LYN_ADMIN_PASSWORD_HASH` or `LYN_ADMIN_PASSWORD` in `.env` still lets you in.

While no password is set in `.env`, the sign-in page lists the administrators' accounts, and one click signs in. That is for the
developer only:

- The address in the browser is `localhost`, `*.localhost`, `127.0.0.1` or `[::1]`. A name in `LYN_ADMIN_HOSTS` doesn't count, since
  it may be a tunnel's; the page then says to open it at `localhost`.
- The request comes from this computer, and not for the visitor of a tunnel or proxy, except those that
  [Lyn can't tell from you](security.md#while-developing).

Such a session ends when it comes from elsewhere, when the account changes, and when a password is set.

To show somebody the console of your computer, set `LYN_ADMIN_PASSWORD`, the tunnel's name in `LYN_ADMIN_HOSTS`, and use an HTTP
tunnel, such as `ngrok http` or `cloudflared`.

Being in the console isn't enough to run something: `@Auth`, `@Permission`, `@RateLimit` and `ability` of each function count here
too, for administrators as for everybody, and what somebody may not run they don't see. Give the role what it needs:
`lyn_perms_grant_role(app->perms, "admin", "*")`. Only who came in with the password or the token of `.env` has no account to
ask about, and may run everything.

After ten tries in a minute an address has to wait.

## Access control

The tab **Access Control** shows and changes roles, permissions, groups of accounts and exceptions for single accounts, tells
why an account may do something or not, and lists who changed what. Changes count at once, are kept in the database, and are
laid over what the app's code defines. It is for administrators and accounts with the permission `admin.rbac`; those can't give
away a permission that they don't have.
