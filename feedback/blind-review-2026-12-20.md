# Lyn C — blind black-box security review (2026-12-20)

An agent with **no source access** (HTTP only, localhost) probed the four demo apps built on
`lync` v0.1.2, running in **production mode** (real `APP_KEY`, `TRUSTED_PROXIES=127.0.0.1`, Studio
and dev auto-admin off). This is the first security review of the C port, an early release.

## Result: framework baseline holds — 0 High, 0 framework-level Medium

No auth bypass, no privilege escalation, no cross-user IDOR, no SQLi, no stored/reflected XSS, no
path traversal, no CSRF, no session forgery, and **no 5xx/crash on any malformed input** (deep JSON,
oversized body, bad UTF-8, wrong/extra arg types, numbers past 2^53 all return clean 4xx).

Verified working (the H-01..H-53 baseline, black-box):
- Guards enforced at the **RPC and endpoint** layer, not just pages; unknown/guest → "Not found".
- `/_lyn/admin` → 403 everywhere; dev persona-switch (`switch_user`/`switch_persona`) disabled in prod.
- CSRF: RPC needs `X-Lyn-Rpc:1` + `application/json`; cross-site Origin / form / text bodies → 403.
- Sessions: `HttpOnly; SameSite=Lax; Secure`, HMAC-signed opaque id; tamper/forge → "Sign in first";
  sign-out invalidates server-side; no user enumeration by message.
- Output: HTML entity-encoded, `\u003c`-escaped inside the embedded JSON state block.
- Uploads: MIME-sniffed (HTML/script rejected), filename reduced to basename; id-based download.
- Traversal (`../`, `%2e%2e`, `..%2f`, backslash, double-encode) on static + downloads → 404.
- No open redirect; no CRLF header injection; full security-header set on every response;
  `Cache-Control: private/no-store` on sensitive responses. Deep JSON → 400, 5 MB → 413, instantly.

## Findings (all demo-app design or hardening nits; none are framework vulns)

| ID | Severity | App | Summary | Nature |
|----|----------|-----|---------|--------|
| F-01 | Medium | roster | `list_requests`/`/requests` show every employee's leave type + free-text reason (incl. medical) to any `staff` account | app design: `@Permission("roster.view")` granted to all staff |
| F-02 | Low | kanban, roster | Unauth `/api/health` returns framework tag ("Lyn-C") + live row counts | app endpoint |
| F-03 | Low | all | Sign-in rate limit is per-IP only (demos use `@RateLimit(30,60)`), no per-account lockout | framework design (documented, cross-port) + loose demo value |
| F-04 | Low | all | Build hash in `<meta name="lyn-version">` and asset `?v=` | framework fingerprinting nit (also cache-busting) |
| F-05 | Low | kanban | Any `member` can edit/move/reassign any task (`tasks.edit`); delete is correctly `tasks.delete`-gated | app permission config, likely by-design |
| lead | nit | coop | `savings_transact` with an unknown `account_type` silently deposits to regular savings (no SQL use, no injection) | app robustness |

## Suggested fixes if we act on them
- F-01: gate leave *reasons* behind a manager/approver permission; show staff only their own items.
- F-02: drop counts + framework tag from the public health endpoint (or require auth for detail).
- F-03: optional per-account failed-attempt backstop in the framework; tighten demo sign-in to e.g. `@RateLimit(10,300)`.
- F-04: optional — opaque per-deploy nonce instead of the published build hash.
- F-05: if cards should be lead-editable, make `save_task_detail`/`move` check the same role as delete.
- coop lead: reject unknown `account_type` in `savings_transact` with a 422.

Method: brief at `lyn-scratch/blind-c/agent/BRIEF.md`, full report at `.../agent/report.md`.
Reproducers (curl + captured responses) are in the report.
