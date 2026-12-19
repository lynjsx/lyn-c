# Endpoints

An address that answers with data instead of a page:

```c
// @Endpoint("GET", "/api/teas/{sku}")
LynVal *api_tea(void) {
    LynVal *tea = db_query_one("SELECT sku, name, price FROM teas WHERE sku = ?", lyn_arr1(lyn_str(req_param("sku"))));
    if (!tea) lyn_throw(404, "No such tea");
    return tea;
}
```

```bash
curl http://127.0.0.1:8080/api/teas/mug
```

The method is `GET`, `POST`, `PUT`, `PATCH` or `DELETE`. Another method on the same address gets 405.

## What was sent

`req_body()` is a JSON body, or the fields of a form. `req_files()` has [the files](forms.md#files).

```c
// @Endpoint("POST", "/api/teas")
// @RateLimit(30, 60)
LynVal *api_add_tea(void) {
    const char *sku = lyn_obj_get_str(req_body(), "sku", ""), *name = lyn_obj_get_str(req_body(), "name", "");
    if (!*sku || !*name) { lyn_throw(422, "sku and name, please"); return NULL; }
    db_exec("INSERT OR IGNORE INTO teas (sku, name, price) VALUES (?, ?, 0)", lyn_arr2(lyn_str(sku), lyn_str(name)));
    LynVal *out = lyn_obj();
    lyn_obj_set_int(out, "id", db_last_id());
    Page_status(201);
    return out;
}
```

```bash
curl -X POST http://127.0.0.1:8080/api/teas -H 'Content-Type: application/json' -d '{"sku":"rooibos","name":"Rooibos"}'
```

## A change

```c
// @Endpoint("PATCH", "/api/teas/{sku}")
// @RateLimit(30, 60)
LynVal *api_rename_tea(void) {
    LynVal *name = lyn_obj_get(req_body(), "name");
    if (db_exec("UPDATE teas SET name = ? WHERE sku = ?", lyn_arr2(name, lyn_str(req_param("sku")))) != 1) {
        lyn_throw(404, "No such tea");
        return NULL;
    }
    LynVal *out = lyn_obj();
    lyn_obj_set_bool(out, "ok", true);
    return out;
}
```

## Other answers

| | |
|---|---|
| `return value;` | JSON with status 200 |
| `Page_status(201);` | another status |
| `lyn_throw(404, "No such tea");` | this status and `{"ok": false, "error": "No such tea"}` |
| `Page_raw(200, "text/plain", text, strlen(text));` | anything, with its type |
| `Page_csv("teas.csv", rows);` | a CSV file that the browser saves |
| `Page_redirect("/about");` | another address of this app |

```c
// @Endpoint("GET", "/api/teas.csv")
void api_teas_csv(void) {
    Page_csv("teas.csv", db_query("SELECT sku, name, price FROM teas ORDER BY sku", NULL));
}

// @Endpoint("GET", "/robots.txt")
void robots(void) {
    const char *text = "User-agent: *\nDisallow: /api/\n";
    Page_raw(200, "text/plain; charset=utf-8", text, strlen(text));
}
```

## What else a request has

`req_method()`, `req_path()`, `req_query("page")`, `req_header("Accept-Language")`.

## Guards

`@Auth`, `@Permission` and `@RateLimit` work above endpoints too, and answer 401, 403 and 429 as JSON. Without one an
endpoint is open to everybody.

Except for `GET` and `HEAD`, requests that a browser sends from another site get 403.

## Is the server up?

`/_lyn/health` answers `{"ok":true}` without touching the app.
