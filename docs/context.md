# State that components share

Two components that name the same `context` have one value. A change in one shows in the other at once:

```c
// ui/components/basket.lync
LynNode BasketButton(void) {
    LynVal *packs = context("basket", 0);
    return <button class="add" onClick={() => { packs = packs + 1; }}>Add to basket</button>;
}

LynNode BasketBadge(void) {
    LynVal *packs = context("basket", 0);
    if (packs == 0) return <span class="badge">Empty</span>;
    return <span class="badge">{packs} in the basket</span>;
}

LynNode BasketPage(void) {
    return <main><BasketBadge /><BasketButton /></main>;
}
```

Give it the same first value everywhere.

## A basket by product

An object as the value, and a key from the tag:

```c
LynNode PackCounter(LynVal *props) {
    LynVal *packs = context("packs", lyn_obj());
    const char *sku = lyn_prop_str(props, "sku", "mug");
    return (
        <p>
            {packs[sku] ?? 0} packs
            <button onClick={() => { packs = { ...packs, [sku]: (packs[sku] ?? 0) + 1 }; }}>+</button>
        </p>
    );
}
```

## How long it lasts

A context is in the open page. With `"navigation": "spa"` in `lyn.json` it stays when the visitor follows a link inside the
app; it is gone after a reload. For longer, keep it in the [session](auth.md#the-session) or the [database](database.md).
