// `lync check` names every mistake with its file and line, and says nothing about what is right.
// node tests/test_check.mjs
import { app, check, done, page, run } from './lib.mjs';

const H = '#include "lyn.h"\n';
const N = '    LynVal *n = state(1);\n';
const P = (body, above = '', notes = '') => page('Index', N + body, H + above, notes);
// [file, what the message has to say]. In P the body starts on line 5 (4 is the state), plus the lines above it.
const wrong = {
  'an unknown name in markup': [P('    return <p>{missing}</p>;'), /:5: .*missing/],
  'an unknown name in a handler': [P('    return <p onClick={() => { missing = 1; }}>x</p>;'), /:5: There is no missing here/],
  'an unknown name in C': [P('    int a = missing + 1; (void)a;\n    return <p>x</p>;'), /:5: .*missing/],
  'an unknown function in C': [P('    nothere(1);\n    return <p>x</p>;'), /:5: .*nothere/],
  'an unknown function in markup': [P('    return <p>{nothere(1)}</p>;'), /:5: .*nothere/],
  'an unknown function in a handler': [P('    return <p onClick={() => { nothere(); }}>x</p>;'), /:5: There is no function nothere/],
  'an unknown method': [P('    return <p>{n.toUperCase()}</p>;'), /:5: .*toUpperCase/],
  'an unknown component': [P('    return <Nope />;'), /:5: There is no component Nope/],
  'a tag that is not closed': [P('    return (<p><b>x</p>);'), /:5: /],
  'an attribute that is not closed': [P('    return (<p class="x>x</p>);'), /:5: /],
  'C the compiler refuses': [P('    int x = 1 + ;\n    return <p>x</p>;'), /:5: /],
  'a missing ;': [P('    int x = 1\n    return <p>x</p>;'), /:[56]: /],
  'a misspelled guard': [P('    return <p>x</p>;', '', '// @Permision("a")\n'), /:3: There is no annotation @Permision\. Did you mean @Permission/],
  'a permission nobody has': [P('    return <p>x</p>;', '', '// @Permission("a.b")\n'), /:3: No role has the permission "a\.b"/],
  'a permission nobody has, in C': [P('    if (is_allowed("c.d")) return NULL;\n    return <p>x</p>;'), /:5: No role has the permission "c\.d"/],
  'two components with one name': [P('    return <p>x</p>;', 'LynNode Two(void) { return <p>1</p>; }\nLynNode Two(void) { return <p>2</p>; }\n'), /:3: There is already a Two/],
  'two functions with one name': [P('    return <p>x</p>;', 'static int two(void) { return 1; }\nstatic int two(void) { return 2; }\n'), /:3: .*two/],
  'a function without a guard': [P('    return <p onClick={() => save()}>x</p>;', 'LynVal *save(void) { return lyn_int(1); }\n'), /:6: save can't be called from the browser\. Above it, say who may: \/\/ @Public/],
  'a function of C': [P('    return <p onClick={() => { strlen("x"); }}>x</p>;'), /:5: strlen\(\) runs on the server only/],
  'a result without await': [P('    return <p onClick={() => { n = save(); }}>x</p>;', '// @Public\nLynVal *save(void) { return lyn_int(1); }\n'), /:7: .*write await save/],
  'too few values': [P('    return <p onClick={() => { save(1); }}>x</p>;', '// @Public\nLynVal *save(int a, int b) { return lyn_int(a + b); }\n'), /:7: save takes 2 values, and here is 1/],
  'a value of C that a handler changes': [P('    int c = 0;\n    return <p onClick={() => { c = 1; }}>{c}</p>;'), /:6: c can't change in the browser.*LynVal \*c = state/],
  'state that C changes': [P('    n = lyn_int(2);\n    return <p>{n}</p>;'), /:5: n is state/],
  'a loop over state': [P('    int sum = 0;\n    for (int i = 0; i < lyn_as_int(n, 0); i++) sum += i;\n    return <p>{sum}</p>;'), /:7: sum gets its value in a loop from n.*line 6/],
  'a loop under a condition on state': [P('    int sum = 0;\n    if (n > 1) { for (int i = 0; i < 3; i++) sum += i; }\n    return <p>{sum}</p>;'), /:7: sum gets its value under a condition that changes in the browser/],
  'a switch on state': [P('    const char *t = "";\n    switch (lyn_as_int(n, 0)) { case 1: t = "one"; break; default: t = "more"; }\n    return <p>{t}</p>;'), /:7: t gets its value/],
  'a return in a switch on state': [P('    switch (lyn_as_int(n, 0)) { case 1: return <p>one</p>; default: return <p>more</p>; }'), /:5: /],
  'a return in a loop over state': [P('    for (int i = 0; i < lyn_as_int(n, 0); i++) return <p>one</p>;\n    return <p>none</p>;'), /:5: /],
  'a function of C on state': [P('    const char *t = lyn_fmt("%s", getenv(lyn_as_str(n, "")));\n    return <p>{t}</p>;'), /:6: .*getenv\(\) runs on the server only.*line 5/],
  'bits of state': [P('    int t = lyn_as_int(n, 0) << 2;\n    return <p>{t}</p>;'), /:6: .*<< works on the bits.*line 5/],
  'a component in what the browser draws': [P('    return <div>{n > 1 ? <One /> : null}</div>;', 'LynNode One(void) { return <p>1</p>; }\n'), /:6: <One> is a component/],
  'a handler that is a value': [P('    return <p onClick={n}>x</p>;'), /:5: onClick needs a function/],
  'a handler for a component': [P('    return <One onClick={() => { n = 1; }} />;', 'LynNode One(void) { return <p>1</p>; }\n'), /:6: .*can't be given a function/],
  'a change in markup': [P('    return <p>{n = 2}</p>;'), /:5: Markup shows values/],
  'a regular expression in markup': [P('    return <p>{n.replace(/a/, "b")}</p>;'), /:5: /],
  'an address that runs as code': [P('    return <a href="javascript:alert(1)">x</a>;'), /:5: href can't go to this address/],
  'text of a script from a value': [P('    return <script>{n}</script>;'), /:5: In <script>/],
  'state that is not a LynVal *': [page('Index', '    int n = state(1);\n    return <p>{n}</p>;', H), /:4: .*LynVal \*n = state/],
  'state inside an expression': [page('Index', '    LynVal *n = lyn_clone(state(1));\n    return <p>{n}</p>;', H), /:4: /],
  'state in a condition': [P('    if (1) { LynVal *m = state(2); return <p>{m}</p>; }\n    return <p>{n}</p>;'), null],
  'a job that does not exist': [P('    queue_push("nojob", lyn_obj(), 0, "");\n    return <p>{n}</p>;'), null],
  'the same @Route twice': [P('    return <p>x</p>;', '// @Route("/x")\nLynNode A(void) { return <p>a</p>; }\n// @Route("/x")\nLynNode B(void) { return <p>b</p>; }\n'), /:\d: .*\/x/],
  'a @Use that names nothing': ['// @Namespace("shop")\n// @Use("nowhere.Thing")\n' + P('    return <p>x</p>;'), /:2: .*nowhere/],
  'a wrong @RateLimit': [P('    return <p>x</p>;', '', '// @RateLimit(5)\n'), /:3: @RateLimit/],
};
const files = {}, c = {};
Object.entries(wrong).forEach(([what, [text, message]], i) => { if (message) files[`ui/pages/p${i}.lync`] = text.replace('Index', `P${i}`); });
const first = await run(['check', app('check-all', files)]);
const left = {};
const says = (out, i, message) => out.split('\n').some(l => l.includes(`/p${i}.lync:`) && message.test(l.slice(l.indexOf(`/p${i}.lync`) + 6 + String(i).length)));
Object.entries(wrong).forEach(([what, [text, message]], i) => { if (message && !first.out.includes(`/p${i}.lync:`)) left[what] = i; });
// What only the C compiler can see comes when the rest is right
for (const [, i] of Object.entries(left)) c[`ui/pages/p${i}.lync`] = files[`ui/pages/p${i}.lync`];
const second = Object.keys(c).length ? await run(['check', app('check-c', c)]) : { out: '', code: 1 };
check(first.code === 1 && second.code === 1, 'mistakes end with 1');
Object.entries(wrong).forEach(([what, [, message]], i) => { if (message) { const own = [first.out, second.out].join('\n').split('\n').filter(l => l.includes(`/p${i}.lync:`)).join('\n'); check(says(first.out, i, message) || says(second.out, i, message), `reports ${what}`, own || 'nothing'); if (process.env.SHOW) console.log(`${what.padEnd(44)} ${own.replace(/^.*\.lync:/gm, '')}`); } });
check(!/\.lyn-cache|gen\//.test(first.out + second.out), 'no message names a generated file', (first.out + second.out).split('\n').filter(l => /\.lyn-cache/.test(l)).slice(0, 3));

// ---- What is right ----
const right = {
  'ui/pages/index.lync': P('    return <p onClick={() => { n = n + 1; }}>{n}</p>;'),
  'ui/pages/below.lync': page('Below', '    LynVal *list = live("list", list_of(2), "list_of_all");\n    return <p>{list.length}</p>;', H) + '// @Public\nLynVal *list_of_all(void) { return list_of(3); }\nLynVal *list_of(int n) { LynVal *l = lyn_arr(); while (n-- > 0) lyn_arr_push(l, lyn_int(n)); return l; }\n',
  'ui/shop/a.lync': '// @Namespace("shop.a")\n' + page('Card', '    return <p>shop</p>;', H),
  'ui/shop/b.lync': '// @Namespace("shop.b")\n' + page('Card', '    return <p>other</p>;', H),
  'ui/pages/use.lync': '// @Namespace("pages.use")\n// @Use("shop.a.Card")\n' + page('Use', '    return <div><Card /></div>;', H),
  'ui/pages/words.lync': P('    /* a { and a " and <p> in a comment */\n    const char *t = "a < b && c > d \\" {"; char q = \'"\'; int less = 1 < 2; (void)q; (void)less;\n    return <p title="it\'s {fine}">{t} it\'s 5 &gt; 4 {"{"}</p>;').replace('Index', 'Words'),
  'ui/pages/plain.lync': P('    int sum = 0;\n    for (int i = 0; i < 4; i++) { if (i == 2) continue; sum += i; }\n    switch (sum) { case 4: sum = 5; break; default: break; }\n    return <p onClick={() => { n = n + 1; }}>{sum} {n}</p>;').replace('Index', 'Plain'),
};
const dir = app('check-right', right);
const ok = await run(['check', dir]);
check(ok.code === 0 && ok.out.startsWith('OK'), 'and nothing about what is right', ok.out);
const kit = [...(await run(['ui:list'])).out.matchAll(/^ +([A-Z]\w+)/gm)].map(x => x[1]);
check(kit.length >= 6, 'the kit has components', kit);
for (const name of kit) { const r = await run(['ui:add', name, dir]); check(r.code === 0, `ui:add ${name}`, r.out); }
const all = await run(['check', dir]);
check(all.code === 0, 'the whole kit compiles', all.out);
check((await run(['ui:add', kit[0] || 'x', dir])).code !== 0, 'ui:add leaves a file that exists alone');
// ---- app/boot.c: what it has runs, however it is written; without its function it is an error ----
const boot = text => app('check-boot', { 'ui/pages/index.lync': right['ui/pages/index.lync'], 'app/boot.c': `#include "lyn.h"\n#include <stdio.h>\n${text}\n` });
for (const [what, head] of Object.entries({ 'with LynApp *': '(LynApp *app)', 'with spaces': ' ( LynApp * app )', 'without a parameter': '(void)', 'over lines': '(\n    LynApp *app\n)\n' })) {
  const r = await run(['list', boot(`void lyn_app_bootstrap${head} { puts("STARTED"); }`)]);
  check(r.code === 0 && r.out.includes('STARTED'), `bootstrap ${what} runs`, r.out);
}
const none = await run(['check', boot('// void lyn_app_bootstrap(LynApp *app) { }\nvoid start(LynApp *app) { (void)app; }')]);
check(none.code === 1 && /app\/boot\.c:1: This file has no void lyn_app_bootstrap/.test(none.out), 'app/boot.c without its function is an error', none.out);
const shared = await run(['check', boot('int shared(int n) { return n + 1; }')]);
check(shared.code === 0, 'app/boot.c with functions for the pages only is fine', shared.out);
const typo = await run(['check', boot('void lyn_bootstrap(void) { }')]);
check(typo.code === 1 && /has no void lyn_app_bootstrap/.test(typo.out), 'a name that is almost right is an error', typo.out);
// ---- what the other commands print ----
const listed = app('check-list', { 'ui/pages/index.lync': right['ui/pages/index.lync'], 'ui/pages/post/[id].lync': `${H}LynNode Post(LynVal *props) { return <p>{props.id}</p>; }\n`, 'ui/api.lync': `${H}
// @Endpoint("GET", "/api/time")
LynVal *time_now(void) { return lyn_int(1); }
// @Endpoint("POST", "/api/pay")
LynVal *pay(void) { return lyn_int(1); }
// @Admin(title="Rebuild", group="Tools")
// @Auth("admin")
LynVal *rebuild(void) { return lyn_int(1); }
` });
const list = await run(['list', listed]), found = JSON.parse((await run(['list', listed, '--json'])).out);
check(list.code === 0 && /\/post\/\[id\]|\/post\/:id/.test(list.out) && /GET +\/api\/time +\S*time_now/.test(list.out) && /POST +\/api\/pay +\S*pay/.test(list.out) && /Tools: Rebuild \(/.test(list.out), 'list names pages, endpoints and what is in the console', list.out);
check(found.endpoints.length === 2 && found.routes.length === 2 && found.admin.length === 1, 'and the same as JSON', JSON.stringify(found).slice(0, 600));
const keys = [await run(['service:keygen']), await run(['service:keygen'])].map(r => Object.fromEntries(r.out.trim().split('\n').map(l => l.split(/=(.*)/s))));
check(keys.every(k => Buffer.from(k.ED25519_PUBLIC_KEY, 'base64url').length === 32 && Buffer.from(k.ED25519_SECRET_KEY, 'base64url').length === 64 && /^[0-9a-f]{64}$/.test(k.SERVICE_HMAC_SECRET)) && keys[0].SERVICE_HMAC_SECRET !== keys[1].SERVICE_HMAC_SECRET, 'service:keygen makes new keys each time', JSON.stringify(keys));
const unknown = await run(['serv', listed]), said = await run(['compile', `${listed}/ui/api.lync`]), not = await run(['compile', `${listed}/nothing.lync`]);
check(unknown.code === 1 && /Unknown command serv\. See: lync help/.test(unknown.out + (unknown.err || '')), 'a command that is none', unknown.out);
check(said.code === 0 && /=== C ===/.test(said.out) && not.code === 1, 'compile shows what a file becomes, or fails', said.out.slice(0, 200) + not.out);
done('Check');
