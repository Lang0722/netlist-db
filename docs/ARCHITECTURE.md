# Architecture

This file is the map of the repository: what each part is for, how data
flows from a netlist file to an answer, the rules a change must keep, and
the design debts that are known. Each source file starts with a comment
(in Rust, a `//!` doc) that states its one job; this file says how they
fit together.

The engine is C++ and lives at the root of the repository. It replaced a
Rust engine, which was deleted when the C++ one gave the same results
([RETIRING_THE_RUST_ENGINE.md](RETIRING_THE_RUST_ENGINE.md) is the record
of that work). The Rust code that is left is a front end over the engine:
a typed binding, a language server and a Python module.

## The parts

| Part | Path | What it is | Depends on |
|---|---|---|---|
| `spice` | `include/spice/`, `src/`, `tools/`, `tests/`, `CMakeLists.txt` | The engine: a C++17 library that reads an HSPICE deck (the top files and every file they include) into a parse tree, in parallel, computes its parameters, tells which model each MOSFET uses, expands the hierarchy into a flat circuit for a simulator, and answers the queries of the tools below. Written by hand: no lex, no yacc, no other library, no exceptions. Its tests use GoogleTest (`third_party/`). | the C++ standard library |
| `netlist-query` | `query/` | The queries over a deck for LLM tools: small questions, JSON answers. An answer holds each of its lists whole; a query over the whole deck answers in pages as long as the caller asks. A typed binding over the query engine, which its `build.rs` compiles from `src/`. Its module `editor` is the binding of the tables of a document for the language server, and `language` that of the answers about its names and its query session. | `spice` |
| `netlist-lsp` | `lsp/` | A language server for editors (the VS Code extension is in `editors/vscode/`): outline, folds, diagnostics on the wrong word, go to definition, references, hover, and the values of parameters and elements in the text. It has no parser and no evaluator of its own: the engine parses a document and keeps flat tables of it (the levels, the definitions, what each word was read as, the outline, the diagnostics), which the server reads in place through `netlist_query::editor`, and `netlist-query` computes every value. The engine also gives the outline as a tree, the folds of a text, the places of the files as written (the `\` joins) and the plan of the split; the server converts byte columns to the editor's UTF-16 columns. What the word at a place names, where it is defined, what uses it, the calls and the nets are the engine's (`netlist_query::language`), as JSON that the server writes as the protocol does. One loop over events, as in rust-analyzer: the facts of a deck are computed on a thread, and a request that needs them is answered when they arrive. JSON-RPC on standard input and output, written on `serde_json`. `netlist-lsp split` writes a copy of a long file in parts that an editor takes. | `netlist-query` |
| `pybind` | `pybind/` | The Python module `netlist_db`: every query of `netlist-query`, answers as JSON. | `netlist-query` |
| `netlist_mcp` | `mcp_server/` | An MCP server (Python) over the Python module. It alone shortens a long answer for a model, and gives the rest through its tool `more`. | `pybind` |

Dependencies point one way: a part never reaches into the internals of
the part it uses. The Rust crates see the engine only through its two C
headers, `include/spice/query.h` and `include/spice/editor.h`.

## From a file to an answer

```text
              deck.sp, included files, .lib sections
                              │
                   the parser (src/parse, src/deck)
                              │
                        the parse tree
        │                     │                      │
 src/netlist: build     src/query: lower → model    src/editor
        │                     │                  (the tables of
     Netlist            hier (bindings, copies,    a document)
        │                    diagnostics)            │
 src/eval (parameters)        │                   editor.h
        │               the queries → JSON           │
 src/hier: the walk           │                      │
   │        │        │     query.h (the C header)    │
 rows    usage     elab       │                      │
   │        │        │     netlist-query (typed answers; `editor`)
 spice_models     spice_elab       │                 │
                           pybind → mcp_server   netlist-lsp
```

One parser reads a deck, and three readers use its tree:

- **The netlist stages** (`src/netlist/`, `src/eval/`, `src/hier/`,
  `src/models/`, `src/elab/`) make one `Netlist` of the trees, follow the
  includes, and walk the hierarchy instance by instance: the model of
  each MOSFET, the count of MOSFETs by model, the flat circuit. "The
  engine" below has a paragraph for each.
- **The query layer** (`src/query/`) answers the queries on the engine: a
  session holds the deck, the `Netlist`, its DSPF files and the root, and
  computes the hierarchy facts on first use. The answers that have not
  moved yet still come from the old query engine below (`src/query/old/`),
  which the session builds at the first question that needs it.
- **The old query engine** (`src/query/old/`) lowers the parse tree into an owned
  model with interned names, because a query session must outlive the
  parse and stay small: memory follows the input lines, not the expanded
  hierarchy. The hierarchy is analysed once at load and never expanded; a
  query walks one instance path. A DSPF does not reach the model line by
  line: the load streams it a block at a time and gives the parser its
  text without the parasitic lines, and the answers that need those lines
  read the blocks again from the file.
- **A document of the editor** (`src/editor/`, `src/language/deck`,
  `query/src/editor.rs`) is one parse of a file with what it includes and
  the `.lib` sections it defines, the Netlist of each, flat tables made
  from them, and the query session on the Netlist of the file: one load
  serves the tables, the answers about names and the values. The
  hierarchy facts are computed when the server asks, on a thread of its
  own. The language server reads the tables in place: nothing is copied
  or written as JSON on an edit. The answers about names
  (`src/language/`, `query/src/language.rs`) read a place in its
  contexts (the instance paths that reach its level, else where it is
  written) by the engine's rules, and are JSON. The language logic that
  needs no parse (`src/language/`: the folds of a buffer, the split of a
  long file) reads the statements of a text by the parser's rules.

**The binding** (`query/src/`): `engine.rs` declares the C header
(`include/spice/query.h`) and gives each answer as the JSON text that the
engine writes; `reply.rs` reads it into the answer types of `api.rs`;
`load.rs` holds what a load reads (the deck, the `.lib` overrides, the
texts that stand for files); `lib.rs` is the typed `Netlist`. The Python
module hands the JSON on as it is.

## The engine

```cpp
#include "spice/circuit.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "spice/parser.h"

spice::Deck deck = spice::parse_deck({"top.sp"});           // 1. the parse tree
spice::Netlist netlist = spice::build_netlist(deck);        // 2. one netlist, includes followed
spice::TopLevel top = spice::top_level(netlist);            // 3. the parameters of the top level
spice::EvalResult w = top.scope.get("w");                   //    w.ok, w.value or w.error
spice::for_each_mosfet_model(netlist, "", [](const spice::MosfetRow& row) {
    ...                                                     // 4. row.path, row.selection
});
spice::Circuit circuit;                                     // 5. the flat circuit: nodes,
spice::elaborate(netlist, spice::ElabOptions(), circuit);   //    devices, model cards
```

Nothing fails as a whole. A statement that does not read, or a file that
cannot be opened, becomes a `Diagnostic`; a parameter that cannot be
computed gives an `EvalError`; a MOSFET without a model gives a
`SelectError`; an X line that cannot be followed gives an `ElabProblem`.
Everything else is still there.

What is **not** there, by decision: the device equations (currents,
charges, derivatives) and the matrix. The flat circuit is their input.

### Build and tools

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build
```

This builds the library `libspice.a`, the test programs (the table of
"Tests" below) and these tools:

| Program | Use |
| --- | --- |
| `spice_dump deck.sp` | prints the parse, one record a line |
| `spice_eval deck.sp` | prints the value of each top-level parameter |
| `spice_models deck.sp` | prints the model of each MOSFET (`--summary`: counts; `--subckt NAME`: one subckt as the top) |
| `spice_elab deck.sp` | prints the circuit: its counts and its problems (`--list`: every device; `--nodes`; `--mosfets`; `--subckt NAME`) |
| `spice_bench deck.sp` | prints the time and the memory of a parse |
| `spice_query deck.sp [--top NAME] < questions` | answers the questions about the deck (with `--top`, the subckt `NAME` is the top level), one a line, as JSON (the queries: see the top of `tools/spice_query.cc`) |

These tools are the first thing to reach for when a deck is read in a way
you did not expect: `spice_dump` for the syntax, `spice_eval` for a value,
`spice_models` for a model, `spice_elab` for the circuit.

### Where things are

The code is in layers. A folder uses only the folders above it in this
table.

| Folder | What it holds |
| --- | --- |
| `include/spice/` | The public API, one header for each stage: `parser.h` and `tree.h` (the parse), `text.h` (the text of a file as the parser reads it, for a caller that gives a text in place of a file), `netlist.h` (the netlist), `eval.h` (parameters), `levels.h` (the parameters of a netlist level), `models.h` (MOSFET models), `circuit.h` (the flat circuit); `diagnostic.h`, `span.h`. `query.h` is the query engine for other languages: a C header with a loaded deck as a handle and each query as one function that answers JSON text (the Rust crate `netlist-query` is a binding over it). `editor.h` is the C header of a document for an editor: its tables, read in place |
| `src/text/` | Bytes to text (`decode`: UTF-8, line ends, `\` lines), classes of characters (`chars`), numbers to text (`number_text`), names in any letter case (`interner`, `name_set`), a table from a number to a number (`flat_map`), the file line of each line of a text that left lines out (`line_map`) |
| `src/scan/` | The small readers: numbers, names, values, separators, lines. `cursor.h` is the place to start |
| `src/*.h` | What all folders share: every error message (`messages`), the names of dot commands (`command_names`), why a statement failed (`failure.h`), the texts that cross a C header (`c_text.h`) |
| `src/element/` | One file for each family of element lines (R/C/L, V/I, M, Q/D, X, E/F/G/H, K) |
| `src/parse/` | The parse of one file: its statements (`file_parser`), `.subckt` and `.data` blocks, the title line, `.prot`, the forms it keeps that HSPICE rejects or warns about (`kept_forms`) |
| `src/deck/` | The files of a deck: the loader, the pool of threads, paths, `.lib` sections, the final order |
| `src/eval/` | Parameters: the expression parser (`expr`), the arithmetic of HSPICE (`math`), the levels of parameters (`scope`, `scope_data`), one evaluation (`evaluation`) |
| `src/netlist/` | From the parse to one netlist (`build`), its parameters level by level (`levels`), and the nodes that the `.connect` statements of a level join (`connect`) |
| `src/models/` | Model selection: the MOSFET line (`mos_line`), the `.option` values that choose models (`options`), the models of a level and the choice of a bin (`selector`, `bin_rules`), the list of MOSFETs with their models (`rows`), and the count of the MOSFETs of each model (`usage`, a reader of the counting walk of `src/hier/`) |
| `src/hier/` | The hierarchy: the walk down it (`walk`): one instance after the other, for a reader that derives from it; how an X line makes an instance (`instance`); the definitions by name, where a walk or a path can start (`roots`); instance and element paths with the names that hold a `.` (`path`: the instances that agree on their place in the path, definition, lookup context, open cyclic definitions and lookup scope are kept once, so a path is read in time polynomial in its readings and linear in its depth); the order in which HSPICE creates the instances, for the creation-order rule of `.param` functions (`order`); the counting walk with its memo (`count`, with `count/`: the memo and its keys in `memo`, what the contents of a subckt read in `reads`, the subckts that a path can re-enter in `reentrant`); and its reader of the copies, bindings, devices and problems of the hierarchy (`facts`) |
| `src/elab/` | Elaboration: instances, nodes and model cards (`elaborator`), one function for each kind of device (`devices`), the values of each kind of element line, read once for every reader (`element_values`), how HSPICE reads an R, C or L line (`rcl_line`), the model card of a line that is not a MOSFET, or why it has none (`card_finder`), the values that HSPICE rejects where an instance reads them (`value_checks`), the value of a source function at t=0, which `.op` uses when the line has no DC value (`source_t0`), names (`circuit`) |
| `src/query/` | The query layer on the engine, which the Rust crate `query/` binds: `session` (the load: the deck with the texts an editor supplies, the `Netlist`, the DSPF files, the root, the walk's creation order, the hierarchy facts on first use, and the old database built lazily), one file per answer (`summary`, `diagnostics`, `subckts` for `list_subckts`, `subckt_info` and `subckt_text`, `instances_of`, `element_info`, `resolve_param`, `resolve_element`), what they share: the instance paths that the engine finds, said in words, with their caveats (`paths`), the element line of a path as the engine reads it at its place (`element`), the values with their chains and caveats (`values`), why a value has none (`reasons`), what the `.alter` blocks and the sweeps change (`other_runs`), the checks the answers report on the netlist (`duplicates`: names that two lines of a level have; `multiplier`: `m` <= 0; `doc_order`: the reading order of the lines through includes), `written` (the statements of a level as written, every `.if` branch), `page` (cursor and limit), `suggest` (closest names), `show` (places and names), `answers` and `json` (the answers and their JSON), and `c_api` (the C header over the queries: the one place that catches an exception, so that none crosses into another language; a question that has not moved goes to the old engine) |
| `src/query/old/` | The old query engine (namespace `spice::query::old`), for the answers that have not moved: the matching of names (`names`), the text of a statement read again byte by byte (`text`), the model that the queries read (`model`), the load of a deck (`load`), which name names which definition (`defs`), how answers write places and names (`show`), the answers and their JSON (`answers`, `json`), the hierarchy that the load works out (`hier`), how HSPICE reads the words after the nodes of an R, C or L line (`rcl`), the key of a net and the nets of a definition as the queries read them (`netkey`), the pins of a definition by net (`net_index`) and the nets that `.connect` statements join (`connect`), the forms of lines that HSPICE rejects, which the load reports (`rejects`), the caveats of `.alter` blocks (`other_runs`) and of `.connect` statements (`connect_notes`). `ids` holds the numbers that name a thing of the model, `rows` a table of rows of different lengths, `lazy` a value of the deck, or of each definition, that its first reader computes, `kept` the elements that a query lowered after the load (the parasitic lines of a DSPF that a path named) |
| `src/query/old/expr/` | The expressions as the queries read them: `parse` (the tree of an expression and the names it uses), `eval` (its value, with the parameters and the `.param` functions of an environment that the caller gives), `builtins` (the built-in functions, with the rules measured on HSPICE). The model selector has its own grammar in `src/eval/`; the two are kept apart until the forms where they differ are measured on HSPICE |
| `src/query/old/lower/` | The lowering: one walk of the parse tree in the order of the deck that fills the model. `walk` (the statements, `.subckt`, `.param`, `.if`, `.alter`), `include`, `diagnose` (the diagnostics of the parser in the words of the queries), `statements` (`.model`, `.option`, `.connect`, the commands), `sweeps`, `elements` and `element_values` (the element lines and their parameters), `prepass` (the MOSFET model names, read before the walk) |
| `src/query/old/hier/` | The analysis of the hierarchy, run once at the end of the load. `tables` (what the search reads of each definition), `search` (one node for each definition in each context of lookup scopes; the call cycles), `reentry` (the cycles that the search could not see from the root), `analyze` (the copies of each node, the expanded totals), `checks` and `messages` (its diagnostics), `rejections` (the count of what the load set aside, for the note of the totals) |
| `src/query/old/paths/` | The walk of an instance path such as `x1.x2.m1`, as a literal search: an instance name may hold a `.`, so a path can have more than one reading. `elem_names` (the elements of a definition by name), `bind` (which definition an `X` line calls, in the lookup scopes of its place), `search` and `walk` (the readings of a path, the one that is kept, its levels and multiplicities, the errors with their suggestions), `caveats` (what the answer of a path must say: port counts, a call cycle, a multiplicity of zero, names used twice), `instance_scope` (the instance that a path names, as the scope of a query about its parameters or its nets), `below` (the paths below a scope that another tool writes with a divider, `XB0/XI0/MN1`: each prefix found once), `flattened` and `flat` (the element names of a flattened DSPF that hold a path, `XI0/MN1`, and the walk of a path into them) |
| `src/query/old/params/` | The resolution of parameters, for one instance path at a time. `resolver` (which definition of a name wins at a level of the path, and the value of a name, a text or a function call; `temperature` is its part for `temper`), `funcs` (which function a call uses, with the creation-order rules measured on HSPICE) and `creation_order` (the walk of the instances in the order HSPICE creates them), `index` (the lists of definitions of a scope by name), `graph` (the definitions that a value was computed from, for the chain and the caveats of an answer), `fail` (why a value has none), `budget` (the limits of one call, and the thread with a large stack that deep decks need), `reasons` and `format` (the wording of the reasons and caveats), `scope` (the levels of a path), `cond` (whether HSPICE takes an `.if` branch that holds `.connect` statements, for the load). The query `resolve_model` (the `.model` card of an element and its items, with `card_choice`: the nearest card on the instance path and, for a MOSFET, its bin, by the rules of `src/models/bin_rules.h`), with `path_m` (the multipliers of the `X` lines of a path) |
| `src/query/old/nets/` | The queries about nets, for one instance at a time; nothing is expanded. `chain` (the instance that a scope path names and the instances above it), `found_net` (a net of a definition by its name: a net with pins, a port, ground, a `.global` name, nodes that `.connect` joins; and what a pin list can miss), `net_at` (the answer for a net as written in its scope: the pins with their roles, the caveats), `net_info` (the query, which also reads an HSPICE full node name such as `x1.x2.n` below the scope) and `trace_net` (where a net goes through ports, breadth-first, down into instances and up along the path of the scope) |
| `src/dspf/format/` | The DSPF format and its reader: a file read as a stream, a `*\|NET` block at a time, so memory follows one block and not the file. `lines` (the lines of a file in chunks of whole lines, decoded as the parser decodes a file, the next chunk read on a thread), `syntax` (the kind of a line, the `*\|` records, the words and the value of an R or C line), `edges` (where a block starts and ends: the one rule of both passes), `facts` (the first pass: the block names, the ports of the first `.SUBCKT`, the header characters; and the detection of a DSPF), `block` (a block while it is read: its node names are interned in the block), `classify` (which R and C lines of a block are parasitics: a union-find over the nodes of its resistors), `scanner` (the second pass: each block held until it ends, classified, given to a sink and dropped; a block over 256 MiB is counted, not held), `source` (what the load holds of a block and of a file to read it again) |
| `src/dspf/` | The DSPF files of a netlist (`files`), each read once, on first use. `read` (the read of an included DSPF that gives the parser the file without its parasitic lines, and the reads of a parse), `included` (its blocks given to the definitions whose netlist it is, and its parasitic lines), `logical` (how blocks and `.connect` make the net of a node), `back_annotated` (the files of `.option sim_dspf`: the scope, and how the names of the file fit the instances below it), `level_nets` (the nets of a level as a DSPF names them), `terminal` (the default terminal names of a pin). `hier/path` reads a path through the levels that an included DSPF flattens |
| `src/query/old/dspf/` | The DSPF files of a loaded deck (`files`: the blocks of a file that the load holds, and a file of `.option sim_dspf` with its scope) and what the answers say of them: `parasitics` (the parasitics of a net, the rows of `summary`, the caveats of `subckt_info`), `lookup` (the block of a net asked below the level where the file has it: by its path below the scope, or through the ports of the instances above), `fit` and `diags` (how the names of a back-annotated file fit the netlist, and one diagnostic for each file and reason). `back_annotated/`: the load of a `.option sim_dspf` file (`attach`), the names of its blocks and of its `*\|I` records below the scope (`names`). `included/`: the blocks of a DSPF that the deck includes (read by `src/dspf/read`) given to the definitions that its lines were lowered into (`attach`). What the answers need of the lines of an included file is read again from the file (`reread`): the logical net of a block and of the blocks that `.connect` joins (`logical`), and a parasitic line as an element of its definition (`element`) |
| `src/editor/` | The tables of a document for an editor (the language server `lsp/` reads them through the Rust module `netlist_query::editor`), made from the parse and the Netlists of its deck (`src/language/deck`). `document` (the files, the tables), `names` (the levels, which are the Netlists', the definitions, and what each word of a file was read as), `outline` (the tree of the outline: the subckts of a level, then its other statements, with their names and details, and each `.lib` section of the document), `places` (a byte of a text as a line and a column of the file as written: the pieces of the lines that a `\` joins, which `src/text/decode` records), `faults` (the diagnostics, each with the text that it marks), `c_api` (the C header `editor.h`) |
| `src/language/` | The language of an editor. Without a parse: `statements` (the statements of a text by the scanner's lines and the parser's block rules, each with its lines as written), `folds` (the regions an editor folds, and which to give for its limit), `split` (the plan of the copy of a long file in parts, which `netlist-lsp split` writes), `c_api` (their part of `editor.h`). On the deck of a document: `deck` (one parse, its Netlists, the tables and the query session), `contexts` (the instance paths that reach a level, else where it is written, with the `.if` branches read as taken), `reader` (what the answers of a deck share), `asked` (what the word at a place asks for), `lookup` (where it is defined in a context), `definition`, `references`, `highlights`, `calls`, `nets`, `scopes`, `pin_names` (one answer each), `answers_api` (the C header `language.h`) |
| `tools/`, `tests/` | The programs and the tests. `tests/decks/` holds the decks of the tests, `tests/expected/` the kept outputs |

### The rules of the code

- **A `Span` is a text of the file**: an offset, a length and a line. The
  tree holds spans, not strings, so a parse copies no text.
  `text_of(file.text, span)` reads one.
- **A reader is `bool read_x(Cursor& c, X& out)`.** It returns true and
  leaves `c` after what it read, or returns false and leaves `c` where it
  was. So readers can be tried one after the other. (`skip_x` never
  fails. The readers of a whole statement are the exception: after false,
  `c` is not to be used, and the loop over statements goes back to the
  start of the statement.)
- **A statement that fails fills a `Failure`** (`src/failure.h`) and
  returns false. The loop in `file_parser.cc` makes it a diagnostic and
  goes on at the next statement.
- **No exceptions, no globals.** One parse of one file uses one thread
  and touches only its own `SourceFile`.

### The stages after the parse

**The netlist** (`netlist.h`, `src/netlist/build.cc`). The parse gives one
tree for each file. `build_netlist` follows the include lines and gives
one `Level` for the top (the first run), one for each `.subckt` body (with
the definition it is written inside, and where the definitions it
replaces are written), and one for each later `.alter` run (its
statements alone). An item of a level is a pointer to its record with its
file (`Item<T>`), so nothing is copied. A `.if` block is an `IfBlock` with
one `Level` for each branch: the build does not choose a branch, because
the choice needs parameters. `join_nodes` (`src/netlist/connect.h`) gives
the nodes that the `.connect` statements of a level join, and their
problems.

**Parameters** (`eval.h`, `src/eval/`). A `ParamScope` is one level of
parameters: the top level, or one instance of a subckt
(`parent.child()`). `define` gives it a `.param`, `pass` a value from the
X line, and `get` computes a value on demand and keeps it. The rules are
the ones measured on HSPICE (which definition of a name a level reads
under `parhier`, the tolerance of `==`, `1/0`, and so on); each is a
comment next to its code. Three files are worth knowing:

- `expr.cc` parses the text of an expression into a tree. A long chain
  `a+b+c+...` is one node with a list, so its length is no depth.
- `math.cc` is the arithmetic and the built-in functions.
- `evaluation.cc` computes one value: it follows the names an expression
  reads, finds loops, and stops before the stack of the program runs out
  (`limits.h`).

Each definition keeps its `Origin`: what wrote it (a `.param`, a `.subckt`
default, an `X`-line value, a function, `.temp`, `.option tnom` or the
engine) and the file and spans of its name and value. An evaluation given a
`Trace` records, depth first, each definition it reads with its level and
value, each call of a `.param` function, and its notes (a statistical
function at its nominal value, `time` read as 0, `asin` out of range, a far
read); a traced evaluation does not use the values the levels keep. An
evaluation is told what its text is: an element value or a card item cannot
call a statistical function directly (golden `stat_direct`). The errors stay
structured (`EvalError`): a loop names its cycle, and a value with a fault of
its text (`Value::fault`) has an error that names the fault.

**The parameters of a netlist** (`levels.h`). `define_statements` gives a
scope the `.param` lines of a level, and `activate` finds the active
branch of each `.if` block. `top_level` does both for the top, with
`temper` and `.option parhier`.

**The walk down the hierarchy** (`src/hier/walk.h`). `HierarchyWalk`
knows how an X line makes an instance: which definition it calls (the
nearest one), the parameters of the instance, its active `.if` branches,
and the X lines that cannot be followed (no definition, a wrong number of
nodes, a subckt inside itself, more than 256 levels). It does not know
what the lines are for. A reader derives from it and gets four calls:
`enter` a level, an `element` line, `leave` the level, a `problem`. A
fifth call, `follows`, asks the reader before the walk goes into an
instance: a reader that already knows what the instance holds answers
no, and the walk goes on after the X line. The readers are the list of
MOSFET models, the count of MOSFETs by model and the elaboration, so the
hierarchy is expanded by one piece of code.

**The creation order** (`src/hier/order.h`). HSPICE creates the instances
breadth-first, and the `.param` function that a call in a text takes can
depend on what the instances created earlier found for that text (golden
`func_sticky_local`, `func_shadow_scope`; the rule is written in
`spice/eval.h`). The walk gives its top level an `InstanceOrder` when a
subckt defines a function that the rule concerns, so other decks pay
nothing. At such a call the evaluation asks it what the earlier instances
found. It searches the instances once per function name and keeps the
result: breadth-first, each definition entered once per list of visible
definitions, at most 4,000,000 X lines (past it the call takes the nearest
definition). The counting walk keeps no instance in its memo in which the
rule was asked.

**Model selection** (`models.h`, `src/models/`). `for_each_mosfet_model`
is the small reader: it calls back with each MOSFET, its path, its size,
and the model or the bin that holds the size. `selector` answers "which
model for this line at this place" and follows the rules measured on
HSPICE; the elaboration asks it the same question.

**The counting walk** (`src/hier/count.h`). It sums what a reader
counts over the instances without reading every instance: it looks up
each subckt instance in a memo before the walk goes into it (`follows`).
The key of an instance holds what its counts depend on: its definition,
the definitions that its lines can find for a model or subckt name, the
values passed that are read, and how each parameter read from above is
bound. So a hierarchy of 300 million MOSFETs is counted in a fraction of
a second. The comment at the top of `count.cc` is the argument that two
instances with the same key have the same counts; read it before a
change there. Its readers: the count of MOSFETs by model (`model_usage`
in `models.h`, `src/models/usage.cc`; `spice_models --summary`), which
`tests/usage_test.cc` and `tests/fuzz.py usage` compare with the tally
of `for_each_mosfet_model`; and the facts of the hierarchy
(`src/hier/facts.h`: the copies of each definition, the bindings of each
X line, the devices, the problems, the values that HSPICE rejects), whose
uses are the levels of the instances, so that the counts of an instance
stay small.

**Paths and roots** (`src/hier/path.h`, `src/hier/roots.h`). A walk or a
path starts at the top level or at any definition, a nested one inside
its text parents. `find_definition` gives the definition of a name or a
qualified name (`outer>cell`). `PathFinder` reads an instance or element
path as HSPICE names the instances: breadth-first, the instance created
first owns a full name, and an element path splits at its last `.`.

**Elaboration** (`circuit.h`, `src/elab/`). `elaborate` is the other
reader, and fills a `Circuit`:

- `instances`: the top level and each instance of a subckt, each with its
  parent, so a path (`X1.X2`) is built when someone asks for it;
- `nodes`: the ground (`0`, `gnd`, `gnd!`, `ground`), the nodes of the top
  level, the `.global` nodes, and the nodes inside each instance. A port
  is the node of the X line, not a node of its own;
- one list for each kind of device: `resistors`, `capacitors`,
  `inductors`, `voltage_sources`, `current_sources`, `mosfets`, `bjts`,
  `diodes`, `controlled_sources`, `mutual_inductors`. A device has its
  nodes as numbers, its values computed with the parameters of its
  instance, its `key=value` parameters as numbers, its multiplier (its
  `m` times the `m` of every X line above), and its model;
- `models`: the cards in use, with their parameters as numbers. A card
  inside a subckt can have other values in each instance (a macro model),
  so each set of values is a card of its own, shared by the instances
  that have the same values.

While it reads a level, the elaborator keeps a `Frame`: the names of the
nodes of that level, the nodes that its `.connect` statements join
(`join_nodes`: a node is the node of the name that its net keeps, a net
that holds a port is the port's node, and the problems of the statements
are problems of the circuit), and its V sources and inductors by name,
because F, H and K lines name them (also before their line: they are
bound when the level ends). `devices.cc` has one function for each kind
of line, and each one is short: find the nodes, compute the values that
`element_values` reads, find the model, add the device. `element_values`
is the one reader of the values of a line (each with its name and where
it is written), and `CardFinder::line_card` the one choice of the card of
an R, C, L, D or Q line; the answers about an element use them too.

What is **not** there, by decision: nothing computes a current, a charge
or a derivative, and nothing knows a matrix. The device structs are plain
data, ready for that code. Also not done yet:

- the function of time of a source (`pulse(...)`, `pwl(...)`) is kept as
  its name and the text of its arguments, not as numbers;
- a controlled source given by an expression (`vol='v(a)*2'`) is kept as
  written (`Form::Behavioral`);
- `.ic`, `.nodeset` and the analysis lines are not read, and a node
  cannot be found by its full name yet;
- an element of another letter (J, T, W, ...) is kept as an `OtherDevice`
  with a warning: the parser does not know which of its words are nodes;
- a device takes about 400 bytes while the lists grow, so `elaborate`
  stops with an error at `ElabOptions::max_devices` (20 million).

Rules of the elaboration that were **not** measured on HSPICE: a port
named as a `.global` node is the port; a port named as the ground stays
the ground (with a warning when the X line gives another node); the `m`
of an X line is computed with the parameters of the level of the line;
the model of an R, C, L, D or Q line is the nearest card of that name;
only the `.global` lines of the top level count.

### How a deck is loaded

`src/deck/loader.cc` starts one task for each top file. A task reads one
file and parses it; when the parser finds an include line, the loader
starts a task for that file. One mutex guards the lists of the loader,
and it is never held while a file is read or parsed.

- A file is read once, however many lines include it. So an include
  cycle ends.
- A `.lib` file is read once for all of its sections.
- Includes that are not found wait until all else is read, then are
  looked for in the folders of `.option search`.
- At the end, `deck_order.cc` puts the files in the order of the deck.
  **The same deck gives the same `Deck`, with any number of threads.**

To debug, set `ParseOptions::threads = 1` (or `spice_dump --threads 1`):
no thread is started and every task runs on the calling thread, one after
the other.

### How to add things

- **A dot command:** add a line to `read_dot_command` in
  `src/parse/file_parser.cc` and write its `dot_...` function next to the
  others. If it needs a new kind of record, add the struct and its list
  to `Scope` in `tree.h`, a `RecordKind`, and a line in
  `tools/spice_dump.cc`.
- **An element:** add its letter to the switch of `read_element_line` in
  `src/element/element.cc`, and its reader to a file of that folder.
- **An error message:** add a `DiagnosticKind` and a function in
  `src/messages.cc`.
- **A built-in function:** add a line to the table `kFunctions1` or
  `kFunctions2` in `src/eval/math.cc`.

Then run the tests and update the expected outputs ("Tests" below).

## Two parameter engines, on purpose for now

Parameters and expressions are evaluated in two places of the engine:

- `src/eval/` — for the netlist stages (the model selector, the
  elaboration). Its own expression parser and arithmetic, a scope per
  instance level, values only.
- `src/query/old/expr/` with `src/query/old/params/` — for the queries. A
  resolver that works on the interned model and gives, with each value,
  the chain of definitions behind it and the caveats.

They implement the same HSPICE scope rules (`.option parhier`, the order of
instance values, `.param` lines and `.subckt` defaults, a text that reads its
own name) and `tests/selector_test.cc` checks that the two agree on
MOSFET sizes and bins. The pure bin rules are shared
(`src/models/bin_rules.h`).

They are not merged. Where their arithmetic differed, the decks of
`scripts/hspice_kit/engines` measured HSPICE: division by zero (`x*1e28`),
truth (from `1e-28`), `exp` (argument clamped at 80), `log` and `db` at 0
(read as 1e-28), `asin`/`acos` out of range (0), `pow` and `pwr` of a zero
base (0), and `min`/`max` (exactly two arguments). Both engines give
HSPICE's result in each case, and the tests name the decks. They still
differ in forms that HSPICE was not asked about: parts of the grammar and
where a result that is not finite stops. They also differ on `.if`: the selector evaluates the conditions for
each instance, the queries read every branch and say so in a caveat.
Unifying them is a behavior decision, not a refactor.

## Where the behavior comes from

The reference is HSPICE P-2019.06, not a document. Every rule that looks odd
was measured:

- `golden/cases/<name>/` holds a deck, HSPICE's listing and the expected
  answers; `golden/NOTES.md` records each finding by topic.
- `scripts/hspice_kit/` holds the kits that were run on HSPICE and the
  record of the comparison rounds (`scripts/README.md` maps the folder).
- A comment that names a golden case or a deck (``golden `ovr_self_local` ``,
  ``deck `c_dup_key` ``) marks a rule that was measured. Keep the rule and
  the citation when you move the code.

Rules that were not measured say so where they are written: the list at
the end of "The stages after the parse" for the elaboration, and
"Choices not probed" in `golden/NOTES.md` for the queries.

## What a change must keep

- **Text is behavior.** Messages, caveats, reasons and diagnostics are read
  by tools and matched by tests: the wording and the order are part of the
  interface.
- **Order is behavior.** Diagnostics come in a documented order
  (`Netlist::diagnostics`). The spelling of a name in an answer is that of
  its first appearance, which depends on the order in which the lowering
  (`src/query/old/lower/`) meets the names. The same deck gives the same
  `Deck`, with any number of threads.
- **Cost is behavior.** The parser, the count of MOSFETs by model and the
  query loader are linear in the input by design. `query/tests/perf.rs`
  (ignored by default) gates load time, query time and peak memory;
  `tests/params_test.cc` and `tests/hier_test.cc` pin work counts.
  [NOTES.md](NOTES.md) holds the measurements and what keeps the code
  fast. Before a change in `src/text/`, `src/scan/`, `src/hier/walk.cc`
  or `src/models/`, measure; after it, measure again.
- **A latent bug gets its own commit**, with the golden case or deck that
  shows HSPICE's answer.

## Tests

The engine. `ctest --test-dir build` runs every row but the last two. The
C++ tests (the `.cc` rows) are GoogleTest tests in one program,
`build/spice_tests`; `build/spice_tests --gtest_filter='Lower.*'` runs one
suite.

| Test | What it checks | Needs |
| --- | --- | --- |
| `unit_test.cc` | numbers, text decoding, `.lib` sections, the pool, the loader | — |
| `eval_test.cc` | the evaluator on its own: long and deep expressions, levels, `parhier`, loops, conditions, numbers as text | — |
| `order_test.cc` | the creation order of the instances, and the creation-order rule of `.param` functions on small forms of the golden cases | — |
| `elab_test.cc` | the circuit of small netlists: nodes, ports, global nodes, multipliers, model cards, sources bound by name, problems, the device limit, a subckt of 20,000 ports, the nodes that `.connect` joins | — |
| `element_values_test.cc` | the values of each kind of element line, the card of a line that is not a MOSFET, the bins passed and the ranges compared by the choice of a model | — |
| `query_test.cc` | the table of names, the matching of names, the reading of a statement byte by byte, the name that a net joined by `.connect` keeps, the key of a net and of ground | — |
| `expr_test.cc` | the tree, the errors and the value of an expression, as the queries read it | — |
| `rcl_test.cc` | the reading of an R, C or L line: one test for each form of the words after the nodes | — |
| `lower_test.cc` | the model that the load of a small deck gives: what each kind of statement and element line gives, the include walk and its diagnostics | — |
| `hier_test.cc` | the hierarchy of a small deck: nodes, contexts, cycles, the budget | — |
| `paths_test.cc` | the walk of an instance path: its levels, the names that continue a wrong path, two elements with one full name, a hidden device, a deck without a top level, the caveats, the paths below a scope, the cuts of a path | — |
| `params_test.cc` | the resolution of parameters on small decks: which definition wins, the reasons, the depth limit, the `.if` branches, and the work of a call, which grows linearly with the deck | — |
| `resolve_test.cc` | the queries `resolve_param`, `resolve_element` and `resolve_model`: the scope that a path names, the parameters of a line, values that HSPICE measured on golden decks, the caveats of a value, the card and the bin of an element, the items of a card | — |
| `selector_test.cc` | the query engine against the model selector, on 53 decks: every MOSFET has the same model, L and W in both, and `resolve_model` chooses the card (the bin) that the selector chooses, or none for a reason of the same kind | — |
| `nets_test.cc` | the queries `net_info` and `trace_net`: the pins of a net and their roles, ground and `.global` names, names that a scope does not have, full node names, the nodes that `.connect` joins, where a trace goes and where it stops (a net of every level, an `X` line that binds no port, a call cycle), pages | — |
| `dspf_test.cc` | the DSPF reader: the chunks and the lines of a file (line ends, `\` joins, bytes that are not UTF-8, a run of lines with no end), the records and the values of R and C lines, the edges of blocks, which lines of a block are parasitics, the text that the parser reads, a block over the size that is held, a scan of one block, the stamp of a file; the default terminal names of a device, the count of the names of a back-annotated file that do not fit, the diagnostic of each reason | — |
| `dspf_engine_test.cc` | the DSPF files of the engine: the blocks of an included DSPF given to its definition (with and without the parser's supply), its parasitic lines read once, the logical net of a node with `.connect`, paths through the levels it flattens and to a parasitic line, a file that changed, the names of a `.option sim_dspf` file below its scope, its scopes and the default terminal names | — |
| `included_test.cc` | a DSPF that the deck includes: the text that the parser reads and its line map, a block over the size that is held, the physical view of a net, the parasitic pins on a set of nodes, a node and an element that only parasitic lines name, the text of a definition, a file that changed after the load | — |
| `c_api_test.cc` | the C header of the query engine: a load and its errors, the texts that a caller gives in place of files, pages and arguments that are left out, the JSON of an error | — |
| `editor_test.cc` | the tables of a document for an editor: the levels and definitions, what each word was read as, the outline, the diagnostics | — |
| `language_test.cc` | the places of a file as written (the `\` joins, wide characters, a `.lib` section), the statements of a text, the folds and the limit of an editor, the split of a long file (the copy is the original, what stays whole, the title, the names) | — |
| `usage_test.cc` | the count of MOSFETs by model against the tally of the list: values passed and read, 2^40 MOSFETs under 40 levels, a parameter that reads differently in an `.if` condition, a read from far above | — |
| `tests/expected.py` | the output of `spice_dump` (3 modes), `spice_eval`, `spice_models` (list and `--summary`) and `spice_elab` (counts and `--list`) on every deck of the repository (455 decks), and the parse of each text of `tests/snippets.json`, against `tests/expected/` | Python |
| `tests/golden.py` | the circuit against HSPICE: the value of each resistor and the counts of the 188 decks of `golden/cases` that HSPICE ran. 181 are the same; 7 are known differences, each with its reason in the script | Python |
| `tests/models_cli.py` | what `spice_models` tells its user: the messages on stderr and the exit status, on small decks made in the script | Python |
| `tests/answers.py` | the answers of the query engine on the questions that `ask --explore` (the Rust tool over the binding) finds for every deck: those that the binding reads and writes again against those of `spice_query`, and those of `spice_query` against the kept ones (`tests/expected/answers.txt`: a digest for each deck) | Python, Rust build |
| `tests/fuzz.py` | many small random decks. `mutations`: `spice_dump` ends, with no crash and in time. `circuit`: the MOSFETs of the circuit of `spice_elab` are the rows of `spice_models`. `usage`: the counts of `spice_models --summary` are the tally of its rows | Python; run by hand |

`tests/decks/` holds one small deck for each group of rules (bins, the
hierarchy, `parhier`, `.if` blocks, the forms of a MOSFET line, options,
errors, values; for the elaboration: every kind of device, nodes, model
cards, problems). Read them with their expected output to learn a rule;
add a line to one when you fix a rule.

After a wanted change of a result:

```bash
python3 tests/expected.py --update
```

and read the diff of `tests/expected/` before you commit it. The kept
outputs (`tests/expected/*.txt`, with the texts of `tests/snippets.json`)
stand where a comparison with the Rust engine stood: they were its
outputs when it was removed, but for the differences that
[NOTES.md](NOTES.md) lists.

`tests/answers.py` needs the Rust tool `ask`:

```bash
cargo build --release -p netlist-query --example ask
python3 tests/answers.py
```

To run with the sanitizers, make a second build and point the scripts at
it:

```bash
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -O1"
cmake --build build-asan -j
build-asan/spice_tests
SPICE_DUMP=build-asan/spice_dump SPICE_EVAL=build-asan/spice_eval \
  SPICE_MODELS=build-asan/spice_models SPICE_ELAB=build-asan/spice_elab \
  python3 tests/expected.py
```

(`-fsanitize=thread` for the thread sanitizer. Only the parse uses
threads.)

The Rust front end and the Python code:

| What | Where | Run |
|---|---|---|
| The queries through the public API of the binding | `query/tests/` (`hier/`, `golden/` by topic) | `cargo test -p netlist-query` |
| Speed and memory gates | `query/tests/perf.rs` | `cargo test --release -p netlist-query --test perf -- --ignored --test-threads=1 --nocapture` |
| The language server, as sessions of an editor | `lsp/tests/session.rs` | `cargo test -p netlist-lsp` |
| The copy of a file in parts, read by the parser | `lsp/tests/split.rs` | same |
| Python API, MCP server | `pybind/tests/`, `mcp_server/tests/` | need the built Python module (see the README); not run in CI |

CI (`.github/workflows/build.yml`) runs `cargo fmt --check`, `cargo check`,
`cargo test --release` and `cargo clippy` on `netlist-query` and
`netlist-lsp`. Its job for the engine builds it, runs `ctest`, builds
`ask` and runs `tests/answers.py`.

## Known design debts

`docs/KNOWN_ISSUES.md` lists the defects that were seen in the code and left
alone, and `golden/NOTES.md` ("Choices not probed") the rules that no HSPICE
run has confirmed yet. The debts below are structural, known, and were left
because fixing them changes a public type or the data model, not only the
structure:

- **Netlist order is rebuilt.** The parser keeps one list per kind of
  statement in a level, so the order of statements of different kinds is
  recovered afterwards: an `.if` block records how many items of each
  list come before it (`BlockPlace` in `include/spice/netlist.h`), and
  `in_order` (`include/spice/levels.h`) puts the items of a level and of
  its active branches back in netlist order. One ordered sequence per
  level in the parse tree would remove both.
- **Two parameter engines** (above).
