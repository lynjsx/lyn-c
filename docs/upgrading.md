# Changes for existing apps

## After 0.3.1

**An app from before starts as it is.** Where it has an old name, the server says once what the new one is.

The layout is now [the one of every Lyn port](project-structure.md):

| Before | Now |
|---|---|
| `bootstrap.c` | `app/boot.c` |
| `migrations/` | `database/migrations/` |
| `data/storage/` | `storage/` |
| `data/cache/`, `data/mail.log` | `.lyn-cache/data/`, `.lyn-cache/mail.log` |
| `"database": "data/app.sqlite"` | `"database": "database/app.sqlite"`; the old one goes on, too: it is a path like any other |

To move an app, stop it first, so that the database is whole:

```bash
mkdir -p app database
git mv bootstrap.c app/boot.c
git mv migrations database/migrations
mv data/shop.sqlite* database/        # and "database": "database/shop.sqlite" in lyn.json
mv data/storage storage               # where there is one
rm -r data                            # the rest is mail.log and the cache
```

- A `#include "x.h"` in `bootstrap.c` still finds a header in the app's folder. `.c` files in `src/` and `lib/` are compiled as before.
- Add `storage/` and `database/*.sqlite*` to `.gitignore`.
- **On a server** the database and `storage/` aren't in git: move them there too, before the new version starts. With the new path
  in `lyn.json` and no file, SQLite starts with an empty database.
- `lync check` now fails for a key in `lyn.json` that holds the wrong kind of value, and the server names it. A `sources` or
  `bootstrap` that can't be read stops the server.
- **Redis:** the cache's keys now begin with `lyn:cache:`. What was kept under the old names is worked out again.

- **Mail:** while developing, the last mails are kept in `.lyn-cache/studio` for [Studio](studio.md#activity). Keep `.lyn-cache`
  out of git and out of what you copy to a server. `MAIL_DRIVER=fake` keeps none.
- **Only if your own code calls them:** `lyn_schedule_due` also gives the position of the task. `lyn_schedule_take` and
  `lyn_schedule_release` lock and unlock the one at a position; the two functions that did it by name are gone.
  `lyn_resolve_client_ip` gives `""` for an address that isn't known, no longer `127.0.0.1`.

The **Admin Console** and **Studio** are new:

- **The console asks everybody to sign in when the app has accounts or a password in `.env`, also at this computer while developing.**
  Until 0.3.1 it was open to you there, whatever was set. Give an account the role `admin`, or set `LYN_ADMIN_PASSWORD_HASH`:
  see [Who gets in](admin.md#who-gets-in).
- While developing, `LYN_ADMIN_PASSWORD` no longer opens the console to every name: allow yours, or a tunnel's, with
  `LYN_ADMIN_HOSTS=shop.test`.
- `@Permission` above an `@Admin` function counts for administrators too. Give the role what it needs:
  `lyn_perms_grant_role(app->perms, "admin", "*")`.
- Endpoints below `/api/admin`, and functions with `@Auth("admin")` that a page calls, are in the console without `@Admin`.
  `"admin": {"autoDiscover": false}` in `lyn.json` turns that off.
- `ability=` in `@Admin` is back, beside `@Permission`. `type="json"` is now called `custom`; the old name works.
- **Export CSV** saves the rows that a table shows. The address `/_lyn/admin/api/export.csv` is gone: write an endpoint with
  `Page_csv` for that.
- `POST /_lyn/admin/api/call` is `POST /_lyn/admin/api/invoke` with `{"id": "...", "args": {...}}`, for scripts that use
  `LYN_ADMIN_TOKEN`.

## 0.3.1

- **Studio, reloading, the open Admin Console and `is_dev()`** are off for the visitors of every tunnel and proxy that says for whom
  it asks: [while developing](security.md#while-developing).
- **While developing everybody signs in once more:** older sessions don't say how they were made. In production they go on.
- **Only if your own code calls `lyn_http_handle`:** give the request the address that connected, as `"peer"`. Without it the
  tools refuse. `"ip"` isn't enough.

## 0.1.0

The first release. For apps written with the code before it:

- **Guards:** every function that a handler calls says who may: `@Public`, `@Auth` or `@Permission`. `@Server` is gone, and
  misspelled or misplaced annotations are errors.
- **Calls from the browser:** only functions that a handler calls can be called. Their names have the namespace in front.
- **`check` finds more:** unknown names, components and permissions, and names that are there twice, stop the app from starting.
- **Signing in** goes through `auth_login` and `auth_logout`. Set `auth.table` in `lyn.json` so that changed accounts count at
  once. Everybody signs in once more.
- **Production** needs an `APP_KEY` of 32 characters or more.
- **The start function** in `bootstrap.c` is called `lyn_app_bootstrap`, or any name with `@Init` in a `.lync` file.
