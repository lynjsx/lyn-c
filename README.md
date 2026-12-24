# Lyn C (`.lync`)

Write web pages in C with JSX. The C compiler of your system makes machine code of them for the server; the parts that react to
clicks also become a little JavaScript.

**[Lyn C on lynjsx.com](https://lynjsx.com/c)** · [Guides](https://lynjsx.com/c/docs) · [Live demos](https://lynjsx.com/c/demo)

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

This is an early release for macOS and Linux.

## Start

You need git, a C11 compiler, `make` and SQLite 3 with its header:

```bash
sudo apt install git build-essential libsqlite3-dev        # Ubuntu, Debian
xcode-select --install                                     # macOS: it has all of them
```

```bash
git clone https://github.com/lynjsx/lyn-c
make -C lyn-c                                              # lyn-c/bin/lync, one file that needs nothing beside it
export PATH="$PWD/lyn-c/bin:$PATH"                         # so that lync is a command in this terminal
lync new my-app                                            # beside lyn-c, not in it
cd my-app
lync migrate
lync serve                                                 # http://127.0.0.1:8080
```

The new app has a page, sign-up at `/register`, sign-in and a dashboard. `lync new my-app --saas` adds projects and settings for each
account; `--minimal` is one page, `--api` endpoints without pages. The program above is a page: save it as `ui/pages/tickets.lync`
and open `/tickets`. The [guide](docs/getting-started.md) goes on from there.

`lync check` reports mistakes with file and line. `make test` runs all tests; it needs Node 22 or later, and Chrome for
the browser tests. `make coverage` runs them once more and shows which lines they reach; it needs clang.

## Demos

| | Folder | Port in `lyn.json` |
|---|---|---|
| Tea shop | `examples/site` | 8081 |
| SprintFlow, a task board | `examples/kanban` | 8082 |
| ShiftGrid, staff shifts and payroll | `examples/roster` | 8083 |
| BayaniCoop, a cooperative's loans and savings | `examples/coop` | 8084 |

They have made-up people with known passwords: don't put them on the internet with data that matters.

## More

[**All guides**](docs/README.md): [Getting started](docs/getting-started.md) ·
[Project structure](docs/project-structure.md) · [Pages](docs/pages.md) ·
[Components](docs/components.md) · [Forms](docs/forms.md) · [Server functions](docs/server-functions.md) ·
[Database](docs/database.md) · [Signing in](docs/auth.md) · [Jobs](docs/queue-and-schedule.md) ·
[Every call](docs/reference.md) · [Running it for visitors](docs/deploying.md) ·
[Changes for existing apps](docs/upgrading.md) · [llms.txt, for a language model](llms.txt)

MIT licence. To report a vulnerability, see [SECURITY.md](SECURITY.md).
