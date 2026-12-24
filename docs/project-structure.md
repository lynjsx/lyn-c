# Project structure and lyn.json

Every Lyn port (PHP, Go, Python, Ruby, and the rest) uses the same project layout and the same `lyn.json` keys, so a Lyn app
looks the same whatever language runs it. This page is the same in every port; only the code-entry file and the namespace
syntax change. In lyn-c the code entry is `app/boot.c`, and a file says its namespace itself (`// @Namespace("shop.pages")`).

## The layout

`lync new my-app` creates:

```text
my-app/
├── lyn.json              the project's settings (below)
├── .env                  APP_ENV, a random APP_KEY, the app's name; never committed
├── .gitignore            .env, the cache, storage/, build/, dist/, *.sqlite*
├── ui/
│   ├── pages/            pages: ui/pages/index.lync is /, ui/pages/layout.lync goes around them
│   └── components/       components the pages use
├── public/               static files (images, CSS, favicon), served as they are
├── database/
│   ├── app.sqlite        the SQLite database (made at the first start, not in git)
│   └── migrations/       migrations, run in the order of their names
├── app/                  server code in C, with the start file (lyn-c: app/boot.c)
└── tests/                if you like
```

What the app writes while it runs is made when it is needed: `storage/` for [files](storage.md), `.lyn-cache/` for what was
compiled, the [cache](cache.md), `mail.log` and what [Studio](studio.md#activity) keeps.

Other folders under `ui/` are yours: `ui/api/` for JSON endpoints, `ui/billing/` for a team's feature. Every `.lync` and `.lc`
file under a source folder belongs to the project. C that isn't UI is in `app/`: every `.c` file there is compiled with the app, and every
`.lync` file can include its headers.

## File extensions

A source file ends in `.lync` or in `.lc`: `card.lync` and `card.lc` are the same kind of file. Use the one you like, or
both in one project; components, pages, layouts and hot reloading work across them. To switch, rename the files: nothing in them
changes, and addresses stay the same (`ui/pages/about.lc` is still `/about`).

`"extension"` in `lyn.json` says which one new files get (`lync ui:add`, Studio's UI kit and its generator).
`lync new my-app --ext=lc` starts an app with it. A component can't be in two files, so having both `card.lync` and
`card.lc` declare `Card` is an error that names both files. The generators replace or refuse the file that is there, whichever
extension it has.

Every Lyn port has two extensions: its own `.lyn…` one, and `l` with the language's (`.lpy`, `.lrs`, `.lgo`).

## lyn.json

```json
{
    "name": "My App",
    "sources": ["ui"],
    "pages": "ui/pages",
    "components": "ui/components",
    "extension": "lync",
    "public": "public",
    "cache": ".lyn-cache",
    "navigation": "spa",
    "bootstrap": "app/boot.c",
    "database": "database/app.sqlite",
    "migrations": "database/migrations",
    "auth": { "table": "users" },
    "port": 8080
}
```

Every key may be left out; the default is used then. A key with a value of the wrong kind, such as `"pages": 7`, is an error for
`lync check`; the server says which one it is, uses the default, and the others count. Only a wrong `sources` or `bootstrap` stops
the server too: without its bootstrap an app would run without its sign-in and access rules. Lyn says nothing about keys it doesn't
know. `lync new` writes them all so they are easy to find and change. Paths are
relative to the folder `lyn.json` is in (absolute paths work too).

| Key | Meaning | Default |
|---|---|---|
| `name` | The app's name: the title of pages without one, and the Admin Console's (`<name> Admin`) | none (`Lyn Admin`) |
| `sources` | The source folders. A list, or an object as in other ports (`{"ui": ""}`); what stands beside a folder isn't used, because a `.lync` file says its namespace itself | the whole project |
| `pages` | The pages folder; `false` for none (`@Route` and `@Endpoint` still work) | `ui/pages` |
| `components` | The components folder: where `lync ui:add`, Studio's UI kit and its generator put components | `ui/components` |
| `extension` | What new source files end in: `"lync"` or `"lc"`. Files of both are always read | `"lync"` |
| `public` | Static files, served as they are (never dotfiles) | `public` |
| `cache` | What was compiled, the cache's files, `mail.log`: a folder of its own. `lync clear` deletes only what Lyn made in it, and nothing at all when it is a folder of the app | `.lyn-cache` |
| `navigation` | `"spa"`: links load the next page in the background and keep shared layouts alive; `"mpa"`: every link loads a whole page | `"mpa"`; new apps say `"spa"` |
| `bootstrap` | The C file with `lyn_app_bootstrap`, which runs once at the start, after the database is open | `app/boot.c`, when it is there |
| `database` | The SQLite database, or `":memory:"` | in memory |
| `migrations` | The migrations folder: `lync migrate`, Studio's Migrations tab | `database/migrations` |
| `port` | The port `lync serve` listens on unless `--port` is given | `8080` |

`"ssr"` is accepted as another name for `"mpa"`. lyn-c also reads `lang`, `auth`, `admin`, `sessionCookie` and `cc`: see
[Commands](cli.md#lynjson).

The other ports use `"spa"` when `navigation` is missing. lyn-c keeps `"mpa"`, so that an app from before goes on as it was.

## The code entry: app/boot.c

```c
#include "lyn.h"

void lyn_app_bootstrap(LynApp *app) {
    lyn_perms_define_role(app->perms, "staff", "Runs the shop");
    lyn_perms_grant_role(app->perms, "staff", "shop.prices");
}
```

lyn-c has read `.env` and opened the database by then. Functions with `@Init` in `.lync` files run after it. An app may do with
one of the two, or neither.

## Folder names and case

The standard folders are lowercase: `ui/pages`, `ui/components`. A port may keep another case only where its language has a hard
rule that requires it.

**lyn-c has no such rule.** The files of pages are lowercase too, because the file name is the address: `ui/pages/price-list.lync`
is `/price-list`. A component has the name of its function (`<Counter />` is `LynNode Counter(...)`), whatever its file is called;
`lync ui:add Card` writes `ui/components/Card.lync`. A file without `@Namespace` has none, and every file finds what is in it:
two files with the same names need one, whatever their folders are.

## Compatibility

Projects made before this layout keep working unchanged. Where lyn-c finds an old name, it prints one line with the new one:

| Old | Now |
|---|---|
| `bootstrap.c` | `app/boot.c` |
| `migrations/` | `database/migrations/` |
| `data/` (`storage/`, `cache/`, `mail.log` in it) | `storage/` and `.lyn-cache/` |
| `src/pages/` | `ui/pages/` |
| `"db"` in `lyn.json` | `"database"` |

- A key in `lyn.json` that names the old folder (`"migrations": "migrations"`) keeps it, without the line.
- `ui/Pages` and `ui/Components` are found when `pages` and `components` aren't set.
- `.c` files in `src/` and `lib/` are compiled with the app as before.
- Other ports read their old keys and folders too (for example COBOL's `src/`, Lua's `sourceDir`, Java's and OCaml's `title`).

`lync new` only writes the standard layout.

## What `lync new` writes

`lyn.json` with every key above, `.env` with a random `APP_KEY` that only you can read, `.gitignore`, `app/boot.c`,
`database/migrations/`, `public/style.css`, `ui/pages/index.lync`, `layout.lync` and `notfound.lync`. And with

- no option: `ui/components/tickets.lync`, and the sign-in: `ui/account.lync`, `ui/pages/login.lync`, `register.lync`, `dashboard.lync` and
  the migration of the table `users`
- `--saas`: the sign-in, `ui/pages/projects.lync` and `settings.lync`, and the migration of `projects`
- `--minimal`: nothing more, and no `"auth"` in `lyn.json`
- `--api`: `ui/api/ping.lync` in place of the pages, and no `"auth"`

`--preset=saas` is the same as `--saas`. The folder has to be empty, but for what a new repository has:
`.git`, `README.md`, `LICENSE` and a `.gitignore`, which gets the lines that it lacks.

The app's name comes from its folder: `lync new my-shop` names it "My Shop" in `lyn.json` and `.env`.

## Upgrading an existing project

Nothing has to change. To use the standard layout, see [Changes for existing apps](upgrading.md#040).
