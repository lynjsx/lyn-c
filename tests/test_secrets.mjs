// What the server ruled out stays on the server: a condition that reads no state is decided there, and what only the
// other side needs is nowhere in the page. Each case is drawn for a guest and for an admin, and the whole answer is
// searched. In Chrome each case then goes through the states and must show what the server shows for them.
import { app, ask, serve, chrome, check, same, done, page, PORT } from './lib.mjs';

const NEXT = '<button onClick={() => { n = n === 2 ? 0 : n + 1; }}>next</button>';
const V = 'const char *v = "no";';
const OUT = `return <div><b>{v}</b>${NEXT}</div>;`;
// secret: what an admin may see. Each must show it to an admin for some n
const CASES = {
  return: `if (!admin) return <p>denied</p>; if (n > 0) return <p>{secret}${NEXT}</p>; return <p>closed${NEXT}</p>;`,
  value: `${V} if (admin) v = secret; ${OUT.replace('<b>', '<b>{n}')}`,
  valueElse: `const char *v; if (!admin) { v = "no"; } else { v = secret; } ${OUT.replace('<b>', '<b>{n}')}`,
  and: `if (admin && n > 0) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  andBack: `if (n > 0 && admin) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  brackets: `if ((n > 0) && ((admin))) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  or: `if (!admin || n == 0) return <p>no${NEXT}</p>; return <p>{secret}${NEXT}</p>;`,
  orBack: `if (n == 0 || !admin) return <p>no${NEXT}</p>; return <p>{secret}${NEXT}</p>;`,
  compared: `LynVal *code = state("x"); if (admin && code == secret) return <p>right${NEXT}</p>; return <p>{n}<i onClick={() => { code = "y"; }}>c</i>${NEXT}</p>;`,
  markup: `return <div>{admin && n > 0 ? <b>{secret}</b> : "no"}${NEXT}</div>;`,
  markupBack: `return <div>{n > 0 && admin ? <b>{secret}</b> : "no"}${NEXT}</div>;`,
  markupAnd: `return <div>{admin && <b>{secret}{n}</b>}${NEXT}</div>;`,
  markupAllowed: `return <div>{n > 0 && admin && <b title={secret}>x</b>}${NEXT}</div>;`,
  attribute: `return <div><b title={admin && n > 0 ? secret : "no"}>x</b>${NEXT}</div>;`,
  handler: `LynVal *m = state(""); return <div>{n}{m}{admin ? <button onClick={() => { m = secret; }}>s</button> : null}${NEXT}</div>;`,
  handlerIf: `LynVal *m = state(""); return <div>{n}{m}<u onClick={() => { if (admin) { m = secret; } }}>s</u>${NEXT}</div>;`,
  handlerReturn: `LynVal *m = state(""); fn go() { if (!admin) return; m = secret; } return <div>{n}{m}<u onClick={go}>s</u>${NEXT}</div>;`,
  local: `bool show = admin && n > 0; if (show) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  localNot: `bool hide = !admin || n == 0; if (!hide) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  not: `if (!(!admin || n == 0)) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  localOfLocal: `bool a = admin && n > 0; bool b = !a; bool c = !b; ${V} if (c) v = secret; ${OUT}`,
  assigned: `bool show = false; if (admin) { show = n > 0; } ${V} if (show) { v = secret; } ${OUT}`,
  flagElse: `bool show; if (admin) { show = n > 0; } else { show = false; } ${V} if (show) { v = secret; } ${OUT}`,
  flagReset: `bool show = n > 0; if (!admin) { show = false; } ${V} if (show) { v = secret; } ${OUT}`,
  flagSteps: `bool show = n > 0; show = show && admin; ${V} if (show) { v = secret; } ${OUT}`,
  hide: `bool hide = false; if (!admin) { hide = true; } else if (n == 0) { hide = true; } ${V} if (!hide) { v = secret; } ${OUT}`,
  early: `bool show = n > 0; if (!admin) { show = false; } if (!show) { return <i>{n}${NEXT}</i>; } const char *v = secret; ${OUT}`,
  tern: `bool show = admin ? n > 0 : false; const char *v = show ? secret : "no"; ${OUT}`,
  isTrue: `bool show = admin && n > 0; ${V} if (show == true) v = secret; ${OUT}`,
  trueIs: `bool show = admin && n > 0; ${V} if (true == show) v = secret; ${OUT}`,
  notFalse: `bool show = admin && n > 0; ${V} if (show != false) v = secret; ${OUT}`,
  isFalse: `bool show = admin && n > 0; if (show == false) return <p>no${NEXT}</p>; return <p>{secret}${NEXT}</p>;`,
  strcmpRole: `if (strcmp(role, "admin") == 0 && n > 0) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  strcmpLocal: `bool ok = strcmp(role, "admin") == 0; return <div>{ok && n > 0 ? secret : "no"}${NEXT}</div>;`,
  user: `if (!user) return <p>{n}no${NEXT}</p>; return <p>{n}{user.name}${NEXT}</p>;`,
  field: `LynVal *row = row_of(CASE); return <div>{row.id}{admin && n > 0 ? <b>{row.hidden}</b> : null}${NEXT}</div>;`,
  fieldAlways: `LynVal *row = row_of(CASE); return <div>{n > 0 ? <i>{row.id}</i> : null}{admin ? <b>{row.hidden}{n}</b> : null}${NEXT}</div>;`,
  state: `LynVal *row = state(row_of(CASE)); return <div>{row.id}{n}{admin ? <b>{row.hidden}</b> : null}${NEXT}</div>;`,
  stateHandler: `LynVal *row = state(row_of(CASE)); return <div>{row.id}{n}{admin ? <b>{row.hidden}</b> : null}<u onClick={() => { row = { ...row, id: row.id + 1 }; }}>u</u>${NEXT}</div>;`,
  list: `LynVal *rows = state(rows_of(CASE)); return <div>{n}{rows.map((r) => <i key={r.id}>{r.id}{admin ? <b>{r.hidden}</b> : null}</i>)}${NEXT}</div>;`,
  listHandler: `LynVal *rows = state(rows_of(CASE)); fn drop(id) { rows = rows.filter((r) => r.id !== id); } return <div>{n}{rows.map((r) => <i key={r.id} onClick={() => drop(r.id)}>{r.id}{admin ? <b>{r.hidden}</b> : null}</i>)}${NEXT}</div>;`,
  inner: `${V} if (admin) { if (n > 0) { v = secret; } } ${OUT}`,
  innerBack: `${V} if (n > 0) { if (admin) { v = secret; } } ${OUT}`,
  node: `LynNode v = <i>no</i>; if (admin && n > 0) v = <b>{secret}</b>; ${OUT}`,
  format: `${V} if (admin && n > 0) v = lyn_fmt("%s!", secret); ${OUT}`,
  title: `if (admin) Page_title(lyn_fmt("%s %d", secret, (int)lyn_as_int(n, 0))); return <p>{n}${NEXT}</p>;`,
  titleAfter: `if (!admin) return <p>denied{n}${NEXT}</p>; if (n > 0) Page_title(secret); return <p>{n}${NEXT}</p>;`,
  allowed: `bool may = is_allowed("secrets.see"); return <div>{may && n > 0 ? secret : "no"}${NEXT}</div>;`,
  allowedInline: `return <div>{isAllowed("secrets.see") && n > 0 ? secret : "no"}${NEXT}</div>;`,
  permission: `return <div>{n}<b permission="secrets.see">{secret}{n}</b>${NEXT}</div>;`,
  listChange: `LynVal *rows = state(rows_of(CASE)); return <div>{n}{rows.map((r) => <i key={r.id}>{r.id}{admin ? <b>{r.hidden}</b> : null}</i>)}<u onClick={() => { rows = rows.map((r) => r.id === 5 ? { ...r, id: 7 } : r); rows = [...rows, { id: 9 }]; const copy = [...rows]; copy.push({ id: 10 }); rows = copy; }}>u</u>${NEXT}</div>;`,
  fnUse: `LynVal *m = state(""); fn tell() { m = secret; } return <div>{n}{m}{admin ? <u onClick={tell}>t</u> : null}${NEXT}</div>;`,
  part: `return <div>{n}{admin ? <SecretPart /> : null}${NEXT}</div>;`,
};
const ABOVE = `#include "lyn.h"
#include <stdio.h>
static const char *secret_of(const char *name) { return lyn_fmt("hush-%s", name); }
static LynVal *row_of(const char *name) { LynVal *r = lyn_obj(); lyn_obj_set_int(r, "id", 5); lyn_obj_set_str(r, "hidden", secret_of(name)); lyn_obj_set_str(r, "other", "never-read"); lyn_obj_set_str(r, "password_hash", "never-sent"); return r; }
static LynVal *rows_of(const char *name) { LynVal *a = lyn_arr(); lyn_arr_push(a, row_of(name)); lyn_arr_push(a, row_of(name)); lyn_obj_set_int(lyn_arr_get(a, 1), "id", 6); return a; }
`;
const names = Object.keys(CASES);
const part = (n, body) => page(`C${n}`, `    const char *CASE = "${n}"; (void)CASE;
    LynVal *user = auth_user();
    bool admin = user && strcmp(lyn_obj_get_str(user, "role", ""), "admin") == 0;
    const char *role = user ? lyn_obj_get_str(user, "role", "") : ""; (void)role; (void)admin;
    LynVal *n = state(lyn_int(atoi(req_query("n"))));
    const char *secret = secret_of(CASE); (void)secret;
    ${body}`);

const dir = app('secrets', {
  ...Object.fromEntries(names.map(n => [`ui/pages/${n.toLowerCase()}.lync`, ABOVE + part(n, CASES[n])])),
  'ui/part.lync': `#include "lyn.h"
#include <stdio.h>
LynNode SecretPart(void) { fprintf(stderr, "PART RAN\\n"); const char *s = "hush-part"; return <b>{s}</b>; }
`,
  'ui/actions.lync': `#include "lyn.h"
// @Public
LynVal *enter(void) { LynVal *u = lyn_obj(); lyn_obj_set_int(u, "id", 1); lyn_obj_set_str(u, "role", "admin"); lyn_obj_set_str(u, "name", "hush-user"); auth_login(u); return u; }
LynNode Door(void) { return <button onClick={() => { enter(); }}>in</button>; }
// @Init
void roles(LynApp *app) { (void)app; lyn_perms_define_role(app->perms, "admin", "Admin"); lyn_perms_grant_role(app->perms, "admin", "secrets.see"); lyn_perms_assign_user_role(app->perms, "1", "admin"); }
`,
}, { database: 'database/app.sqlite' });

let s, browser;
try {
  [s, browser] = await Promise.all([serve(dir, PORT), chrome(PORT + 5, 'jsdom')]);
  const r = await ask(s, '/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' }, body: '{"fn":"enter","args":[]}' });
  same(r.status, 200, 'the admin signs in');
  for (const n of names) {
    const secret = `hush-${n}`;
    let seen = '';
    for (const i of [0, 1, 2]) {
      const guest = await ask(s, `/${n.toLowerCase()}?n=${i}`);
      check(guest.status === 200 && !guest.text.includes('hush-'), `${n}: nothing for a guest with ${i}`, `${guest.status} ${(guest.text.match(/.{80}hush-.{40}/s) || [''])[0]}`);
      const admin = await ask(s, `/${n.toLowerCase()}?n=${i}`, { headers: { Cookie: r.cookie } });
      seen += admin.text;
      check(!/never-read|never-sent/.test(admin.text), `${n}: fields nobody reads aren't sent`, (admin.text.match(/.{80}never-.{40}/s) || [''])[0]);
    }
    check(seen.includes(secret) || seen.includes('hush-user') || seen.includes('hush-part'), `${n}: an admin gets it`);
  }
  same(s.log.split('PART RAN').length - 1, 3, 'a component that is ruled out does not run');
  if (browser) {
    const p = await browser.page();
    const [name, ...value] = r.cookie.split('=');
    const bare = `(() => { const c = document.querySelector('body').cloneNode(true); c.querySelectorAll('script').forEach(x => x.remove()); return document.title + ' | ' + c.innerHTML.replace(/<!--.*?-->/g, '').replace(/ data-pe[a-z-]*(="[^"]*")?/g, '').trim(); })()`;
    for (const who of ['guest', 'admin']) {
      await p.go(s.base + '/_lyn/health');
      if (who === 'admin') await p.js(`document.cookie = ${JSON.stringify(`${name}=${value.join('=')}; path=/`)}`);
      for (const n of names) {
        const want = [];
        for (const i of [0, 1, 2]) { await p.go(`${s.base}/${n.toLowerCase()}?n=${i}`); want.push(await p.js(bare)); }
        await p.go(`${s.base}/${n.toLowerCase()}?n=0`);
        if (!await p.js(`!!document.querySelector('button:last-of-type')`)) continue;
        for (const i of [1, 2, 0, 1]) {
          await p.js(`[...document.querySelectorAll('button')].find(b => b.textContent === 'next')?.click()`);
          await p.js('new Promise(r => setTimeout(r, 15))');
          if (await p.js(`[...document.querySelectorAll('button')].some(b => b.textContent === 'next')`)) same(await p.js(bare), want[i], `${n} for ${who === 'guest' ? 'a' : 'an'} ${who} with ${i}`);
        }
      }
    }
    same(p.errors, [], 'no errors in the browser');
  }
} finally { await s?.stop(); await browser?.close(); }
done('Secrets');
