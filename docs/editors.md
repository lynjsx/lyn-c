# Editors

`lync lsp` reports the mistakes of `lync check` while you type, completes names and explains them, in every editor that speaks
the Language Server Protocol.

## VS Code

The folder `editors/vscode` has the colours, icons and snippets for `.lync`. Copy it into your extensions, then restart VS Code:

```bash
cp -R editors/vscode ~/.vscode/extensions/lyn-c
```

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
