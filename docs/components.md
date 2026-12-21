# Components, state and events

A function that returns `LynNode` is a component. In `ui/pages` it is a page; elsewhere it is a tag.

```c
LynNode Tickets(void) {
    int price = 25;
    LynVal *quantity = state(2);
    LynVal *answer = state("");
    return (
        <section>
            <button disabled={quantity === 0} onClick={() => { quantity = quantity - 1; }}>-</button>
            {" "}{quantity}{" "}
            <button onClick={() => { quantity = quantity + 1; }}>+</button>
            <p>Total: ${quantity * price}</p>
            <button onClick={async () => { answer = await order_tickets(quantity); }}>Order</button>
            <p>{answer}</p>
        </section>
    );
}

// @Public
LynVal *order_tickets(int quantity) {
    if (quantity < 1 || quantity > 20) { lyn_throw(400, "Order between 1 and 20 tickets"); return NULL; }
    return lyn_str(lyn_fmt("Ordered: %d", quantity));
}
```

C works out the first page. What follows the state, and the handlers, also become a little JavaScript.

## Values from the tag, and children

```c
LynNode Panel(LynVal *props, const char *children) {
    const char *title = lyn_prop_str(props, "title", "Untitled");
    return (
        <section class={"panel level-" + (props.level ?? 1)}>
            <h2>{title}</h2>
            {children}
        </section>
    );
}

LynNode PanelPage(void) {
    LynVal *names = lyn_json("[\"Ann\", \"Bob\"]");
    return (
        <>
            <Panel title="People" level={2}>
                <ul>{names.map((n, i) => <li key={n}>{i + 1}. {n}</li>)}</ul>
            </Panel>
            <Panel><p>No title given</p></Panel>
        </>
    );
}
```

## Markup

Inside `{ }` in markup stands JavaScript, also where the server works it out:

```jsx
<>two elements <b>side by side</b></>
{rows.length === 0 ? <p>None</p> : null}
<p class={done ? "done" : "open"} style={"width:" + percent + "%"}>{percent}%</p>
<input disabled={locked} />
one{" "}two
<article html={trusted_html} />
```

Text is escaped, and an address like `javascript:...` becomes `about:blank`. `html={...}` writes HTML as it is: only for HTML
that you made, never for a visitor's text.

A C value of any plain type can be shown: numbers, `bool`, `const char *`, `LynVal *`. Of a `LynVal *`, `row.name` is a field.

## Values that change

| | |
|---|---|
| `LynVal *n = state(0);` | the browser may change it, and what depends on it follows |
| `LynVal *cart = context("cart", lyn_obj());` | [state shared by all components on the page](context.md) |
| `LynVal *score = live("score", lyn_int(0));` | [follows events from the server](live.md) |

Only values that the browser code uses are sent to the browser. A page without state and events has no JavaScript in
production.

## Conditions and calculations on the state

Write them in C. `if`, calculations and the usual `lyn_as_...`, `strcmp` and `lyn_fmt` follow the state in the browser too:

```c
LynNode Counter(void) {
    LynVal *n = state(0);
    int64_t next = lyn_as_int(n, 0) + 1;
    if (n == 3) return <p>Three! <button onClick={() => { n = 0; }}>Again</button></p>;
    return <button onClick={() => { n = next; }}>{n * 2}, then {next * 2}</button>;
}
```

A loop, a `switch` or a function that only C knows can't follow the state. `lync check` says so, with the line.

State that the component itself gives a value, above `return`, is worked out like that too:

```c
LynNode Level(void) {
    LynVal *count = state(0);
    LynVal *level = state("low");
    if (count > 2) { level = "high"; } else { level = "low"; }
    return <p>{level} <button onClick={() => { count = count + 1; }}>{count}</button></p>;
}
```

`level` starts with `"low"` and follows `count`, as `const char *level = "low";` would. When nothing it reads is state, the
server works it out once and it stays as it is. A handler can't change it as well: the next change of `count` would overwrite
that. `lync check` says `state variable "level" is computed in the component body and also changed in an event handler`. Let
handlers change one value, and work out a second one from it.

## Functions for handlers

`fn` makes a function that runs in the browser:

```c
LynNode Steps(void) {
    LynVal *n = state(1);
    LynVal *log = state(lyn_arr());
    fn go(by) {
        n = n + by;
        log = [...log, "now " + n];
    }
    return (
        <div>
            <button onClick={() => go(1)}>One</button>
            <button onClick={() => go(5)}>Five</button>
            <ol>{log.map((l) => <li>{l}</li>)}</ol>
        </div>
    );
}
```

[What works in the browser](browser-code.md) has more, and [Forms](forms.md) about fields.

## Namespaces

`// @Namespace("shop.components")` at the top names the file; `// @Use("shop.components.Tickets")` in another file brings the
tag `<Tickets />` there. `// @Use("shop.components")` brings all of that namespace. Two files with the same names need this.

## Not possible

These are errors when compiling, with the line:

- a component inside a part that the browser draws, or with changing values for a component that the server draws
- a function of C in markup on a value that follows the state
- changing a `context(...)` or `live(...)` value in C: it changes in handlers
- changing the same state in C and in a handler
- `state(...)` inside an expression or under a condition on other state
- a handler given to a component: put the handler inside it
