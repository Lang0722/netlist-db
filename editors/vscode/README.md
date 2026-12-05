# HSPICE Netlist for VS Code

Makes a raw HSPICE netlist readable in the editor. It starts the language
server `netlist-lsp` (the crate `lsp/` of this repository, on the parser of
`netlist-db`) and gives:

| In the editor | What it does |
|---|---|
| Outline, breadcrumbs, "Go to Symbol in Editor" | the subckts of the file with their ports, and in each one its elements, models and parameters; the `.lib` sections of a library file |
| Folding | `.subckt` … `.ends`, `.if` / `.elseif` / `.else` … `.endif`, `.lib` … `.endl`, `.data` … `.enddata`, `.prot` … `.unprot`, `.alter` blocks, a statement with its `+` lines, a run of comment lines |
| Go to Definition / Declaration (F12) | from the subckt name of an `X` line to its `.subckt`; from a node of an `X` line to the port it connects; from a model name to its `.model`; from a parameter in an expression to its `.param` or `.subckt` default; from an `.include` or `.lib` line to the file |
| Find All References (Shift+F12) | the `X` lines that call a subckt, the devices of a model, the places that read a parameter |
| Hover | the statement that defines the name; over a node of an `X` line, "pin 2 of `inv`: port `y`" |
| Problems | what the parser could not read, at its line |
| Colors | comments, dot commands, numbers, strings, `key=` |

Definitions are found through `.include` and `.lib` lines, also in files
that are not open. A file opened for itself (a cell library, a model file)
finds the names that it does not define in the other decks that are open.

## Install

1. Build the server (Rust 1.88 or later), from the root of the repository:

   ```
   cargo build --release -p netlist-lsp
   ```

   The program is `target/release/netlist-lsp`. Put it on `PATH`, or give
   its full path in the setting `hspiceNetlist.server.path`.

2. Build and install the extension, from this folder:

   ```
   npm install
   npx vsce package
   code --install-extension hspice-netlist-0.4.10.vsix
   ```

   To try it without installing: open this folder in VS Code and press F5.

The extension handles the files `.sp .spi .spice .hsp .cir .ckt .cdl .inc
.lib .l .mdl .net .spf .dspf`; for another name, choose the language
"HSPICE" in the status bar.

## What it does not do yet

- A name is looked for where the text defines it: in its subckt, then in
  the levels around it. Which definition HSPICE uses for one instance
  (`.option parhier`, values passed on `X` lines) and what a parameter
  evaluates to are answers of `netlist-query`, not of this server.
- A diagnostic marks its line from the start of the statement, not the
  word that is wrong.
- A deck whose parse takes more than 0.2 s is parsed again when the
  document is saved, not at each key.
- The `.lib` sections of a library file are read from the file on the
  disk: save the file to see a change inside a section.
- Columns are off inside a statement that a `\` at the end of a line
  continues.
- An environment variable in an include path (`.lib '$PDK/models.lib' tt`)
  is not replaced (see `scripts/hspice_kit/path_forms/`).
