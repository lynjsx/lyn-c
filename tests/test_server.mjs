// The server under load, with broken and slow requests, when a program of the app goes wrong, while the source
// changes, and jobs in more than one process.   node tests/test_server.mjs
import fs from 'node:fs';
import http from 'node:http';
import net from 'node:net';
import path from 'node:path';
import { app, ask, check, done, rpc, run, same, serve, sleep, PORT } from './lib.mjs';


/** Sends bytes as they are and gives everything that comes back */
const raw = (s, bytes, { half = false, wait = 15000 } = {}) => new Promise(r => {
  const c = net.connect(s.port, '127.0.0.1');
  let out = '';
  c.setTimeout(wait, () => c.destroy());
  c.on('connect', () => { c.write(bytes); if (half) c.end(); });
  c.on('data', d => out += d.toString('latin1'));
  c.on('error', () => {});
  c.on('close', () => r(out));
});
const status = text => Number(text.match(/^HTTP\/1\.1 (\d+)/)?.[1] || 0);
const post = (extra, body) => `POST /_lyn/rpc HTTP/1.1\r\nHost: localhost\r\nX-Lyn-Rpc: 1\r\nContent-Type: application/json\r\n${extra}\r\n${body}`;
const restarts = s => (s.log.match(/the worker ended/g) || []).length;

const files = {
  'ui/pages/index.lync': `#include "lyn.h"
LynNode Index(void) {
    LynVal *n = db_query_one("SELECT COUNT(*) AS n FROM items", NULL);
    LynVal *list = lyn_json("[1,2,3]");
    LynVal *t = state("a");
    return <main><p>{n.n} items</p>{list.map((x) => <Part n={x} />)}<button onClick={() => { t = await size(t); }}>{t}</button></main>;
}
`,
  'ui/pages/away.lync': '#include "lyn.h"\nLynNode Away(LynVal *props) {\n    Page_redirect(lyn_prop_str(props, "next", ""));\n    return <p>gone</p>;\n}\n',
  'ui/part.lync': '#include "lyn.h"\nLynNode Part(LynVal *props) {\n    int64_t n = lyn_prop_int(props, "n", 0);\n    return <i>{n}</i>;\n}\n',
  'ui/api.lync': `#include "lyn.h"
#include <signal.h>
// @Public
LynVal *size(const char *text) { return lyn_str(lyn_fmt("%zu", strlen(text))); }
// @Endpoint("GET", "/crash")
LynVal *crash(void) { int *volatile nowhere = NULL; return lyn_int(*nowhere); }
// @Endpoint("GET", "/half")
LynVal *half(void) { db_begin(); db_exec("INSERT INTO items (name) VALUES ('half')", NULL); return lyn_obj(); }
// @Endpoint("GET", "/publish")
LynVal *publish(void) { LynVal *a = lyn_obj(), *b = lyn_obj(); lyn_obj_set_int(a, "n", 1); lyn_obj_set_int(b, "n", 2); live_emit("news", a); live_emit("other", b); return lyn_obj(); }
// @Endpoint("GET", "/jobs")
LynVal *addJobs(void) { for (int i = 0; i < 60; i++) queue_push("note", lyn_arr1(lyn_str("hello")), 0, ""); queue_push("nobody", lyn_obj(), 0, ""); return lyn_obj(); }
// @Endpoint("GET", "/to")
void to(void) { Page_redirect(req_query("next")); }
// @Job("note")
LynVal *noteJob(LynReqCtx *rc, const LynVal *payload, int64_t id, const char *lease) { (void)rc; (void)payload; (void)lease; db_exec("INSERT INTO runs (n) VALUES (?)", lyn_arr1(lyn_int(id))); return lyn_str("done"); }
`,
  'app/boot.c': `#include "lyn.h"
void lyn_app_bootstrap(LynApp *app) {
    (void)app;
    db_exec("CREATE TABLE IF NOT EXISTS items (id INTEGER PRIMARY KEY, name TEXT); CREATE TABLE IF NOT EXISTS runs (id INTEGER PRIMARY KEY, n TEXT);", NULL);
    live_allow("news", "public");
}
`,
};
const dir = app('server', files);
const sql = async q => (await run(['-batch', path.join(dir, 'database/app.sqlite'), '.timeout 5000', q], { bin: 'sqlite3' })).out.trim();

let s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
try {
  // C1
  for (const kb of [1, 7, 8, 9, 64, 150]) same((await rpc(s, 'size', ['b'.repeat(kb * 1024)])).json, { ok: true, result: String(kb * 1024) }, `a body of ${kb} KB arrives whole`);
  same((await rpc(s, 'size', ['b'.repeat(1100 * 1024)])).status, 413, 'more than 1 MB is refused');
  // an answer that is given before the whole request was read arrives all the same: the visitor is still sending
  for (const [what, type, mb] of [['a body', 'application/json', 12], ['an upload', 'multipart/form-data; boundary=x', 58]])
    same((await ask(s, '/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': type, 'X-Lyn-Rpc': '1' }, body: Buffer.alloc(mb * 1024 * 1024, 98) }).catch(e => ({ status: e.code }))).status, 413, `${what} of ${mb} MB is refused, and the visitor hears it`);
  // an address in a header is ASCII, whoever writes it
  for (const [next, want] of [['/%C4%AF/other.example', '/%C4%AF/other.example'], ['/%C4%8D%C4%8A', '/%C4%8D%C4%8A'], ['/ok%3Fa=1%202', '/ok?a=1%202'], ['/tea%2541%25C4', '/tea%41%C4']]) {
    for (const [url, code] of [['/to', 302], ['/away', 302]]) {
      const head = (await raw(s, `GET ${url}?next=${next} HTTP/1.1\r\nHost: localhost\r\n\r\n`)).split('\r\n\r\n')[0].split('\r\n');
      same([status(head[0]), head.filter(l => /^location:/i.test(l)).map(l => l.slice(10)), head.filter(l => !/^[A-Za-z-]+: |^HTTP/.test(l))], [code, [want], []], `${url} to ${next}`);
    }
  }
  // an object with a great many keys costs no more than its bytes
  const keys = Array.from({ length: 100000 }, (_, i) => i.toString(36)), began = performance.now();
  same((await ask(s, '/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' }, body: `{"fn":"nobody","args":[{${keys.map(k => `"${k}":1`)}}]}` })).status, 404, 'an object of 100,000 keys is read');
  await ask(s, '/', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body: keys.map(k => k + '=1').join('&') });
  check(performance.now() - began < 5000, 'and in no time, as is a form', performance.now() - began);
  // S9: chunks, limits
  const body = JSON.stringify({ fn: 'size', args: ['b'.repeat(20000)] });
  const chunks = body.match(/.{1,777}/gs).map(c => `${c.length.toString(16)};x=y\r\n${c}\r\n`).join('') + '0\r\nTrailer: x\r\n\r\n';
  check((await raw(s, post('Transfer-Encoding: chunked\r\n', chunks))).includes('"result":"20000"'), 'a chunked body arrives whole');
  const long = '/?q=' + 'a'.repeat(6000);
  same((await ask(s, long)).status, 200, 'an address of 6000 characters is read, not cut');
  const get = (line, more = '') => `${line}\r\nHost: localhost\r\n${more}\r\n`;
  for (const [what, bytes, want] of [
    ['a longer address', get(`GET /?${'a'.repeat(9000)} HTTP/1.1`), 414],
    ['headers over 32 KB', get('GET / HTTP/1.1', `X-A: ${'a'.repeat(40000)}\r\n`), 431],
    ['101 headers', get('GET / HTTP/1.1', Array.from({ length: 101 }, (_, i) => `X-${i}: 1\r\n`).join('')), 400],
    ['a length and chunks', post('Content-Length: 5\r\nTransfer-Encoding: chunked\r\n', '0\r\n\r\n'), 400],
    ['two lengths', post('Content-Length: 2\r\nContent-Length: 3\r\n', '{}x'), 400],
    ['a negative length', post('Content-Length: -1\r\n', '{}'), 400],
    ['a length that is too large for a number', post(`Content-Length: ${'9'.repeat(40)}\r\n`, '{}'), 413],
    ['a chunk of 4 GB', post('Transfer-Encoding: chunked\r\n', 'ffffffff\r\n'), 413],
    ['a bad chunk', post('Transfer-Encoding: chunked\r\n', 'zz\r\n'), 400],
    ['another encoding', post('Transfer-Encoding: gzip, chunked\r\n', ''), 501],
    ['a folded header', get('GET / HTTP/1.1', 'X-A: 1\r\n folded\r\n'), 400],
    ['a space before the colon', get('GET / HTTP/1.1', 'X-A : 1\r\n'), 400],
    ['no Host', 'GET / HTTP/1.1\r\n\r\n', 400], ['two Hosts', get('GET / HTTP/1.1', 'Host: b\r\n'), 400],
    ['HTTP/2.0', get('GET / HTTP/2.0'), 505], ['nonsense', 'hello\r\n\r\n', 400], ['a zero byte', get('GET /\0 HTTP/1.1'), 400], ['only line ends', '\n\n\n\n\r\n\r\n', 400],
  ]) same(status(await raw(s, bytes)), want, `${what}`);
  const t0 = Date.now(); // goes on beside the checks below
  const half = raw(s, 'GET / HTTP/1.1\r\nHost: lo').then(r => [status(r), Date.now() - t0]);

  // C2
  const codes = {};
  await Promise.all(Array.from({ length: 50 }, async (_, v) => {
    for (let i = 0; i < 20; i++) { const r = await (v % 5 ? ask(s, '/') : rpc(s, 'size', ['x'.repeat(v * 100 + i + 1)])).catch(e => ({ status: e.code || e.message, text: '' }));
      const good = v % 5 ? r.text.replace(/<!--.*?-->/g, '').includes('<p>0 items</p><i>1</i><i>2</i><i>3</i>') && r.text.trimEnd().endsWith('</html>') : r.json?.result === String(v * 100 + i + 1);
      const k = r.status === 200 && good ? 'good' : String(r.status); codes[k] = (codes[k] || 0) + 1; }
  }));
  same(codes, { good: 1000 }, 'fifty visitors at once, every answer whole');
  // slow visitors don't keep others waiting
  const slow = Array.from({ length: 60 }, () => { const c = net.connect(PORT, '127.0.0.1'); c.on('error', () => {}); c.write('POST /_lyn/rpc HTTP/1.1\r\nHost: x\r\nContent-Length: 100\r\n\r\n{'); return c; });
  const t1 = Date.now();
  same((await ask(s, '/')).status, 200, 'with sixty slow visitors a page is served');
  check(Date.now() - t1 < 2000, 'at once');
  slow.forEach(c => c.destroy());
  // more connections than there are places
  let told = '';
  let whole = 0, reset = 0;
  const many = Array.from({ length: 300 }, () => { const c = net.connect(PORT, '127.0.0.1'); let mine = ''; c.on('error', () => { if (!mine) reset++; }); c.on('data', d => mine += d); c.on('end', () => { if (/^HTTP\/1\.1 503 [^]*503 Service Unavailable\n$/.test(mine)) whole++; }); c.on('data', d => told += d); c.write('GET / HT'); return c; });
  for (let i = 0; i < 100 && !told; i++) await sleep(25);
  check(/^HTTP\/1\.1 503 [^]*Retry-After: 2/.test(told), 'too many connections are told to come back', told.slice(0, 200));
  for (let i = 0; i < 100 && whole < 40; i++) await sleep(25);
  check(whole >= 40 && reset === 0, 'each of them, and none is cut off', [whole, reset]);
  many.forEach(c => c.destroy());
  for (let i = 0; i < 100 && (await ask(s, '/').catch(() => ({}))).status !== 200; i++) await sleep(50);
  same((await ask(s, '/')).status, 200, 'and afterwards all is well');

  // C3: broken requests of every kind
  let seed = 7;
  const random = n => { seed = (seed * 1103515245 + 12345) % 2147483648; return Math.floor(seed / 2147483648 * n); };
  const bases = [get('GET / HTTP/1.1'), get('GET /?q=%zz%0&n=1 HTTP/1.1', 'Cookie: a=b; =; lyn_session=x.y\r\n'), post('Content-Length: 25\r\n', '{"fn":"size","args":["a"]}'),
    post('Content-Type: multipart/form-data; boundary=q\r\nContent-Length: 60\r\n', '--q\r\nContent-Disposition: form-data; name="a"; filename="b"\r\n\r\nx\r\n--q--'), get('GET /_lyn/live?channels=a,b,,&since=-1 HTTP/1.1'), get('GET /_lyn/admin/api/export.csv?table=items HTTP/1.1')];
  const broken = Array.from({ length: 400 }, () => {
    let b = Buffer.from(bases[random(bases.length)], 'latin1');
    for (let k = random(5) + 1; k--;) { const at = random(b.length); const x = random(3); b = x === 0 ? Buffer.concat([b.subarray(0, at), Buffer.from([random(256)]), b.subarray(at + 1)]) : x === 1 ? Buffer.concat([b.subarray(0, at), b.subarray(at + random(30))]) : Buffer.concat([b.subarray(0, at), Buffer.from(Array.from({ length: [1, 5, 300, 5000][random(4)] }, () => random(256))), b.subarray(at)]); if (!b.length) b = Buffer.from('x'); }
    return b;
  });
  for (let i = 0; i < broken.length; i += 20) await Promise.all(broken.slice(i, i + 20).map(b => raw(s, b, { half: true, wait: 4000 })));
  same((await ask(s, '/')).status, 200, 'after 400 broken requests the server answers');
  same(restarts(s), 0, 'and it is still the same worker');

  const [halfStatus, halfTime] = await half;
  check([0, 408].includes(halfStatus) && halfTime > 5000 && halfTime < 14000, 'half a request is over after 10 seconds', [halfStatus, halfTime]);

  // a transaction that a program leaves open
  await ask(s, '/half');
  same([await sql('SELECT COUNT(*) FROM items'), (await ask(s, '/')).status], ['0', 200], 'a transaction left open is rolled back');

  // events as they come
  const events = await new Promise((ok, fail) => {
    let text = '';
    const r = http.get(`${s.base}/_lyn/live?channels=news&stream=1`, res => { same(res.headers['content-type'], 'text/event-stream; charset=utf-8', 'live is a stream'); res.on('data', d => { text += d; if (text.includes('data:')) { setTimeout(() => { r.destroy(); ok(text); }, 400); } }); ask(s, '/publish'); });
    r.on('error', () => {}); setTimeout(() => fail(new Error('no event')), 8000).unref();
  });
  check(/data: .*"n":1/.test(events) && !events.includes('"n":2'), 'an event arrives, and only of that channel', events);

  // a program that goes wrong ends one request, not the site
  const before = restarts(s);
  const hurt = await ask(s, '/crash').catch(e => ({ status: e.code }));
  check(hurt.status !== 200, 'a null pointer is an error', hurt.status);
  let back = 0;
  for (let i = 0; i < 200 && !back; i++) { back = (await ask(s, '/').catch(() => ({}))).status === 200; if (!back) await sleep(50); }
  check(back, 'after that the site answers again', s.log);
  check(restarts(s) - before <= 1, 'with at most one new worker', s.log);
} finally { await s.stop(); }
same(s.ended, 0, 'the server ends when asked');

// ---- jobs in three processes ----
await sql('DELETE FROM runs');
s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
try {
  same((await ask(s, '/jobs')).status, 200, 'jobs are queued');
  const workers = await Promise.all([1, 2, 3].map(() => run(['queue:work', dir, '--once'])));
  check(workers.every(w => w.code === 0), 'three queue:work processes', workers.map(w => w.out));
  same(await sql("SELECT COUNT(*), COUNT(DISTINCT n) FROM runs"), '60|60', 'every job ran once');
  same(await sql("SELECT status, COUNT(*), MAX(attempts) FROM lyn_jobs WHERE type='note' GROUP BY status"), 'completed|60|1', 'and is done');
  check(/nobody|handler|function/i.test(await sql("SELECT failure FROM lyn_jobs WHERE type='nobody'")), 'a job nobody does says so');
} finally { await s.stop(); }
await sql("DELETE FROM runs; DELETE FROM lyn_jobs;");
s = await serve(dir, PORT);
try {
  await ask(s, '/jobs');
  for (let i = 0; i < 200 && await sql("SELECT COUNT(*) FROM lyn_jobs WHERE status='completed'") !== '60'; i++) await sleep(100);
  same(await sql("SELECT COUNT(*), COUNT(DISTINCT n) FROM runs"), '60|60', 'the server does jobs itself too');

  // ---- changes while developing (B5) ----
  const stream = [];
  const hmr = http.get(`${s.base}/_lyn/hmr`, res => res.on('data', d => stream.push(String(d))));
  hmr.on('error', () => {});
  for (let i = 0; i < 100 && !stream.length; i++) await sleep(50);
  check(stream.join('').includes('"code"'), 'the reload stream stays open and says which code runs', stream);
  const file = path.join(dir, 'ui/part.lync'), old = fs.readFileSync(file, 'utf8');
  const until = async (want, what) => { for (let i = 0; i < 400; i++) { const r = await ask(s, '/').catch(() => null); if (r && want(r)) return check(true, what); await sleep(50); } check(false, what, s.log.slice(-600)); };
  fs.writeFileSync(file, old.replace('<i>{n}</i>', '<b>new {n}</b>'));
  await until(r => r.text.includes('<b>new 1</b>'), 'changed source is on the page without a restart by hand');
  fs.writeFileSync(file, old.replace('{n}', '{nix}'));
  await until(r => r.status === 500 && r.text.includes('nix'), 'a mistake is shown in the browser');
  fs.writeFileSync(file, old);
  await until(r => r.status === 200 && r.text.includes('<i>1</i>'), 'and goes away when it is right again');
  for (const [where, text] of Object.entries({ 'lib/helper.c': 'int helper(void) { return 1; }\n', 'own.h': '#define OWN 1\n' })) {
    const times = () => (s.log.match(/changed|reload/gi) || []).length, seen = stream.length, was = times();
    fs.mkdirSync(path.dirname(path.join(dir, where)), { recursive: true });
    fs.writeFileSync(path.join(dir, where), text);
    for (let i = 0; i < 400 && stream.length === seen && times() === was; i++) await sleep(50);
    check(stream.length > seen || times() > was, `a change of ${where} starts the app again`, s.log.slice(-300));
    await until(r => r.status === 200, `and it answers after ${where}`);
  }
  hmr.destroy();
} finally { await s.stop(); }

// ---- asked to end at any moment, also while the worker starts again ----
let ended = 0;
for (let i = 0; i < 12; i++) {
  const q = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
  ask(q, '/crash').catch(() => {});
  await sleep(i * 12);
  await Promise.race([q.stop(), sleep(10000)]);
  if (q.ended !== null) ended++; else { q.child?.kill('SIGKILL'); break; }
}
same(ended, 12, 'the server ends whenever it is asked');

// ---- the server's own start ----
const taken = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
const second = await run(['serve', dir, '--port', String(PORT)]);
check(second.code !== 0 && /cannot listen/.test(second.out), 'a port that is taken is an error', second.out);
await taken.stop();

// ---- a slip in the name of where the app runs doesn't open the tools of development ----
for (const [name, dev] of [['prodution', false], ['staging', false], ['PROD', false], ['Local', true], ['testing', true]]) {
  const q = await serve(app('server-env', { 'ui/pages/index.lync': '#include "lyn.h"\nLynNode Index(void) { return <p>x</p>; }\n', 'ui/api.lync': '#include "lyn.h"\n// @Endpoint("GET", "/crash")\nvoid crash(void) { *(volatile int *)0 = 1; }\n', '.env': `LYN_ENV=\nAPP_ENV=${name}\nAPP_KEY=0123456789abcdef0123456789abcdef\n` }), PORT, { env: { LYN_JOBS: 'off' } });
  const tools = [];
  for (const u of ['/_lyn/studio', '/_lyn/studio/api/overview', '/_lyn/hmr']) { const r = await fetch(`http://127.0.0.1:${PORT}${u}`, { signal: AbortSignal.timeout(20000) }); tools.push(r.status === 200); await r.body?.cancel(); }
  if (name === 'prodution') { await ask(q, '/crash').catch(() => {}); await sleep(1500); }
  await q.stop();
  same([tools, q.log.split(`APP_ENV is "${name}"`).length - 1, /as in production/.test(q.log)], [[dev, dev, dev], ['prodution', 'staging'].includes(name) ? 1 : 0, ['prodution', 'staging'].includes(name)], `APP_ENV=${name}`, q.log);
}
done('Server');
