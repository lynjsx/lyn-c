// Source files end in .lync or .lc: both are read, side by side, and "extension" in lyn.json says which one new files
// get.   node tests/test_source_extension.mjs
import fs from 'node:fs';
import path from 'node:path';
import { PORT, TMP, app, ask, check, done, hub, page, run, same, serve, sleep } from './lib.mjs';

const H = '#include "lyn.h"\n';
const COMP = (name, body) => `${H}LynNode ${name}(LynVal *props) {\n    LynVal *text = lyn_prop(props, "text");\n    LynVal *n = state(0);\n    return <b onClick={() => { n++; }}>${body} {text} {n}</b>;\n}\n`;
const SHELL = name => `${H}LynNode ${name}(LynVal *props, const char *children) { (void)props; return <main id="own">{children}</main>; }\n`;
const files = dir => fs.readdirSync(dir, { recursive: true }).map(String).filter(f => /\.(lync|lc)$/.test(f)).sort();

// ---------------------------------------------------------------------------------------------------------------------
// One app with both: pages, layout, 404 page, endpoint, components of the other kind, functions
// ---------------------------------------------------------------------------------------------------------------------
const both = app('ext-both', {
  'ui/pages/layout.lc': SHELL('Layout'),
  'ui/pages/index.lync': page('Index', '    return <Fresh text="from lync" />;', H),
  'ui/pages/blog/[slug].lc': `${H}LynNode Post(LynVal *props) {\n    LynVal *slug = lyn_prop(props, "slug");\n    return <Old text={slug} />;\n}\n`,
  'ui/pages/not_found.lc': page('NotFound', '    return <p>nothing here</p>;', '', H),
  'ui/pages/bad.lc': page('Bad', '    lyn_throw(500, "broken on purpose");\n    return <p>never</p>;', H),
  'ui/wrong.lc': `${H}// @Endpoint("GET", "/api/wrong")\nvoid wrong(void) { lyn_throw(500, "broken on purpose"); }\n`,
  'ui/components/Fresh.lc': COMP('Fresh', 'Fresh:'),
  'ui/components/Old.lync': COMP('Old', 'Old:'),
  'ui/api.lc': `${H}// @Endpoint("GET", "/api/ping")\nLynVal *ping(void) { return lyn_json("{\\"ok\\": true}"); }\n`,
  'ui/components/notes.lc.txt': 'not a source', 'ui/components/.lc': 'not a source', 'ui/components/Fresh.lc~': 'not a source', 'ui/components/LOUD.LC': 'not a source', 'ui/components/lc': 'not a source',
});
let s = await serve(both, PORT, { env: { LYN_JOBS: 'off' } });
const github = hub('ext');
try {
  const get = async url => (await ask(s, url)).text;
  const home = await get('/');
  check(home.includes('<main id="own">') && home.includes('Fresh: from lync'), 'a .lync page in a .lc layout with a .lc component', home);
  check((await get('/blog/hello')).includes('Old: hello'), 'a .lc page with a .lync component, its address without the ending');
  const missing = await ask(s, '/nowhere');
  same([missing.status, missing.text.includes('nothing here')], [404, true], 'the page for wrong addresses');
  same((await ask(s, '/api/ping')).json, { ok: true }, 'an endpoint');
  const bad = (await ask(s, '/api/wrong')).json;
  same([bad.error, bad.file, bad.line], ['broken on purpose', 'ui/wrong.lc', 3], 'an error names the file as it is');
  // A save, a new file and a rename are seen while the server runs
  const change = async (what, now, url, text) => {
    now();
    let got = '';
    for (const until = Date.now() + 60000; Date.now() < until && !got.includes(text); await sleep(150)) got = await get(url);
    check(got.includes(text), what, got.slice(0, 800));
  };
  await change('a saved .lc file', () => fs.writeFileSync(path.join(both, 'ui/components/Fresh.lc'), COMP('Fresh', 'Newer:')), '/', 'Newer: from lync');
  await change('a new .lc file', () => fs.writeFileSync(path.join(both, 'ui/pages/more.lc'), page('More', '    return <p>more of it</p>;', '', H)), '/more', 'more of it');
  await change('a renamed file keeps its address', () => { fs.writeFileSync(path.join(both, 'ui/pages/more.lync'), page('More', '    return <p>renamed</p>;', '', H)); fs.unlinkSync(path.join(both, 'ui/pages/more.lc')); }, '/more', 'renamed');
} finally { await s.stop(); }
same((await run(['check', both])).code, 0, 'lync check');
fs.renameSync(path.join(both, 'ui/components/Old.lync'), path.join(both, 'ui/components/Old.lc'));
const again = await run(['check', both]);
same([again.code, again.out.includes('Old.lync')], [0, false], `after a rename nothing asks for the old file: ${again.out}`);
fs.writeFileSync(path.join(both, 'ui/pages/bad.lc'), page('Bad', '    return <p>{nowhere}</p>;', H));
const wrongName = await run(['check', both]);
check(wrongName.code !== 0 && /bad\.lc:4/.test(wrongName.out), 'what the C compiler says has the file and line', wrongName.out);
const alone = await run(['compile', path.join(both, 'ui/components/Fresh.lc')]);
same([alone.code, alone.out.includes('Newer:')], [0, true], 'lync compile takes one too');

// ---------------------------------------------------------------------------------------------------------------------
// The same in two files names both
// ---------------------------------------------------------------------------------------------------------------------
const INDEX = page('Index', '    return <p>home</p>;', '', H);
const problems = async (name, more, config) => { const r = await run(['check', app(name, { 'ui/pages/index.lync': INDEX, ...more }, config)]); return { bad: r.code !== 0, out: r.out }; };
const names = (r, ...parts) => r.bad && parts.every(p => r.out.includes(p));
let r = await problems('ext-twice', { 'ui/pages/about.lync': page('About', '    return <p>one</p>;', '', H), 'ui/pages/about.lc': page('About', '    return <p>two</p>;', '', H) });
check(names(r, 'about.lync', 'about.lc'), 'one component in two files', r.out);
const TWO = (file, name) => ({ [`ui/pages/${file}.lync`]: SHELL(name + 'One'), [`ui/pages/${file}.lc`]: SHELL(name + 'Two') });
r = await problems('ext-layouts', TWO('layout', 'Shell'));
check(names(r, 'are both the layout of this app', 'layout.lync', 'layout.lc'), 'two layouts', r.out);
r = await problems('ext-notfound', TWO('not_found', 'Gone'));
check(names(r, 'are both the page for wrong addresses of this app', 'not_found.lync', 'not_found.lc'), 'two pages for wrong addresses', r.out);
r = await problems('ext-pages', { 'ui/pages/faq.lync': page('Faq', '    return <p>1</p>;', '', H), 'ui/pages/faq.lc': page('FaqToo', '    return <p>2</p>;', '', H) });
check(names(r, 'already answers at /faq', 'faq.lync', 'faq.lc'), 'two pages at one address', r.out);
const param = (nr, name) => `${H}LynNode Show_${nr}(LynVal *props) {\n    LynVal *${name} = lyn_prop(props, "${name}");\n    return <p>{${name}}</p>;\n}\n`;
r = await problems('ext-params', { 'ui/pages/post/[id].lync': param('one', 'id'), 'ui/pages/post/[slug].lync': param('two', 'slug') });
check(names(r, 'already answers at /post/[id]', '[id].lync', '[slug].lync'), 'two pages whose addresses differ only in the name of a part', r.out);
r = await problems('ext-params-ok', { 'ui/pages/post/[id].lync': param('one', 'id'), 'ui/pages/post/[id]/edit.lync': param('two', 'id'), 'ui/pages/post/new.lync': page('New_', '    return <p>new</p>;', '', H), 'ui/pages/news/[id].lync': param('three', 'id') });
same(r.bad, false, `pages with other addresses: ${r.out}`);

// ---------------------------------------------------------------------------------------------------------------------
// "extension" in lyn.json
// ---------------------------------------------------------------------------------------------------------------------
for (const [extension, end] of [[undefined, '.lync'], ['lync', '.lync'], ['lc', '.lc'], [null, '.lync']]) {
  const dir = app('ext-setting', {}, { extension });
  same([(await run(['ui:add', 'Badge', dir])).code, files(dir)], [0, [`ui/components/Badge${end}`]], `"extension": ${JSON.stringify(extension)}`);
}
for (const extension of ['c', '.lc', 'LC', 7, ['lc'], '', '../lc']) {
  r = await problems('ext-wrong', {}, { extension });
  check(names(r, '"extension" has to be "lync" or "lc"', 'lyn.json'), `a wrong "extension" is named: ${JSON.stringify(extension)}`, r.out);
  const added = await run(['ui:add', 'Badge', path.join(TMP, 'ext-wrong')]);
  same([added.code, fs.existsSync(path.join(TMP, 'ext-wrong/ui/components/Badge.lync'))], [0, true], 'and the usual one used');
}

// ---------------------------------------------------------------------------------------------------------------------
// New projects and the kit, in the terminal
// ---------------------------------------------------------------------------------------------------------------------
const fresh = name => { const dir = path.join(TMP, name); fs.rmSync(dir, { recursive: true, force: true }); return dir; };
const STARTER = ['account', 'components/tickets', 'pages/dashboard', 'pages/index', 'pages/layout', 'pages/login', 'pages/notfound', 'pages/register'];
const KEYS = ['name', 'sources', 'pages', 'components', 'extension', 'public'];
for (const [args, extension] of [[[], 'lync'], [['--ext=lc'], 'lc'], [['--ext', 'lc'], 'lc'], [['--ext=lync'], 'lync']]) {
  const dir = fresh('ext-new'), made = await run(['new', dir, ...args]);
  const config = JSON.parse(fs.readFileSync(path.join(dir, 'lyn.json'), 'utf8'));
  same([made.code, files(dir), config.extension, Object.keys(config).slice(0, 6)], [0, STARTER.map(f => `ui/${f}.${extension}`), extension, KEYS], `lync new ${args.join(' ')}`);
  const says = fs.readFileSync(path.join(dir, `ui/pages/index.${extension}`), 'utf8') + fs.readFileSync(path.join(dir, 'app/boot.c'), 'utf8');
  same([...new Set(says.match(/\.(lync|lc)\b/g))], [`.${extension}`], 'its texts name the files as they are');
}
for (const args of [['--ext=c'], ['--ext=.lc'], ['--ext='], ['--ext=../x'], ['--exit=lc'], ['--ext']]) {
  const dir = fresh('ext-new-wrong'), made = await run(['new', dir, ...args]);
  same([made.code, fs.existsSync(dir), args[0].startsWith('--ext=') ? made.out.includes(`Unknown extension '${args[0].slice(6)}': Lyn's source files end in .lync or .lc`) : made.out.includes('Usage: ')], [1, false, true], `lync new ${args}: ${made.out}`);
}
const mine = fresh('ext-new');
await run(['new', '--ext=lc', mine]);
await run(['ui:add', 'Badge', mine]);
fs.writeFileSync(path.join(mine, 'lyn.json'), fs.readFileSync(path.join(mine, 'lyn.json'), 'utf8').replace('"extension": "lc"', '"extension": "lync"'));
const second = await run(['ui:add', 'Badge', mine]);
same([second.code, second.out.includes('Badge.lc is already there'), files(mine)], [1, true, [...STARTER.map(f => `ui/${f}.lc`), 'ui/components/Badge.lc'].sort()], 'no second file beside the first');
fs.writeFileSync(path.join(mine, 'lyn.json'), fs.readFileSync(path.join(mine, 'lyn.json'), 'utf8').replace('"extension": "lync"', '"extension": "lc"'));

// ---------------------------------------------------------------------------------------------------------------------
// Studio's generators
// ---------------------------------------------------------------------------------------------------------------------
const SHA = 'a'.repeat(40), RAW = `https://raw.githubusercontent.com/some/kit/${SHA}/`, API = 'https://api.github.com/repos/some/kit/';
const CHIP = `${H}\nLynNode Chip(LynVal *props) {\n    LynVal *text = lyn_prop(props, "text");\n    return <i>{text}</i>;\n}\n`;
github.tell({ [`${API}commits/main`]: [200, JSON.stringify({ sha: SHA })], [`${RAW}components/Chip.lync`]: [200, CHIP], [`${RAW}components/Tag/Tag.lc`]: [200, CHIP.replaceAll('Chip', 'Tag')], [`${RAW}components/Chip.c`]: [200, CHIP] });
s = await serve(mine, PORT, { env: { ...github.env, LYN_JOBS: 'off' } });
try {
  const studio = async (action, body) => { const a = await ask(s, '/_lyn/studio/api/' + action, { method: body ? 'POST' : 'GET', headers: { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' }, body: body && JSON.stringify(body) }); return [a.status, a.json?.path ?? a.json?.error ?? a.json]; };
  same((await studio('overview'))[1].framework?.fileExt, '.lc', 'Studio shows the ending of the project');
  const installed = async () => (await studio('ui/catalog'))[1].catalog.filter(c => c.installed).map(c => c.name);
  same(await installed(), ['Badge'], 'what is installed');
  same(await studio('ui/add', { name: 'DataTable' }), [200, 'ui/components/DataTable.lc'], 'ui/add');
  same((await studio('ui/add', { name: 'DataTable' }))[0], 409, 'which is there then');
  fs.renameSync(path.join(mine, 'ui/components/Badge.lc'), path.join(mine, 'ui/components/Badge.lync'));
  same([await installed(), (await studio('ui/add', { name: 'Badge' }))[0]], [['DataTable', 'Badge'], 409], 'also in a file with the other ending');
  same(await studio('ui/add', { name: 'Badge', force: true }), [200, 'ui/components/Badge.lync'], 'Overwrite replaces that file');
  same(await studio('ui/crud', { model: 'Gadget', fields: 'name:string' }), [200, 'ui/pages/gadgets.lc'], 'ui/crud');
  const bundle = (await studio('ui/export', { file: 'ui/components/DataTable.lc' }))[1].bundle;
  same([bundle.name, bundle.schema], ['DataTable', 'lyn-ui/v1'], 'ui/export');
  same((await studio('ui/export', { file: 'ui/components/Nothing.lc' }))[0], 404, 'of a file that is there');
  fs.unlinkSync(path.join(mine, 'ui/components/DataTable.lc'));
  same(await studio('ui/install', { bundle: JSON.stringify(bundle) }), [200, 'ui/components/DataTable.lc'], 'ui/install');
  same(await studio('ui/remote/install', { repo: 'some/kit', file: 'components/Chip.lync' }), [200, 'ui/components/Chip.lc'], 'the ending of the project counts, not the one in the repository');
  same(await studio('ui/remote/install', { repo: 'some/kit', file: 'components/Tag/Tag.lc' }), [200, 'ui/components/Tag.lc'], 'a .lc file of a repository');
  same((await studio('ui/remote/install', { repo: 'some/kit', file: 'components/Chip.c' }))[0], 422, 'another file isn\'t installed');
  same(files(mine), [...STARTER.map(f => `ui/${f}.lc`), 'ui/components/Badge.lync', ...['Chip', 'DataTable', 'Tag'].map(f => `ui/components/${f}.lc`), 'ui/pages/gadgets.lc'].sort(), 'one file each');
} finally { await s.stop(); }
const whole = await run(['check', mine]);
same(whole.code, 0, `the project with all that: ${whole.out}`);

done('source files of both endings');
