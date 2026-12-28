# HSPICE Netlist for VS Code

Makes a raw HSPICE netlist readable in the editor. It starts the language
server `netlist-lsp` (`src/lsp/` of this repository, a program of the C++
engine of `netlist-db`) and gives:

| In the editor | What it does |
|---|---|
| Outline, breadcrumbs, "Go to Symbol in Editor" | the subckts of the file with their ports, and in each one its elements, models and parameters; the `.lib` sections of a library file |
| Folding | `.subckt` … `.ends`, `.if` / `.elseif` / `.else` … `.endif`, `.lib` … `.endl`, `.data` … `.enddata`, `.prot` … `.unprot`, `.alter` blocks, a statement with its `+` lines, a run of comment lines |
| Go to Definition / Declaration (F12) | from the subckt name of an `X` line to its `.subckt`; from a node of an `X` line to the port it connects; from a model name to its `.model`; from a parameter in an expression to its `.param` or `.subckt` default; from an `.include` or `.lib` line to the file |
| Find All References (Shift+F12) | the `X` lines that call a subckt, the devices of a model, the places that read a parameter; for a node, the places of its net, in its cell and in the subckts below that an `X` line gives it to |
| "HSPICE Netlist: Trace the net through the cells" (also in the menu of the editor) | the tree of a net: where it goes on below its cell and above it, one `X` line at a time (below) |
| Show Call Hierarchy (Shift+Alt+H), Peek Call Hierarchy | the call tree: what a subckt, or the top level of a file, instantiates with its `X` lines, and what instantiates a subckt, each with the number of the lines, or line by line with the instance names (below) |
| Hover | the statement that defines the name; over a node of an `X` line, "pin 2 of `inv`: port `y`"; over a parameter or an element, its values (below) |
| Values in the text | after a value that is written as an expression, what it evaluates to (`.param half='vdd/2'` shows `= 900m`), where it is one value: at the top level and in a subckt with one instance. Setting `hspiceNetlist.inlayHints.enabled` |
| Port names in the text | before each node of an `X` line, the name of the port that it connects (`x1 a: in y: out vdd inv`), where the node has another name than the port. Setting `hspiceNetlist.inlayHints.pinNames` |
| Marks of the name under the cursor | every place of the file that names the same thing: the uses of a parameter, a subckt or a model, with its definition; the places of a net in its cell |
| Problems | what the parser could not read, with the wrong word underlined where the error is about one word |
| Colors | comments, dot commands, numbers, strings, `key=` |

Definitions are found through `.include` and `.lib` lines, also in files
that are not open. A file opened for itself (a cell library, a model file)
finds the names that it does not define in the other decks that are open.

A name is defined where HSPICE finds it: a word in a subckt is read in the
instance paths that reach it (the first three), and the definition is the
one that wins in each, by `.option parhier`, the values that `X` lines
pass and the nested definitions an `X` line sees; a subckt that nothing
instantiates is read where it is written. A word in an `.if` branch that
is not taken is read as if it were. A node of an `X` line names a port
only when the line has as many nodes as the subckt has ports; a MOSFET
names the cards of the bins of its model. The uses of a name are the
words whose definition it is.

## Install

The extension needs VS Code 1.74 or later. (It uses version 8 of the
language client library, the last one for editors before 1.82.)

**A package with the server inside.** The workflow `vsix` of the
repository (`.github/workflows/vsix.yml`) builds one `.vsix` for each
platform: `linux-x64` (glibc 2.17 or later: CentOS 7 and later),
`win32-x64`, `darwin-arm64`, `darwin-x64`. Take the one of your platform
from the artifacts of a run (Actions, "vsix"), unpack the download, and
install it: "Extensions: Install from VSIX..." in the editor, or

```
code --install-extension hspice-netlist-linux-x64.vsix
```

Nothing else is needed: the extension starts the server that its package
holds.

**From the sources.**

1. Build the server (CMake 3.16 and a C++17 compiler), from the root of the
   repository:

   ```
   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
   cmake --build build -j --target netlist-lsp
   ```

   The program is `build/netlist-lsp` (with Visual Studio:
   `build/Release/netlist-lsp.exe`). Put it on `PATH`, or give its full
   path in the setting `hspiceNetlist.server.path`.

2. Build and install the extension, from this folder:

   ```
   npm install
   npx vsce package
   code --install-extension hspice-netlist-0.4.10.vsix
   ```

   To try it without installing: open this folder in VS Code and press F5.

The setting `hspiceNetlist.server.path` names another server than the one
of the package; empty (the default), the extension starts the one of its
package, and `netlist-lsp` on `PATH` when it has none.

The extension handles the files `.sp .spi .spice .hsp .cir .ckt .cdl .inc
.lib .l .mdl .net .spf .dspf`; for another name, choose the language
"HSPICE" in the status bar.

## The call tree

"Show Call Hierarchy" opens the tree of the cells in the side bar, for
the subckt under the cursor (on its name in a `.subckt` line or on an `X`
line), else for the cell that holds the cursor: a subckt, or the top level
of the file. The two buttons of the view choose the direction:

- **Show Outgoing Calls**: what the cell instantiates. Each entry is a
  subckt with the number of the `X` lines that call it (`inv ×2`), and
  opens to what that subckt instantiates, down to the cells with no `X`
  line. A name that no subckt has is listed too (`nosuch ×1, no
  definition`).
- **Show Incoming Calls**: what instantiates the subckt: the subckts and
  the top levels of the files with an `X` line of it, and so on up.

A click on an entry goes to its `X` lines. VS Code opens the view in the
direction that was used last (the first time: incoming). An `X` line calls
the subckt that "Go to Definition" finds for its name. An answer lists at
most 2000 cells, and 1000 `X` lines for one cell; the count is of all of
them.

### With the instance names

The setting `hspiceNetlist.callHierarchy.instances` (off by default)
gives the tree an entry for each `X` line, where it has one for each
subckt: the name of the line, then its subckt.

```
top.sp  top level            top.sp  top level
  buf  ×2                      x1  buf
    inv  ×2                      xa  inv
  inv  ×1                        xb  inv
                               x2  inv
                               x3  buf
                                 xa  inv
                                 xb  inv
```

- **Show Outgoing Calls**: the `X` lines of the cell (`x1  buf`), each
  opening to the lines of the subckt that it calls: the entries from the
  top down to a line are its instance path (`x1.xa`).
- **Show Incoming Calls**: the `X` lines that instantiate the subckt,
  each with the cell that holds it (`xa  in buf`), and opening to the
  lines that instantiate that cell.

A click on an entry goes to its `X` line. The tree still starts at a
cell, and an answer lists at most 2000 lines. The command "HSPICE
Netlist: Call tree by instance name (each X line), or by subckt" turns
the setting on and off. A change is for the next answers, without a new
start of the server: show the call hierarchy again for a whole tree of
one kind. In "Peek Call Hierarchy", the text beside the outgoing calls
marks the lines of an entry that are in the file of the entry above it.

For another editor, the server takes the same choice as
`callHierarchyInstances` (true or false) in the `initializationOptions`
of `initialize`, and later in the `settings` of
`workspace/didChangeConfiguration`.

## The nets through the cells

A net does not end at its cell. An `X` line gives it to a subckt, where
it has the name of a port; and a port of a subckt is, above, the net of
each `X` line that calls the subckt.

**Find All References** on a node lists the places of its net in its cell
and then in every subckt below that the net is given to, however deep.
A name of `.global`, and ground, is one net in every cell that has no
port of that name: its places are those of all the cells.

**Trace the net through the cells** (the command, or the menu of the
editor on a node) opens the tree of the net. VS Code shows it in its view
for a type hierarchy, so the two directions have the names of that view:

- **Subtypes** is *down*: one entry for each `X` line of the cell with a
  node on the net, with the port that it becomes (`q  xl: port of
  latch`). An entry opens to where that net goes on below.
- **Supertypes** is *up*, for a net that is a port: one entry for each
  `X` line that calls the subckt, with the net of that line (`gated  xg
  in top.sp`).

The nets are those of the definitions, not of the instance paths: a net
of a subckt is one entry for all its instances. Going down stays on one
net; going up from a port gives a net for each use of the subckt.
An answer lists at most 2000 steps, and "Find All References" at most
20000 places of a net.

## Long files

VS Code has three limits that a long netlist meets. They are the editor's,
and they hold for every extension.

| The file has | VS Code | What to do |
|---|---|---|
| more than 5000 regions to fold | shows the first 5000: the folds stop in the middle of the text ("Folding ranges, only 5000 shown" in the language status) | nothing: the extension sets `editor.foldingMaximumRegions` to 65000 for netlists, the most that VS Code takes |
| more than 20 MB, or 300 000 lines | turns off folding and colors | set `editor.largeFileOptimizations` to `false` (below) |
| more than 50 MB | does not give the file to extensions: no outline, no definitions, no values, no folds of this extension | work in a copy of the file in parts: the extension offers to write it when the file is opened (below) |

```json
"[spice]": {
  "editor.largeFileOptimizations": false
}
```

### A file of more than 50 MB

When such a netlist is opened, the extension asks whether to split a copy
of it. "Split a copy" writes, beside the file, parts that the editor takes
and one file that includes them in their order, and opens that file (with
the setting `hspiceNetlist.offerToSplit` off, it does not ask):

```
big.sp              the file, which is only read
big.split.sp        line 1 of big.sp, then an .include line for each part
big.split.001.sp    the parts: the lines of big.sp, after one comment line
big.split.002.sp
```

`big.split.sp` is the same deck as `big.sp`: with each `.include` line
replaced by its file it is the text of `big.sp`. Every part has the
outline, the folds and the colors, and the names are found from one part
to another, also in parts that are not open: a part is read in the whole
deck that `big.split.sp` includes, whether that file is open or not, so
go to definition, references, hover and the call tree go through the
parts.

- A part ends between two statements, outside of the blocks. A `.subckt`
  that is too long for one part has its first and its last line in
  `big.split.sp`, with the `.include` lines of its parts between them;
  so has every `.lib` section, so that `.lib 'big.split.l' tt` finds it.
  The lines from the first `.alter` or `.end` on stay in `big.split.sp`
  too. An `.if`, `.data` or `.prot` block is never split: one that is too
  long is in a part of its own, which is then too long, and the message
  at the end says so.
- A part holds at most 16 MB and 240 000 lines, or 40 MB when
  `editor.largeFileOptimizations` is `false` (a fifth below the limits of
  the table, for the lines that are added later).
- The parts are beside the file, so that a relative `.include` or `.lib`
  of the file reads the same file from a part.
- The copy is not kept up to date: after a change of `big.sp`, choose
  "Split again" (it removes `big.split.sp` and the files
  `big.split.<number>.sp`, and writes them again; what was changed in
  them is lost).

The command "HSPICE Netlist: Split a copy of the file into parts that the
editor takes" does the same for the file of the active tab, also for one
of less than 50 MB (a file that fits in one part is not split). Outside
of the editor it is `netlist-lsp split`:

```
netlist-lsp split big.sp [--bytes <n>] [--lines <n>] [--replace]
```

A 100 MB netlist of 3.3 million lines is split in about a second.

### Folds

Within the limit of the editor, the server chooses the folds that hide the
most, and a kind of fold is there in the whole text or not at all: first
the blocks (`.subckt`, `.lib`, `.if`, `.data`, `.prot`, `.alter`), the
outermost first; then the statements with `+` lines and the runs of
comment lines, the longest first, all those of one length or none. So in
a deck of 600 000 lines with 43 000 subckts, every subckt folds, to the
last one, and the statements of two lines do not. A deck with more than
65000 subckts folds the first 65000.

## Values

The values are those of the query engine, which follows HSPICE as measured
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

The values are computed in the background, on the parse of the deck: the
editor stays usable while a large deck is evaluated, and a hover that
waits more than 5 s is answered without values.

## What it does not do yet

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
- Encrypted text (below `.prot freelib`) is not read: its names have no
  definitions and its words name nothing.
- An environment variable in an include path (`.lib '$PDK/models.lib' tt`)
  is not replaced, and `~` is not the home folder. HSPICE reads such a
  path as written too (the decks `pf_*` of `tests/hspice/`).
