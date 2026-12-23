# Server functions

A function with a guard above it can be called from a handler. Here the two stand in one file:

```c
// ui/components/loan_check.lync
LynNode LoanCheck(void) {
    LynVal *loan = state(1000);
    LynVal *answer = state("");
    if (answer != "") {
        return <p><strong>{answer}</strong> <button onClick={() => { answer = ""; }}>Change</button></p>;
    }
    return (
        <p>
            {loan} to borrow
            <button onClick={() => { loan = loan + 1000; }}>More</button>
            <button onClick={async () => { answer = await check_loan(loan); }}>Ask</button>
        </p>
    );
}

// @Public
const char *check_loan(int amount) {
    return amount >= 5000 ? "This loan needs a co-maker" : "No co-maker needed";
}
```

1. A click on **Ask** sends `loan` to the server. The browser never gets the code of `check_loan`.
2. The answer goes into `answer`. That is state, so the `if` now draws the other `return`.

## Who may call it

One of these above the function, or `check` refuses it:

```text
// @Public                        everybody
// @Auth                          who is signed in
// @Auth("admin", "staff")        with one of these roles
// @Permission("loans.approve")   with this permission
// @RateLimit(10, 60)             also: 10 times in 60 seconds from one address
```

A function that no handler calls can't be called from outside either, whatever stands above it.

## Values

A value of another type than the function takes is refused before it runs.

| C | from the browser |
|---|---|
| `int`, `int64_t`, `unsigned`, ... | a whole number that fits |
| `double` | a number |
| `bool` | `true` or `false` |
| `const char *` | text |
| `LynVal *` | anything: check it yourself |

It returns one of these too, or nothing (`void`).

## Errors

`lyn_throw(status, message)` makes the call fail. Write `return` after it: it doesn't end the function.

```c
LynNode TeaSearch(void) {
    LynVal *word = state("");
    LynVal *found = state(lyn_arr());
    LynVal *error = state("");
    LynVal *busy = state(false);
    return (
        <section>
            <input type="search" value={word} onInput={(e) => { word = e.target.value; }} />
            <button disabled={busy} onClick={async () => {
                busy = true; error = "";
                try { found = await search_teas(word); } catch (e) { error = e.message; }
                busy = false;
            }}>Search</button>
            {error ? <p role="alert">{error}</p> : null}
            <ul>{found.map((t) => <li key={t.sku}>{t.name}</li>)}</ul>
        </section>
    );
}

// @Public
// @RateLimit(60, 60)
LynVal *search_teas(const char *word) {
    if (!*word) { lyn_throw(400, "Type a word first"); return NULL; }
    return db_query("SELECT sku, name FROM teas WHERE name LIKE '%' || ? || '%' ORDER BY name LIMIT 20", lyn_arr1(lyn_str(word)));
}
```

What `lyn_throw` says is shown to visitors. What goes wrong in the database isn't: that is in the log. With a status of 500 or more
the log and, while developing, [you at this computer](security.md#who-sees-an-error) also get the file and the line.

## Is it theirs?

A guard says who may call, not which row they may touch. Put the owner into the `WHERE`:

```c
// @Auth
bool remove_my_note(int64_t id) {
    return db_exec("DELETE FROM notes WHERE id = ? AND owner_id = ?", lyn_arr2(lyn_int(id), lyn_obj_get(auth_user(), "id"))) == 1;
}
```

## Another name outside

The browser calls a function by its name, with its namespace: `shop.cart.add`. `// @Rpc("give-tip")` gives it another one:

```c
LynNode TipJar(void) {
    LynVal *thanks = state("");
    return <p><button onClick={async () => { thanks = await give_tip(2.5); }}>Give 2.5</button> {thanks}</p>;
}

// @Rpc("give-tip")
// @Public
const char *give_tip(double amount) {
    return lyn_fmt("Thank you for %s", lyn_fmt_money_sym(amount, "$"));
}
```

## From outside

The browser sends `POST /_lyn/rpc` with `Content-Type: application/json` and `X-Lyn-Rpc: 1`:

```json
{ "fn": "check_loan", "args": [6000] }
```

For other programs, write an [endpoint](endpoints.md): that has an address of its own.
