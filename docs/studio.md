# Studio

`/_lyn/studio`, while developing:

| | |
|---|---|
| Overview | what the app has, and its `.env` settings with the middle of secrets hidden |
| Routes | pages, endpoints and server functions, and a place to call them |
| Components | [the component graph](#the-component-graph): props, what renders what, and who reads or writes each context |
| Auth | act as another account; who may do what |
| Database | tables, read-only SQL with the result as a table, [migrations](database.md#changing-a-table-later), the queue |
| UI | add a [ready-made component](ui-components.md), or make a page for a table |
| Profiler | the last requests, with their queries |

It is for a browser on this computer that asks for `localhost`, `*.localhost`, `127.0.0.1` or `[::1]`. It is off in production,
for the visitors of a tunnel or proxy, and for requests from another site. Some tunnels can't be told from you:
[what Lyn can't see](security.md#while-developing).

A setting whose name has `secret`, `pass`, `token`, `key`, `private`, `credential` or `auth` in it shows only its ends
(`sk_l••••••••3f9a`; under 8 characters, nothing of it). **Unmask** shows the whole value and **Copy** copies it: both ask
`POST /_lyn/studio/api/env/reveal`, which only Studio's own page can call (the `X-Lyn-Studio: 1` header, from this site),
and which gives only what the `.env` file sets, not the process environment.

The SQL runner shows the rows it gets as a table, one column per field, the first 200 of them; **JSON** shows what the
server sent.
## The component graph

The Components tab draws every component of the app as a box: pages (with their address), the layout and components, in
columns from the pages to what they render.

- **Renders**: an arrow from a component to each component tag in its markup, also inside `{...}` and `.map(...)`, labelled
  with what the tag gives it (`title, count, children`). The dashed arrows of the layout go to the pages it is around;
  a page with `// @NoLayout` has none.
- **Props**: what a component reads from its tag, in the order it first reads it: `lyn_prop_str(props, "title", "Untitled")`
  is a prop `title` of type `const char *` with the default `"Untitled"` (`lyn_prop_int` is `int64_t`, `lyn_prop_bool` is
  `bool`, `lyn_prop` is `LynVal *`); `props.level ?? 1` in markup is a prop `level` with the default `1`; a `children`
  parameter, or `{children}`, is the prop `children`. In C every prop may be left out, so none is required.
- **Contexts**: `context("cart", lyn_obj())` that components share on the page, and the values of the server for the
  components drawn later (`context_get_val("user", ...)`, `context_set_val("user", ...)`) as round boxes. An orange arrow
  goes from each component that writes a context (a handler or a `fn` gives it a value, or it calls `context_set_val`;
  `bootstrap.c` and the other C files of the app count too), a dotted one to each component that only reads it.
- Click a box for its props, what it renders and with which props, who renders it, the layout around it, and its
  contexts. Clicking a context lists who writes and who reads it. The list on the left filters by name, address or file;
  scroll to zoom and drag to move. Components that nothing renders, and markup that can't be read, are listed when
  nothing is selected; the rest of the graph is still drawn.

`GET /_lyn/studio/api/graph` gives the same as JSON, read from the files as they are now:

```json
{ "components": [{ "id": "shop.ui.Card", "name": "Card", "file": "ui/components/card.lync", "line": 3,
                   "kind": "component", "route": null, "layouts": [],
                   "props": [{ "name": "title", "type": "const char *", "required": false, "default": "\"Untitled\"" }],
                   "renders": [{ "component": "shop.ui.Price", "tag": "Price", "props": ["amount"], "line": 6 }],
                   "contexts": [{ "id": "client:cart", "key": "cart", "kind": "client", "access": "read", "variable": "cart" }] }],
  "contexts": [{ "id": "client:cart", "key": "cart", "kind": "client", "default": "lyn_obj()", "readers": ["shop.ui.Card"], "writers": [] }],
  "problems": [{ "file": "ui/pages/broken.lync", "line": 4, "message": "<div> has no closing </div>" }] }
```

`id` is the name with its [namespace](components.md#namespaces); `kind` is `page`, `layout` or `component`, and a
context's `kind` is `client` for `context(...)` and `server` for `context_get_val` / `context_set_val`. Every Lyn port
answers in this shape and draws it with the same view.
