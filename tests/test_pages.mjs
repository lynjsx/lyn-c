// Studio's and the Admin Console's pages, used as a person does: the cases are in tests/pages, which run the pages with what
// this port really answers about an app that has something in every section. All of them run in the small DOM of dom.js, those of
// activity.js once more in jsdom (`npm ci --ignore-scripts` in tests/pages), which reads and writes HTML as browsers do.
//   node tests/test_pages.mjs
import fs from 'node:fs';
import path from 'node:path';
import { PORT, ROOT, TMP, app, ask, check, done, hub, rpc, run, same, serve } from './lib.mjs';

const H = '#include "lyn.h"\n', COMMIT = 'a1b2c3d4'.repeat(5), LIBRARY = 'components/Feedback/StatusBadge/', REPO = 'lynjsx/c-components';
const RAW = `https://raw.githubusercontent.com/${REPO}/${COMMIT}/`;
const github = hub('pages');
github.tell({
  [`https://api.github.com/repos/${REPO}/commits/main`]: [200, JSON.stringify({ sha: COMMIT })],
  [`${RAW}registry.json`]: [200, JSON.stringify({ components: [{ name: 'StatusBadge', version: '1.1.0', category: 'Feedback', author: 'Jane Dev', website: 'https://janedev.example', contributedAt: '2026-12-10', description: 'A small pill', tags: ['badge', 'status'],
    file: `${LIBRARY}component/StatusBadge.lync`, demo: `${LIBRARY}demo/Demo.lync`, docs: `${LIBRARY}docs/README.md`, faq: `${LIBRARY}faq/FAQ.md`, image: `${LIBRARY}preview.png` }] })],
  [`${RAW}${LIBRARY}component/StatusBadge.lync`]: [200, `${H}LynNode StatusBadge(LynVal *props) { return <span>{props.label}</span>; }\n`],
  [`${RAW}${LIBRARY}demo/Demo.lync`]: [200, `${H}LynNode Demo(void) { return <StatusBadge label="Online" />; }\n`],
  [`${RAW}${LIBRARY}docs/README.md`]: [200, '# StatusBadge\n\nA **pill**.\n'],
  [`${RAW}${LIBRARY}faq/FAQ.md`]: [200, '## Why?\n\nBecause.\n'],
});
const dir = app('pages', {
  '.env': 'APP_NAME=Shop\nAPP_KEY=0123456789abcdef0123456789abcdef\nCACHE_DRIVER=file\n',
  'app/boot.c': `${H}
static LynVal *rebuild(const LynVal *args) { (void)args; return lyn_json("{\\"ok\\": true}"); }
void lyn_app_bootstrap(LynApp *app) {
    db_exec("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password TEXT)", NULL);
    if (!db_query_one("SELECT 1 AS n FROM users", NULL)) {
        db_exec("INSERT INTO users VALUES (1,'Ada','ada@example.com','admin','x'), (2,'Bob','bob@example.com','editor','x'), (3,'Cy','cy@example.com','viewer','x')", NULL);
        lyn_perms_grant_role(app->perms, "editors", "cards.view");
    }
    admin_group("Cards", "tasks", 1, "Every card");
    admin_register((LynAdminItem){ .id = "rebuild", .title = "Rebuild the index", .group = "Maintenance", .run = rebuild });
    lyn_schedule_add(&app->schedule, "odd", "not a cron");
}
`,
  'ui/pages/layout.lync': `// @Namespace("shop.pages")\n${H}LynNode Layout(LynVal *props, const char *children) {\n    LynVal *cart = context("cart", 0);\n    return <main><span>{cart}</span>{children}</main>;\n}\n`,
  'ui/pages/index.lync': `// @Namespace("shop.pages")
// @Use("shop.components.Card")
${H}LynNode Index(void) {
    LynVal *cart = context("cart", 0);
    LynVal *left = state(1);
    LynVal *saved = state("");
    return <section><Card title="Cart"><button onClick={async () => { saved = await save_card("x", 1); left = left - 1; }}>Add {left}{saved}</button></Card></section>;
}
// @Public
// @Admin(title="Save a card", type="action", group="Cards", confirm="Sure?", danger=true)
const char *save_card(const char *title, int copies) { (void)copies; return title; }
`,
  'ui/components/Card.lync': `// @Namespace("shop.components")\n${H}LynNode Card(LynVal *props, const char *children) {\n    return <div permission="cards.view"><h2>{props.title}</h2>{children}</div>;\n}\n`,
  'ui/api/cards.lync': `// @Namespace("shop.api")
${H}// @Endpoint("GET", "/api/cards")
// @Auth
// @Admin(title="All cards", type="table", group="Cards", columns="title, n", fields='{"status": {"label": "Status", "input": "select", "options": {"open": "Open", "done": "Done"}, "help": "Which ones", "placeholder": "any"}}')
LynVal *cards(void) { return lyn_json("{\\"items\\": [{\\"id\\": 1, \\"title\\": \\"One\\", \\"n\\": 5}, {\\"id\\": 2, \\"title\\": \\"Two\\", \\"n\\": 7}]}"); }
// @Admin(title="Import cards", type="import", group="Cards", columns="title, n")
LynVal *import_cards(const LynVal *rows) { (void)rows; return lyn_json("{\\"imported\\": 0}"); }
// @Admin(title="Numbers", type="stats", group="Reports", icon="chart", groupOrder=3)
LynVal *card_numbers(void) { return lyn_json("{\\"cards\\": 2, \\"open\\": true}"); }
// @Service("billing")
LynVal *charge(int amount) { return lyn_int(amount); }
`,
  'ui/work.lync': `// @Namespace("shop")
${H}// @Init
void channels(void) { live_allow("orders", "public"); live_allow("orders:*", "public"); }
// @Scheduled("0 3 * * *")
void clean_up(void) {}
// @Scheduled("0 0 31 2 *")
void report(void) { lyn_throw(500, "No space left"); }
// @Job("fails")
void fails(const LynVal *payload) { (void)payload; lyn_throw(500, "No paper"); }
// @Job("counts")
void counts(const LynVal *payload, int64_t id, const char *lease) { (void)payload; queue_progress(id, lease, 50, "Half"); }
// @Endpoint("POST", "/api/start")
void start(void) {
    LynQueue *q = &lyn_cur_rc()->app->queue;
    lyn_queue_push(q, "fails", lyn_json("{\\"n\\": 1}"), 0, 0, NULL, NULL, 1);
    lyn_queue_push(q, "counts", lyn_json("{\\"n\\": 2}"), 0, 0, NULL, NULL, 1);
    lyn_queue_push(q, "waits", lyn_json("{\\"n\\": 3}"), 0, 3600, NULL, NULL, 1);
    cache_set("cards.all", lyn_json("[1, 2]"), 60);
    cache_set("cards.kept", lyn_json("[1]"), 0);
}
// @Endpoint("POST", "/api/tell")
void tell(void) {
    live_emit("orders", lyn_json("{\\"id\\": 1, \\"note\\": \\"</script>\\"}"));
    live_emit("job:17", NULL);
    lyn_mailer_send(&lyn_cur_rc()->app->mailer, "Shop <shop@example.com>", "Ann <ann@example.com>", "Your order",
                    "<h1>Hello</h1><p><a href=\\"https://shop.example/reset?token=abc\\">Choose a new password</a></p>", true);
    LynMailer none;
    memset(&none, 0, sizeof(none));
    lyn_mailer_init_none(&none);
    none.note = lyn_cur_rc()->app->mailer.note;
    none.note_ctx = lyn_cur_rc()->app->mailer.note_ctx;
    lyn_mailer_send(&none, "shop@example.com", "eve@example.com", "", "Hi", false);
}
`,
  'database/migrations/2026_01_01_000001_create_notes.sql': 'CREATE TABLE notes (id INTEGER PRIMARY KEY, body TEXT);\n-- down\nDROP TABLE notes;\n',
}, { name: 'Shop', auth: { table: 'users' } });

const preview = async read => { for (const f of ['component/StatusBadge.lync', 'demo/Demo.lync', 'docs/README.md', 'faq/FAQ.md']) await read(`ui/remote/preview?file=${LIBRARY}${f}&repo=${REPO}&branch=${COMMIT}`); };

/** Every answer the pages read, by the address they ask (without the API's prefix) */
async function answers(restart) {
  const headers = { 'X-Lyn-Studio': '1', 'X-Lyn-Admin': '1', 'Content-Type': 'application/json', 'Sec-Fetch-Site': 'same-origin' };
  const send = async (url, body, cookie = '') => {
    const r = await ask(s, encodeURI(url), { headers: { ...headers, ...(cookie ? { Cookie: cookie } : {}) }, ...(body ? { method: 'POST', body: JSON.stringify(body) } : {}) });
    check(r.status === 200, `${url} answers`, `${r.status} ${r.text.slice(0, 300)}`);
    return r;
  };
  const studio = {}, admin = {}, read = async a => { studio[a] = (await send(`/_lyn/studio/api/${a}`)).json; };
  await send('/api/start', {});
  await send('/_lyn/studio/api/queue/work', {});
  const role = (await send('/_lyn/admin/api/dev-login', { id: 1 })).cookie;
  await send('/_lyn/admin/api/rbac/permissions', { key: 'cards.print', label: 'Print cards', group: 'Cards', description: 'On paper' }, role);
  const [{ id }] = (await send('/_lyn/admin/api/rbac', undefined, role)).json.roles;
  const editors = (await send('/_lyn/admin/api/rbac/roles', { id, name: 'Editors', description: 'Who edit', permissions: ['cards.view', 'cards.print'] }, role)).json.role;
  await send('/_lyn/admin/api/rbac/groups', { name: 'Desk', description: 'The desk', roleIds: [editors.id], memberIds: ['2'] }, role);
  await restart(); // the events of all this are gone
  await send('/api/tell', {});
  for (const id of ['0:shop.clean_up', '1:shop.report']) await send('/_lyn/studio/api/schedules/run', { id });
  await ask(s, '/?q=1');
  await rpc(s, 'shop.pages.save_card', ['x', 1]);
  await ask(s, '/api/cards');
  for (const a of ['overview', 'routes', 'services', 'middlewares', 'impersonation', 'db/tables', 'db/rows?table=users&page=1', 'migrations', 'queue', 'live', 'schedules', 'mail', 'cache', 'ui/catalog', `ui/remote?repo=${REPO}&branch=main`]) await read(a);
  for (const m of studio.mail.messages) await read(`mail/message?id=${m.id}`);
  await preview(read);
  await read('profiler');
  const signed = await send('/_lyn/admin/api/dev-login', { id: 1 });
  admin['dev-login'] = signed.json;
  for (const a of ['schema', 'docs', 'rbac', 'rbac/inspect?userId=2&check=cards.view']) admin[a] = (await send(`/_lyn/admin/api/${a}`, undefined, signed.cookie)).json;
  // With a file that doesn't compile and one that uses a component there isn't; the server goes on with the app it has
  fs.writeFileSync(path.join(dir, 'ui/components/Broken.lync'), `// @Namespace("shop.components")\n${H}LynNode Broken(void) {\n    return <div>;\n}\n`);
  fs.writeFileSync(path.join(dir, 'ui/components/Lost.lync'), `// @Namespace("shop.components")\n${H}LynNode Lost(void) { return <Missing title="x" />; }\n`);
  for (const a of ['graph', 'diagnostics']) for (let i = 0; i < 50; i++) { try { await read(a); break; } catch { await new Promise(r => setTimeout(r, 100)); } }
  return { studio, admin };
}

let s;
const start = async () => { s = await serve(dir, PORT, { env: { ...github.env, LYN_JOBS: 'off' } }); };
await start();
const file = path.join(TMP, 'pages-answers.json');
try { fs.writeFileSync(file, JSON.stringify(await answers(async () => { await s.stop(); await start(); }))); } finally { await s.stop(); }

// Each view that the features allow, opened with the answers: of the app above, and of one that has nothing
async function smoke(what, answersFile, least) {
  const r = await run([path.join(ROOT, 'tests/pages/smoke.js'), answersFile, path.join(ROOT, 'runtime/ui')], { bin: process.execPath, timeout: 300000 });
  const views = Number(/^(\d+) views, nothing wrong$/m.exec(r.out)?.[1]);
  check(r.code === 0 && views >= least, `${what}: every view opens, and nothing is wrong in it`, r.out.slice(0, 3000));
}
await smoke('an app with something everywhere', file, 80);
const bare = app('pages-nothing', { 'ui/pages/index.lync': `${H}LynNode Index(void) { return <p>Hello</p>; }\n` });
s = await serve(bare, PORT, { env: { ...github.env, LYN_JOBS: 'off' } });
try {
  const headers = { 'X-Lyn-Studio': '1', 'X-Lyn-Admin': '1', 'Sec-Fetch-Site': 'same-origin' }, nothing = { studio: {}, admin: {} };
  const tables = async () => (await run(['-batch', path.join(bare, 'database/app.sqlite'), "SELECT type, name, sql FROM sqlite_master; SELECT 'roles', COUNT(*) FROM lyn_roles"], { bin: 'sqlite3' })).out;
  const before = await tables();
  for (const a of ['overview', 'routes', 'services', 'middlewares', 'impersonation', 'graph', 'db/tables', 'migrations', 'queue', 'live', 'schedules', 'mail', 'cache', 'ui/catalog', `ui/remote?repo=${REPO}&branch=main`, 'diagnostics', 'profiler']) nothing.studio[a] = (await ask(s, `/_lyn/studio/api/${a}`, { headers })).json;
  await preview(async a => { nothing.studio[a] = (await ask(s, encodeURI(`/_lyn/studio/api/${a}`), { headers })).json; });
  for (const t of nothing.studio['db/tables'].tables.filter(t => t.name !== 'lyn_sessions')) nothing.studio[`db/rows?table=${t.name}&page=1`] = (await ask(s, `/_lyn/studio/api/db/rows?table=${t.name}&page=1`, { headers })).json;
  for (const a of ['schema', 'docs', 'rbac']) nothing.admin[a] = (await ask(s, `/_lyn/admin/api/${a}`, { headers })).json;
  same(await tables(), before, 'reading makes no table and no role');
  const nothingFile = path.join(TMP, 'pages-nothing.json');
  fs.writeFileSync(nothingFile, JSON.stringify(nothing));
  await smoke('an app with nothing', nothingFile, 30);
} finally { await s.stop(); }

const casesOf = (...files) => files.flatMap(f => [...fs.readFileSync(path.join(ROOT, 'tests/pages', f), 'utf8').matchAll(/^ {2,4}async (\w+)\(\) \{$/gm)].map(m => m[1])).sort();
async function pages(cases, dom, ...only) {
  const r = await run([path.join(ROOT, 'tests/pages/pages.js'), path.join(ROOT, 'runtime/ui'), file, ...only], { bin: process.execPath, env: { LYN_TEST_DOM: dom }, timeout: 300000 });
  const seen = [];
  for (const line of r.out.split('\n').filter(Boolean)) {
    let c; try { c = JSON.parse(line); } catch { check(false, `${dom}: a case per line`, line.slice(0, 1000)); continue; }
    seen.push(c.name);
    check(c.ok, `${dom}: ${c.name}`, String(c.message).slice(0, 1500));
  }
  same(seen.sort(), cases, `${dom}: every case ran`);
}
const activity = casesOf('activity.js');
check(activity.length > 10, 'the cases are found');
await pages([...casesOf('pages.js', 'access.js'), ...activity].sort(), './dom.js');
if (fs.existsSync(path.join(ROOT, 'tests/pages/node_modules/jsdom'))) await pages(activity, './jsdom.js', 'activity');
else if (process.env.CI) check(false, 'CI has jsdom: npm ci --ignore-scripts in tests/pages');
else console.log('  no jsdom here (npm ci --ignore-scripts in tests/pages): the cases of activity.js ran in dom.js only');
done('The shared pages in use');
