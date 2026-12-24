// An app from v0.3.1 with its database, as that version left them, at the first start of this one: accounts, roles, sessions,
// jobs and migrations are what they were.   node tests/test_upgrade.mjs
import { createHash, createHmac } from 'node:crypto';
import path from 'node:path';
import { app, ask, check, done, rpc, run, same, serve, sleep, PORT } from './lib.mjs';

const KEY = '0123456789abcdef0123456789abcdef0123456789abcdef', now = Math.floor(Date.now() / 1000);
const SID = { ada: 'a1'.repeat(32), bo: 'b0'.repeat(32), cart: 'c4'.repeat(32), late: '1a'.repeat(32) };
const row = (name, user, data, born = now - 3600) => `('${createHash('sha256').update(SID[name]).digest('hex')}', '${user?.id ?? ''}', '${JSON.stringify({ _sid: SID[name], _csrf: 'cc'.repeat(24), _born: born, ...(user && { _user: user, _by: 'login', _pwm: PWM[user.id] }), ...data })}', ${born}, ${Math.max(born, now - 3600)})`;
const PWM = { 1: '2d711642b726b044', 2: 'a1fce4363854ff88' }; // what v0.3.1 noted about the password hashes x and y
/** The cookie as v0.3.1 signed it */
const cookie = name => {
  const says = Buffer.from(JSON.stringify({ _sid: SID[name], _exp: now + 6 * 86400 })).toString('base64url');
  return `lyn_session=${says}.${createHmac('sha256', KEY).update(`lyn-session:lyn_session:${says}`).digest('base64url')}`;
};
const ADA = { id: 1, name: 'Ada', email: 'ada@example.com', role: 'member' }, BO = { id: 2, name: 'Bo', email: 'bo@example.com', role: 'admin' };

/* The tables are the output of ".dump" for a database that v0.3.1 made; the rows are what its functions put there */
const OLD = `
CREATE TABLE lyn_sessions (id TEXT PRIMARY KEY, user_id TEXT NOT NULL DEFAULT '', data TEXT NOT NULL, born INTEGER NOT NULL, seen INTEGER NOT NULL);
CREATE TABLE lyn_roles (name TEXT PRIMARY KEY, description TEXT DEFAULT '');
CREATE TABLE lyn_permission_groups (name TEXT PRIMARY KEY, description TEXT DEFAULT '');
CREATE TABLE lyn_permissions (name TEXT PRIMARY KEY, group_name TEXT DEFAULT 'general', description TEXT DEFAULT '');
CREATE TABLE lyn_role_permissions (role_name TEXT NOT NULL, permission_name TEXT NOT NULL, effect TEXT NOT NULL DEFAULT 'allow', PRIMARY KEY (role_name, permission_name));
CREATE TABLE lyn_user_roles (user_id TEXT NOT NULL, role_name TEXT NOT NULL, PRIMARY KEY (user_id, role_name));
CREATE TABLE lyn_user_permissions (user_id TEXT NOT NULL, permission_name TEXT NOT NULL, effect TEXT NOT NULL DEFAULT 'allow', PRIMARY KEY (user_id, permission_name));
CREATE TABLE lyn_rbac_groups (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, slug TEXT NOT NULL UNIQUE, description TEXT NOT NULL DEFAULT '');
CREATE TABLE lyn_rbac_group_roles (group_id INTEGER NOT NULL, role_name TEXT NOT NULL, PRIMARY KEY (group_id, role_name));
CREATE TABLE lyn_rbac_group_members (group_id INTEGER NOT NULL, user_id TEXT NOT NULL, PRIMARY KEY (group_id, user_id));
CREATE TABLE lyn_permission_audit (id INTEGER PRIMARY KEY AUTOINCREMENT, actor TEXT, action TEXT, target TEXT, detail TEXT, created_at TEXT DEFAULT (datetime('now')));
CREATE TABLE lyn_jobs (id INTEGER PRIMARY KEY AUTOINCREMENT,type TEXT NOT NULL,payload TEXT NOT NULL,status TEXT NOT NULL DEFAULT 'pending',priority INTEGER NOT NULL DEFAULT 0,unique_key TEXT,owner_id TEXT DEFAULT '',attempts INTEGER NOT NULL DEFAULT 0,max_attempts INTEGER NOT NULL DEFAULT 3,progress INTEGER NOT NULL DEFAULT 0,progress_msg TEXT DEFAULT '',result TEXT DEFAULT '',last_error TEXT DEFAULT '',lease TEXT DEFAULT '',lease_until INTEGER NOT NULL DEFAULT 0,available_at INTEGER NOT NULL,created_at INTEGER NOT NULL,updated_at INTEGER NOT NULL);
CREATE INDEX lyn_sessions_user ON lyn_sessions(user_id);
CREATE UNIQUE INDEX lyn_jobs_unique ON lyn_jobs(unique_key) WHERE unique_key IS NOT NULL AND status IN ('pending','running');
CREATE TABLE _lyn_migrations (id TEXT PRIMARY KEY, batch INTEGER NOT NULL, applied_at TEXT NOT NULL);
CREATE TABLE notes (id INTEGER PRIMARY KEY, text TEXT);
CREATE TABLE users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password_hash TEXT);
CREATE TABLE done (what TEXT);
INSERT INTO _lyn_migrations VALUES ('001_notes.sql', 1, '2026-12-23 17:25:35');
INSERT INTO notes VALUES (1, 'kept');
INSERT INTO users VALUES (1,'Ada','ada@example.com','member','x'), (2,'Bo','bo@example.com','admin','y'), (3,'Cy','cy@example.com','member','z');
INSERT INTO lyn_roles VALUES ('editor','Writes'), ('boss','All');
INSERT INTO lyn_permissions VALUES ('notes.write','general',''), ('notes.erase','general','');
INSERT INTO lyn_role_permissions VALUES ('editor','notes.write','allow'), ('boss','notes.write','allow'), ('boss','notes.erase','allow');
INSERT INTO lyn_user_roles VALUES ('1','editor'), ('3','boss');
INSERT INTO lyn_user_permissions VALUES ('2','notes.erase','allow'), ('3','notes.erase','deny');
INSERT INTO lyn_rbac_groups (name, slug) VALUES ('Desk','desk');
INSERT INTO lyn_rbac_group_roles VALUES (1,'editor');
INSERT INTO lyn_rbac_group_members VALUES (1,'2');
INSERT INTO lyn_permission_audit (actor, action, target, detail) VALUES ('system','define_role','editor','Writes');
INSERT INTO lyn_jobs (type, payload, status, owner_id, attempts, last_error, lease, lease_until, unique_key, available_at, created_at, updated_at) VALUES
  ('letter', '{"to":"Ann"}', 'pending', '1', 0, '', '', 0, 'ann', ${now}, ${now}, ${now}),
  ('letter', '{"to":"Ben"}', 'running', '', 1, '', 'gone', ${now - 60}, NULL, ${now - 400}, ${now - 400}, ${now - 400}),
  ('letter', '{"to":"Cat"}', 'completed', '', 1, '', '', 0, NULL, ${now}, ${now}, ${now}),
  ('letter', '{"to":"Dan"}', 'dead', '1', 3, 'no answer from smtp://shop:hunter2secret@mail.example', '', 0, NULL, ${now}, ${now}, ${now});
INSERT INTO lyn_sessions VALUES ${row('ada', ADA)}, ${row('bo', BO)}, ${row('cart', null, { cart: 'two teas' })}, ${row('late', ADA, {}, now - 8 * 86400)};
`;
const files = {
  '.env': `APP_ENV=production\nAPP_KEY=${KEY}\n`,
  'migrations/001_notes.sql': 'CREATE TABLE notes (id INTEGER PRIMARY KEY, text TEXT);\n',
  'migrations/002_colour.sql': 'ALTER TABLE notes ADD COLUMN colour TEXT;\n',
  'bootstrap.c': `#include "lyn.h"
void lyn_app_bootstrap(LynApp *app) {
    lyn_perms_define_role(app->perms, "editor", "Writes");
    lyn_perms_grant_role(app->perms, "editor", "notes.write");
    lyn_perms_define_role(app->perms, "boss", "All");
    lyn_perms_grant_role(app->perms, "boss", "notes.erase");
    /* what an app could call before, as the examples of v0.3.1 did for a worker of their own */
    LynVal *none = lyn_queue_pop(NULL, 60);
    if (!lyn_queue_progress(&app->queue, 99, "x", 5, "m") && !lyn_queue_complete(&app->queue, 99, "x", none) && !lyn_queue_fail(&app->queue, 99, "x", "why")) db_exec("INSERT INTO done VALUES ('old calls')", NULL);
    db_exec("DELETE FROM done WHERE what = 'old calls'", NULL);
}\n`,
  'ui/pages/index.lync': `#include "lyn.h"
// @Endpoint("GET", "/me")
LynVal *me(void) {
    LynVal *o = lyn_obj(), *cart = session_get("cart");
    lyn_obj_set_str(o, "name", lyn_obj_get_str(auth_user(), "name", ""));
    lyn_obj_set_bool(o, "writes", is_allowed("notes.write"));
    lyn_obj_set_bool(o, "erases", is_allowed("notes.erase"));
    lyn_obj_set_str(o, "cart", lyn_as_str(cart, ""));
    return o;
}
// @Endpoint("GET", "/job/{id}")
LynVal *job(void) { return queue_get(atoll(req_param("id"))); }
// @Endpoint("GET", "/again")
LynVal *again(void) { return lyn_int(lyn_queue_push(&lyn_cur_rc()->app->queue, "letter", lyn_obj(), 0, 0, "ann", "", 3)); }
// @Job("letter")
LynVal *letter(const LynVal *payload, int64_t job_id, const char *lease) {
    (void)job_id; (void)lease;
    db_exec("INSERT INTO done VALUES (?)", lyn_arr1(lyn_str(lyn_obj_get_str(payload, "to", "nobody"))));
    return lyn_str("sent");
}
LynNode Index(void) { return <p>shop</p>; }
`,
};
const dir = app('upgrade', { ...files, 'data/.keep': '' }, { database: 'data/app.sqlite', auth: { table: 'users' } });
const file = path.join(dir, 'data/app.sqlite'), sql = async q => { const r = await run(['-batch', file, '.timeout 5000', q], { bin: 'sqlite3' }); return r.out.trim(); };
same(await sql(`PRAGMA journal_mode = WAL; BEGIN; ${OLD} COMMIT;`), 'wal', 'a database as v0.3.1 leaves it');
const FACTS = "SELECT (SELECT group_concat(name || role) FROM users), (SELECT group_concat(user_id || role_name) FROM lyn_user_roles), (SELECT group_concat(user_id || permission_name || effect) FROM lyn_user_permissions), (SELECT group_concat(role_name || permission_name || effect) FROM (SELECT * FROM lyn_role_permissions ORDER BY 1, 2)), (SELECT group_concat(group_id || user_id) FROM lyn_rbac_group_members), (SELECT group_concat(text) FROM notes)";
const facts = await sql(FACTS);

const migrated = await run(['migrate', dir]);
same([migrated.code, /001_notes/.test(migrated.out), /002_colour/.test(migrated.out)], [0, false, true], `a migration that ran doesn't run again, the new one does: ${migrated.out}`);
const as = async (s, who) => (await ask(s, '/me', { headers: who ? { Cookie: cookie(who) } : {} })).json;
for (const start of ['first', 'second']) {
  const s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
  try {
    same([(await as(s, 'ada')), (await as(s, 'bo')), (await as(s, 'cart'))], [{ name: 'Ada', writes: true, erases: false, cart: '' }, { name: 'Bo', writes: true, erases: true, cart: '' }, { name: '', writes: false, erases: false, cart: 'two teas' }], `at the ${start} start who was signed in is, with what each may do, also through a group`);
    same([(await as(s, 'late')).name, (await as(s, '')).name], ['', ''], 'a session that is over stays over');
    same(await sql(FACTS), facts, 'accounts, roles, permissions, groups and rows are what they were');
    const broken = await ask(s, '/job/4', { headers: { Cookie: cookie('ada') } });
    same([broken.json.status, broken.json.last_error, broken.text.includes('hunter2secret')], ['dead', 'The job failed', false], 'what an old job failed with is no longer for its page');
    same(await sql('SELECT failure FROM lyn_jobs WHERE id = 4'), 'no answer from smtp://shop:hunter2secret@mail.example', 'but kept for Studio');
    if (start === 'first') same((await ask(s, '/again')).json, 1, 'a job with a name that waits already is that one');
    check(!/no such column|duplicate column|SQL:/.test(s.log), 'no statement failed', s.log);
  } finally { await s.stop(); }
}
same(await sql("SELECT count(*) FROM pragma_table_info('lyn_jobs') WHERE name = 'failure'"), '1', 'the new column is there once');
const s = await serve(dir, PORT);
try {
  for (let i = 0; i < 200 && (await sql('SELECT COUNT(*) FROM done')) !== '2'; i++) await sleep(50);
  await sleep(300);
  same(await sql('SELECT group_concat(what) FROM (SELECT * FROM done ORDER BY what)'), 'Ann,Ben', 'the job that waited and the one whose worker is gone are done, each once');
  same(await sql('SELECT group_concat(status) FROM (SELECT * FROM lyn_jobs ORDER BY id)'), 'completed,completed,completed,dead', 'the others stay as they are');
} finally { await s.stop(); }
done('Upgrade');
