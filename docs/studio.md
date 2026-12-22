# Studio

`/_lyn/studio`, while developing. It looks the same in every Lyn port:

| | |
|---|---|
| Overview | what the app has, and its `.env` settings with the middle of secrets hidden |
| Routes & RPC | pages, endpoints and server functions, and a place to call them |
| Components | [the component graph](#the-component-graph): props, what renders what, and who reads or writes each context |
| Auth & Middleware | act as another account; which guards stand before each address |
| Database | tables, a SQL runner, [migrations](database.md#changing-a-table-later), the queue, the cache |
| UI & Generator | add a [ready-made component](ui-components.md) or one that others share, make a page for a table, save a component as a file for another app |
| Profiler | the last requests, with their queries |
| Diagnostics | what `lync check` finds, now |

## Who can open it

A browser on this computer that asks for `localhost`, a name that ends in `.localhost`, or an IP address. Other names are
allowed in `.env`: `LYN_STUDIO_HOSTS=shop.test`. It is off in production, behind a proxy, and for requests from another site.

What changes something also needs the header `X-Lyn-Studio: 1`, which only Studio's own page can send.

## Secrets

A setting whose name has `secret`, `pass`, `token`, `key`, `private`, `credential` or `auth` in it shows only its ends
(`sk_l••••••••3f9a`; under 8 characters, nothing of it). **Unmask** shows the whole value and **Copy** copies it: both ask
`POST /_lyn/studio/api/env/reveal`, which gives only what the `.env` file sets, not the process environment.

The profiler hides passwords, tokens and cookies, and the values of queries that write them. The cache tab lists keys, never
values.

## SQL

The SQL runner shows the rows it gets as a table, one column per field, the first 200 of them; **JSON** shows what the
server sent. It runs one `SELECT` that reads, for ten seconds at most. For anything else, switch on **Allow write queries**; the sessions stay out
of reach.

## Components of others

**Online Explorer** lists the components of a GitHub repository, `lynjsx/c-components` unless you name another, shows their code
and their demo, and copies one into `ui/components`. Both are C of somebody else that runs on your computer, the demo as soon as
you open it: read the code first. A demo runs in a process of its own, for a minute at most, without the settings of your app; it
can still read what your account can.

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
  `app/boot.c` and the other C files of the app count too), a dotted one to each component that only reads it.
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
