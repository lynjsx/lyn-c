# Signing in and permissions

## The table

Name it in `lyn.json`, so that every request looks the account up again:

```json
{ "name": "Club", "database": "database/app.sqlite", "auth": { "table": "users" } }
```

```c
// ui/users.lync

// @Init
void club_users(void) {
    db_exec("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, email TEXT UNIQUE NOT NULL, name TEXT NOT NULL, role TEXT NOT NULL, password_hash TEXT NOT NULL)", NULL);
    if (db_query_one("SELECT id FROM users", NULL)) return;
    // For trying out. Choose another password before anybody else can reach the app
    db_exec("INSERT INTO users (email, name, role, password_hash) VALUES ('ann@example.com', 'Ann', 'staff', ?)", lyn_arr1(lyn_str(auth_hash("correct horse"))));
}
```

## The sign-in page

```c
// ui/pages/login.lync
LynNode Login(void) {
    LynVal *email = state("");
    LynVal *password = state("");
    LynVal *error = state("");
    Page_title("Sign in");
    return (
        <form onSubmit={async (e) => {
            e.preventDefault();
            try { await sign_in(email, password); navigate("/me"); } catch (err) { error = err.message; }
        }}>
            <input type="email" autocomplete="username" required value={email} onInput={(e) => { email = e.target.value; }} />
            <input type="password" autocomplete="current-password" required value={password} onInput={(e) => { password = e.target.value; }} />
            <button>Sign in</button>
            {error ? <p role="alert">{error}</p> : null}
        </form>
    );
}

// @Public
// @RateLimit(5, 300)
void sign_in(const char *email, const char *password) {
    LynVal *values = lyn_arr1(lyn_str(email));
    LynVal *row = db_query_one("SELECT password_hash FROM users WHERE email = ?", values);
    // Without an account it takes as long, so that the time doesn't tell which accounts exist
    if (!auth_verify(password, lyn_obj_get_str(row, "password_hash", NULL))) {
        lyn_throw(400, "Wrong email or password");
        return;
    }
    auth_login(db_query_one("SELECT id, name, role FROM users WHERE email = ?", values));
}
```

`auth_login` trusts what it gets: check the password first.

## Who is it?

```c
// ui/pages/me.lync

// @Auth
LynNode Me(void) {
    LynVal *user = auth_user();
    return (
        <main>
            <h1>Hello, {user.name}</h1>
            {is_allowed("reports.make") ? <a href="/reports">Reports</a> : null}
            <button onClick={async () => { await sign_out(); navigate("/login"); }}>Sign out</button>
        </main>
    );
}

// @Public
void sign_out(void) { auth_logout(); }
```

`reports.make` is a permission, which [a role gives](#roles-and-permissions): `lync check` wants one role that has it.

`auth_user()` is the account without its password columns. On a page without `@Auth` it is `NULL` for a guest.

## Roles and permissions

`@Auth("staff")` compares the account's `role`. Permissions are finer; roles have them, and accounts have roles:

```c
// @Init
void club_roles(LynApp *app) {
    lyn_perms_define_role(app->perms, "staff", "Works here");
    lyn_perms_grant_role(app->perms, "staff", "reports.make");
    lyn_perms_grant_role(app->perms, "staff", "members.*");
    lyn_perms_assign_user_role(app->perms, "1", "staff");
}

// @Permission("reports.make")
LynNode Reports(void) {
    LynVal *said = state("");
    return (
        <main>
            <h1>Reports</h1>
            <button permission="members.remove" onClick={async () => { said = await remove_member(7); }}>Remove member 7</button>
            {said}
        </main>
    );
}

// @Permission("members.remove")
const char *remove_member(int64_t id) {
    return lyn_fmt("Removed %lld", (long long)id);
}
```

- `members.*` is every permission that starts with `members.`, and `*` is all of them.
- The second value of `lyn_perms_assign_user_role` is the account's `id`, as text.
- `lyn_perms_deny_role` takes a permission away again, also from `members.*`.
- `permission="..."` on a tag leaves it out of the page. The function still needs its own guard.

## A new password

```c
// @Auth
// @RateLimit(5, 300)
const char *change_password(const char *password) {
    if (strlen(password) < 12) { lyn_throw(400, "At least 12 characters, please"); return NULL; }
    LynVal *id = lyn_obj_get(auth_user(), "id");
    db_exec("UPDATE users SET password_hash = ? WHERE id = ?", lyn_arr2(lyn_str(auth_hash(password)), id));
    auth_end_sessions(lyn_fmt("%lld", (long long)lyn_as_int(id, 0)));
    return "Changed. Sign in again";
}
```

`auth_end_sessions` signs the account out on every device.

Hashes made with fewer rounds than today's still work. After a good sign-in, `lyn_password_needs_rehash(hash)` says whether
to store a new one.

## The session

Small things about one visitor, also without an account:

```c
// @Endpoint("GET", "/api/visits")
int64_t api_visits(void) {
    int64_t visits = lyn_as_int(session_get("visits"), 0) + 1;
    if (visits > 3) session_del("visits");
    else session_set("visits", lyn_int(visits));
    return visits;
}
```

Sessions are in the database. The cookie holds a signed, random number only. They end after 12 hours without a visit, or
after 7 days. `"sessionCookie": "club_session"` in `lyn.json` gives the cookie another name: needed when two apps run on one
host.

## Not included

Sign-in with Google or GitHub, second factors and password mails aren't built in.
