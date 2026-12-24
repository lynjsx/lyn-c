# Mail

```c
// @Job("welcome_mail")
void welcome_mail(const LynVal *payload) {
    const char *text = lyn_fmt("Hello %s,\n\nGlad you're here.", lyn_obj_get_str(payload, "name", ""));
    if (!mail_send(lyn_obj_get_str(payload, "email", ""), "Welcome", text)) lyn_throw(500, "The mail wasn't sent");
}

// @Endpoint("POST", "/api/welcome")
// @RateLimit(5, 300)
void api_welcome(void) {
    LynVal *values = lyn_obj();
    lyn_obj_set_str(values, "email", lyn_obj_get_str(req_body(), "email", ""));
    lyn_obj_set_str(values, "name", "Ann");
    queue_push("welcome_mail", values, 0, "");
}
```

In a job a mail that fails is tried again, and no visitor waits for the mail server.

## Where it goes

| `MAIL_DRIVER` | |
|---|---|
| `log` | the file `.lyn-cache/mail.log`; the default in development |
| `smtp` | a relay |
| `none` | nowhere, and `mail_send` is false; the default in production |
| `fake` | nowhere, and `mail_send` is true; for tests |

```ini
MAIL_DRIVER=smtp
MAIL_FROM=shop@example.com
SMTP_HOST=127.0.0.1
SMTP_PORT=25
```

There is no TLS and no sign-in to the mail server. Use a relay on this computer or network, such as Postfix, that sends it on.

While developing, [Studio](studio.md#activity) shows the last mails under **Activity**, also those that failed.

Mails are plain text. An address or subject with a line break in it is refused.
