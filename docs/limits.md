# Limits

## How much at once

**App code runs one at a time.** While one request waits for a slow query, the other visitors wait too. So:

- keep queries short, and add indexes
- cache what takes long: [Cache](cache.md)
- give long jobs `lync queue:work`: [Jobs and schedules](queue-and-schedule.md#long-jobs)

Files in `public/` and `/_lyn/health` don't wait.

| | |
|---|---|
| connections at a time | 256 |
| a request | 1 MB, with files 50 MB |
| JSON | 64 levels deep |
| calls in one batch from the browser | 100 |
| live channels in one request | 32 |

## Memory

What a request makes is freed when its answer is out: rows, text of `lyn_fmt`, lists. A loop that makes millions of values in
one request needs the memory for all of them. What you `malloc` yourself you `free` yourself, or give it to `lyn_pstr`.

`static` variables stay between requests, for all visitors together. Keep a value there only with `lyn_keep`.

## Not there yet

- Windows
- TLS, HTTP/2 and WebSocket: use a web server in front
- an HTTP client
- mail over TLS, HTML mail
- sign-in with other sites, second factors
- databases other than SQLite
- several servers that share live channels or the schedule

## Not in markup

See [Not possible](components.md#not-possible) for what the compiler refuses.
