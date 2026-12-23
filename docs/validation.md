# Validation

`lyn_validate` takes the values and the rules, and gives `valid` and `errors`:

```c
// @Endpoint("POST", "/api/members/check")
LynVal *api_check_member(void) {
    LynVal *rules = lyn_obj();
    lyn_obj_set_str(rules, "name", "required|min:2|max:40");
    lyn_obj_set_str(rules, "email", "required|email");
    lyn_obj_set_str(rules, "age", "integer|min:18");
    LynVal *result = lyn_validate(req_body(), rules);
    if (!lyn_obj_get_bool(result, "valid", false)) Page_status(422);
    return lyn_obj_get(result, "errors");
}
```

```json
{"name":["Must be at least 2 characters."],"age":["Must be at least 18."]}
```

| rule | |
|---|---|
| `required` | not empty |
| `min:3`, `max:40` | the length of text, the size of a number, the number of items in a list |
| `email`, `url` | one address, without blanks; `url` is for `http` and `https` |
| `numeric`, `integer` | a number, a whole number |
| `in:S,M,L` | one of these |

- Rules other than `required` let an empty value pass.
- With `numeric` or `integer`, `min` and `max` compare the size, also of text like `"17"`.
- A misspelled rule is an error of that field, so nothing passes by accident.

## Errors beside the fields

```c
LynNode JoinForm(void) {
    LynVal *email = state("");
    LynVal *errors = state(lyn_obj());
    LynVal *joined = state(false);
    return (
        <form onSubmit={async (e) => { e.preventDefault(); errors = await join_club(email); joined = !errors.email; }}>
            <input type="text" name="email" value={email} onInput={(e) => { email = e.target.value; }} />
            {errors.email ? <small role="alert">{errors.email[0]}</small> : null}
            <button>Join</button>
            {joined ? <p>Welcome!</p> : null}
        </form>
    );
}

// @Public
// @RateLimit(10, 60)
LynVal *join_club(const char *email) {
    LynVal *data = lyn_obj(), *rules = lyn_obj();
    lyn_obj_set_str(data, "email", email);
    lyn_obj_set_str(rules, "email", "required|email");
    return lyn_obj_get(lyn_validate(data, rules), "errors");
}
```
