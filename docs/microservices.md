# Splitting an app

Mark what other services would need:

```c
// @Service("stock")
// @Auth
int64_t stock_of(const char *sku) {
    return lyn_obj_get_int(db_query_one("SELECT stock FROM teas WHERE sku = ?", lyn_arr1(lyn_str(sku))), "stock", 0);
}
```

```bash
lync split:plan        # lists the functions with @Service and their files
lync service:keygen    # makes keys for signed requests
```

That is a plan, not a split: `@Service` changes nothing while the app runs. To talk to an app from another program, give it
an [endpoint](endpoints.md).

## Signed requests

Both sides know one secret. The sender signs, the receiver checks, and a request that is sent twice is refused:

```c
// @Endpoint("POST", "/internal/ping")
LynVal *internal_ping(void) {
    LynReqCtx *rc = lyn_cur_rc();
    const char *secret = lyn_env_get(&rc->app->env, "SERVICE_HMAC_SECRET", "");
    const char *body = lyn_obj_get_str(rc->req, "raw_body", "");
    int64_t at = strtoll(req_header("X-Time"), NULL, 10);
    if (!*secret || !lyn_service_verify_hmac(secret, req_header("X-Service"), "POST", "/internal/ping", body, at, req_header("X-Nonce"), req_header("X-Signature"), &rc->app->replay)) {
        lyn_throw(401, "Not signed");
        return NULL;
    }
    return lyn_str("pong");
}
```

`lyn_service_sign_hmac(secret, service, method, path, body, time, nonce)` makes the signature; free it, or give it to
`lyn_pstr`. Lyn has no HTTP client: use libcurl for the sending side.
