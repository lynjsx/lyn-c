# Admin Console

`/_lyn/admin` lists the functions with `@Admin` and shows what they answer.

```c
// @Admin(title="Members", type="table", group="People")
LynVal *admin_members(void) { return db_query("SELECT id, name, role FROM users", NULL); }

// @Admin(title="Today", type="stats", group="Shop")
LynVal *admin_today(void) { return db_query_one("SELECT COUNT(*) AS teas, SUM(stock) AS packs FROM teas", NULL); }

// @Admin(title="Stock", type="chart", group="Shop")
LynVal *admin_stock(void) { return db_query("SELECT name AS label, stock AS value FROM teas ORDER BY stock DESC LIMIT 10", NULL); }
```

| `type` | shows |
|---|---|
| `table` | a list of rows |
| `stats`, `detail` | `{"members": 7}` |
| `chart` | `[{"label": "Mon", "value": 5}]` |
| `log` | rows as lines |
| `json` | the value as it is |
| `form` | a field for every value the function takes, and a button |
| `action` | a button |
| `import` | a CSV file, given to the function as a list of rows |

## Forms, actions and imports

```c
// @Admin(title="Add a tea", type="form", group="Shop", submitLabel="Add")
const char *admin_add_tea(const char *sku, const char *name, double price) {
    if (!*sku || !*name) { lyn_throw(422, "Fill in sku and name"); return NULL; }
    db_exec("INSERT INTO teas (sku, name, price) VALUES (?, ?, ?)", lyn_arr3(lyn_str(sku), lyn_str(name), lyn_double(price)));
    return "Added";
}

// @Admin(title="Delete all notes", type="action", group="Shop", confirm="Really delete them all?", danger=true)
const char *admin_wipe_notes(void) {
    db_exec("DELETE FROM notes", NULL);
    return "Deleted";
}

// @Admin(title="New prices", type="import", group="Shop")
const char *admin_prices(const LynVal *rows) {
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        const LynVal *r = lyn_arr_get(rows, i);
        db_exec("UPDATE teas SET price = ? WHERE sku = ?", lyn_arr2(lyn_double(atof(lyn_obj_get_str(r, "price", "0"))), lyn_str(lyn_obj_get_str(r, "sku", ""))));
    }
    return lyn_fmt("%zu rows", lyn_arr_len(rows));
}
```

Also: `description="..."`, `icon="..."`, `order=10`, `groupOrder=1`. With `@Permission` above it too, only staff with that
permission sees and runs it.

## Who gets in

- accounts with the role `admin` or `superadmin`, or the permission `admin.access`
- who knows `LYN_ADMIN_PASSWORD`, when it is set; the name is `LYN_ADMIN_USER`, or `admin`
- requests with the header `X-Lyn-Admin-Token`, when `LYN_ADMIN_TOKEN` has 32 characters or more
- **in development also every browser on this computer**, without signing in, also when there is a password. Not the visitors of
  a tunnel or proxy, except those that [Lyn can't tell from you](security.md#while-developing)

In development `/_lyn/admin/login` also signs you in to the app as one of its administrators, with one click and no password.
That works only at `localhost`, `*.localhost`, `127.0.0.1` or `[::1]` on this computer, and only while there is no
`LYN_ADMIN_PASSWORD`. So do the sessions it makes: one that comes from elsewhere, or after a password was set, is signed out.

To show somebody the console of your computer, set `LYN_ADMIN_PASSWORD` and use an HTTP tunnel, such as `ngrok http` or
`cloudflared`.

## Access control

The tab **Access Control** shows and changes roles, groups of accounts and permissions, and tells why somebody may do
something or not.

A table can be saved as CSV, without password and token columns. Text that a spreadsheet would run as a formula gets a `'` in
front.
