// State that the component body gives a value is computed: the same as a variable of C there.
// node tests/test_computed_state.mjs
import fs from 'node:fs';
import path from 'node:path';
import { TMP, app, ask, check, done, page, PORT, run, same, serve } from './lib.mjs';

const H = '#include "lyn.h"';
const END = '\n    return <section><p>{level}</p><button onClick={() => { count = count + 1; }}>{count}</button></section>;';
const index = (first, change) => page('Index', `    LynVal *count = state(0);\n    LynVal *level = ${first};\n    ${change}${END}`, H);
const file = path.join(TMP, 'computed.lync');
async function js(text) {
  fs.writeFileSync(file, text);
  const r = await run(['compile', file]);
  check(r.code === 0, 'compiles', r.out);
  return r.out.split('/* ========== JavaScript ========== */')[1] || r.out;
}

// ---- The browser code is that of a variable ----
const plain = (first, change) => index(first, change).replace('LynVal *level', 'const char *level');
for (const [what, change] of Object.entries({
  'if and else': 'if (count > 2) { level = "high"; } else { level = "low"; }',
  'its first value stays': 'if (count > 2) level = "high";',
})) {
  const computed = await js(index('state("low")', change));
  same(computed, await js(plain('"low"', change)), `${what}: the same browser code`);
  check(/function D\(/.test(computed) && !/\$s\.level/.test(computed), `${what}: the browser works it out`, computed);
}

// ---- Run in Node: what D gives for another count ----
const D = (await js(index('state("low")', 'if (count > 2) level = "high"; else level = "low";'))).match(/function D\([^]*?return \$d\}/)[0];
const level = count => new Function(`${D}; return D({ count: ${count} }, {}).level`)();
same([0, 2, 3, 1].map(level), ['low', 'low', 'high', 'low'], 'the value follows count');

// ---- Nothing in it follows state: the server works it out once ----
const fixed = await js(index('state("user")', 'if (is_dev()) level = "developer";'));
check(!/level|function D/.test(fixed), 'the browser knows nothing of it', fixed);

// ---- The page, and what stays on the server ----
const dir = app('computed', {
  'ui/pages/index.lync': page('Index', `    LynVal *count = state(lyn_int(atoi(req_query("n"))));
    LynVal *level = state("low");
    LynVal *note = state("none");
    LynVal *sum = state(1);
    LynVal *last = state(NULL);
    if (count > 2) { level = "high"; } else { level = "low"; }
    if (strcmp(req_query("who"), "boss") == 0) { note = "SECRET"; if (count > 5) note = "SECRET TOO"; }
    sum = sum + 4; sum += 2; sum *= 3; sum--;
    if (sum == 20) sum = twice(lyn_as_int(sum, 0));
    for (int i = 0; i < 3; i++) last = lyn_int(i);
    Page_title(sum);
    return <section><p>{level}|{note}|{sum}|{last}</p><button onClick={() => { count = count + 1; }}>{count}</button></section>;`,
    `${H}\n#include <stdlib.h>\n#include <string.h>\nint twice(int x) { return 2 * x; }`),
  'ui/pages/rows.lync': page('Rows', `    LynVal *count = state(0);
    LynVal *rows = state(lyn_arr());
    if (strcmp(req_query("who"), "boss") == 0) rows = lyn_json("[\\"SALARY\\"]");
    LynVal *n = state(0);
    n = count + rows.length_of;
    return <section>{rows.length}<button onClick={() => { count = count + 1; }}>{n}</button></section>;`, `${H}\n#include <string.h>`).replace('count + rows.length_of', 'count + lyn_arr_len(rows)'),
});
const server = await serve(dir, PORT);
try {
  const at = async q => (await ask(server, `/${q}`)).text;
  const shown = t => t.replace(/<!--.*?-->/g, '').match(/<p>(.*?)<\/p>/)?.[1];
  same(shown(await at('')), 'low|none|40|2', 'the server draws the values');
  same(shown(await at('?n=3')), 'high|none|40|2', 'the server draws the other branch');
  same(shown(await at('?n=3&who=boss')), 'high|SECRET|40|2', 'and what is for some only');
  check((await at('')).includes('<title>40'), 'Page_title takes it');
  check(/>1<|>1</.test((await at('rows?who=boss')).replace(/<!--.*?-->/g, '')) && !(await at('rows?who=boss')).includes('SALARY'), 'of a list only its length is sent');
} finally { await server.stop(); }
done('Computed state');
