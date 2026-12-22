# Editors

`lync lsp` reports the mistakes of `lync check` while you type, completes names and explains them, in every editor that speaks
the Language Server Protocol.

For the page that is open it runs the C compiler as well (`cc -fsyntax-only`, with the include paths and flags of the
app) on the C that Lyn makes of the page: a name that isn't declared and code that isn't C are marked on their line of the
`.lync` file, a moment after you stop typing, also before the file is saved. The compiler is the one of `LYN_CC` or `CC`, else
`cc`; without one the editor shows what Lyn finds.

## VS Code

The Lyn extension colours `.lync`, suggests names, jumps to definitions and shows this language server's errors. It covers
every Lyn language and works in VS Code, Cursor, Windsurf and VSCodium. Download the `.vsix` of its latest `vscode-v…` release
from [lynjsx/lyn-editors](https://github.com/lynjsx/lyn-editors/releases?q=vscode-v&expanded=true) and run "Extensions:
Install from VSIX". Plugins for the other editors are in the same repository.

## Neovim

```lua
vim.filetype.add({ extension = { lync = "lync" } })
vim.lsp.config("lync", { cmd = { "lync", "lsp" }, filetypes = { "lync" }, root_markers = { "lyn.json" } })
vim.lsp.enable("lync")
```

## Helix

```toml
# languages.toml
[language-server.lync]
command = "lync"
args = ["lsp"]

[[language]]
name = "lync"
scope = "source.lync"
file-types = ["lync"]
roots = ["lyn.json"]
comment-token = "//"
language-servers = ["lync"]
```

## While you work

`lync serve` compiles again when a file of the app, `lyn.json` or `.env` changes, and the browser loads the new page. A change
in a stylesheet shows without loading the page. A mistake is shown in the browser until it is fixed.
