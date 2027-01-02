# Architecture

This file is the map of the repository: what each part is for, how data
flows from a netlist file to an answer, the rules a change must keep, and
the design debts that are known. Each source file starts with a comment
that states its one job; this file says how they
fit together.

The engine is C++ and lives at the root of the repository. The language
server, the MCP server, the Python module and the command-line tools are
built on it.

## The parts

| Part | Path | What it is | Depends on |
|---|---|---|---|
| `spice` | `include/spice/`, `src/`, `tools/`, `tests/`, `CMakeLists.txt` | The engine: a C++17 library that reads an HSPICE deck (the top files and every file they include) into a parse tree, in parallel, computes its parameters, tells which model each MOSFET uses, elaborates the circuit for a simulator, and answers the queries of the tools below. Written by hand: no lex, no yacc, no other library, no exceptions. Its tests use GoogleTest (`third_party/`). | the C++ standard library |
| `netlist-lsp` | `src/lsp/`, `tools/netlist_lsp.cc` | A language server for editors (the VS Code extension is in `editors/vscode/`): outline, folds, diagnostics, go to definition, references, call trees, hover, and the values of parameters and elements in the text. It holds the protocol only: JSON-RPC, the loop and its threads, URIs, UTF-16 columns. The rules of the language are the engine's (`src/language/`). `netlist-lsp split` writes a copy of a long file in parts that an editor takes. | `spice` |
| `pybind` | `pybind/` | The Python module `netlist_db`: every query of the query engine (`src/query/`), answers as the JSON that the engine writes. One C++ file over the limited API of CPython 3.10, built by CMake (`SPICE_PYTHON`), which pip runs (scikit-build-core). | `spice` |
| `netlist-mcp` | `src/agent/`, `src/mcp/`, `tools/netlist_mcp.cc` | The tools with which an agent asks about a netlist (`docs/TOOLS.md`), and the MCP server that offers them. They are defined once, in `src/agent/`. The Circuit Workbench gives its agent the same ones. | `spice` |

Dependencies point one way: a part never reaches into the internals of
the part it uses. The two servers and the Python module are built with the
engine and call its C++. So does the engine of the Circuit Workbench
(`editors/workbench/circuit/engine/`).

## From a file to an answer

```text
        deck.sp, its included files and .lib sections
                            │
          the parser (src/scan, element, parse, deck)
                            │
           one parse tree for each file (`Deck`)
                            │
        src/netlist: one netlist of them (`Netlist`)
                            │
    src/eval: the parameters     src/models: the model selector
                            │
        src/hier: the walks down the hierarchy, the paths
            │                             │
  src/elab: the circuit,       src/dspf: the parasitics
  and the facts read from it              │
            │                             │
  src/signal: what drives                 │
  each net of the circuit                 │
            └──────────────┬──────────────┘
                           │
           src/query: the answers about a deck
            │              │                  │
  pybind        src/view: as a           src/editor, src/language:
  spice_query   designer looks at it     the answers about a text
                           │                  │
                src/agent: the tools     src/lsp: the protocol
                of an agent              netlist-lsp
                           │
                src/mcp: the protocol
                netlist-mcp
```

One parser reads a deck, and every stage below it uses the tree:

- **The circuit** (`src/elab/`). A walk goes down the hierarchy and gives the
  elaborator each different instance. The elaborator makes the circuit: the
  devices with their nodes, their values and their models. "The engine" below
  has a paragraph for each stage.
- **The way of a signal** (`src/signal/`). The circuit says what is on a net;
  this says what drives it and what follows it, from the transistors alone.
  "Signals" below has its parts.
- **The query layer** (`src/query/`). A session holds the deck, the
  `Netlist`, its DSPF files and the root, and makes the circuit on first use.
  The counts of the hierarchy (`facts`) and what HSPICE rejects in it
  (`diagnostics`) are read from the circuit: there is one set of checks. The
  answers about one instance path walk that path. A DSPF does not reach the
  netlist line by line. The load streams it a block at a time and gives the
  parser its text without the parasitic lines, and the answers that need those
  lines read the blocks again from the file.
- **A document of the editor** (`src/language/deck`) is one parse of a file
  with what it includes and the `.lib` sections it defines, the `Netlist` of
  each, flat tables made from them (`src/editor/`), and the query session on
  the `Netlist` of the file. So one load serves the tables, the answers about
  names and the values. The facts of the hierarchy are computed when the
  server asks, on a thread of its own. The answers about names read a place in
  its contexts: the instance paths that reach its level, else where it is
  written. A name that means the same in all of them, such as that of a cell,
  does not wait for the facts. A hover and the value hints ask the query
  session (`resolve_param`, `resolve_element`). A subckt that no open deck
  instantiates is read as the top cell of a session of its own, which the
  document keeps for its last four such subckts. The folds of a buffer and the
  split of a long file need no parse: they read the statements of the text by
  the parser's rules.
- **The Python module** (`pybind/`). Each method of `Netlist` asks one query
  without the GIL and gives the JSON that `query/json.h` writes, which
  `netlist_db/__init__.py` reads into a `dict`.
- **An agent** (`src/agent/`). A language model has little room and no use for
  JSON: a tool asks the queries and the `Navigator` (`src/view/`), and puts
  what they answer into a few lines that look like a netlist. A name is read
  as a designer writes it, or as another program does (`name_reader`). The
  tools know nothing of a protocol or a window. The MCP server holds the
  netlists that are open and passes the questions on. The workbench does the
  same with the one that its window shows.

## The engine

```cpp
#include "spice/circuit_index.h"
#include "spice/design.h"
#include "spice/levels.h"

const spice::Design design({"top.sp"});                     // 1. the parse tree (`deck`), one
                                                            //    netlist with the includes in
                                                            //    their places (`netlist`), and
                                                            //    the circuit (`circuit`)
spice::TopLevel top = spice::top_level(design.netlist);     // 2. the parameters of the top level
spice::EvalResult w = top.scope.get("w");                   //    w.ok, w.value or w.error
const spice::Circuit& circuit = design.circuit;             // 3. the circuit: each different
circuit.for_each_instance([&](const spice::Instance& x) {   //    cell once; its devices, one by one
    for (const spice::MosfetDevice& m : x.cell->mosfets) {
        x.full_name(m.name());                              //    `X1.X2.M1`
        circuit.node(x, m.nodes[spice::kGate]);             //    the number of its gate node
        circuit.models[m.model];                            //    the model that HSPICE chooses
    }
});
spice::CircuitIndex index(circuit);                         // 4. names, and what is on a node
spice::FlatNode out = 0;
if (index.find_node("x1.x2.out", out)) {
    index.for_each_pin(out, [&](const spice::Instance& x, const spice::Device& d, std::size_t pin) {
        ...                                                 //    the node is d.nodes[pin] in `x`
    });
}
```

Each stage is a call of its own for who needs it alone: `parse_deck`,
`build_netlist`, `elaborate` (one netlist can have many circuits, one for each
point of a sweep).

Nothing fails as a whole. A statement that does not read, or a file that
cannot be opened, becomes a `Diagnostic`; a parameter that cannot be
computed gives an `EvalError`; a MOSFET without a model or an X line that
cannot be followed gives an `ElabProblem`. Everything else is still there.

What is **not** there, by decision: the device equations (currents,
charges, derivatives) and the matrix. The circuit is their input.

The README says how to build, and has the table of the tools. The tools are
the first thing to use when a deck is read in a way that you did not expect:
`spice_dump` for the syntax, `spice_eval` for a value, `spice_models` for a
model, `spice_elab` for the circuit.

### Where things are

The code is in layers. A file uses only its own folder and the folders above
it in this table (`tests/layers.py` checks this).

| Folder | What it holds |
| --- | --- |
| `include/spice/` | The public API: `design.h` (all the stages with one owner), then one header for each stage: `parser.h` and `tree.h` (the parse), `text.h` (the text of a file as the parser reads it, for a caller that gives a text in place of a file), `netlist.h` (the netlist), `eval.h` (parameters), `levels.h` (the parameters of a netlist level), `circuit.h` (the circuit), `circuit_index.h` (what has a full name in it, and what is on a node), `analysis_plan.h` (what an analysis line runs), `output_plan.h` (what an output line or a measure reads); `diagnostic.h`, `span.h`. |
| `src/text/` | Bytes to text (`decode`: UTF-8, line ends, `\` lines), classes of characters, the quotes of a text and the one key of a name with a `\` in it (`chars`), numbers to text (`number_text`), names in any letter case (`interner`, `name_set`), the names close to a wrong one (`close_names`), the names of dot commands with their short forms (`command_names`), a digest of a list (`digest`), a table from the names of a list to their places (`name_table`), a table from a number to a number (`flat_map`), the file line of each line of a text that left lines out (`line_map`), the order of names with numbers in them (`natural_order`) |
| `src/scan/` | The small readers: numbers, names, values, separators, lines. `cursor.h` is the place to start |
| `src/*.h` | What the folders below share: every error message (`messages`), why a statement failed (`failure.h`) |
| `src/element/` | One file for each family of element lines (R/C/L, V/I, M, Q/D, X, E/F/G/H, K) |
| `src/parse/` | The parse of one file: its statements (`file_parser`), the dot commands that become records (`records`), the analyses with their sweeps (`analysis`), the output lines and the measures (`outputs`), `.subckt` and `.data` blocks (`blocks`), the title line, `.lib` lines (`lib_line`), `.prot`, what is said of the text itself (`text_notes`: other bytes than UTF-8, `;` comments, an encrypted file), the blocks it keeps as text (`unread_block`: `.variation`), the forms it keeps that HSPICE rejects or warns about (`kept_forms`, `value_faults`) |
| `src/deck/` | The files of a deck: the loader, the pool of threads, paths, `.lib` sections, the include lines of a file (`include_lines`), the final order. What a later read needs ("How a deck is read again" below): whether a file on the disk is still the one that was read (`file_stamp`), how each file was read (`file_read`), and whether two reads found the same, or would find it (`same_deck`) |
| `src/eval/` | Parameters: the expression parser (`expr`), the arithmetic of HSPICE (`math`), the levels of parameters (`scope`, `scope_data`), one evaluation (`evaluation`) and its limits (`limits.h`), and the expression that a simulator takes for a value that reads voltages (`reduce`) |
| `src/netlist/` | From the parse to one netlist (`build`), what it uses and does not have, taken from further files (`complete`), its parameters level by level (`levels`), the nodes that the `.connect` statements of a level join (`connect`), the nodes of an element line with the one rule for what net a name is (`level_nets`), and the walk over the `.if` branches and the definition bodies of a level as written (`level_walk`) |
| `src/models/` | Model selection (`selection`): the MOSFET line (`mos_line`), the `.option` values that choose models (`options`), the models of a level and the choice of a bin (`selector`, `bin_rules`), and the lines of an instance with their nodes and their `.connect` joins (`instance_nodes`) |
| `src/hier/` | The hierarchy: the walk down it, one instance after the other (`walk`); how an X line makes an instance (`instance`); the definitions by name, where a walk or a path can start (`roots`); instance and element paths, with the names that hold a `.` (`path`); the order in which HSPICE creates the instances, for the creation-order rule of `.param` functions (`order`); and the walk that reads each different instance once (`cells`), with what the contents of a subckt read (`reads`), the subckts that a path can re-enter (`reentrant`) and the numbers of the lists of definitions that a level sees (`lists`) |
| `src/elab/` | The readers of the walks. The circuit: its cells and model cards (`elaborator`), their nodes and the names in their instances (`nodes`), one function for each kind of device (`devices`), the `.ic` and `.nodeset` lines (`start_voltages`), what makes two cells one (`cell_contents`), its problems, each once (`problem_list`), the flat circuit that the cells stand for (`circuit`), the one reader of a path in the instances of a cell, with the names of its ports (`circuit_names`), the pins on each node of a cell (`cell_pins`), and the look-ups by a full name and by a node (`circuit_index`). The deck, the netlist and the circuit in one object (`design`). What the analysis lines run: their loops, points and times (`analysis_plans`). What the output lines and the measures read of the results, by the names that HSPICE finds (`output_plans`). The copies, bindings and devices of the hierarchy, read from the circuit (`facts`). What the lines of an instance say, once for every reader: the values of each kind of line (`element_values`), how HSPICE reads an R, C or L line (`rcl_line`), the model card of a line that is not a MOSFET (`card_finder`), the value of a source function at t=0 (`source_t0`), the nets of an instance by name (`instance_nets`) |
| `src/dspf/format/` | The DSPF format and its reader: a file read as a stream, a `*\|NET` block at a time, so memory follows one block and not the file. `lines` (the lines of a file in chunks of whole lines, decoded as the parser decodes a file, the next chunk read on a thread), `syntax` (the kind of a line, the `*\|` records, the words and the value of an R or C line), `edges` (where a block starts and ends: the one rule of both passes), `facts` (the first pass: the block names, the ports of the first `.SUBCKT`, the header characters; and the detection of a DSPF), `block` (a block while it is read: its node names are interned in the block), `classify` (which R and C lines of a block are parasitics: a union-find over the nodes of its resistors), `scanner` (the second pass: each block held until it ends, classified, given to the caller and dropped; a block over 256 MiB is counted, not held), `source` (what the load holds of a block and of a file to read it again) |
| `src/dspf/` | The DSPF files of a netlist (`files`), each read once, on first use: the read of an included DSPF that gives the parser the file without its parasitic lines (`read`), its blocks given to the definitions whose netlist it is (`included`), how blocks and `.connect` make the net of a node (`logical`), the files of `.option sim_dspf` with their scope and names (`back_annotated`), the default terminal names of a pin (`terminal`), a path through the levels that an included DSPF flattens (`flat_path`) |
| `src/signal/` | The way of a signal through the transistors of the circuit, as an engineer reads a schematic (docs/QUERIES.md, "Following a signal"). What a device does to its nets (`kinds`: by its line, and by its name where the deck does not have the PDK), what its value reads (`reads`), the nodes that are one net through a wire (`wires`), and for each cell its pins, its supplies and whether it is only one device (`cell_tables`). A flat circuit made where a question goes (`flat`), and what is on a net of it (`ties`). The transistors between a net and the supplies (`stages`), the loops that hold a state (`states`), which levels come together (`levels`), which way a signal goes through a switch (`feeds`), what makes a supply (`supplies`), and from these what decides a net and what follows it (`drivers`). The small cells as one step, computed once for all their instances (`blocks`), and the ports of a cell by what they do (`port_roles`). The walk back, forward or between two nets (`trace`) |
| `src/query/` | The answers about a deck. `session` is the load: the deck with the texts an editor supplies and with what an earlier load has read, the `Netlist`, the DSPF files, the root (also another one on the same parse), and on first use the circuit, the facts of the hierarchy, what the analysis lines run and what the output lines read. One file for each answer (`summary`, `diagnostics` with those of the DSPF files in `dspf_diagnostics`, `analyses`, `subckts` for `list_subckts`, `subckt_info` and `subckt_text`, `instances_of`, `devices`, `element_info`, `resolve_param`, `resolve_element`, `resolve_model`, `net_info`, `trace_net`, `trace_signal`, `net_summary`, `level_info`). What they share: the instance paths in words, with their caveats (`paths`), the element line of a path (`element`), the values with their chains (`values`), why a value has none (`reasons`), the nets of an instance path and their parasitics (`nets`, `net_parasitics`), what the `.alter` blocks and the sweeps change (`other_runs`), the reading order of the lines (`doc_order`), the statements of a level as written (`written`), pages (`page`), the closest names (`suggest`), places and names (`show`), a device with its values (`device_row`). For the questions about signals: the signal layer of the session with the names that the answers show (`signals`), the nets that an extraction cut into pieces (`net_names`), the pins of a net counted cell by cell (`net_tally`), the devices on some nets (`devices_on`), and the rows that stand for many (`patterns`, over `number_blocks`). `answers` and `json` are the answers and their JSON, `json_value` is a strict reader of the JSON that a program sends, and `json_rpc` has the envelopes of its messages for both servers |
| `src/view/` | A loaded netlist as a designer looks at it: level by level, with the names as they are written, and also where the netlist has no top level (a CDL export, a cell library: there its top cells start the paths). `navigator` has the questions and the way to a place (`Place`, `Net`); `devices` and `kinds` tell which device a line stands for (in a PDK, a transistor is an X line). `name_reader` knows what a name means that a person, a model or another tool wrote. Then one file for each subject: `nets` (what is on a net, through all levels), `find`, `facts` (what a block is made of, what is simulated), `parameters` (the number of a formula in one instance), `match` (mirrors and pairs), `checks` with `message_text` and `lines_of_cells`, `results` (the operating points of a listing), `result_files` (what simulations have left beside a netlist), `device_search` (the devices below a level that fit a filter) with `device_filter`, `device_sites` (in which instances they can be, by the real nets that they are on and by their paths), `device_values` and `pattern`, `changes` (what is different in two versions), `cell_file` with `cell_needs`, `named_files`, `file_lines` and `own_file` (a cell as a netlist of its own) |
| `src/agent/` | The tools of an agent, for a program in which a language model asks about a netlist. They are defined here once: `tools` has each one with its name, its description and its arguments (`given` reads those of a call), and `about` what a model is told about them. Each tool is one file, `circuit_level` is `level`, and its answer is a text that a model reads: short, close to a netlist, in parts when it is long. What they share: what a call is about, the open netlist, its level and the folder of the agent (`bench`), numbers and lists in words (`words`), an element, a check and a mirror as a line (`lines`), a row or a bus that stands for many (`rows`), some elements and nets as one part of a circuit (`part`), what is simulated (`simulated`), and what is different in two versions (`difference`). `netlists` keeps those that were asked about last, and reads the files again that have changed when it is asked about one |
| `src/mcp/` | The MCP server `netlist-mcp` (`tools/netlist_mcp.cc` is its `main`): `server` has the protocol, one message of JSON-RPC a line, and the tool `circuit_open`, which opens a netlist. All other tools are those of `src/agent/` |
| `src/editor/` | The tables of a document for an editor (the language server `src/lsp/` reads them), made from the parse and the Netlists of its deck (`src/language/deck`). `document` (the files, the tables), `names` (the levels, which are the Netlists', the definitions, and what each word of a file was read as), `outline` (the tree of the outline: the subckts of a level, then its other statements, with their names and details, and each `.lib` section of the document), `places` (a byte of a text as a line and a column of the file as written: the pieces of the lines that a `\` joins, which `src/text/decode` records), `faults` (the diagnostics, each with the text that it marks), `tables` (the rows of the tables) |
| `src/language/` | The language of an editor. Without a parse: `statements` (the statements of a text by the scanner's lines and the parser's block rules), `folds` (the regions an editor folds), `split` (the plan of the copy of a long file in parts). On the deck of a document: `deck` (one parse, its Netlists, the tables and the query session), `contexts` (the instance paths that reach a level, else where it is written), `reader` (what the lookups of a deck share), `asked` (what the word at a place asks for), `lookup` (where it is defined in a context), then one file for each answer (`definition`, `references`, `highlights`, `calls`, `nets`, `hover`, `hints`) as the plain values of `answers`, and `values` (what a hover and the hints share) |
| `src/lsp/` | The language server `netlist-lsp` (`tools/netlist_lsp.cc` is its `main`): `rpc` (the framing of the messages), `columns` (UTF-16 columns and bytes), `uri` (`file:` URIs and the paths of files), `changes` (what the editor changed in a text, put into it), `deck` (the deck of an open document, read with the texts of the editor), `protocol` (the shapes of the protocol, written with the engine's JSON writer), `events` and `evaluations` (the queue of the loop and the evaluations on threads), `session` and `requests` (the loop, the open documents, the waits and the answers), `split` (the command `netlist-lsp split`) |
| `tools/`, `tests/` | The programs and the tests. `tests/hspice/` holds the decks that HSPICE ran with what it printed, `tests/decks/` other decks, `tests/expected/` the kept outputs |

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
- **A `SourceFile` has what its own text says**, and is the same after that:
  decks share it. What depends on another file too, such as where an include
  line leads (`Deck::included`), belongs to the `Deck`.
- **No exceptions, no globals.** One parse of one file uses one thread
  and touches only its own `SourceFile`. An exception of the standard
  library (out of memory) is caught only where the C++ meets a caller
  outside it: the Python module (`pybind/module.cc`), and the language
  server around one message or one parse, so that the server goes on.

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

**What net a name is.** `src/netlist/level_nets.h` has the one rule, and
says it at its top: the `.connect` joins first, then a port, a name of
ground, a `.global` name, else a node of the level. `line_nodes` gives the
nodes of an element line, and `net_kind` applies the rule. The circuit
(`Elaborator::node`), the queries (`InstanceNets`), the DSPF files and the
language server (`language::net_of`) all call them. Each keeps only its own
way to store a net: a number, a key, a place in a file. A new reader of nets
must call them too. `tests/net_rules_test.cc` asks three of these readers for
the same nodes and compares each with HSPICE.

**Where a shared rule goes.** Before you write a loop over `.if` branches, a
check of an X line or a test of a name, look here: `for_each_branch` and
`for_each_level` (`src/netlist/level_walk.h`), `fits_ports` and
`is_multiplier` (`src/hier/instance.h`), `is_name_word`
(`src/element/shared.h`), `elements_of` (`src/models/instance_nodes.h`),
`for_each_written` (`src/query/written.h`, in netlist order), and
`src/text/chars.h`. A rule of HSPICE has one function, and each reader
calls it.

**Only the parser reads netlist text.** A query, the elaborator or the
editor takes what it needs from the parse tree. When a reader must look at
the text (to show a statement, or to find a section before the parse), it
calls the function that the parser calls: `line_kind`, `statement_start` and
`statement_end` (`src/scan/lines.h`) for the lines of a statement,
`dollar_comment` (`src/text/chars.h`) for a `$` comment, `read_command`
(`src/scan/words.h`) and `ends_section` (`src/parse/`) for a `.lib` section,
`command_of` for a short form of a command. When the tree does not hold a fact, add it to the tree.
Two readers have words of their own: `src/language/asked.cc`, for the word
under the cursor where the parse holds nothing (a line half typed), and
`src/dspf/format/`, because DSPF is another format.
`tests/one_parse_test.cc` holds the forms where two rules once disagreed.

**A line with an error stays in the tree.** Many decks have some lines that
HSPICE rejects: a slip, or a form of another simulator. Such a line must not
take a device, and the connections that it makes, away from every tool. So the
parser gives the error, and it keeps an element line whose nodes it read, with a
mark (`Record::has_error`). The words and parameters after the error can be
missing. The value just before text that does not read can be a part of a longer
one (the `a` of `k = a > b`): it has a fault, and no reader uses it. The circuit
has an error for such a line, and the answers about it have a caveat.

**A value that HSPICE rejects is a value with a fault** (`Value::fault`,
`src/parse/value_faults`): `{...}`, a `$` or a comment line inside quotes. The
parser reads its text and goes on, finds the fault, and gives one diagnostic for
the statement. So the queries, the editor and the circuit have the same error,
and each reader of the value has the reason why it has no number.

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
  reads and finds loops. A chain of names too long for the stack of the
  program is computed in parts, from its far end (`limits.h`).

No deck may use up a small stack: a thread of the language server has 512 KB
on macOS. So the limits count what takes the stack (levels of the hierarchy,
names, nested expressions, calls), and what a recursion seldom needs is in
functions of its own. A chain of includes can be 1100 files long, so the walk
that builds the netlist keeps the open files in a list. `tests/stack_test.cc`
measures the worst decks that the limits allow: 300 KB.

Each definition keeps its `Origin`: what wrote it (a `.param`, a `.subckt`
default, an `X`-line value, a function, `.temp`, `.option tnom` or the
engine) and the file and spans of its name and value. An evaluation given a
`Trace` records, depth first, each definition it reads with its level and
value, each call of a `.param` function, and its notes (a statistical
function at its nominal value, `time` read as 0, `asin` out of range, a far
read). A trace never computes a value of its own: the value comes first, from
the evaluation that every reader uses, and a second pass gives its steps. An
evaluation is told what its text is: an element value or a card item cannot
call a statistical function directly (deck `stat_direct`). A parameter that
calls one in an expression has its nominal value, and the evaluator notes it
(`ParamScope::statistical_calls`), for the circuit and the queries to report:
HSPICE rejects the deck. The errors stay structured (`EvalError`): a loop
names its cycle, and a value with a fault of its text (`Value::fault`) has an
error that names the fault.

**The parameters of a netlist** (`levels.h`). `define_statements` gives a
scope the `.param` lines of a level, and `activate` finds the active
branch of each `.if` block. `top_level` does both for the top, with
`temper` and `.option parhier`.

**The walk down the hierarchy** (`src/hier/walk.h`). `HierarchyWalk`
knows how an X line makes an instance: which definition it calls (the
nearest one), the parameters of the instance, its active `.if` branches,
and the X lines that cannot be followed (no definition, a wrong number of
nodes, a subckt inside itself, more than 256 levels). It does not know
what the lines are for. A reader derives from it and is told each level
(`enter`, `leave`), each line (`element`, `subckt_line`), and what the walk
cannot follow (`not_followed`, `failed_condition`). The cell walk below derives
from it and overrides one step, `follow`: how an instance is read. So the
hierarchy is expanded by one piece of code. Read alone, this walk visits every
instance: the tests check the circuit and the facts with it.

**The creation order** (`src/hier/order.h`). HSPICE creates the instances
breadth-first, and the `.param` function that a call in a text takes can
depend on what the instances created earlier found for that text (decks
`func_sticky_local`, `func_shadow_scope`; the rule is written in
`spice/eval.h`). The walk gives its top level an `InstanceOrder` when a
subckt defines a function that the rule concerns, so other decks pay
nothing. At such a call the evaluation asks it what the earlier instances
found. It searches the instances once per function name and keeps the
result: breadth-first, each definition entered once per list of visible
definitions, at most 4,000,000 X lines (past it the call takes the nearest
definition). The cell walk always reads an instance in which the rule was
asked.

**Model selection** (`src/models/`). `selector` answers "which model for
this line at this place": the model of the name, or the bin that holds the
size. It follows the rules measured on HSPICE. The elaboration asks it for
each MOSFET, and an answer about one path asks it the same question.

**The cell walk** (`src/hier/cells.h`). A chip repeats a few hundred
different cells millions of times. A cell is a definition with one set of
contents: two instances of `inv` with the same sizes are one cell, a third
with another width is a second cell. `CellWalk` reads each different
instance once and gives each cell a number, and a reader keeps what it
wants for a cell. So 300 million MOSFETs are counted in a fraction of a
second. It works in two steps:

- *Before an instance*, its key says whether the walk must read it. The key
  holds all that the contents can depend on: the definition, the depth, the
  models that its lines see, and the values of the parameters that its
  contents read (`src/hier/reads.h` finds their names from the text). An
  instance with a known key is the cell of that key, and the walk goes on
  after the X line.
- *After an instance*, its contents decide. The reader gives a digest of
  what it kept (`new_cell`), and contents met before are a known cell.

A key can hold too much: the instance is then read again and is found to be
a known cell. It must never hold too little. The comment at the top of
`cells.cc` is the argument for that; read it before a change there. A
digest has 128 bits (`src/text/digest.h`), so that two different contents
get one number is far less likely than a fault of the machine. `copies`
gives how many instances each cell stands for, in one pass from the root
down. The reader is the elaborator, below.

**Paths and roots** (`src/hier/path.h`, `src/hier/roots.h`). A walk or a
path starts at the top level or at any definition, a nested one inside
its text parents. `find_definition` gives the definition of a name or a
qualified name (`outer>cell`). `PathFinder` reads an instance or element
path as HSPICE names the instances: breadth-first, the instance created
first owns a full name, and an element is in the instance with the longest
full name on its path.

**Elaboration** (`circuit.h`, `src/elab/`). `elaborate` fills a
`Circuit`. A chip has millions of instances of some hundred cells, so the
circuit keeps each different cell once:

- `cells`: a `Cell` is a subckt with one set of contents. It has the names
  of its own nodes, one list for each kind of device (`resistors`,
  `capacitors`, `inductors`, `voltage_sources`, `current_sources`,
  `port_elements`, `mosfets`, `bjts`, `jfets`, `diodes`,
  `controlled_sources`, `mutual_inductors`, `multiports`, `black_boxes`), and a
  `Call` for each X line: the cell that the line makes an instance of, the
  nodes at its ports, its `m`. A cell comes after the cells that it calls, so
  the last one is the top level. `multiports` has the elements with any number
  of nodes: the T, U, W, S, B and N lines, and an L line with the matrix of
  several inductors;
- a `Device` has what a simulator takes for it: its line, its model, its
  nodes by number, its `m`, and its parameters as name and number. The
  devices of a type add their values (`l`, `w` and `nf` of a MOSFET, the
  resistance, the DC and AC values of a source, the numbers of its function
  of time, the form and the numbers of a controlled source). A list (`poly` of
  a C line) is one parameter for each number, all with its name;
- a value that only a simulation knows is an `Expression` of its device: a
  resistance `'r0*(1+vc*v(a,b))'`, as the resistors of a PDK have it, a
  controlled source `vol='v(a)*gain'`, anything that reads `time`. Its text
  has each parameter as a number and the `.param` functions written out,
  `1000*(1+(0.5*v(a,b)))`, so a simulator needs no scope to read it
  (`ParamScope::eval_for_simulator`, `src/eval/reduce.cc`);
- the nodes of a cell have the numbers of the ground (`0`, `gnd`, `gnd!`,
  `ground`), of the `.global` nets, then of its ports, then of its own
  nodes, then of the nodes in its instances that its lines name: the line
  `V1 Xb.vreg 0 1.2` is on the node `vreg` of `Xb`, as in HSPICE
  (`inner_nodes`). A port of `Xb` is the node that the port joins. So each
  node of the flat circuit has one number;
- `models`: the models that the devices name, with the parameters of their
  cards as numbers. A card inside a subckt can have other values in each
  instance (a macro model), so each set of values is a card of its own,
  shared by the instances that have the same values;
- `start_voltages`: the voltages of the `.ic` and `.nodeset` lines, of the
  nodes of a cell by number. A node can have more than one, in its cell and in
  the instances. `Circuit::start_voltages` gives for each node of the flat
  circuit the one that HSPICE takes;
- `analyses`: what each `.op`, `.dc`, `.ac` and `.tran` line runs, with its
  numbers computed, and `temperatures`: those of the `.temp` lines. A sweep is
  a `Loop`: what it changes (a parameter, a source, the temperature), its number
  of points, and the value at each point, which is computed when it is asked
  for. The first loop is the inner one (`include/spice/analysis_plan.h`). The
  values of the circuit are those of the netlist. For the circuit at a point of
  a sweep, `Loop::set` writes what the loop changes into `ElabOptions::point`,
  and `elaborate` reads the hierarchy again with it. All that reads a parameter
  can change there: a value, the bin of a MOSFET, the numbers of an inner loop.
  The branch of an `.if` does not change, as in HSPICE;
- `outputs` and `measures`: what each `.print`, `.probe`, `.plot`, `.graph` and
  `.meas` line reads of the results, and of which analysis
  (`include/spice/output_plan.h`). A measure has its numbers computed. An
  expression is a text with every parameter as a number, `v(a)*2`. What HSPICE
  leaves out of a line, as a node that the circuit does not have, is not there,
  and is a warning of the circuit;
- **a deck without its PDK stays whole**, as most decks that people share
  are. Each line that the walk reads is in the circuit. An X line whose subckt
  has no definition (`X1 d g s b nch_lvt w=1u`) is a device of `black_boxes`,
  with its nodes and its parameters. A device whose card is missing has the
  name of the model: an entry of `models` with no card. Each missing name (a
  subckt, a model, a parameter) is one error for all the lines that name it,
  so the list of the problems says what to add to the deck.

The flat circuit is not stored, but every question about it has an answer:
`for_each_instance` goes through the instances, each with its cell, its
path, the `m` of all the X lines above and the numbers of its nodes, and
`node` and `node_name` give the number and the full name of a node. The
counts need no walk: each cell knows its copies.

This is the shape of the simulators: ngspice, Xyce and VACASK all keep the
devices by type, each with its model and its nodes by number, and take a
parameter by its name (`CKTparam`, `InstanceBlock::params`,
`setParameter`). What they need from a front end is therefore one pass over
the instances.

A `CircuitIndex` (`circuit_index.h`) answers the other way round: the node,
the instance or the device that has a full name, and each pin on a node. It
takes memory, about a quarter of that of the circuit, so it is an object of
its own: a simulator that reads the devices in their order does not need it.
It has a table of the names of each cell, and the pins of each node of a
cell, so its size follows the cells and not the instances. To give the pins
on a node of the flat circuit, it goes down from the top level to the
instance that owns the node, as a line above can name it (`V1 Xb.vreg 0 1`),
and from there into each instance that has it at a port. A path
(`x1.x2.n`) has one reader, `CircuitNames` (`src/elab/circuit_names.h`): the
elaborator finds with it what such a line names, and the index what has a
full name.

While it reads a level, the elaborator keeps a `Frame`: the cell being
made, the numbers of the names of its nodes, the nodes that its `.connect`
statements join, and its problems. When the level ends, `CellWalk` tells
whether a cell with these contents is known: then the new one is dropped.
F, H and K lines name a V source or an inductor of their level, also
before its line, so they are bound at that moment. A K line can name an
inductor of an instance (`K1 X1.L1 X2.L1 0.5`): the inductors have numbers
in the flat circuit, as the nodes have.

`Circuit::problems` has each problem once (`ProblemList`): its kind, the
file and the line, the path of the first instance that has it, and how many
lines and instances have it. A line that the parser found an error in has
that problem alone, as others can follow from it. These are the checks of
the queries too. With `ElabOptions::unreached`, as a query session has it,
the definitions that no instance path reaches are cells with no copies, and a
problem that only they have has the count 0: HSPICE does not check them. The
facts of the hierarchy (`src/elab/facts.h`) are read from the cells: the copies
of each definition, the bindings of each X line, the devices by kind.
`tests/facts_test.cc` compares them with a walk of every instance of every deck.

`devices.cc` has one function for each kind of line, and each
one is short: find the nodes, compute the values that `element_values`
reads, find the model, add the device. `element_values` is the one reader
of the values of a line (each with its name and where it is written), and
`line_card` (`card_finder.h`) the one choice of the card of a line that is no
M line; the answers about an element use them too.

What is **not** there, by decision: nothing computes a current, a charge
or a derivative, and nothing knows a matrix. The device structs are plain
data, ready for that code. Also not done yet:

- the nodes in a `v(...)` of an expression are names, not numbers;
- the points of a `PWLFILE=` are not read, and the pattern of a `pat` source
  is only in its line;
- an output line or a measure in the body of a subckt is a warning. HSPICE reads
  it in each instance (`out_in_a_body`);
- nothing checks which values an element has for an output (`gm(m1)`);
- where no two instances are alike, nothing is shared: some 700 bytes for
  each instance with one MOSFET. `elaborate` stops with an error after
  reading `ElabOptions::max_lines` lines (20 million) more than the
  netlist has.

Rules of the elaboration that were **not** measured on HSPICE: the `m`
of an X line is computed with the parameters of the level of the line;
the model of an R, C, L, D or Q line is the nearest card of that name;
only the `.global` lines of the top level count.

**Signals** (`src/signal/`). A netlist has no direction: this layer finds which
device drives a net. It reads the circuit, never the text, and it computes no
voltage. docs/QUERIES.md has the rules, which are ours and not HSPICE's. Each
file has one of them:

- `CellTables` reads each cell once, the called ones first: what each line does
  (`DeviceKind`), which nodes are one net through a wire, which are supplies.
  Only here a name means something.
- `Flat` is the flat circuit as far as a question went: an instance or a net
  gets its number when somebody asks for it, so a trace through a chip makes a
  few thousand of them. `TieTable` gives the pins on such a net, through all
  ports. It counts them, and stops a question that would take too long
  (`is_cut`).
- `StageTable`, `StateTable`, `LevelTable` and `Feeds` say what the transistors
  around a net do. Each keeps its answer for a net. `Drivers::decide` puts them
  together: the drivers of a net with the nets that they follow.
  `Drivers::followers` is the same backwards: it takes the nets that could
  follow, and asks `decide` for each. So back and forward are one rule, and a
  test compares them.
- `Blocks` asks the same `Drivers` about a small cell alone, from its ports, and
  keeps which port follows which (`BlockModel`). An instance of it is then one
  step, at no cost. What is only a part of a gate or of a register is no block.
- `trace_signal` and `find_way` walk over `Drivers`, breadth-first.

A change of a rule can turn a signal around somewhere else. `ctest` has small
circuits of each kind; before a larger change, compare the decisions on a cell
library too, whose inputs and outputs are known from its timing files.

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

### How a deck is read again

A netlist has a few kB, and the models that it includes can have 100 MB. So
whoever has read a deck gives it to the next read (`ParseOptions::before`,
`query::LoadOptions::before`): the workbench for the older version of a
netlist, an agent's tools for each question, the language server for each letter
that is typed. The loader then takes over the files that are the same, and
parses only the others.

- **A file is the same when its text is the same** and it is read in the same
  way: as a top file or not, with the same title line. The parser makes a
  `SourceFile` of these alone. So the text is read and compared, and no date can
  lie about it.
- It is not even read when the disk proves that nobody has written it since. The
  one rule for that is `FileStamp` (`src/deck/file_stamp.h`), which says whether a
  file has changed: yes, no or maybe. It is a no when its number, its size and its
  dates are as they were, and it had not been written in the two seconds before
  it was read. Else it could have been written twice in one tick of the clock of
  its disk.
- **Nothing else is taken over.** Where an include line leads, the sections and
  the corners, the folders of `.option search`, the order of the files and the
  errors can change with another file. They are worked out at each read, by the
  same code as at the first one.
- When all files are the same and lead to the same ones (`src/deck/same_deck.h`),
  the `Netlist` is taken over, too. Then all that was computed from it stays true,
  and `agent::Netlist::read_again` keeps it.
- Whether a read would find something else now is a question of its own, for who
  then reads the netlist in another place (`changed`, for a deck that is to be
  read). The same loader answers it. It parses nothing for that: the first text
  that is different is a yes.
- No list of files is kept somewhere beside the decks, so nothing must be
  cleared: a file lives as long as the last deck that has it.

The window of the workbench goes on answering with the open netlist while the
next state of it is read. So another program reads that (`circuit-engine`), and
the open one tells whether it has to (`changed`). The program that is not needed
any more then reads the state after it, and has the files of before for that: two
of them take turns (`enginesOf` in `editors/workbench/circuit/client.js`). One
with most of its text in the netlist itself ends instead: it would find little to
take over, and a large extracted netlist takes much memory.

**The result is the one of a read from scratch.** `tests/read_again_test.cc`
does each read in both ways and compares all that they say, on every deck and on
random netlists with random changes. What no read can see: a second write of the
same size within one tick of a disk whose clock is behind the one here, and a
write through a memory map that the system has not written back yet.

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

## Where the behavior comes from

The reference is HSPICE P-2019.06, not a document. Every rule that looks odd
was measured:

- `tests/hspice/` holds the decks that HSPICE ran, a text file for each topic. A
  line `=== NAME` starts a deck, and a line `--- FILE` each of its files. The
  last part, `--- hspice`, has the lines of the listing that say something: the
  errors and warnings, the values, the tables and the counts.
- [HSPICE.md](HSPICE.md) has the rules that these decks show, by topic, and how
  to run and add a deck.
- A comment that names a deck (``deck `ovr_self_local` ``) marks a rule that was
  measured. Search for `=== ovr_self_local` in `tests/hspice/`. Keep the
  rule and the citation when you move the code. A message to the user says what
  HSPICE does, and names no deck.

Rules that were not measured say so where they are written: the list at
the end of "The stages after the parse" for the elaboration, and
"Choices not probed" in [HSPICE.md](HSPICE.md) for the queries.

## What a change must keep

- **Text is behavior.** Messages, caveats, reasons and diagnostics are read
  by tools and matched by tests: the wording and the order are part of the
  interface.
- **Order is behavior.** Diagnostics come in a documented order
  (`Netlist::diagnostics`). The spelling of a name in an answer is that of
  its first appearance in the deck. The same deck gives the same `Deck`,
  with any number of threads, and also when an earlier one is given
  (`ParseOptions::before`).
- **Cost is behavior.** The parser, the elaboration and the query loader are
  linear in the input by design. The gate
  `tests/perf/perf_gate.cc` (`build/spice_perf`, not run by `ctest`) gates
  load time, query time and peak memory.
  [SPEED.md](SPEED.md) holds the measurements and what keeps the code
  fast. Before a change in `src/text/`, `src/scan/`, `src/hier/walk.cc`
  or `src/models/`, measure; after it, measure again.
- **A latent bug gets its own commit**, with the deck that shows HSPICE's
  answer.

## Tests

`ctest --test-dir build` runs all the tests but those with the words "by hand"
below. They need Python 3.8 or later: without it, only the library and the tools
are built. The build unpacks the decks of `tests/hspice/` to
`build/decks/NAME/deck.sp`, and again when a topic file changes.

The C++ tests are one GoogleTest program, `build/spice_tests`, from the files
`tests/NAME_test.cc`. `build/spice_tests --gtest_filter='EvalMath.*'` runs one
suite. `test_kit.h` has what the files share: the path of a deck, a netlist from
a text, a folder that goes away.

| Tests | What they check |
| --- | --- |
| `unit`, `text`, `parse`, `one_parse`, `analysis`, `outputs` | the text and the small readers, the loader, and what the parse tree keeps of each kind of line |
| `file_stamp`, `read_again` | whether a file is still the one that was read, and that a read which takes over what did not change says the same as one from scratch (with `SPICE_SEEDS=3000` in the environment: on so many random netlists) |
| `netlist`, `eval`, `element_values` | the netlist of a deck, the evaluator on its own, and the values of each kind of element line |
| `walk`, `cells`, `facts`, `order`, `stack` | the walks down the hierarchy, the facts read from the circuit, the order in which HSPICE creates the instances, and the stack that the worst decks need |
| `elab`, `elab_analysis`, `analysis_plan`, `output_plan`, `sweep_point`, `circuit_index`, `design` | the circuit: its devices, nodes, models and problems; its analyses, outputs and measures; the circuit at a point of a sweep; the look-ups by a full name and by a node; its owner |
| `net_rules`, `selector` | one rule with several readers: what net a name is, and the model of a MOSFET, are the same in the circuit, the queries and the editor |
| `signal_directions`, `signal_analog` | which way a signal goes, in latches, memories, multiplexers, amplifiers and dividers; back and forward are the same ways (`signal_kit.h` has the cells that these tests share) |
| `patterns` | the rows that stand for many: written out again, they are the rows that were given (`unfold.h`) |
| `dspf`, `dspf_engine`, `included` | the DSPF format, the DSPF files of a netlist, and a DSPF that the deck includes |
| `query_*`, `view_*` | the answers of the query engine, one file for each subject, and what the Navigator reads |
| `agent_*`, `mcp_server` | the answers of the tools of an agent, as a model reads them (`agent_kit.h`), and sessions of the MCP server. What the Navigator finds for them (`src/view/`) has more tests in the Circuit Workbench, in `editors/workbench/circuit/test/` |
| `editor`, `language*`, `lsp_*` | the tables of a document, the answers about the names and the values in a text, and sessions of the language server |

The scripts are in `tests/`:

| Script | What it checks |
| --- | --- |
| `hspice.py` | the circuit and the queries against HSPICE, on every deck of `tests/hspice/`: the values of the resistors and the sources, how many nodes, instances and devices of each type there are, the points of each sweep and the outputs of each table. A deck that HSPICE rejects must have an error. The script lists the known differences by their reason, and a deck that no longer differs fails until it is off the list |
| `expected.py` | the output of each tool, and the answers of `spice_query`, on every deck of the repository, against `tests/expected/` |
| `tools_cli.py` | the messages and the exit status of the tools |
| `random_netlists.py` | the answers of the tools of an agent, and of two queries, on small random netlists against the plain count over every instance written out: what is on a net, which devices a filter fits, a parameter that several levels have, what decides the output of gates, two versions of a netlist, a saved cell, and the checks of a cell that is used many times. And programs that stay open while the files change against ones that were started just now. With `--seeds 0 2000` by hand after a larger change of `src/view/`, `src/query/`, `src/signal/` or `src/agent/` |
| `lsp_stdio.py` | the frames that `netlist-lsp` writes while the editor writes to it |
| `layers.py` | a file of `src/` includes only its own folder and the folders above it in the table of "Where things are" |
| `fuzz.py` | (by hand) small random decks, also with a word many times: `spice_dump` ends with no crash and in time (`mutations`), and the circuit is the one that `spice_elab --no-share` makes with a cell for each instance (`cells`) |
| `hspice/test_run_hspice.sh` | (by hand) `run_hspice.sh`, which runs a deck with HSPICE, with a program in the place of the virtual machine |

`tests/decks/` holds one small deck for each group of rules (bins, the
hierarchy, `parhier`, `.if` blocks, the forms of a MOSFET line, options,
errors, values; for the elaboration: every kind of device, nodes, model
cards, problems). Read them with their expected output to learn a rule;
add a line to one when you fix a rule. A new question to HSPICE is a new deck of
`tests/hspice/` ([HSPICE.md](HSPICE.md) says how).

After a wanted change of a result:

```bash
python3 tests/expected.py --update
```

and read the diff of `tests/expected/` before you commit it. It holds the
outputs themselves for the decks of `tests/decks/`. `digests.txt` has one
line for each deck, with a digest of its output at each stage: to see what
changed for another deck, write the outputs with `--write DIR` before and
after the change, and compare the two folders.

The speed and memory gate is a release build of `tests/perf/perf_gate.cc`.
It writes its decks once under `build/perf`:

```bash
timeout 300 build/spice_perf
```

To run with the sanitizers, make a second build:

```bash
cmake -S . -B build-asan -DSPICE_SANITIZE=address,undefined
cmake --build build-asan -j
ctest --test-dir build-asan -j4
CIRCUIT_ENGINE=$PWD/build-asan/circuit-engine editors/workbench/test.sh window
```

(`-DSPICE_SANITIZE=thread` for the thread sanitizer. The parse and the
language server use threads, and a caller can ask one session from several
threads: the test `QueryLoad.ThreadsShareASession`.) A test that fails when a
run takes too long gets its limit from `tests/time_limit.h`, which gives such
a build more.

The Python module has its tests in `pybind/tests/`: `pytest pybind/tests`, with
the module installed (see the README).

The Circuit Workbench has its own tests, of its window, of its agent and of
the programs of that: `editors/workbench/test.sh` builds what they need and
runs them ([README](../editors/workbench/README.md), "Tests").

Two linters look for mistakes that the compilers do not name. Both are clean,
and a false alarm gets a comment with its reason. `.clang-tidy` is for the C++
code, and `editors/eslint.config.js` for the JavaScript of the editors:

```bash
cmake -S . -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DSPICE_PYTHON=ON
run-clang-tidy-18 -p build -quiet '/(src|tools|tests|engine|pybind)/'   # all files: half an hour
git diff -U0 main -- '*.cc' '*.h' | clang-tidy-diff-18.py -p1 -path build -quiet   # the lines changed since main
cd editors && npm ci && npm run lint
```

Tools write how the code looks, at 100 columns: clang-format 18 the C++ code
(`.clang-format`), prettier the JavaScript and the CSS of the editors, gofmt
the Go code. Run them before a commit, as CI compares:

```bash
git clang-format-18                # the C++ lines that are changed and staged
cd editors && npm run format
```

`git config blame.ignoreRevsFile .git-blame-ignore-revs` lets `git blame` look
through the commits that only changed how the code looks.

CI (`.github/workflows/build.yml`) runs all of this for each pull request and
each push to `main`:

| Job | What it does |
| --- | --- |
| C++ engine | builds it with the two servers, where a warning fails, runs `ctest`, and has a short session with each server (`.github/scripts/lsp-smoke.js`, `mcp-smoke.js`) |
| Python module | installs the module and runs its tests |
| Circuit Workbench | `editors/workbench/test.sh`, with the parser of simulation results |
| Memory checks, Thread checks | `ctest` and the tests of the window with an engine that is built with sanitizers |
| Linters | clang-tidy on the lines that the pull request changes, ESLint, and whether clang-format and prettier would write anything another way |
| Code Coverage | builds the engine with `--coverage`, runs `ctest` and measures the lines of `src/` and `tools/` with gcovr |

## Known design debts

`docs/KNOWN_ISSUES.md` lists the defects that were seen in the code and left
alone, and `docs/HSPICE.md` ("Choices not probed") the rules that no HSPICE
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
- **A question about one instance path walks that path**
  (`PathFinder`, `src/hier/path.cc`), so the rule for two instances with one
  full name is there and in the look-ups of the circuit
  (`src/elab/circuit_names.cc`). `resolve_param` explains where a value comes
  from, and needs the parameter scopes of the path: the circuit has the values
  only. And such a question must not wait for the circuit of a deck where
  little repeats, which takes seconds.
