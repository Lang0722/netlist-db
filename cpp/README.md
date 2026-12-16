# spice — the HSPICE netlist front end in C++

A C++17 library that reads an HSPICE deck (the top files and every file
they include) into a parse tree, in parallel, computes its parameters,
tells which model each MOSFET uses, and expands the hierarchy into a flat
circuit for a simulator. The first stages are a port of the Rust code of
this repository (`src/parser/`, `src/eval/`, `src/models/`); the last one,
the elaboration, is new here. All of it is written by hand: no lex, no
yacc, no other library, no exceptions.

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

## Status

| Part | State |
| --- | --- |
| Parser: text, statements, elements, `.subckt`, `.lib`, `.include`, `.option search`, `.prot`, `.alter`, title line | done, same output as the Rust parser |
| Netlist build: includes followed, `.if` blocks, the table of subckts | done, same results as Rust |
| Expressions and parameters: `'a*2'`, `.param f(x)=...`, subckt parameters, `parhier`, `.if` conditions, `temper` | done, same values as Rust |
| Model selection: the model or the bin of each MOSFET through the hierarchy | done, same rows as Rust. **To be reworked** when the simulator exists |
| The query engine: every query of the Rust crate `netlist-query`, which is now a binding over it | done, same answers as the Rust engine was (see `docs/RETIRING_THE_RUST_ENGINE.md`) |
| The tables of a document for an editor, which the language server `netlist-lsp` reads | done, same answers of the server as on the Rust parser |
| Elaboration: the flat circuit (instances, nodes, devices with their values, model cards) | done. Checked against HSPICE on the golden decks and against the model selection; no Rust code to compare with (see `NOTES.md`) |
| Device equations (currents, charges, derivatives) and the matrix | **not started, on purpose**: the circuit is their input |

"Same as Rust" is what the tests below measure, with the differences
listed in `NOTES.md`. It is not a proof.

## Build and test

```bash
cmake -S cpp -B cpp/build
cmake --build cpp/build -j
ctest --test-dir cpp/build
```

This builds the library `libspice.a` and these programs:

| Program | Use |
| --- | --- |
| `spice_dump deck.sp` | prints the parse, one record a line |
| `spice_eval deck.sp` | prints the value of each top-level parameter |
| `spice_models deck.sp` | prints the model of each MOSFET (`--summary`: counts; `--subckt NAME`: one subckt as the top) |
| `spice_elab deck.sp` | prints the circuit: its counts and its problems (`--list`: every device; `--nodes`; `--mosfets`; `--subckt NAME`) |
| `spice_bench deck.sp` | prints the time and the memory of a parse |
| `spice_query deck.sp [--top NAME] < questions` | answers the questions about the deck (with `--top`, the subckt `NAME` is the top level), one a line, as JSON (the queries: see the top of `tools/spice_query.cc`) |
| `unit_tests`, `eval_tests`, `elab_tests`, `query_tests`, `expr_tests`, `rcl_tests`, `lower_tests`, `hier_tests`, `params_tests`, `paths_tests`, `resolve_tests`, `selector_tests`, `nets_tests`, `dspf_tests`, `included_tests`, `c_api_tests`, `editor_tests` | the unit tests |

These tools are the first thing to reach for when a deck is read in a way
you did not expect: `spice_dump` for the syntax, `spice_eval` for a value,
`spice_models` for a model, `spice_elab` for the circuit.

## Where things are

The code is in layers. A folder uses only the folders above it in this
table.

| Folder | What it holds |
| --- | --- |
| `include/spice/` | The public API, one header for each stage: `parser.h` and `tree.h` (the parse), `text.h` (the text of a file as the parser reads it, for a caller that gives a text in place of a file), `netlist.h` (the netlist), `eval.h` (parameters), `levels.h` (the parameters of a netlist level), `models.h` (MOSFET models), `circuit.h` (the flat circuit); `diagnostic.h`, `span.h`. `query.h` is the query engine for other languages: a C header with a loaded deck as a handle and each query as one function that answers JSON text (the Rust crate `netlist-query` is a binding over it). `editor.h` is the C header of a document for an editor: its tables, read in place |
| `src/text/` | Bytes to text (`decode`: UTF-8, line ends, `\` lines), classes of characters (`chars`), numbers to text (`number_text`) |
| `src/scan/` | The small readers: numbers, names, values, separators, lines. `cursor.h` is the place to start |
| `src/*.h` | What all folders share: every error message (`messages`), the names of dot commands (`command_names`), why a statement failed (`failure.h`), the texts that cross a C header (`c_text.h`) |
| `src/element/` | One file for each family of element lines (R/C/L, V/I, M, Q/D, X, E/F/G/H, K) |
| `src/parse/` | The parse of one file: its statements (`file_parser`), `.subckt` and `.data` blocks, the title line, `.prot` |
| `src/deck/` | The files of a deck: the loader, the pool of threads, paths, `.lib` sections, the final order |
| `src/eval/` | Parameters: the expression parser (`expr`), the arithmetic of HSPICE (`math`), the levels of parameters (`scope`, `scope_data`), one evaluation (`evaluation`) |
| `src/netlist/` | From the parse to one netlist (`build`), and its parameters level by level (`levels`) |
| `src/models/` | Model selection: the MOSFET line (`mos_line`), the models of a level and the choice of a bin (`selector`, `bin_rules`), the list of MOSFETs with their models (`rows`) |
| `src/hier/` | The walk down the hierarchy (`walk`): one instance after the other, for a reader that derives from it |
| `src/elab/` | Elaboration: instances, nodes and model cards (`elaborator`), one function for each kind of device (`devices`), how HSPICE reads an R, C or L line (`rcl_line`), the model of a line that is not a MOSFET (`card_finder`), names (`circuit`) |
| `src/query/` | The query engine, which the Rust crate `query/` binds (see `docs/RETIRING_THE_RUST_ENGINE.md`): the table of names (`interner`), the matching of names (`names`), the text of a statement read again byte by byte (`text`), the model that the queries read (`model`), the load of a deck (`load`), which name names which definition (`defs`), how answers write places and names (`show`), the answers and their JSON (`answers`, `json`), the C header over the queries (`c_api`: the one place that catches an exception, of the standard library, so that none crosses into another language), the hierarchy that the load works out (`hier`), how HSPICE reads the words after the nodes of an R, C or L line (`rcl`), the key of a net and the nets of a definition as the queries read them (`netkey`), the pins of a definition by net (`net_index`) and the nets that `.connect` statements join (`connect`), the forms of lines that HSPICE rejects, which the load reports (`rejects`), and the queries: `overview` (`summary`, `diagnostics`), `subckts` (`list_subckts`, `subckt_info`, `subckt_text`), `instances_of` and `element_info`, with the caveats of `.alter` blocks (`other_runs`) and of `.connect` statements (`connect_notes`). `ids` holds the numbers that name a thing of the model, `rows` a table of rows of different lengths, `flat_map` a table from a pair of numbers to a number, `lazy` a value of the deck, or of each definition, that its first reader computes, `name_set` a set of names in any letter case, `line_map` the line of a file of each line of a text that leaves lines of the file out, `kept` the elements that a query lowered after the load (the parasitic lines of a DSPF that a path named) |
| `src/query/expr/` | The expressions as the queries read them: `parse` (the tree of an expression and the names it uses), `eval` (its value, with the parameters and the `.param` functions of an environment that the caller gives), `builtins` (the built-in functions, with the rules measured on HSPICE). The model selector has its own grammar in `src/eval/`; the two are kept apart until the forms where they differ are measured on HSPICE |
| `src/query/lower/` | The lowering: one walk of the parse tree in the order of the deck that fills the model. `walk` (the statements, `.subckt`, `.param`, `.if`, `.alter`), `include`, `diagnose` (the diagnostics of the parser in the words of the queries), `statements` (`.model`, `.option`, `.connect`, the commands), `sweeps`, `elements` and `element_values` (the element lines and their parameters), `prepass` (the MOSFET model names, read before the walk) |
| `src/query/hier/` | The analysis of the hierarchy, run once at the end of the load. `tables` (what the search reads of each definition), `search` (one node for each definition in each context of lookup scopes; the call cycles), `reentry` (the cycles that the search could not see from the root), `analyze` (the copies of each node, the expanded totals), `checks` and `messages` (its diagnostics), `rejections` (the count of what the load set aside, for the note of the totals) |
| `src/query/paths/` | The walk of an instance path such as `x1.x2.m1`, as a literal search: an instance name may hold a `.`, so a path can have more than one reading. `elem_names` (the elements of a definition by name), `bind` (which definition an `X` line calls, in the lookup scopes of its place), `search` and `walk` (the readings of a path, the one that is kept, its levels and multiplicities, the errors with their suggestions), `caveats` (what the answer of a path must say: port counts, a call cycle, a multiplicity of zero, names used twice), `instance_scope` (the instance that a path names, as the scope of a query about its parameters or its nets), `below` (the paths below a scope that another tool writes with a divider, `XB0/XI0/MN1`: each prefix found once), `flattened` and `flat` (the element names of a flattened DSPF that hold a path, `XI0/MN1`, and the walk of a path into them) |
| `src/query/params/` | The resolution of parameters, for one instance path at a time. `resolver` (which definition of a name wins at a level of the path, and the value of a name, a text or a function call; `temperature` is its part for `temper`), `funcs` (which function a call uses, with the creation-order rules measured on HSPICE) and `creation_order` (the walk of the instances in the order HSPICE creates them), `index` (the lists of definitions of a scope by name), `graph` (the definitions that a value was computed from, for the chain and the caveats of an answer), `fail` (why a value has none), `budget` (the limits of one call, and the thread with a large stack that deep decks need), `reasons` and `format` (the wording of the reasons and caveats), `scope` (the levels of a path), `cond` (whether HSPICE takes an `.if` branch that holds `.connect` statements, for the load). The queries: `resolve_param` (a parameter as an instance sees it), `resolve_element` (the parameters of an element line) and `resolve_model` (the `.model` card of an element and its items, with `card_choice`: the nearest card on the instance path and, for a MOSFET, its bin, by the rules of `src/models/bin_rules.h`); with `element_items` (which parameters a line has: the value of an R, C or L line, the values of a source, the overrides of an `X` line), `source_t0` (the value of a source function at t=0, which `.op` uses when the line has no DC value) and `path_m` (the multipliers of the `X` lines of a path) |
| `src/query/nets/` | The queries about nets, for one instance at a time; nothing is expanded. `chain` (the instance that a scope path names and the instances above it), `found_net` (a net of a definition by its name: a net with pins, a port, ground, a `.global` name, nodes that `.connect` joins; and what a pin list can miss), `net_at` (the answer for a net as written in its scope: the pins with their roles, the caveats), `net_info` (the query, which also reads an HSPICE full node name such as `x1.x2.n` below the scope) and `trace_net` (where a net goes through ports, breadth-first, down into instances and up along the path of the scope) |
| `src/query/dspf/format/` | The DSPF format and its reader: a file read as a stream, a `*\|NET` block at a time, so memory follows one block and not the file. `lines` (the lines of a file in chunks of whole lines, decoded as the parser decodes a file, the next chunk read on a thread), `syntax` (the kind of a line, the `*\|` records, the words and the value of an R or C line), `edges` (where a block starts and ends: the one rule of both passes), `facts` (the first pass: the block names, the ports of the first `.SUBCKT`, the header characters; and the detection of a DSPF), `block` (a block while it is read: its node names are interned in the block), `classify` (which R and C lines of a block are parasitics: a union-find over the nodes of its resistors), `scanner` (the second pass: each block held until it ends, classified, given to a sink and dropped; a block over 256 MiB is counted, not held), `source` (what the load holds of a block and of a file to read it again) |
| `src/query/dspf/` | The DSPF files of a loaded deck (`files`: the blocks of a file that the load holds, and a file of `.option sim_dspf` with its scope) and what the answers say of them: `parasitics` (the parasitics of a net, the rows of `summary`, the caveats of `subckt_info`), `lookup` (the block of a net asked below the level where the file has it: by its path below the scope, or through the ports of the instances above), `fit` and `diags` (how the names of a back-annotated file fit the netlist, and one diagnostic for each file and reason). `back_annotated/`: the load of a `.option sim_dspf` file (`attach`), the names of its blocks and of its `*\|I` records below the scope (`names`), and the default terminal names of `.option BA_TERMINAL` (`terminal`). `included/`: the read of a DSPF that the deck includes, which gives the parser the file without its parasitic lines (`read`), and its blocks given to the definitions that its lines were lowered into (`attach`). What the answers need of the lines of an included file is read again from the file (`reread`): the logical net of a block and of the blocks that `.connect` joins (`logical`), and a parasitic line as an element of its definition (`element`) |
| `src/editor/` | A document for an editor (the language server `lsp/` reads it through the Rust module `netlist_query::editor`): one parse of a file with what it includes, kept as flat tables and not as a tree. `document` (the load, the files, the tables), `names` (the levels, the definitions, and what each word of a file was read as), `outline` (the entries of the outline: the subckts of a level, then its other statements), `faults` (the diagnostics, each with the text that it marks), `c_api` (the C header `editor.h`) |
| `tools/`, `tests/` | The programs and the tests |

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
one `Level` for the top and one for each `.subckt` body. An item of a
level is a pointer to its record with its file (`Item<T>`), so nothing is
copied. A `.if` block is an `IfBlock` with one `Level` for each branch:
the build does not choose a branch, because the choice needs parameters.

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
`enter` a level, an `element` line, `leave` the level, a `problem`. The
two stages below are its two readers, so the hierarchy is expanded by one
piece of code.

**Model selection** (`models.h`, `src/models/`). `for_each_mosfet_model`
is the small reader: it calls back with each MOSFET, its path, its size,
and the model or the bin that holds the size. `selector` answers "which
model for this line at this place" and follows the rules measured on
HSPICE; the elaboration asks it the same question.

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
nodes of that level, and its V sources and inductors by name, because F,
H and K lines name them (also before their line: they are bound when the
level ends). `devices.cc` has one function for each kind of line, and
each one is short: find the nodes, compute the values, find the model,
add the device.

What is **not** there, by decision: nothing computes a current, a charge
or a derivative, and nothing knows a matrix. The device structs are plain
data, ready for that code. Also not done yet:

- the function of time of a source (`pulse(...)`, `pwl(...)`) is kept as
  its name and the text of its arguments, not as numbers;
- a controlled source given by an expression (`vol='v(a)*2'`) is kept as
  written (`Form::Behavioral`);
- `.connect`, `.ic`, `.nodeset` and the analysis lines are not read, and
  a node cannot be found by its full name yet;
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

Then run the tests and update the expected outputs (below).

## How a deck is loaded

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

## Tests

| Test | What it checks | Needs |
| --- | --- | --- |
| `unit_tests` | numbers, text decoding, `.lib` sections, the pool, the loader | — |
| `eval_tests` | the evaluator on its own: long and deep expressions, levels, `parhier`, loops, conditions, numbers as text | — |
| `elab_tests` | the circuit of small netlists: nodes, ports, global nodes, multipliers, model cards, sources bound by name, problems, the device limit, a subckt of 20,000 ports | — |
| `query_tests` | the table of names, the matching of names, the reading of a statement byte by byte, the name that a net joined by `.connect` keeps, the key of a net and of ground | — |
| `expr_tests` | the tree, the errors and the value of an expression: the tests of the Rust crate `netlist-expr` | — |
| `rcl_tests` | the reading of an R, C or L line: one test for each form of the words after the nodes | — |
| `lower_tests` | the model that the load of a small deck gives: what each kind of statement and element line gives, the include walk and its diagnostics | — |
| `hier_tests` | the hierarchy of a small deck: nodes, contexts, cycles, the budget | — |
| `paths_tests` | the walk of an instance path: its levels, the names that continue a wrong path, two elements with one full name, a hidden device, a deck without a top level, the caveats, the paths below a scope, the cuts of a path | — |
| `params_tests` | the resolution of parameters on small decks: which definition wins, the reasons, the depth limit, the `.if` branches, and the work of a call, which grows linearly with the deck | — |
| `resolve_tests` | the queries `resolve_param`, `resolve_element` and `resolve_model`: the scope that a path names, the parameters of a line, values that HSPICE measured on golden decks, the caveats of a value, the card and the bin of an element, the items of a card | — |
| `selector_tests` | the query engine against the model selector, on 53 decks: every MOSFET has the same model, L and W in both, and `resolve_model` chooses the card (the bin) that the selector chooses, or none for a reason of the same kind | — |
| `nets_tests` | the queries `net_info` and `trace_net`: the pins of a net and their roles, ground and `.global` names, names that a scope does not have, full node names, the nodes that `.connect` joins, where a trace goes and where it stops (a net of every level, an `X` line that binds no port, a call cycle), pages | — |
| `dspf_tests` | the DSPF reader: the chunks and the lines of a file (line ends, `\` joins, bytes that are not UTF-8, a run of lines with no end), the records and the values of R and C lines, the edges of blocks, which lines of a block are parasitics, the text that the parser reads, a block over the size that is held, a scan of one block, the stamp of a file; the default terminal names of a device, the count of the names of a back-annotated file that do not fit, the diagnostic of each reason | — |
| `included_tests` | a DSPF that the deck includes: the text that the parser reads and its line map, a block over the size that is held, the physical view of a net, the parasitic pins on a set of nodes, a node and an element that only parasitic lines name, the text of a definition, a file that changed after the load | — |
| `c_api_tests` | the C header of the query engine: a load and its errors, the texts that a caller gives in place of files, pages and arguments that are left out, the JSON of an error | — |
| `tests/expected.py` | the output of `spice_dump` (3 modes), `spice_eval`, `spice_models` (list and `--summary`) and `spice_elab` (counts and `--list`) on every deck of the repository and of `tests/decks/` (455 decks), against `tests/expected/` | Python |
| `tests/golden.py` | the circuit against HSPICE: the value of each resistor and the counts of the 188 decks of `golden/cases` that HSPICE ran. 173 are the same; 15 are known differences, each with its reason in the script | Python |
| `tests/parity.py` | the same outputs against the Rust tools | Rust build |
| `tests/answers.py` | the answers of the query engine on the questions that `ask --explore` (the Rust tool over the binding) finds for every deck: those that the binding reads and writes again against those of `spice_query`, and those of `spice_query` against the kept ones (`tests/expected/answers.txt`: a digest for each deck) | Rust build |
| `tests/fuzz.py` | random small decks against the Rust parser | Rust build |
| `tests/fuzz_values.py` | random decks of parameters, and of models in a hierarchy, against the Rust evaluator and selector; `circuit`: the MOSFETs of the circuit against the rows of `spice_models` | Rust build (not for `circuit`) |

`tests/decks/` holds one small deck for each group of rules (bins, the
hierarchy, `parhier`, `.if` blocks, the forms of a MOSFET line, options,
errors, values; for the elaboration: every kind of device, nodes, model
cards, problems). Read them with their expected output to learn a rule;
add a line to one when you fix a rule.

`ctest` runs the first five. After a wanted change of a result:

```bash
python3 cpp/tests/expected.py --update
```

and read the diff of `tests/expected/` before you commit it.

To compare with the Rust code:

```bash
cargo build --release --examples
python3 cpp/tests/parity.py
python3 cpp/tests/fuzz.py literals
python3 cpp/tests/fuzz.py mutations --count 20000 --seed 1
python3 cpp/tests/fuzz_values.py values --count 12000 --seed 1
python3 cpp/tests/fuzz_values.py models --count 6000 --seed 1
python3 cpp/tests/fuzz_values.py usage --count 4000 --seed 1
python3 cpp/tests/fuzz_values.py subckt --count 4000 --seed 1
```

The Rust side of each comparison is an example of the crate: `dump_parse`,
`dump_eval`, `model_select`.

To run with the sanitizers, make a second build and point the scripts at
it:

```bash
cmake -S cpp -B cpp/build-asan -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -O1"
cmake --build cpp/build-asan -j
cpp/build-asan/unit_tests && cpp/build-asan/eval_tests && cpp/build-asan/elab_tests
SPICE_DUMP=cpp/build-asan/spice_dump SPICE_EVAL=cpp/build-asan/spice_eval \
  SPICE_MODELS=cpp/build-asan/spice_models SPICE_ELAB=cpp/build-asan/spice_elab \
  python3 cpp/tests/expected.py
```

(`-fsanitize=thread` for the thread sanitizer. Only the parse uses
threads.)

## Performance, and the differences from the Rust code

See [`NOTES.md`](NOTES.md): the measurements, what keeps the code fast,
and every known difference from the Rust code and from HSPICE.
