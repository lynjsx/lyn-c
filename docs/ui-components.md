# Ready-made components

```bash
lync ui:list
lync ui:add DataTable
```

`ui:add` copies the component to `ui/components`. From then on it is your file: change what you like.

| | |
|---|---|
| `Button` | a link that looks like a button |
| `Card` | a box with a heading |
| `DataTable` | rows with a search field |
| `Modal` | a button that opens a dialog |
| `Toast` | a message that any component can show |
| `Badge`, `StatCard` | a status, a figure |
| `FormField` | a field with its label and error |
| `Tabs` | tabs that switch in the browser |

## Use them

They are in the namespace `app.components`:

```bash
lync ui:add Card && lync ui:add DataTable && lync ui:add Toast
```

```c kit
// @Use("app.components")
LynNode Stock(void) {
    LynVal *rows = db_query("SELECT name, stock FROM teas ORDER BY name", NULL);
    LynVal *columns = lyn_json("[{\"key\":\"name\",\"label\":\"Tea\"},{\"key\":\"stock\",\"label\":\"Packs\"}]");
    return (
        <main>
            <Card title="Stock"><DataTable rows={rows} columns={columns} /></Card>
            <SaveButton />
            <Toast />
        </main>
    );
}

LynNode SaveButton(void) {
    LynVal *toast = context("toast", "");
    return <button onClick={() => { toast = "Saved"; }}>Save</button>;
}
```

They bring class names (`card`, `btn`, `badge`, `data-table`, `modal`, `toast`, `tab`) and no styles: write those in your
stylesheet.
