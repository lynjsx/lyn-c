# Pages and addresses

A function with markup in `ui/pages` is a page.

| file | address |
|---|---|
| `ui/pages/index.lync` | `/` |
| `ui/pages/about.lync` | `/about` |
| `ui/pages/products/index.lync` | `/products` |
| any, with `// @Route("/teas/{sku}")` | `/teas/mug`, `/teas/pot`, ... |

## A part of the address, and the query

`/teas/mug?tab=care`:

```c
// ui/pages/tea_page.lync

// @Route("/teas/{sku}")
LynNode TeaPage(void) {
    const char *sku = req_param("sku"), *tab = req_query("tab");
    Page_title(sku);
    return (
        <main>
            <h1>{sku}</h1>
            <a href={"/teas/" + sku + "?tab=care"}>Care</a>
            {tab === "care" ? <p>Wash by hand.</p> : <p>Good tea.</p>}
        </main>
    );
}
```

What isn't in the address is `""`. Numbers, with a default:

```c
// ui/pages/archive.lync

// @Route("/archive/{year}")
LynNode Archive(void) {
    int year = atoi(req_param("year"));
    int page = *req_query("page") ? atoi(req_query("page")) : 1;
    double most = atof(req_query("max"));
    if (year < 1959) { Page_notFound(); return lyn_empty(); }
    return <h1>{year}, page {page}, up to {most.toFixed(2)}</h1>;
}
```

`Page_notFound` answers 404 with your `NotFound` page.

## Around every page

```c
// ui/pages/layout.lync
LynNode Layout(LynVal *props, const char *children) {
    const char *path = Page_path();
    Page_stylesheet("/style.css");
    Page_head("<link rel=\"icon\" href=\"/icon.svg\" />");
    return (
        <div>
            <nav>
                <a href="/" aria-current={path === "/" ? "page" : null}>Home</a>
                <a href="/about" aria-current={path === "/about" ? "page" : null}>About</a>
            </nav>
            {children}
        </div>
    );
}
```

`Page_head` writes its HTML as it is: never give it text from a visitor.

A page without the layout:

```c
// ui/pages/receipt.lync

// @NoLayout
LynNode Receipt(void) {
    return <main class="print"><h1>Receipt</h1></main>;
}
```

## Not found

```c
// ui/pages/notfound.lync
LynNode NotFound(void) {
    Page_title("Not found");
    return <p>Nothing here. <a href="/">Home</a></p>;
}
```

## Going somewhere else

```c
// ui/pages/old.lync

// @Route("/old-address")
LynNode OldAddress(void) {
    Page_redirect("/about");
    return lyn_empty();
}
```

Only addresses of this app work. An address of another site is ignored, so `?next=https://...` can't send visitors away.

In the browser: `<a href="/about">`, or `onClick={() => navigate("/about")}`.

With `"navigation": "spa"` in `lyn.json`, a link inside the app changes the page without loading it anew.

## For some visitors only

```c
// ui/pages/accounts.lync

// @Auth("admin")
LynNode Accounts(void) {
    return <h1>Accounts</h1>;
}
```

Somebody who isn't signed in goes to `/login` when the app has that page, and gets 401 otherwise. A wrong role gets 403.
See [Signing in and permissions](auth.md).
