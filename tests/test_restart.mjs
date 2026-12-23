// What must not be lost or done twice: live events when the server starts again, and jobs while a request has a
// transaction open.   node tests/test_restart.mjs
import fs from 'node:fs';
import path from 'node:path';
import { app, ask, check, done, run, same, serve, sleep, PORT } from './lib.mjs';

const H = '#include "lyn.h"\n#include <unistd.h>\n';
const dir = app('restart', {
  'app/boot.c': `${H}void lyn_app_bootstrap(LynApp *app) {
    (void)app;
    live_allow("news", "public");
    live_allow("other", "public");
    db_exec("CREATE TABLE IF NOT EXISTS notes (id INTEGER PRIMARY KEY, text TEXT)", NULL);
}\n`,
  'ui/pages/index.lync': `${H}
// @Endpoint("GET", "/tell")
LynVal *tell(void) { live_emit("news", lyn_json("{\\"n\\": 1}")); return lyn_str("ok"); }
// @Public
LynVal *read_it(void) { return lyn_str("read"); }
static LynVal *changed_meanwhile(void) { live_emit("news", lyn_p(lyn_int(7))); return lyn_p(lyn_str("old")); }
LynNode Index(void) {
    LynVal *v = live("news", changed_meanwhile(), "read_it");
    return <p>{v}</p>;
}
`,
  'ui/work.lync': `${H}#include <stdio.h>
#include <stdlib.h>
// @Job("count")
LynVal *count(LynReqCtx *rc, const LynVal *payload, int64_t id, const char *lease) {
    (void)rc; (void)id; (void)lease;
    FILE *f = fopen(getenv("EFFECTS"), "a");
    if (f) { fprintf(f, "%lld\\n", (long long)lyn_obj_get_int(payload, "n", 0)); fclose(f); }
    return lyn_str("done");
}
// @Job("sync")
LynVal *sync_all(LynReqCtx *rc, const LynVal *payload, int64_t id, const char *lease) { (void)rc; (void)payload; (void)id; (void)lease; lyn_throw(500, "no answer from redis://app:hunter2secret@cache.example"); return NULL; }
// @Job("import")
LynVal *import(LynReqCtx *rc, const LynVal *payload, int64_t id, const char *lease) { (void)rc; (void)payload; (void)id; (void)lease; lyn_throw(422, "Line 7 has no price"); return NULL; }
// @Endpoint("GET", "/add/{type}")
LynVal *add(void) { return lyn_int(queue_push(req_param("type"), lyn_p(lyn_obj()), 0, "")); }
// @Endpoint("GET", "/job/{id}")
LynVal *job(void) { return queue_get(atoll(req_param("id"))); }
// @Endpoint("GET", "/queue/{n}")
LynVal *queue_it(void) { LynVal *p = lyn_p(lyn_obj()); lyn_obj_set_int(p, "n", atoi(req_param("n"))); return lyn_int(queue_push("count", p, 0, "")); }
// Has a transaction open for a while, and takes it back
// @Endpoint("GET", "/hold")
LynVal *hold(void) {
    db_begin();
    db_exec("INSERT INTO notes (text) VALUES ('never kept')", NULL);
    usleep(600000);
    db_rollback();
    return lyn_str("undone");
}
`,
});
const news = async (s, since, channels = 'news') => (await ask(s, `/_lyn/live?channels=${channels}&since=${since}`)).json;

/* ---------------- live events ---------------- */
let s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } }), before;
try {
  const html = (await ask(s, '/')).text, from = Number(/"cursor":(\d+)/.exec(html)?.[1]);
  const missed = await news(s, from);
  check(from > 1.7e12, 'a page starts with a number that is the clock\'s', String(from));
  same(missed.events.map(e => e.payload), [7], 'what changes while the page\'s first value is read arrives at the page');
  for (let i = 0; i < 5; i++) await ask(s, '/tell');
  before = (await news(s, missed.cursor)).cursor;
  same([(await news(s, missed.cursor)).events.length, (await news(s, before)).events], [5, []], 'five events, each once');
} finally { await s.stop(); }
s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
try {
  const again = await news(s, before, 'news,other');
  same(again.events.map(e => [e.channel, e.payload]), [['news', null], ['other', null]], 'after a restart a page that was open reads its values again, once: something may have been missed');
  check(again.cursor > before && again.events.every(e => e.cursor <= again.cursor), 'the numbers go on', `${before} ${again.cursor}`);
  same((await news(s, again.cursor)).events, [], 'only once');
  await ask(s, '/tell');
  const next = await news(s, again.cursor);
  same([next.events.map(e => e.payload), next.cursor > again.cursor], [[{ n: 1 }], true], 'and hears the next event');
  same((await news(s, 0)).events.map(e => e.payload), [{ n: 1 }], 'who says no number gets what there is');
  const ahead = next.cursor + 60000; // the clock was set back
  same((await news(s, ahead)).events.map(e => [e.channel, e.payload]).at(0), ['news', null], 'a number that doesn\'t exist yet: the page reads again');
} finally { await s.stop(); }

/* ---------------- a job while a request has a transaction open ---------------- */
s = await serve(dir, PORT, { env: { EFFECTS: path.join(dir, 'effects.txt') } });
try {
  const jobs = 6, effects = () => { try { return fs.readFileSync(path.join(dir, 'effects.txt'), 'utf8').trim().split('\n'); } catch { return []; } };
  for (let n = 1; n <= jobs; n++) {
    await ask(s, `/queue/${n}`);
    same((await ask(s, '/hold')).json, 'undone', `a request that takes its transaction back (${n})`);
  }
  for (let i = 0; i < 200 && new Set(effects()).size < jobs; i++) await sleep(50);
  await sleep(600);
  same(effects().sort(), Array.from({ length: jobs }, (_, i) => String(i + 1)), 'each job is done once');
  const left = (await run(['-batch', path.join(dir, 'database/app.sqlite'), '.timeout 5000', "SELECT status || attempts, COUNT(*) FROM lyn_jobs GROUP BY 1; SELECT COUNT(*) FROM notes;"], { bin: 'sqlite3' })).out.trim();
  same(left, `completed1|${jobs}\n0`, 'at the first try, and nothing of the requests is there');
} finally { await s.stop(); }
/* ---------------- what a failed job tells, and whom; and one whose data can't be read ---------------- */
s = await serve(dir, PORT, { env: { EFFECTS: path.join(dir, 'effects.txt'), LYN_JOBS: 'off' } });
try {
  const lines = () => fs.readFileSync(path.join(dir, 'effects.txt'), 'utf8').trim().split('\n').length, before = lines();
  const file = path.join(dir, 'database/app.sqlite'), sql = async q => (await run(['-batch', file, '.timeout 5000', q], { bin: 'sqlite3' })).out.trim();
  const ids = {}, said = {}, reasons = {};
  for (const type of ['sync', 'import', 'nobody']) ids[type] = (await ask(s, `/add/${type}`)).json;
  for (const [name, text] of [['cut', '{"n": 9'], ['none', ''], ['two', '{"n": 9}{"n": 9}']]) { ids[name] = (await ask(s, '/queue/9')).json; await sql(`UPDATE lyn_jobs SET payload = '${text}' WHERE id = ${ids[name]}`); }
  ids.blob = (await ask(s, '/queue/9')).json;
  await sql(`UPDATE lyn_jobs SET payload = CAST('{"n": 9}' || char(0) || 'x' AS BLOB) WHERE id = ${ids.blob}`);
  ids.whole = (await ask(s, '/queue/9')).json;
  const worker = await run(['queue:work', dir, '--once'], { env: { EFFECTS: path.join(dir, 'effects.txt') } });
  const studio = (await ask(s, '/_lyn/studio/api/queue', { headers: { 'X-Lyn-Studio': '1' } })).json.jobs;
  for (const [name, id] of Object.entries(ids)) {
    const page = await ask(s, `/job/${id}`), row = studio.find(j => String(j.id) === String(id));
    said[name] = page.json.last_error;
    reasons[name] = row?.lastError ?? null;
    check(!/failure|"lease"|hunter2secret/.test(page.text), `${name}: a page gets nothing else about it`, page.text);
  }
  const CUT = "What was queued with this job can't be read: its payload isn't JSON", FAILED = 'The job failed';
  same(said, { sync: FAILED, import: 'Line 7 has no price', nobody: FAILED, cut: FAILED, none: FAILED, two: FAILED, blob: FAILED, whole: '' }, 'pages hear that it failed, and what was written for them');
  same(reasons, { sync: 'no answer from redis://\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022@cache.example', import: 'Line 7 has no price', nobody: 'No @Job handler for nobody', cut: CUT, none: CUT, two: CUT, blob: CUT, whole: null }, 'Studio says why');
  same(lines(), before + 1, 'only the job whose data is whole ran');
  same([worker.out.includes('no answer from redis:'), worker.out.includes('hunter2secret'), worker.out.includes(CUT)], [true, false, true], 'the terminal says why too, without the password', worker.out);
} finally { await s.stop(); }
done('Restarts and jobs');
