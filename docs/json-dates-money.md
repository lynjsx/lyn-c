# Values, JSON, dates and money

`LynVal` holds any value: nothing, yes/no, a number, text, a list, an object. It is what the database gives, what JSON
becomes, and what state is.

## Make

```c
// @Endpoint("GET", "/api/order-example")
LynVal *api_order_example(void) {
    LynVal *tags = lyn_arr(), *order = lyn_obj();
    lyn_arr_push(tags, lyn_str("gift"));
    lyn_arr_push(tags, lyn_int(3));
    lyn_arr_push(tags, lyn_json("{\"fast\": true}"));
    lyn_obj_set_str(order, "name", "Ann \"Tea\" Lee");
    lyn_obj_set_int(order, "packs", 3);
    lyn_obj_set(order, "tags", tags);
    return order;
}
```

```json
{"name":"Ann \"Tea\" Lee","packs":3,"tags":["gift",3,{"fast":true}]}
```

| into an object | the value |
|---|---|
| `lyn_obj_set_str(o, "name", text)` | text |
| `lyn_obj_set_int(o, "packs", 3)` | a whole number |
| `lyn_obj_set_double(o, "price", 4.5)` | a number |
| `lyn_obj_set_bool(o, "open", true)` | yes or no |
| `lyn_obj_set(o, "tags", list)` | another value |

`lyn_json(text)` reads JSON, and is `NULL` when the text isn't JSON.

## Read

```c
// @Endpoint("GET", "/api/read-example")
LynVal *api_read_example(void) {
    LynVal *row = lyn_json("{\"name\":\"Mug\",\"stock\":7}"), *out = lyn_obj();
    lyn_obj_set_str(out, "was", lyn_obj_get_str(row, "name", ""));
    lyn_obj_set_int(out, "next", lyn_obj_get_int(row, "stock", 0) + 1);
    return out;
}
```

The last value is what you get when the field is missing or of another kind. `NULL` is fine as an object, too.

| | |
|---|---|
| `lyn_obj_get(o, "tags")`, `lyn_obj_has(o, "tags")` | a field, whether it is there |
| `lyn_arr_get(list, 0)`, `lyn_arr_len(list)` | an item, how many |
| `lyn_as_str(v, "")`, `lyn_as_int(v, 0)`, `lyn_as_double(v, 0)`, `lyn_as_bool(v, false)` | the value in C |

In markup it is shorter: `{row.name}`, `{list[0]}`, `{list.length}`.

## Text

`lyn_fmt("%d packs", n)` is `printf` into new text. Nobody has to free it.

## Dates

```c
// @Endpoint("GET", "/api/dates")
LynVal *api_dates(void) {
    LynVal *out = lyn_obj();
    lyn_obj_set_str(out, "today", date_today());
    lyn_obj_set_str(out, "due", date_add("2026-12-30", 14));
    lyn_obj_set_int(out, "now", (int64_t)time(NULL));
    return out;
}
```

Dates are text, `2026-12-30`, in the time zone of the server. So `strcmp` and `ORDER BY` put them in order.

## Money

Count in cents, as whole numbers: `0.1 + 0.2` isn't `0.3` in a `double`.

```c
// ui/pages/invoice.lync
LynNode Invoice(void) {
    int64_t price = 1250, packs = 3;
    int64_t tax = (price * packs * 12 + 50) / 100;
    int64_t sum = price * packs + tax;
    char text[32];
    lyn_fmt_money_cents(sum, text, sizeof(text));
    return (
        <dl>
            <dt>Tax</dt><dd>{fmtMoney(tax / 100.0, "₱")}</dd>
            <dt>Total</dt><dd>₱{text}</dd>
        </dl>
    );
}
```

## A loan

```c
// @Endpoint("GET", "/api/loan")
LynVal *api_loan(void) {
    LynAmortResult loan;
    lyn_amort_calc(30000, 12, 12, 2, 0, &loan);
    LynVal *out = lyn_obj();
    lyn_obj_set_double(out, "monthlyPayment", loan.monthly_payment);
    lyn_obj_set_double(out, "netProceeds", loan.net_proceeds);
    return out;
}
```

30,000 over 12 months at 12% a year with a fee of 2%: 2665.46 a month, and 29,400 paid out. With 1 instead of the 0 the
interest is over the whole amount for the whole time.
