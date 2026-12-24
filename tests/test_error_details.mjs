// What an error tells, and whom: its message, paths and source code are for the developer at this computer. Everybody else
// hears only that something went wrong, and the terminal has it all.   node tests/test_error_details.mjs
import fs from 'node:fs';
import path from 'node:path';
import { app, ask, check, done, rpc, same, serve, sleep, PORT } from './lib.mjs';

const H = '#include "lyn.h"\n', KEY = 'tok-12345678/x';
const AWAY = { 'behind a proxy': { 'X-Forwarded-For': '192.0.2.7' }, 'at another name': { Host: 'shop.example' } };
const PLAIN = 'Something went wrong';

/* ---------------- an app that doesn't compile any more ---------------- */
const INDEX = `${H}LynNode Index(void) { return <p>fine</p>; }\n`;
let dir = app('error-compile', { '.env': `API_TOKEN=${KEY}\n`, 'ui/pages/index.lync': INDEX });
let s = await serve(dir, PORT);
try {
  same((await ask(s, '/')).status, 200, 'an app that compiles');
  fs.writeFileSync(path.join(dir, 'ui/pages/index.lync'), `${H}\nLynNode Index(void) { return <p>{no_such_thing_("${KEY}")}</p>; }\n`);
  let r;
  for (let i = 0; i < 600; i++) { r = await ask(s, '/').catch(() => ({})); if (r.status === 500) break; await sleep(100); }
  const NAMES = ['no_such_thing_', 'index.lync'], told = t => NAMES.filter(n => t.includes(n));
  same([r.status, told(r.text), /index\.lync:3:/.test(r.text), r.text.includes(KEY)], [500, NAMES, true, false], 'the developer sees file, line and message, without the secrets of .env', r.text);
  const api = await ask(s, '/api/things'), call = await rpc(s, 'x');
  same([api.status, api.json?.ok, told(api.json?.error || ''), told(call.json?.error || '')], [500, false, NAMES, NAMES], 'code that asks gets the same as JSON');
  for (const [who, headers] of Object.entries(AWAY)) {
    const p = await ask(s, '/', { headers }), j = await ask(s, '/api/things', { headers }), c = await rpc(s, 'x', [], '', headers);
    same([p.status, told(p.text), p.text.includes(PLAIN), p.text.includes(dir), p.text.includes('<script')], [500, [], true, false, false], `${who}: a page that says nothing about it`);
    same([j.status, j.json, c.status, c.json], [500, { ok: false, error: 'Server error' }, 500, { ok: false, error: 'Server error' }], `${who}: nor does the JSON`);
  }
  check(NAMES.every(n => s.log.includes(n)), 'the terminal has it');
  fs.writeFileSync(path.join(dir, 'ui/pages/index.lync'), INDEX);
  for (let i = 0; i < 600; i++) { r = await ask(s, '/').catch(() => ({})); if (r.status === 200) break; await sleep(100); }
  same(r.status, 200, 'and when it compiles again, it is there');
} finally { await s.stop(); }

/* ---------------- lyn_throw while the app runs ---------------- */
const lineOf = (text, words) => text.split('\n').findIndex(l => l.includes(words)) + 1;
const FORM = `${H}
// @Public
void save(const char *what) {
    db_query("SELECT 1", NULL);
    if (!strcmp(what, "said")) { lyn_throw(409, "Somebody else has it"); return; }
    lyn_throw(500, "the disk is full");
}
// @Endpoint("GET", "/api/sql")
LynVal *failing(void) {
    db_query("SELECT 1 FROM nowhere WHERE password = 'hunter2secret'", NULL);
    db_query("SELECT 'postgres://app:hunter2secret@db/shop', '${KEY}', 'other-text' FROM nowhere", NULL);
    return lyn_int(1);
}
// @Scheduled("* * * * *")
void nightly(void) { lyn_throw(500, "no answer from redis://app:hunter2secret@cache.example password=hunter2secret, ${KEY}"); }
// @Endpoint("GET", "/api/export")
void export_all(void) {
    lyn_throw(500, "nothing to export");
}
// @Endpoint("GET", "/api/address")
void address(void) { lyn_throw(503, "no answer from postgres://app:hunter2secret@db/shop with ${KEY}"); }
LynNode Form(void) { return <button onClick={() => { save("x"); }}>Save</button>; }
`;
const file = 'ui/pages/form.lync', line = lineOf(FORM, 'the disk is full');
dir = app('error-thrown', { '.env': `API_TOKEN=${KEY}\n`, [file]: FORM });
s = await serve(dir, PORT);
try {
  const failed = { error: 'the disk is full', file, line };
  const both = headers => ask(s, '/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1', ...headers }, body: JSON.stringify({ batch: [{ fn: 'save', args: ['said'] }, { fn: 'save', args: ['x'] }] }) });
  const call = await rpc(s, 'save', ['x']), batch = await both({});
  same([call.status, call.json], [500, { ok: false, ...failed }], 'a server function: the developer gets file and line too');
  same(batch.json?.results, [{ ok: false, status: 409, error: 'Somebody else has it' }, { ok: false, status: 500, ...failed }], 'several in one request; what is said to visitors has no place in it');
  const api = await ask(s, '/api/export');
  same([api.status, api.json], [500, { ok: false, error: 'nothing to export', file, line: lineOf(FORM, 'nothing to export') }], 'an address of an API');
  check(s.log.includes(`${file}:${line}: the disk is full`) && !s.log.includes('Somebody else has it'), 'the terminal has file and line', s.log);
  for (const [who, headers] of Object.entries(AWAY)) {
    const c = await rpc(s, 'save', ['x'], '', headers), a = await ask(s, '/api/export', { headers }), b = await both(headers);
    same([[c.status, c.json], [a.status, a.json], b.json?.results?.[1]], [[500, { ok: false, error: failed.error }], [500, { ok: false, error: 'nothing to export' }], { ok: false, status: 500, error: failed.error }], `${who}: what the app says, not where`);
  }
  const masked = await ask(s, '/api/address');
  same([masked.status, /no answer from postgres:/.test(masked.text), masked.text.includes('hunter2secret'), masked.text.includes(KEY)], [503, true, false, false], 'passwords are hidden from the developer too', masked.text);
  check(/no answer from postgres:/.test(s.log), 'the terminal has the message');
  same((await ask(s, '/api/sql')).json, 1, 'statements that fail');
  for (let i = 0; i < 200 && !/no answer from redis:/.test(s.log); i++) await sleep(25);
  same([s.log.split('\n').filter(l => l.includes('hunter2secret') || l.includes(KEY)), s.log.includes('WHERE password = ••'), s.log.includes("SELECT '...', '...'"), s.log.includes('no answer from redis:')], [[], true, true, true], 'nor has the terminal the passwords of messages, statements and tasks', s.log);
} finally { await s.stop(); }

/* ---------------- the app and its cache folder reached through links, as releases of a site are ---------------- */
const link = `${dir}-link`, kept = `${dir}-shared`, config = fs.readFileSync(path.join(dir, 'lyn.json'), 'utf8');
for (const f of [link, kept]) fs.rmSync(f, { recursive: true, force: true });
fs.mkdirSync(kept);
fs.symlinkSync(dir, link);
fs.symlinkSync(kept, path.join(dir, 'var'));
fs.writeFileSync(path.join(dir, 'lyn.json'), JSON.stringify({ ...JSON.parse(config), cache: 'var/cache' }));
s = await serve(link, PORT);
try {
  check(fs.readdirSync(path.join(kept, 'cache')).length > 0, 'the cache is behind the link');
  const c = await rpc(s, 'save', ['x']);
  same([c.json?.file, c.json?.line], [file, line], 'file and line, through links');
  fs.writeFileSync(path.join(dir, 'ui/pages/odd.lync'), `${H}LynNode Odd(void) {\n    return <p>{nowhere}</p>;\n}\n`);
  let text = '';
  for (let i = 0; i < 400 && !/nowhere/.test(text); i++) { await sleep(50); text = (await ask(s, '/odd').catch(() => null))?.text ?? ''; }
  check(/ui\/pages\/odd\.lync:3:/.test(text), 'and a mistake of the compiler', text);
} finally { await s.stop(); }
fs.unlinkSync(path.join(dir, 'ui/pages/odd.lync'));
fs.unlinkSync(link);
fs.unlinkSync(path.join(dir, 'var'));
fs.rmSync(kept, { recursive: true });
fs.writeFileSync(path.join(dir, 'lyn.json'), config);

/* ---------------- a live site ---------------- */
fs.writeFileSync(path.join(dir, '.env'), 'APP_ENV=production\nAPP_KEY=0123456789abcdef0123456789abcdef0123456789abcdef\n');
s = await serve(dir, PORT);
try {
  const c = await rpc(s, 'save', ['x']);
  same([c.status, c.json], [500, { ok: false, error: 'the disk is full' }], 'in production what the app says to its visitors, and nobody sees where');
  check(s.log.includes(`${file}:${line}: the disk is full`), 'the log has it');
} finally { await s.stop(); }
done('Error details');
