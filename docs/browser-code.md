# What works in the browser

## Handlers

A handler is JavaScript: `onClick={() => { ... }}`. It knows the state, the values of the component, `fn` functions, the
browser's own names (`document`, `fetch`, `setTimeout`, ...) and the server functions.

```c
LynNode Workbench(void) {
    LynVal *n = state(1);
    LynVal *open = state(false);
    LynVal *items = state(lyn_arr());
    return (
        <div>
            <button onClick={() => { n = n + 5; }}>Add</button>
            <button onClick={() => { if (n > 100) n = 0; else n = n * 2; }}>Double</button>
            <button onClick={() => { open = !open; }}>Open</button>
            <button onClick={() => { items = [...items, { label: "Item " + n }]; }}>Keep</button>
            <button onClick={() => { n = 1; items = []; }}>Start over</button>
            <p>{n} {open ? "open" : "closed"} {items.map((i) => i.label).join(", ")}</p>
        </div>
    );
}
```

State changes with `=`. A list that only gets a `push` looks the same to the page: give it a new one, as above.

| in handlers | |
|---|---|
| `await place_order(x)` | a [server function](server-functions.md) |
| `navigate("/path")` | another page of this app |
| `Page.path()`, `Page.title("...")`, `Page.redirect("/path")` | the address and the title |

## Markup

The server works these out for the first page and the browser when state changes, with the same result:

| | |
|---|---|
| on text | `.length` `.toUpperCase()` `.toLowerCase()` `.trim()` `.includes()` `.startsWith()` `.endsWith()` `.slice()` `.split()` `.replace()` `.replaceAll()` `.padStart()` `.padEnd()` `.repeat()` `.charAt()` `.indexOf()` |
| on lists | `.length` `.map()` `.filter()` `.find()` `.findIndex()` `.some()` `.every()` `.reduce()` `.sort()` `.reverse()` `.slice()` `.join()` `.concat()` `.includes()` `.indexOf()` `.at()` `.flat()` `.flatMap()` |
| on numbers | `.toFixed()` |
| functions | `fmtMoney(price, "$")` `Math.round()` `Math.floor()` `Math.ceil()` `Math.max()` `Math.min()` `Math.abs()` `Number()` `String()` `parseInt()` `Object.keys()` `Object.values()` `Object.entries()` `JSON.stringify()` `encodeURIComponent()` |
| operators | `+ - * / % **` `=== !== == != < >` `&& \|\| ! ??` `a ? b : c` `?.` `` `${n} items` `` |

Markup also takes a C function of your own when nothing in it follows the state: `{price_text(row)}`.

## What is sent

Only values that browser code uses, and never a server function's code. What only the server needs stays there:

```c
LynNode PriceTag(void) {
    int bought_for = 70;
    int price = bought_for + 30;
    LynVal *quantity = state(1);
    return <button onClick={() => { quantity = quantity + 1; }}>{quantity * price}</button>;
}
```

The page has `quantity` and `price` in it; `bought_for` isn't there.

A whole row is sent whole when the browser uses it: select only columns that may be seen. A part under a condition without
state, such as `{is_allowed("costs.see") ? ... : null}`, isn't sent to who may not see it.

## What visitors can read

The browser code of a component is the same for everyone. Values and markup behind a condition of the server aren't sent to
visitors for whom it is false, but they can read the handlers, with the names of the server functions in them. What protects a
server function is its `@Auth` or `@Permission`, not a hidden button.
