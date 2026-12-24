# Getting started

## What the machine needs

git, a C11 compiler, `make` and SQLite 3 with its header:

```bash
sudo apt install git build-essential libsqlite3-dev        # Ubuntu, Debian
xcode-select --install                                     # macOS: it has all of them
```

A server that runs an app needs the compiler and SQLite, too.

## The first app

```bash
git clone https://github.com/lynjsx/lyn-c
make -C lyn-c
export PATH="$PWD/lyn-c/bin:$PATH"
lync new my-app
cd my-app
lync migrate
lync serve
```

Open http://127.0.0.1:8080, and sign up at http://127.0.0.1:8080/register. [Studio](studio.md), the developer's tools, is at
http://127.0.0.1:8080/_lyn/studio.

The line with `export` counts in this terminal only: put it into `~/.profile` (`~/.zprofile` on macOS) with the whole path, or
copy or link `lyn-c/bin/lync` into a folder of your `PATH`. It is one file and needs nothing else from its folder. Make apps
beside `lyn-c`, not in it: git would take them for a part of Lyn.

| | |
|---|---|
| `lync new my-app` | a page, sign-up, sign-in and a dashboard |
| `lync new my-app --saas` | the same with projects and settings, each account its own |
| `lync new my-app --minimal` | one page |
| `lync new my-app --api` | endpoints, no pages |

`serve` compiles the app and compiles it again when a file changes; a mistake is shown in the browser.

## The files

| | |
|---|---|
| `lyn.json` | name, folders, `database` (a file, or `:memory:`), `port`, `auth.table` |
| `.env` | secrets and settings, see [Security](security.md) |
| `public/` | files served as they are |
| `database/` | the database, and `migrations/` |
| `ui/pages/index.lync` | `/` |
| `ui/pages/login.lync`, `register.lync`, `dashboard.lync` | `/login`, `/register`, `/dashboard`: [signing in](auth.md) |
| `ui/account.lync` | the server functions that they call |
| `ui/pages/layout.lync` | goes around every page, which stands at `{children}` |
| `ui/pages/notfound.lync` | the 404 page |
| `ui/components/tickets.lync` | a component and the server function that it calls |
| `ui/**/*.lync` | everything else that you add: `ui/pages/about.lync` is `/about` |
| `app/boot.c`, `app/**/*.c`, `*.h` | ordinary C, compiled with the app; `lyn_app_bootstrap` runs at the start |

Every Lyn port has this layout: see [Project structure](project-structure.md).

## A page with data

`ui/pages/product.lync`, a new file:

```c
// @Route("/products/{sku}")
LynNode Product(void) {
    LynVal *row = db_query_one("SELECT name, price FROM products WHERE sku = ?", lyn_arr1(lyn_str(req_param("sku"))));
    if (!row) { Page_notFound(); return lyn_empty(); }
    Page_title(lyn_obj_get_str(row, "name", ""));
    return <h1>{row.name}: {fmtMoney(row.price, "$")}</h1>;
}

// @Init
void make_tables(void) {
    db_exec("CREATE TABLE IF NOT EXISTS products (sku TEXT PRIMARY KEY, name TEXT, price REAL)", NULL);
}
```

`/products/none` is a 404 until the table has rows. `lync make:crud Product` makes a page that shows, adds and deletes
them, for who is signed in.

Values go into SQL through `?` and a list, never by `lyn_fmt`.

## C in a .lync file

- `#include "lyn.h"` is there by itself, and so are `stdio.h`, `stdlib.h`, `string.h`, `math.h`, `ctype.h` and `time.h`.
- Nobody frees values: what is made while a request is answered goes when the answer is out. `lyn_keep(v)` gives a copy that
  stays, for a `static` variable.
- Other C libraries: `"cc": ["-I/opt/x/include", "-lx"]` in `lyn.json`.

## Next

- [Pages and addresses](pages.md), [Components](components.md), [Server functions](server-functions.md)
- [Database](database.md), [Signing in](auth.md), [Every command](cli.md)
- Four whole apps are in the clone: `lync serve lyn-c/examples/kanban`
