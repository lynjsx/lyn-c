# Cache

Keep an answer that takes long to work out:

```c
// @Endpoint("GET", "/api/tea-stats")
LynVal *api_tea_stats(void) {
    LynVal *stats = cache_get("tea-stats");
    if (!stats) {
        stats = db_query_one("SELECT COUNT(*) AS teas, AVG(price) AS price FROM teas", NULL);
        cache_set("tea-stats", stats, 600);
    }
    return stats;
}
```

The last value is how many seconds it lasts. `cache_del("tea-stats")` takes it out sooner.

## One value for each visitor

Put the account into the key, or one visitor sees what is another's:

```c
// @Auth
// @Endpoint("GET", "/api/my-cart")
LynVal *api_my_cart(void) {
    const char *key = lyn_fmt("cart:%lld", (long long)lyn_obj_get_int(auth_user(), "id", 0));
    LynVal *cart = cache_get(key);
    return cart ? cart : lyn_arr();
}
```

## Where it is

| `CACHE_DRIVER` | |
|---|---|
| `memory` | in the server; the default, gone after a restart |
| `file` | `.lyn-cache/data` |
| `redis` | `REDIS_HOST` and `REDIS_PORT`; several servers share it. The keys begin with `lyn:cache:` |
