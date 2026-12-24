# Getting started

You need a C11 compiler, `make` and SQLite 3:

```bash
xcode-select --install                                     # macOS: it has all three
sudo apt-get install build-essential libsqlite3-dev        # Ubuntu, Debian
```

```bash
git clone https://github.com/lynjsx/lyn-c && cd lyn-c
make
./bin/lync new my-app
./bin/lync serve my-app
```

Open http://127.0.0.1:8080. The guides write `lync` for `./bin/lync`: copy `bin/lync` into a folder of your `PATH`. It is one
file and needs nothing else from this folder.

`serve` compiles the app and compiles it again when a file changes; a mistake is shown in the browser.

## The files

| | |
|---|---|
| `lyn.json` | name, folders, `database` (a file, or `:memory:`), `port`, `auth.table` |
| `.env` | secrets and settings, see [Security](security.md) |
| `public/` | files served as they are |
| `database/` | the database, and `migrations/` |
| `ui/pages/index.lync` | `/` |
| `ui/pages/about.lync` | `/about` |
| `ui/pages/layout.lync` | goes around every page, which stands at `{children}` |
| `ui/pages/notfound.lync` | the 404 page |
| `ui/**/*.lync` | components and server functions |
| `app/boot.c`, `app/**/*.c`, `*.h` | ordinary C, compiled with the app; `lyn_app_bootstrap` runs at the start |

Every Lyn port has this layout: see [Project structure](project-structure.md).

## A page with data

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

Values go into SQL through `?` and a list, never by `lyn_fmt`.

## C in a .lync file

- `#include "lyn.h"` is there by itself, and so are `stdio.h`, `stdlib.h`, `string.h`, `math.h`, `ctype.h` and `time.h`.
- Nobody frees values: what is made while a request is answered goes when the answer is out. `lyn_keep(v)` gives a copy that
  stays, for a `static` variable.
- Other C libraries: `"cc": ["-I/opt/x/include", "-lx"]` in `lyn.json`.

## Next

- [Pages and addresses](pages.md), [Components](components.md), [Server functions](server-functions.md)
- [Database](database.md), [Signing in](auth.md), [Every command](cli.md)
- Four whole apps are in `examples/`: `./bin/lync serve examples/kanban`
