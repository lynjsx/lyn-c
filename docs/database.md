# Database

SQLite. `lyn.json` names the file, which is made at the first start:

```json
{ "name": "Tea shop", "database": "database/app.sqlite" }
```

`":memory:"` keeps everything in memory until the server stops.

## Tables

Functions with `@Init` run at every start, before the first visitor:

```c
// ui/tables.lync

// @Init
void tea_tables(void) {
    db_exec("CREATE TABLE IF NOT EXISTS teas (sku TEXT PRIMARY KEY, name TEXT NOT NULL, price REAL NOT NULL, stock INTEGER NOT NULL DEFAULT 10);"
            "CREATE TABLE IF NOT EXISTS notes (id INTEGER PRIMARY KEY, owner_id INTEGER, title TEXT NOT NULL);", NULL);
    if (lyn_obj_get_int(db_query_one("SELECT COUNT(*) AS n FROM teas", NULL), "n", 0) == 0)
        db_exec("INSERT INTO teas (sku, name, price) VALUES ('assam','Assam',3.9), ('sencha','Sencha',4.5), ('mug','Mug',12)", NULL);
}
```

In `app/boot.c` the function is `void lyn_app_bootstrap(LynApp *app)`, without `@Init`.

## Rows on a page

```c
// ui/pages/teas.lync
LynNode Teas(void) {
    LynVal *rows = db_query("SELECT sku, name, price FROM teas ORDER BY name", NULL);
    return (
        <main>
            <h1>{rows.length} teas</h1>
            <ul>{rows.map((t) => <li key={t.sku}><a href={"/teas/" + t.sku}>{t.name}</a> {fmtMoney(t.price, "$")}</li>)}</ul>
            {rows.length === 0 ? <p>Nothing yet.</p> : null}
        </main>
    );
}
```

## Values

Every `?` takes a value from a list, in order. Never build SQL from a visitor's text with `lyn_fmt`.

```c
// @Endpoint("GET", "/api/cheap")
LynVal *api_cheap(void) {
    double max = *req_query("max") ? atof(req_query("max")) : 5;
    return db_query("SELECT sku, price FROM teas WHERE price <= ? AND stock >= ? ORDER BY price", lyn_arr2(lyn_double(max), lyn_int(1)));
}
```

`lyn_arr1` to `lyn_arr8` make the list. For more values: `LynVal *v = lyn_arr(); lyn_arr_push(v, lyn_int(1));`

## The calls

| | |
|---|---|
| `db_query(sql, values)` | all rows, as a list |
| `db_query_one(sql, values)` | the first row, or `NULL` |
| `db_exec(sql, values)` | the number of rows that changed; -1: it failed, and the log says why |
| `db_last_id()` | the `id` of the last `INSERT` |
| `db_begin()`, `db_commit()`, `db_rollback()` | a transaction |

The line in the log has the statement. Where it names a password or another secret, the texts in it are left out.

## Row by row in C

```c
// @Endpoint("GET", "/api/stock-report")
LynVal *api_stock_report(void) {
    LynVal *rows = db_query("SELECT sku, stock FROM teas", NULL), *out = lyn_obj();
    int64_t total = 0;
    for (size_t i = 0; i < lyn_arr_len(rows); i++) total += lyn_obj_get_int(lyn_arr_get(rows, i), "stock", 0);
    lyn_obj_set_int(out, "stock", total);
    return out;
}
```

## All or nothing

```c
// @Endpoint("POST", "/api/buy/{sku}")
LynVal *api_buy(void) {
    LynVal *sku = lyn_arr1(lyn_str(req_param("sku"))), *out = lyn_obj();
    db_begin();
    if (db_exec("UPDATE teas SET stock = stock - 1 WHERE sku = ? AND stock > 0", sku) != 1) {
        db_rollback();
        lyn_throw(409, "Sold out");
        return NULL;
    }
    db_exec("INSERT INTO notes (title) VALUES ('Sold ' || ?)", sku);
    db_commit();
    lyn_obj_set_bool(out, "ok", true);
    return out;
}
```

A transaction that is still open when the request ends is rolled back, and the log says so.

## Changing a table later

Files in `database/migrations/`, in the order of their names. What stands below `-- down` undoes it:

```sql
-- database/migrations/001_origin.sql
ALTER TABLE teas ADD COLUMN origin TEXT DEFAULT '';
-- down
ALTER TABLE teas DROP COLUMN origin;
```

```bash
lync migrate            # runs what hasn't run yet
lync migrate:rollback   # undoes what the last one did
lync migrate:status     # which have run
```

`lync make:migration add_origin` makes a new file. Its name begins with the time in UTC and is always later than those that are
there, so they run in the order in which they were made.

When one file fails, nothing of that run is kept. `serve` runs no migrations: do that before you start it. It says when some wait.
