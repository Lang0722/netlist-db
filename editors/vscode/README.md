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
| Hover | the statement that defines the name; over a node of an `X` line, "pin 2 of `inv`: port `y`"; over a parameter or an element, its values (below) |
| Values in the text | after a value that is written as an expression, what it evaluates to (`.param half='vdd/2'` shows `= 900m`), where it is one value: at the top level and in a subckt with one instance. Setting `hspiceNetlist.inlayHints.enabled` |
| Problems | what the parser could not read, with the wrong word underlined where the error is about one word; and what the deck has wrong as a whole, once it is evaluated: an `X` line whose subckt nothing defines, a node count that is not the port count of the subckt, a parameter that nothing defines, and the other errors and warnings of `netlist-query` (the name of each kind is shown, e.g. `unresolved_subckt`), at the line of the statement, also in an included file |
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

## Values

The values are those of `netlist-query`, which follows HSPICE as measured
(`.option parhier`, the values that `X` lines pass, the `.lib` sections
that the deck loads), for the text in the editor, saved or not.

A parameter in a subckt has one value for each instance. The hover gives
the value in the first three instance paths, each with the definition
that gave it and its line:

```
wn
- in `x1`: 2u (2e-6) — `2u` at top.sp:7        (the X line passes it)
- in `x2`: 1u (1e-6) — `1u` at cells.inc:1     (the default of the subckt)
```

A subckt that nothing instantiates (a cell library opened for itself) is
evaluated as the top cell, with its defaults, and the hover says so. A
file that another open deck includes is evaluated in that deck. Over an
element, the hover lists its parameters; an `m` on the instance path is
named, because the values are those of one element as written. What makes
a value less certain (a temperature coefficient at another temperature,
an `.alter` block, a form that HSPICE was not probed for) follows it as a
caveat, and a name with no value says why.

The values are computed in the background, on a second read of the deck:
the editor stays usable while a large deck is evaluated, and a hover that
waits more than 5 s is answered without values.

## End-to-end test

`test/e2e.js` runs the packaged extension in a real VS Code workbench and
does what a person does: it opens the decks of `test/workspace`, reads the
language in the status bar and the Problems panel, opens the outline,
presses F12 on the subckt of an `X` line, finds its references from the
file of the definition, reads the hover with the values of each instance
and the values in the text, folds the subckts, and edits a value without
saving to see the values follow. It reads what the workbench shows.

The workbench is [code-server](https://github.com/coder/code-server): the
VS Code workbench and extension host, served to a browser, which
Playwright drives in Chromium. (It installs from the npm registry, so it
runs where the download of desktop VS Code is not allowed.)

```
cargo build --release -p netlist-lsp          # from the root of the repository
npm install && npx vsce package               # from this folder
npm install --no-save playwright code-server  # the test's own tools
node test/e2e.js node_modules/.bin/code-server ../../target/release/netlist-lsp
```

`E2E_SHOTS=<folder>` keeps a screenshot of each step. The versions that
ran: code-server 4.106.3 (VS Code 1.106.3) on Node 22; a newer code-server
needs Node 24. Its install builds native modules (it needs a C++ compiler
and the headers of `libkrb5`), and downloads a ripgrep binary from GitHub;
where that download is not allowed, install with `--ignore-scripts`, copy
the system `rg` to `lib/vscode/node_modules/@vscode/ripgrep/bin/rg` and
run the steps of its `postinstall.sh` by hand.

## What it does not do yet

- Go to definition finds a name where the text defines it: in its subckt,
  then in the levels around it. The values follow HSPICE's rules; the
  jump follows the text, and the hover names the definition that HSPICE
  uses when it is another one.
- A generic "Syntax error" marks the place where the grammar stopped,
  which is usually, not always, the wrong word. An error about something
  missing (no value, too few nodes) marks its line.
- A deck whose parse takes more than 0.2 s is parsed again when the
  document is saved, not at each key. The values always follow the text
  in the editor.
- The `.lib` sections of a library file are read from the file on the
  disk: save the file to see a change inside a section. A file that is
  changed outside the editor is read again when a document of its deck
  changes or is saved.
- An environment variable in an include path (`.lib '$PDK/models.lib' tt`)
  is not replaced, and `~` is not the home folder. HSPICE reads such a
  path as written too (decks in `scripts/hspice_kit/path_forms/`).
- A very large deck is held twice (the parse for the outline, the model
  for the values).
