# Files

Files that the app writes are in `data/storage`, where no address leads. A signed address lets somebody fetch one:

```c
// @Endpoint("POST", "/api/teas/export")
LynVal *api_export_teas(void) {
    char *csv = lyn_pstr(lyn_csv_from_rows(db_query("SELECT sku, name FROM teas ORDER BY sku", NULL)));
    if (!storage_put("exports/teas.csv", csv, strlen(csv))) { lyn_throw(500, "Not written"); return NULL; }
    LynVal *out = lyn_obj();
    lyn_obj_set_str(out, "url", storage_url("exports/teas.csv", 600));
    return out;
}
```

The address works for 600 seconds, for everybody who has it.

## Read one back

```c
// @Endpoint("GET", "/api/terms")
void api_terms(void) {
    const char *text = storage_get("terms.txt", NULL);
    if (!text) {
        text = "Pay within 14 days.";
        storage_put("terms.txt", text, strlen(text));
    }
    Page_raw(200, "text/plain; charset=utf-8", text, strlen(text));
}
```

`storage_del("terms.txt")` deletes it. A path with `..` or through a link out of the folder is refused.

## Files for everybody

What is in `public/` has an address: `public/logo.svg` is `/logo.svg`.

## Uploads

See [Forms](forms.md#files).
