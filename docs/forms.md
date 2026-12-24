# Forms

## Fields

Give a value `state`, show it with `value`, and change it with `e.target.value`:

```c
LynNode TeaOrder(void) {
    LynVal *name = state("");
    LynVal *size = state("M");
    LynVal *count = state(1);
    LynVal *gift = state(false);
    LynVal *note = state("");
    LynVal *message = state("");
    return (
        <form onSubmit={async (e) => {
            e.preventDefault();
            try { message = await place_tea_order(name, count); } catch (err) { message = err.message; }
        }}>
            <input type="text" required value={name} onInput={(e) => { name = e.target.value; }} />
            <input type="number" min="1" max="20" value={count} onInput={(e) => { count = Number(e.target.value); }} />
            <select value={size} onChange={(e) => { size = e.target.value; }}>
                <option>S</option><option>M</option><option>L</option>
            </select>
            <label><input type="checkbox" checked={gift} onChange={() => { gift = !gift; }} /> A gift</label>
            {gift ? <textarea value={note} onInput={(e) => { note = e.target.value; }}></textarea> : null}
            <button disabled={name === ""}>Order {count}, size {size}</button>
            <p role="status">{message}</p>
        </form>
    );
}

// @Public
// @RateLimit(20, 60)
LynVal *place_tea_order(const char *name, int count) {
    if (!*name || strlen(name) > 40 || count < 1 || count > 20) {
        lyn_throw(400, "A name, please, and 1 to 20 packs");
        return NULL;
    }
    return lyn_str(lyn_fmt("Thank you, %s", name));
}
```

`required`, `min` and `disabled` help the visitor. They guard nothing: the server function checks again.

What a visitor typed or chose in an `<input>` or `<textarea>` before the page's JavaScript ran stays when it starts; the next
re-render of that markup shows the state again, so give the field a handler that stores what it holds. A `<select>` shows the state
from the start.

A field gives text. Where a number is needed, write `Number(e.target.value)`.

## What an event knows

`e` is the event of the browser: `e.target.value`, `e.target.checked`, `e.key`, `e.preventDefault()`.

```jsx
<input type="checkbox" onChange={(e) => { gift = e.target.checked; }} />
<input type="text" onKeyDown={(e) => { if (e.key === "Escape") name = ""; }} />
```

## A form without JavaScript

It posts to an endpoint, which sends the visitor on:

```c
// ui/pages/contact.lync
LynNode Contact(void) {
    return (
        <form method="post" action="/contact/send">
            <input type="email" name="email" required />
            <textarea name="text" required></textarea>
            <button>Send</button>
        </form>
    );
}

// @Endpoint("POST", "/contact/send")
// @RateLimit(5, 300)
LynVal *contact_send(void) {
    LynVal *form = req_body();
    if (!*lyn_obj_get_str(form, "email", "") || !*lyn_obj_get_str(form, "text", "")) {
        lyn_throw(422, "Fill in both fields");
        return NULL;
    }
    Page_redirect("/about");
    return NULL;
}
```

Posts from another site are refused, so no token is needed in the form.

## Files

```c
// ui/pages/photo.lync
LynNode Photo(void) {
    return (
        <form method="post" action="/photo/send" enctype="multipart/form-data">
            <input type="file" name="photo" accept="image/*" required />
            <button>Send</button>
        </form>
    );
}

// @Endpoint("POST", "/photo/send")
// @RateLimit(10, 300)
LynVal *photo_send(void) {
    LynVal *file = lyn_arr_get(req_files(), 0), *data = lyn_obj_get(file, "data");
    if (!file || strcmp(lyn_obj_get_str(file, "mime", ""), "image/png") != 0) { lyn_throw(422, "A PNG picture, please"); return NULL; }
    storage_put("photos/last.png", lyn_as_str(data, ""), data->u.s.len);
    LynVal *out = lyn_obj();
    lyn_obj_set_int(out, "size", lyn_obj_get_int(file, "size", 0));
    lyn_obj_set_str(out, "url", storage_url("photos/last.png", 600));
    return out;
}
```

`mime` comes from the first bytes of the file, not from its name. `filename` is what the visitor called it: don't use it as a
path. `field`, `size` and `data` are there too. A request may have 50 MB.

More rules at once: [Validation](validation.md).
