# Changes for existing apps

## 0.5.1

**Text behind a condition of the server follows the state.** In `{admin ? n : "-"}`, with `n` held in state, the page kept the first `n`
when it changed. The same with `admin && n`, `admin || n` and conditions within conditions. Markup, as in `{admin ? <b>{n}</b> : "-"}`,
was right before. An app needs no change; build it again with the new `lync`.

## 0.5.0

- **`lync clear` never deletes the app.** With a `cache` in `lyn.json` that is the app's own folder, or has something of the app in
  it, it deletes nothing and says so. In a folder that others use too, only the files that Lyn made go.
- **A folder without an app is refused** by `serve`, `check`, `migrate` and the others: one that has no `lyn.json` in it or above it, and
  no source files in `ui/` or `src/`. For an app that is laid out in another way and has no `lyn.json`, make one with `{}` in it.
- **An option that a command doesn't know is an error**, and so is one word too many. They were ignored before.
- **`lync new` wants an empty folder** and makes an app with a sign-in; `--minimal` makes one without.
- **Studio's "Create CRUD" for the table of the accounts** makes a page for the role `admin`. An unknown type of a field is an error; it was
  text before.

## 0.4.0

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
- **A second file extension:** a source file may end in `.lc` as well as in `.lync`: see [File extensions](project-structure.md#file-extensions).
  Files that end in `.lc` already and are something else have to go out of the source folders.
- **Redis:** the cache's keys now begin with `lyn:cache:`. What was kept under the old names is worked out again.

- **Mail:** while developing, the last mails are kept in `.lyn-cache/studio` for [Studio](studio.md#activity). Keep `.lyn-cache`
  out of git and out of what you copy to a server. `MAIL_DRIVER=fake` keeps none.
- **Only if your own code calls them:** `lyn_schedule_due` also gives the position of the task. `lyn_schedule_take` and
  `lyn_schedule_release` lock and unlock the one at a position; the two functions that did it by name are gone.
  What `lyn_queue_fail` is told is for Studio now, and a page that asks for the job hears `The job failed`; `lyn_queue_fail_told` takes a
  text for each. `lyn_resolve_client_ip` gives `""` for an address that isn't known, no longer `127.0.0.1`.

What is stricter, or answers differently:

- **`LYN_ENV` and `APP_ENV`:** a name that Lyn doesn't know, such as `staging` or a slip like `prodution`, now counts as production;
  until 0.3.1 it was development, with Studio open to this computer. The server names it. For development write `development`, `dev`, `local`,
  `test` or `testing`.
- **`.env`:** a `#` after a blank begins a comment, also behind a quoted value: write `NAME="a # b"` for a value that has one. A
  `.env` that is there and can't be read, or isn't text, stops the server.
- **Errors while developing:** a `lyn_throw` with 500 or more comes with `file` and `line` in JSON, for a browser on this computer.
  The page of an app that doesn't compile is for that browser only too; everybody could see it until 0.3.1. Through a tunnel or a
  proxy, and at a phone in your network, it says only that something failed. Passwords are masked in what such a `lyn_throw` says.
- **Failed jobs:** `last_error` says `The job failed`, unless the job called `lyn_throw` with a status from 400 to 499. If a page of
  yours shows `last_error`, use such a status for what visitors may read. Studio and the terminal have the reason.
- **What a job gets:** a text or a number that was queued arrives as that (`lyn_as_str(payload, "")`), no longer as its JSON
  (`"\"hello\""`). Objects and lists arrive as before. A job whose data can't be read fails; it ran with something else before.
- **Pages made by Studio's "Create CRUD"** now add and delete rows as well. They leave out secrets, as before, and columns that say
  who may do what (`role`, `is_admin`, `permissions`, ...). A page that you made until 0.3.1 (`ui/pages/users_table.lync`) goes on and
  still lists those: make it again, and delete the old file. Whole numbers past 2^53 go to the browser as text, since it would
  round them; Delete and Add take a whole number as a number or as text, and say so when no row was deleted or added.
- **A redirect's address** is percent-encoded where it has letters outside ASCII or blanks: `/café` goes out as `/caf%C3%A9`.
- **Live values:** the number of an event is a time now, so that pages that stay open over a restart miss nothing. It isn't 1, 2, 3
  any more; code that reads `/_lyn/live` itself should only compare numbers.
- **`@Scheduled` with a time that can't be read** is a warning, no longer an error: the app starts, and that function doesn't run.
- **Permissions:** when the tables of roles and permissions can't be read, nobody has a permission.
- **A database file that is moved away or replaced while the app runs:** until 0.3.1 the app went on writing into the old file, and
  the new one could be damaged. Now statements fail while no file is there, and with another file `lync serve` and
  `lync queue:work` start again: see [Copies](deploying.md#copies). A small file, `app.sqlite-lyn`, stands beside
  the database now; keep it out of git, like `app.sqlite-wal`.
- **The SQL Runner** stops statements that write after ten seconds as well; one without an end held the app until it was killed.
- **Annotations in a comment that begins with `@brief`, `@note` and the like** did nothing until 0.3.1, so that a page with `@Auth`
  there was open. That is an error now: put them first, or in a comment of their own.
- **The rule `email`** takes one plain address: a blank, a line break or a second address was accepted at its end until 0.3.1.
  Trim what people type first, if you want to be kind. `mail_send` sends to the address in `<...>` only, and to nobody when there are two.
- **Roles and permissions:** `lyn_perms_grant_role` and the others answer `false` when the database didn't take the change. They said `true`.
- **Revoked tokens:** when the file given to `lyn_token_revoke` is there and can't be read or is damaged, every token counts as revoked, and
  `lyn_token_revoke` answers false. Until 0.3.1 none counted as revoked then, and the next one revoked replaced the list.
- **`value={true}`** in a field is `1` in the page, as it is in the browser, and `0.0000001` is written `1e-7`, as JavaScript does.
- **Two pages at one address:** `/post/[id]` and `/post/[slug]` were both accepted, and only the first was ever shown. It is an
  error that names both files.
- **`"database"` in `lyn.json`** takes the path of a file. An address (`file:app.sqlite`) is an error; it made a folder of that name.
- **Fields:** what somebody typed before the page's JavaScript ran stays there when it starts. See [Forms](forms.md#fields).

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
