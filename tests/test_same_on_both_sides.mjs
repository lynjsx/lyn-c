// What the server draws and what the browser draws must be the same HTML. The browser only touches what changed, so
// comparing after a click says nothing about the rest. Here the whole part goes away and comes back: two clicks on
// a toggle, and then every expression in it was worked out by the browser.   node tests/test_same_on_both_sides.mjs
import { app, ask, serve, chrome, check, same, done, page, PORT } from './lib.mjs';

// Names of state: see FIELDS
const EXPRESSIONS = [
  'text', 'empty', 'num', 'dec', 'neg', 'longest', 'json.name', 'json.missing', 'json.deep.x', 'json["name"]',
  'num + 1', 'num * dec', 'num / 3', '10 / 4', 'num - 100', '0.1 + 0.2', '7 % 4', '-num', '1 / 0', '-7 % 3', '2 ** 10',
  'text + "!"', 'num + " x " + dec', '"a" + empty + "b"', '`${num} of ${text}`', 'num + json.name', '"5" * 2', '"5" + 2', 'json.t + 1',
  'num === 7 ? "yes" : "no"', 'num == "7" ? "yes" : "no"', 'num !== 7 ? 1 : 2', 'text === "Tea & <b>cup</b>" ? "same" : "other"', 'empty === "" ? "empty" : "full"',
  'num > 3 && dec < 5 ? 1 : 2', 'num === 1 || num === 7 ? 1 : 2', '!(num === 7) ? 1 : 2', '!num ? 1 : 2', '"b" > "a" ? 1 : 2', '"10" < "9" ? 1 : 2', '10 < "9" ? 1 : 2',
  'num >= 7 && "and"', 'empty || "or"', 'json.missing ?? "none"', 'json.zero ?? "none"', 'json.zero || "none"', 'json.missing?.x ?? "none"',
  'json.t ? "t" : "f"', 'json.f ? "t" : "f"', 'json.nul ? "t" : "f"', 'json.t', 'json.f', 'json.nul', 'String(json.t)', 'String(json.nul)',
  'list.length', 'list.join("-")', 'list[1]', 'list[9]', 'list.map((x) => x * 2).join(",")', 'list.filter((x) => x > 2).length',
  'list.reduce((a, b) => a + b, 0)', 'list.includes(3) ? "in" : "out"', 'list.slice(1, 2).join(",")', 'list.slice(-1)', 'list.indexOf(2)', 'list.some((x) => x > 2) ? 1 : 0', 'list.every((x) => x > 2) ? 1 : 0', 'list.find((x) => x < 3)',
  '[...list].sort((a, b) => a - b).join(",")', '[...list].reverse().join(",")', 'list.concat([9]).join(",")', 'rows.map((r) => r.s).join("|")',
  'text.length', 'text.toUpperCase()', 'text.toLowerCase()', 'text.slice(0, 3)', 'text.includes("cup") ? 1 : 0', 'utf.toUpperCase()', 'utf.length', 'utf.slice(0, 2)', 'text.split(" ").length', 'text.replace("cup", "mug")', 'text.startsWith("Tea") ? 1 : 0', 'text.endsWith(">") ? 1 : 0', '" x ".trim()', '"7".padStart(3, "0")', '"ab".repeat(3)', 'empty.repeat(1e15).length', 'text.indexOf("&")', 'text.charAt(1)',
  'dec.toFixed(1)', '(2.005).toFixed(2)', '(1234.5).toFixed(0)', 'Math.round(2.5)', 'Math.round(-2.5)', 'Math.floor(-2.5)', 'Math.ceil(2.1)', 'Math.max(1, num)', 'Math.min(1, num)', 'Math.abs(neg)', 'Number("12.50")', 'Number("x")', 'Number("")', 'parseInt("12px", 10)', 'parseFloat("1.5kg")',
  'Object.keys(json).join(",")', 'Object.keys(order).join(",")', 'Object.values(order).join(",")', 'encodeURIComponent(text)', 'order["2"]', 'Object.keys(order).length',
  'fmtMoney(dec, "$")', 'fmtMoney(1234567.5, "€")', 'fmtMoney(-3, "$")', 'fmtPhp(1234.5)', '1234567890123', '0.000001', '0.0000001', '100000000 * 100000000', '1e21', 'big', 'big + 1', '1.0', '1.50',
  'num > 5 ? (dec > 5 ? "a" : "b") : "c"', 'typeof num', 'num === 7', '[1, [2, 3]]', '({a: 1}).a', '({[text]: num})[text]', 'Object.keys({...order, [num]: 1, ["x" + num]: 2}).join(",")', 'doubled(7)', 'shout("hey")', 'server', 'server + num', 'LIMIT', 'role',
  '"0x1F" * 1', '"0x" * 1', '"0xZ" * 1', '[5] * 2', '[] * 2', '[1, 2] * 2', 'json * 2', 'json.nul * 2', 'json.t * 2', 'list + "!"', 'list.concat([null, [4, 5]]) + "!"', 'json.deep + "!"', '"name" in json ? 1 : 0', '"nope" in json ? 1 : 0',
  '[1, [2, [3]]].flat().length', 'text.concat("!", num, null)', 'Math.sqrt(16)', 'Math.pow(2, 5)', 'Math.sign(neg)', 'Math.sign(0)', 'Math.trunc(neg)', 'Object.entries(json).length', 'Object.entries(order).map((e) => e[0] + e[1]).join(",")', 'list["1"]', 'list["x"]', 'json.t === true ? 1 : 0',
  '["b", "a", "B", "10", "9"].sort().join(",")', '["é", "z", "a"].sort().join(",")', '[10, 9, 1].sort().join(",")', '"Ünï Œž".toLowerCase()', '"ÿœž straße".toUpperCase()', '[] ? 1 : 2', 'json.missing?.x.y ?? "none"', 'dec ? 1 : 2', '"0" ? 1 : 2', 'NaN ? 1 : 2', '"\\u00e9\\x41\\t|"', '"\\u{1f375}".length',
  'text.indexOf("nope")', '"a,b,,c".split(",").length', '"abc".split("").join("-")', '"abc".charAt(1)', '"abc".charAt(9)', '"abc"[1]', '"abc".substring(2, 0)', '"ab".repeat(3)', '"a-b-a".replaceAll("a", "x")', 'num % 0', '5 / 0 - 5 / 0',
  'num > 5 ? server : "x"', 'json.tags.map((t) => "#" + t).join(" ")', 'rows[0].s', 'rows.length > 1 ? rows[1].n : 0', 'rows.filter((r) => r.n === 2).map((r) => r.n * 10)[0]',
];
const MARKUP = [
  '<p>{num}{" "}{text}</p>', '<p title={text} class={num === 7 ? "on" : "off"}>x</p>', '<p hidden={num === 7}>x</p>', '<p hidden={num === 8}>x</p>',
  '<input type="text" value={text} disabled={num > 100} required />', '<input type="checkbox" checked={num === 7} />', '<a href={url}>bad</a>', '<a href={"/x?q=" + encodeURIComponent(text)}>ok</a>',
  '<ul>{list.map((x, i) => (<li class={"n" + i}>{x}{i === 0 ? <b>first</b> : null}</li>))}</ul>', '<table><tbody>{rows.map((r) => (<tr key={r.n}><td>{r.n}</td><td>{r.s}</td></tr>))}</tbody></table>',
  '<p>{num === 7 && <u>seven</u>}</p>', '<p>{num === 7 ? <b>a</b> : <i>b</i>}</p>', '<p>a{null}b{""}c{false}{true}</p>', '<p>&amp; &lt; &copy; “x”</p>', '<><b>1</b><i>2</i></>', '<p style={"width:" + num + "px"}>w</p>',
  '<select value={pick}><option value="a">A</option><option value="b">B</option></select>', '<p data-n={num} aria-hidden={num === 7 ? "true" : "false"}>d</p>', '<textarea value={text}></textarea>',
  '<p>{/* a comment */}x</p>', '<img alt="" srcset={"/a.png?n=" + num + " 1x, /b.png 2x"} />', '<img alt="" srcset={"/a.png 1x,javascript:alert(" + num + ") 2x"} />', '<img alt="" srcset={num > 9 ? "/c.png" : "https://a.test/a.png"} />', '<p>{list}</p>', '<p>{server}</p>', '<p>{role === "admin" ? <b>{server}</b> : "no"}</p>',
];
const FIELDS = `    LynVal *show = state(1);
    LynVal *text = state("Tea & <b>cup</b>");
    LynVal *utf = state("ñandú café");
    LynVal *empty = state("");
    LynVal *num = state(7);
    LynVal *dec = state(2.50);
    LynVal *neg = state(-3.5);
    LynVal *longest = state(-12);
    LynVal *big = state(123456789012345LL);
    LynVal *url = state("javascript:alert(1)");
    LynVal *pick = state("b");
    LynVal *list = state(lyn_json("[3,1,2]"));
    LynVal *rows = state(lyn_json("[{\\"n\\":1,\\"s\\":\\"<a>\\"},{\\"n\\":2,\\"s\\":null}]"));
    LynVal *json = state(lyn_json("{\\"name\\":\\"Ada\\",\\"deep\\":{\\"x\\":4},\\"zero\\":0,\\"t\\":true,\\"f\\":false,\\"nul\\":null,\\"tags\\":[\\"a\\",\\"b\\"]}"));
    LynVal *order = state(lyn_json("{\\"b\\":1,\\"2\\":5,\\"1\\":3}"));
    const char *server = "from <C>";
    const char *role = "admin";`;
const ABOVE = `#include "lyn.h"
#define LIMIT 12
static int doubled(int n) { return n * 2; }
static const char *shout(const char *t) { return lyn_fmt("%s!", t); }
`;

// What a handler does, with every kind of statement: the same lines, run here, give what must come out
const STEPS = {
  while: 'let i = 0; while (i < 5) { i++; if (i === 2) continue; if (i === 4) break; out += i + ","; }',
  do: 'let i = 9; do { out += i; i -= 1; } while (i > 7); out += "end";',
  for: 'for (let i = 0; i < 3; i++) out += i * 2 + " ";',
  'for, two of them': 'for (let i = 0; i < 2; i++) { for (let j = i; j < 3; j++) { if (j === 1) continue; out += `${i}${j} `; } }',
  'for without a step': 'for (let i = 0; i < 3;) { i += 1; out += i; } for (let i = 5; ; i--) { if (i < 3) break; out += i; }',
  'for of': 'for (const x of [3, 1, 2]) { if (x === 1) continue; out += x; } for (let c of "añ") out += "[" + c + "]";',
  switch: 'for (const k of ["a", "b", "c", 4]) { switch (k) { case "a": out += "A"; break; case "b": out += "B"; case "c": out += "C"; break; default: out += "?"; } }',
  escapes: 'out = "\\t|\\r|\\b|\\f|\\v|\\x41|\\u00e9|\\u{1f375}|\\ud83c\\udf75|\\q|\\\\|\\\'|\\"|" + \'\\\'"\' + `\\`${1 + 1}\\${`;',
  'a line that goes on': 'out = "one \\\ntwo";',
  numbers: 'out = [0x1F, 1e3, .5, 0.1 + 0.2, 1.50].join();',
  'an object': 'const a = { b: [1, { c: 2 }] }; out = a.b[1].c + (a.x?.y ?? "no");',
};
const doStep = body => new Function(`let out = ""; ${body}; return out;`)();

// A condition on the state, in every form: the server draws it for ?n=0, 1, 2 and the browser gets there from n=0
const NEXT = '<button onClick={() => { n = n === 2 ? 0 : n + 1; }}>next</button>';
const VIEWS = {
  IfReturn: `if (n == 1) return <div><b>one</b>${NEXT}</div>;\n return <div><i>{n}</i>${NEXT}</div>;`,
  IfBraces: `if (lyn_as_int(n, 0) == 1) {\n return (<div><b>one</b>${NEXT}</div>);\n }\n return (<div><i>{n}</i>${NEXT}</div>);`,
  IfElse: `if (n > 0) { return <div><b>{n}</b>${NEXT}</div>; } else { return <p>none ${NEXT}</p>; }`,
  ElseIf: `if (n == 0) return <div>zero${NEXT}</div>; else if (n == 1) return <p>one${NEXT}</p>; else return <h3>two${NEXT}</h3>;`,
  Assigned: `const char *t = "small"; int d = lyn_as_int(n, 0) * 10; if (d > 5) t = "big"; return <div>{d} {t}${NEXT}</div>;`,
  AssignedElse: `const char *t; if (n > 1) { t = "big"; } else { t = "small"; } return <div class={t}>{t}${NEXT}</div>;`,
  Derived: `int64_t d = lyn_as_int(n, 0) * 10; if (d > 5) { return <div>{d}${NEXT}</div>; } return <p>low ${NEXT}</p>;`,
  Sum: `double sum = 1.5; if (n >= 1) sum += 2; if (n >= 2) { sum = sum * 2; } return <div>{sum}${NEXT}</div>;`,
  Flag: `bool ready = lyn_as_int(n, 0) == 1; bool not_ready = !ready; if (not_ready) return <p>wait${NEXT}</p>; return <p>{ready ? "ready" : "?"}${NEXT}</p>;`,
  Fragment: `if (n == 1) return <><b>one</b>${NEXT}</>; return <><i>{n}</i>${NEXT}</>;`,
  Nothing: `if (n == 1) return <div>one${NEXT}</div>; return <div>{n === 2 ? <b>two</b> : null}${NEXT}</div>;`,
  Nested: `return <div>{n === 0 ? <p>{n === 0 ? <b>in</b> : <i>out</i>}</p> : <u>{"n" + n}</u>}${NEXT}</div>;`,
  NestedIf: `const char *t = "a"; if (n > 0) { if (n > 1) t = "c"; else t = "b"; } return <div>{t}${NEXT}</div>;`,
  Handler: `const char *t = "low"; if (n > 1) t = "high"; LynVal *seen = state(""); return <div>{n}<u>{seen}</u><button onClick={() => { seen = seen + t[0]; n = n === 2 ? 0 : n + 1; }}>next</button></div>;`,
  Node: `LynNode inner = <i>{n}</i>; if (n == 1) inner = <b>one</b>; return <div>{inner}${NEXT}</div>;`,
  FromObject: `LynVal *o = state(lyn_json("{\\"a\\":\\"x\\",\\"n\\":4,\\"d\\":1.5,\\"b\\":true,\\"l\\":[5,\\"six\\",null],\\"t\\":\\"7up\\"}")); int i = lyn_as_int(n, 0); const char *k = i == 0 ? "a" : i == 1 ? "t" : "none"; const char *t = lyn_obj_get_str(o, k, "-"); int64_t c = lyn_obj_get_int(o, "n", 9) + lyn_obj_get_int(o, "none", 9) * i; double d = lyn_obj_get_double(o, "d", 0) + i; bool b = lyn_obj_get_bool(o, "b", false) && i > 0; return <p>{t} {c} {d} {b ? "b" : "-"}${NEXT}</p>;`,
  FromList: `LynVal *o = state(lyn_json("{\\"a\\":\\"x\\",\\"n\\":4,\\"d\\":1.5,\\"b\\":true,\\"l\\":[5,\\"six\\",null],\\"t\\":\\"7up\\"}")); LynVal *l = lyn_obj_get(o, "l"); int i = lyn_as_int(n, 0); LynVal *x = lyn_arr_get(l, i); int many = lyn_arr_len(l); const char *t = lyn_as_str(x, "none"); return <p>{t} {many + i}${NEXT}</p>;`,
  Money: `const char *a = lyn_fmt_php(lyn_as_double(n, 0) * 1234.5); const char *b = lyn_fmt_money_sym(lyn_as_double(n, 0), "$"); return <p>{a} {b}${NEXT}</p>;`,
  Reads: `int i = lyn_as_int(n, 0); LynVal *two = lyn_int(i * 2); LynVal *half = lyn_double(i / 2.0); LynVal *yes = lyn_bool(i > 0); bool on = lyn_is_truthy(n); return <p>{two} {half} {yes ? "y" : "n"} {on ? "on" : "off"} {lyn_to_int(n) + 1}${NEXT}</p>;`,
  Format: `const char *t = lyn_fmt("%s has %d (%.2f)", "Ada", (int)lyn_as_int(n, 0), lyn_as_double(n, 0) / 4); return <p>{t}${NEXT}</p>;`,
  Division: `int64_t half = (lyn_as_int(n, 0) + 5) / 2; return <p>{half} {(lyn_as_int(n, 0) + 5) % 3}${NEXT}</p>;`,
  Ternary: `const char *t = n == 1 ? "one" : "other"; return <p class={t}>{t}${NEXT}</p>;`,
  Strcmp: `LynVal *s = state("b"); const char *v = lyn_as_str(s, ""); bool b = strcmp(v, "b") == 0 && n > 0; return <p>{b ? "b" : "-"}${NEXT}</p>;`,
  Null: `LynVal *x = state(lyn_null()); if (x || n == 0) return <p>none${NEXT}</p>; return <p>some${NEXT}</p>;`,
  Switched: `LynNode v = NULL; if (n > 0) v = <b>{n}</b>; return <div>{v}${NEXT}</div>;`,
  Function: `fn go() { n = n === 2 ? 0 : n + 1; }\n return <div>{n}<button onClick={go}>next</button></div>;`,
};

// Rows of a value of the server, each with a handler: the browser draws them again when it takes over
const CHAINS = ['people', 'people.slice(0, 2)', 'people.slice(0, 2).filter((x) => x.n > 1)', 'people.filter((x) => x.n !== 2)', 'people.concat(people)', 'box.people', 'box.people.slice(1)', '(many ? people : people.slice(2))'];

const dir = app('same', {
  'ui/pages/chains.lync': page('Chains', `    LynVal *people = lyn_json("[{\\"n\\":1,\\"s\\":\\"Ada\\"},{\\"n\\":2,\\"s\\":\\"Bo\\"},{\\"n\\":3,\\"s\\":\\"Cy\\"}]");
    LynVal *box = lyn_obj(); lyn_obj_set(box, "people", lyn_clone(people)); lyn_p(box);
    bool many = lyn_arr_len(people) > 2;
    LynVal *got = state("");
    return (<main><u>{got}</u>${CHAINS.map(c => `<section>{${c}.map((p) => <button key={p.n} onClick={() => { got = p.s; }}>{p.s}</button>)}</section>`).join('\n')}</main>);`, '#include "lyn.h"'),
  'ui/pages/index.lync': page('Index', `${FIELDS}
    return (<main>
        <button id="toggle" onClick={() => { show = !show; }}>toggle</button>
        {show ? (<div id="all">
${EXPRESSIONS.map(e => `            <p>{${e}}</p>`).join('\n')}
${MARKUP.map(m => `            <section>${m}</section>`).join('\n')}
        </div>) : null}
    </main>);`, ABOVE),
  'ui/pages/steps.lync': page('Steps', `    LynVal *said = state("");
    return (<main><u>{said}</u>
${Object.values(STEPS).map(b => `<button onClick={() => { let out = ""; ${b} said = out; }}>do</button>`).join('\n')}
</main>);`, '#include "lyn.h"'),
  'ui/pages/views.lync': page('Views', `    return (<main>${Object.keys(VIEWS).map(v => `<section id="${v}"><V${v} /></section>`).join('\n')}</main>);`, '#include "lyn.h"'),
  'ui/views.lync': `#include "lyn.h"
LynNode Tag(LynVal *props, const char *children) { return <span class={"tag" + props.n}>{props.label}{children}</span>; }
` + Object.entries(VIEWS).map(([n, body]) => page(`V${n}`, `    LynVal *n = state(lyn_int(atoi(req_query("n"))));\n    ${body}`)).join('\n'),
});

// The markup without the marks by which the browser code finds its places
// (what is in a field the browser keeps as a property, so that counts and not the attribute)
const BARE = `(e => { const c = e.cloneNode(true); c.querySelectorAll('input').forEach(x => { if (x.type === 'checkbox') x.toggleAttribute('checked', x.checked); else { const v = x.value; x.removeAttribute('value'); x.setAttribute('value', v); } }); c.querySelectorAll('textarea').forEach(x => { x.textContent = x.value; }); c.querySelectorAll('script').forEach(x => x.remove()); return c.innerHTML.replace(/<!--.*?-->/g, '').replace(/ data-pe[a-z-]*(="[^"]*")?/g, ''); })`;

let server, browser;
try {
  [server, browser] = await Promise.all([serve(dir, PORT), chrome(PORT + 5, 'jsdom')]);
  if (!browser) console.log('  no Chrome on this computer: only checked that the pages compile and are drawn');
  else {
    const p = await browser.page();
    await p.go(server.base + '/');
    const rows = `[...document.querySelectorAll('#all > *')].map(${BARE})`;
    const drawn = await p.js(rows);
    check((await ask(server, '/')).text.includes('1e-7<') && drawn[EXPRESSIONS.indexOf('0.0000001')] === '1e-7', 'the server writes a small number as the browser does');
    same([...(await ask(server, '/')).text.matchAll(/srcset="([^"]*)"/g)].map(m => m[1]), ['/a.png?n=7 1x, /b.png 2x', 'about:blank', 'https://a.test/a.png'], 'the server itself draws no list of pictures with an address that is a script');
    same(drawn.length, EXPRESSIONS.length + MARKUP.length, 'the server draws every row');
    await p.js(`document.querySelector('#toggle').click()`);
    await p.until(`!document.querySelector('#all')`, 'the part goes away');
    await p.js(`document.querySelector('#toggle').click()`);
    await p.until(`document.querySelector('#all')`, 'the part comes back');
    const again = await p.js(rows);
    [...EXPRESSIONS, ...MARKUP].forEach((e, i) => same(again[i], drawn[i], `browser and server agree on ${e}`));
    if (process.env.SHOW) [...EXPRESSIONS, ...MARKUP].forEach((e, i) => console.log(`${e.padEnd(60)} ${drawn[i]}`));
    same(p.errors.splice(0), [], 'no errors in the browser');

    await p.go(`${server.base}/chains`);
    const raw = (await ask(server, '/chains')).text.match(/<main.*<\/main>/s)[0].split('<section').slice(1).map(x => [...x.matchAll(/<button[^>]*>([^<]*)/g)].map(m => m[1]).join(' '));
    const live = await p.js(`[...document.querySelectorAll('main > section')].map(s => [...s.querySelectorAll('button')].map(b => b.textContent).join(' '))`);
    CHAINS.forEach((c, i) => { check(raw[i] !== '', `${c} has rows`); same(live[i], raw[i], `${c}.map(...) stays when the browser takes over`); });
    for (let i = 0; i < CHAINS.length; i++) same(await p.js(`(async () => { const b = [...document.querySelectorAll('main > section')[${i}].querySelectorAll('button')].pop(); b.click(); await new Promise(r => setTimeout(r, 30)); return document.querySelector('u').textContent === b.textContent; })()`), true, `${CHAINS[i]}: the handler of a row knows its row`);
    same(p.errors.splice(0), [], 'no errors in the browser');

    await p.go(`${server.base}/steps`);
    for (const [i, [what, body]] of Object.entries(STEPS).entries()) {
      await p.js(`document.querySelectorAll('main > button')[${i}].click()`);
      await p.js('new Promise(r => setTimeout(r, 30))');
      same(await p.js(`document.querySelector('u').textContent`), doStep(body), `a handler with ${what}`);
    }
    same(p.errors.splice(0), [], 'no errors in the browser');

    const seen = `Object.fromEntries([...document.querySelectorAll('main > section')].map(s => [s.id, ${BARE}(s)]))`;
    const byServer = [];
    for (const n of [0, 1, 2]) { await p.go(`${server.base}/views?n=${n}`); byServer.push(await p.js(seen)); }
    for (const v of Object.keys(VIEWS)) check(new Set(byServer.map(s => s[v])).size > 1, `${v} changes with the state`, byServer.map(s => s[v]));
    await p.go(`${server.base}/views?n=0`);
    for (const n of [1, 2, 0, 1]) { // the last two: back to a return that was there before
      await p.js(`document.querySelectorAll('main > section').forEach(s => s.querySelector('button').click())`);
      await p.js('new Promise(r => setTimeout(r, 60))');
      const now = await p.js(seen);
      for (const v of Object.keys(VIEWS)) if (v !== 'Handler') same(now[v], byServer[n][v], `${v} with ${n}`);
      if (n === 0) same(now.Handler.includes('<u>llh</u>'), true, 'a handler sees the value of a variable as it is now');
    }
    same(p.errors, [], 'no errors in the browser');
  }
  check(!/\[lyn\]|rror/.test(server.log), 'the server has nothing to say', server.log);
} finally {
  await server?.stop();
  await browser?.close();
}
done('Server and browser');
