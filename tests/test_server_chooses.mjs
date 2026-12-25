// {may ? n : "no"}: which side is shown is for the server to say, and what it chose follows the state. Each form is drawn by the server for
// every n; then its button is pressed, and the page has to show each time what the server showed.   node tests/test_server_chooses.mjs
import { app, ask, check, chrome, done, run, same, serve, PORT } from './lib.mjs';

// may: a bool of the server, count: a number of it (0 or 2), word: a text of it, or nothing; n is state
const forms = [
  '{may ? n : "no"}', '{may ? "no" : n}', '{may && n}', '{may || n}', '{count && n}', '{count || n}', '{word ?? n}', '{word || n}',
  '{may ? n + 1 : n * 2}', '{may ? (count ? n : "none") : "no"}', '{may ? (n > 1 ? "many" : "few") : "no"}', '{may && (count ? n : "none")}',
  '{!may ? "no" : `${n} of ${count}`}', '{may ? n : <b>no</b>}', '{may ? <b>{n}</b> : n}', '{may && count > 1 && n}', '{(may ? n : 0) + 1}',
];
const dir = app('server-chooses', {
  'ui/pages/index.lync': `#include "lyn.h"
#include <string.h>
static const char *asked(const char *name) { const char *v = req_query(name); return v ? v : ""; }
LynNode Index(void) {
    const char *form = asked("form"), *from = asked("n"); bool yes = strcmp(asked("may"), "1") == 0; int start = from[0] - '0';
${forms.map((_, i) => `    if (strcmp(form, "${i}") == 0) return <Form${i} may={yes} start={start} />;\n`).join('')}    return <p>?</p>;
}
${forms.map((f, i) => `LynNode Form${i}(LynVal *props) {
    bool may = lyn_as_bool(lyn_obj_get(props, "may"), false);
    int count = may ? 2 : 0;
    const char *word = may ? "word" : NULL;
    LynVal *n = state(lyn_as_int(lyn_obj_get(props, "start"), 0));
    return <main><button onClick={() => { n++; }}>+</button><em>${f}</em></main>;
}
`).join('')}`,
});
const bad = await run(['check', dir]);
check(bad.code === 0, 'lync check', bad.out.slice(0, 3000));
const s = await serve(dir, PORT), browser = await chrome(PORT + 1, 'jsdom'), p = await browser?.page();
const seen = html => (/<em>([^]*?)<\/em>/.exec(html.replace(/<!--[^]*?-->/g, '')) || ['', `? ${html.slice(0, 300)}`])[1].replace(/ data-pe-[a-z]+="[^"]*"/g, '');
for (const [i, form] of forms.entries()) for (const may of [1, 0]) {
  const url = n => `/?form=${i}&may=${may}&n=${n}`, drawn = [];
  for (let n = 0; n < 4; n++) drawn.push(seen((await ask(s, url(n))).text));
  check(!drawn[0].startsWith('?'), `${form}, may=${may}: a page`, drawn[0]);
  if (!browser) continue;
  p.errors.length = 0;
  await p.go(`${s.base}${url(0)}`);
  const now = [];
  for (let n = 0; n < 4; n++) {
    if (n) await p.js(`document.querySelector('button').click()`);
    now.push(seen(await p.js(`document.querySelector('main').innerHTML`)));
  }
  same([now, p.errors], [drawn, []], `${form}, may=${may}: the page after 0 to 3 clicks`);
}
await browser?.close();
await s.stop();
done('what the server chooses');
