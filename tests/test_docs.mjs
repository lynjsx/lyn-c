// The documentation is true: programs in it compile, and every call, command and setting it names exists.
// node tests/test_docs.mjs
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, app, check, done, run, same } from './lib.mjs';

const read = f => fs.readFileSync(path.join(ROOT, f), 'utf8');
const docs = ['README.md', 'SECURITY.md', 'llms.txt', ...fs.readdirSync(path.join(ROOT, 'docs')).map(f => `docs/${f}`)];
const source = fs.readdirSync(path.join(ROOT, 'src')).map(f => read(`src/${f}`)).join('\n');
const headers = ['include/lyn.h', ...fs.readdirSync(path.join(ROOT, 'src')).filter(f => f.endsWith('.h')).map(f => `src/${f}`)].map(read).join('\n').replace(/\/\*[^]*?\*\//g, '');
const notes = new Set([...read('src/lyn_compiler.c').matchAll(/^ {4}\{"(\w+)", A_/gm)].map(m => m[1]));
const index = '#include "lyn.h"\nLynNode Index(void) { return <p>x</p>; }\n';
check(notes.size > 12, 'the annotations were found', [...notes]);

let programs = 0;
const queue = [];
for (const f of docs) {
  const text = read(f);
  for (const [, code] of text.matchAll(/```c\n([^]*?)```/g)) {
    const n = programs++;
    queue.push(async () => {
      // A permission needs a role that has it: that is in another program of the same guide
      const roles = /is_allowed|@Permission|permission="/.test(code) && !code.includes('lyn_perms_grant_role') ? [...text.matchAll(/```c\n([^]*?)```/g)].map(m => m[1]).find(c => c.includes('lyn_perms_grant_role')) : '';
      const r = await run(['check', app(`docs-${n}`, { 'ui/pages/index.lync': index, ...(roles ? { 'ui/roles.lync': roles } : {}), [code.match(/^\/\/ (ui\/\S+\.lync)\n/)?.[1] || 'ui/example.lync']: code })]);
      check(r.code === 0, `${f}: program ${code.match(/(\w+)\(/)?.[1]} compiles`, r.out);
    });
  }
  const told = text.replace(/`[A-Z][A-Z_]+`/g, '').replace(/```(?!c\n|c kit\n)\w*\n[^]*?```/g, '');
  same([...new Set(told.match(/\b(?:lyn|db|req|auth|session|cache|mail|storage|live|queue|Page|date|context|Page)_[a-z]\w*(?=\(|`)/g) || [])].filter(c => !new RegExp(`\\b${c}\\b`).test(headers) && c !== 'lyn_app_bootstrap' && !text.includes(` ${c}(void)`) && !text.includes(`"${c}"`)), [], `${f}: every call exists`);
  same([...new Set([...text.matchAll(/(?:^|[`/ ])lync (new|[a-z]+:[a-z]+|serve|check|list|lsp|build|test|migrate|clear|compile|version)\b/gm)].map(m => m[1]))].filter(c => !read('src/main.c').includes(`strcmp(cmd, "${c}")`)), [], `${f}: every command exists`);
  same([...new Set(text.match(/\b(?:LYN|APP|MAIL|SMTP|REDIS|CACHE|TRUSTED)_[A-Z0-9_]+\b/g) || [])].filter(c => !source.includes(`"${c}"`)), [], `${f}: every setting exists`);
  if (f !== 'docs/upgrading.md') same([...new Set([...text.matchAll(/(?:^|[`/ ])@([A-Z]\w+)/gm)].map(m => m[1]))].filter(a => !notes.has(a)), [], `${f}: every annotation exists`);
  for (const [, to, at] of text.matchAll(/\]\(([^)#:]*)#([^)]+)\)/g)) check(read(to ? path.join(path.dirname(f), to) : f).split('\n').some(l => /^#+ /.test(l) && l.replace(/^#+ /, '').toLowerCase().replace(/[^a-z0-9 -]/g, '').replaceAll(' ', '-') === at), `${f}: link to ${to}#${at}`);
  for (const [, to] of text.matchAll(/\]\(([^)#:]+)\)/g)) check(fs.existsSync(path.join(ROOT, path.dirname(f), to)), `${f}: link to ${to}`);
  same(text.match(/\/(?:Users|Volumes|home)\/\w+/g), null, `${f}: no folder of somebody's computer`);
}
// The snippets of the Lyn extension are right, too: from lyn-editors (LYN_EDITORS, or a checkout next to this one)
const snippetFile = path.join(process.env.LYN_EDITORS || path.join(ROOT, '..', 'lyn-editors'), 'vscode', 'snippets', 'lync.json');
const snippets = fs.existsSync(snippetFile) ? JSON.parse(fs.readFileSync(snippetFile, 'utf8')) : {};
for (const [name, { body }] of Object.entries(snippets)) queue.push(async () => {
  let code = body.join('\n').replace(/\$\{\d+\|([^,|]*)[^}]*\}/g, '$1');
  for (let was = ''; was !== code;) { was = code; code = code.replace(/\$\{\d+:([^{}]*)\}/g, '$1').replace(/\$\{?\d+\}?/g, ''); }
  if (/^ *LynVal \*\w+ = (state|context|live)/.test(code)) code = `LynNode X(void) {\n${code}\n    return <p>x</p>;\n}`;
  if (code.includes('@Permission')) code += '\n// @Init\nvoid roles(LynApp *app) { lyn_perms_grant_role(app->perms, "staff", "items.manage"); }\n';
  const r = await run(['check', app(`docs-snippet-${name.replace(/\W+/g, '-')}`, { 'ui/pages/index.lync': index, 'ui/example.lync': code })]);
  check(r.code === 0, `the editor's snippet "${name}" compiles`, r.out + code);
});
await Promise.all([1, 2, 3].map(async () => { while (queue.length) await queue.shift()(); }));
check(programs >= 50, 'the programs were found', programs);

const calls = [...read('src/lyn_runtime.h').replace(/\/\*[^]*?\*\//g, '').matchAll(/^[\w ]+?[ *]+(\w+)\(/gm)].map(m => m[1]).filter(c => c !== 'lyn_set_cur_rc');
check(calls.length > 55, 'the calls were found', calls.length);
for (const f of ['llms.txt', 'docs/reference.md']) {
  same(calls.filter(c => !new RegExp(`\\b${c}\\b`).test(read(f))), [], `${f} has every call`);
  same([...notes].filter(a => !read(f).includes(`@${a}`)), [], `${f} has every annotation`);
}
const examples = docs.map(f => [...read(f).matchAll(/```(?:c|c kit)\n([^]*?)```/g)].map(m => m[1]).join('')).join('');
same([...notes].filter(a => !examples.includes(`@${a}`) && !['Layout', 'NotFound', 'Namespace'].includes(a)), [], 'every annotation has an example');
const linked = read('docs/README.md');
same(docs.filter(f => f.startsWith('docs/') && f !== 'docs/README.md' && !linked.includes(`](${f.slice(5)})`)), [], 'docs/README.md links to every guide');
const help = (await run(['help'])).out;
same([...read('docs/cli.md').matchAll(/^\| `lync ([\w:]+)/gm)].map(m => m[1]).filter(c => !help.includes(`lync ${c}`) && c !== 'build'), [], 'docs/cli.md and lync help have the same commands');
same([...help.matchAll(/^ {2}lync ([\w:]+)/gm)].map(m => m[1]).filter(c => !read('docs/cli.md').includes(`lync ${c}`)), [], 'and the other way round');
done('Documentation');
