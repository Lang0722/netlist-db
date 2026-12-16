# Retiring the Rust engine

The plan to make the C++ code (then in `cpp/`) the only engine of this
repository, and Rust the front ends on top of it. It says where we are,
where we end, and the steps between, each with the test that must pass
before the next one starts.

The rule of the whole plan: **no feature and no speed is lost at any
step.** A step that cannot show that does not land.

The plan is carried out: step 5 deleted the Rust engine and moved the C++
code from `cpp/` to the root of the repository. The text of steps 0 to 4
is left as it was written, so a path `cpp/...` in it is the same path
without `cpp/` today (`cpp/src/query/` is `src/query/`), and
`cpp/tests/parity.py`, the comparison with Rust, no longer exists. The last
commit that holds the Rust engine is `0283812`.

## Where we end

| Part | Language | What it does |
| --- | --- | --- |
| `cpp/` | C++ | The engine: parser, netlist, parameters, models, hierarchy, the queries (with DSPF), the tables of a document for the editor, the flat circuit. Two C headers for the other languages: the queries, and the tables of the editor. |
| `query/` (`netlist-query`) | Rust | The binding: the same typed API as today (`Netlist::load`, the twelve queries), each call answered by the engine. |
| `lsp/` (`netlist-lsp`) | Rust | The language server: the protocol, the open documents, the rules of an editor (what a word names, where it is defined, what uses it), the texts of hovers and hints. Reads the engine's tables of a document, and asks the binding for every value. |
| `pybind/`, `mcp_server/` | Rust, Python | As today, on the binding. |

Removed at the end: `src/` (the Rust parser, `eval`, `models`), `expr/`,
`macros/`, and the engine modules of `query/src/`.

## Where we are

Measured on this branch, on the 4-core development VM.

**The Rust side** (lines with tests):

| Code | Lines | Tests |
| --- | --- | --- |
| `src/` parser, `eval`, `models` | 28,900 | 299 |
| `expr/` | 2,300 | 51 |
| `query/src/` engine | 30,700 | 98 inside, 265 on the public API |
| `lsp/src/` | 7,100 | 59 |

**The C++ side** (12,500 lines of `cpp/src`): parser, netlist, parameters,
model selection, flat circuit. Against the Rust tools on the 455 decks of
the repository: 1365 parse dumps, 455 value lists and 910 model lists are
the same, none differs. Against HSPICE on the 260 decks of `golden/cases`:
the flat circuit is the same but for 15 decks, each listed with its reason
in `cpp/tests/golden.py`.

**Who reads the Rust engine:**

- `netlist-query` reads the parse tree of `netlist-db` in `lower` (every
  statement type and nearly every field), the parser options
  (`SupplyText`, `LibOverride`, `TitleLine`), the include limits, and the
  bin and option rules of `models`. It has its own parameter engine.
- `netlist-lsp` reads the parse tree itself for its index (symbols,
  definitions, references, pins, folding, diagnostics), and asks
  `netlist-query` for values (`resolve_param`, `resolve_element`,
  `instances_of`).
- `pybind` uses only the public API of `netlist-query`; the MCP server
  only the binding.
- The examples `dump_parse`, `dump_eval`, `model_select` (the Rust side of
  `cpp/tests/parity.py`), `scripts/` that run `model_select` and
  `resolve_model`, and `src/sim_output` (no user in the repository).

**What the C++ side lacks for these readers:**

1. Text from memory in place of a file (`SupplyText`): the editor's open
   documents, and an included DSPF without its parasitic lines.
2. Public forms of a few helpers that are internal today: `decode_text`,
   the include limits, the nesting limit, `canonical_command`, the names of
   the positional parameters, the bin and option rules.
3. Data in a diagnostic beyond kind, place and message (the path and
   section of a missing `.lib` section, the line of a lone CR, ...).
4. The query engine, the index for the editor, a C API. None exists.
5. The eight `func_sticky` decks: the Rust query engine gives the HSPICE
   answer, the C++ evaluator does not yet.

**Known differences between the two parsers** (`cpp/NOTES.md`): a missing
file included twice is reported on every include line in C++, on one of
them in Rust (which one depends on thread timing); a file reached under two
spellings is named by the first include line in C++, by thread timing in
Rust. In both, C++ is the one that gives the same result on every run, and
the plan keeps the C++ behaviour. The fuzz run over the decks of the Rust
tests (`fuzz.py literals`) differs on 7 of 24,619 decks, all of the first
kind.

## The boundary

One boundary, between the engine and everything else: a C header with a
handle and text answers.

```c
spice_deck* spice_load(const spice_load_options* options, char** error);
void        spice_free(spice_deck* deck);

/* Each query returns its answer as JSON text, freed with spice_free_text. */
char* spice_summary(const spice_deck* deck);
char* spice_resolve_param(const spice_deck* deck, const char* scope_path, const char* name);
/* ... one function for each query ... */
```

Why this shape:

- **The answers are already this contract.** Every answer type of
  `netlist-query` is serialized to JSON today for Python and the MCP
  server. The engine writes that JSON; the Rust binding reads it back into
  the same types. No answer type is declared twice by hand in C.
- **The parse tree does not cross.** A boundary that carried the tree
  would be as large as the tree (dozens of types). Each reader of the tree
  moves to the engine side instead.
- **One answer is not JSON: the tables of a document for the editor**
  (`cpp/include/spice/editor.h`, step 4). A language server reads a parse
  at every key press, and a deck has a table row for nearly every word:
  the engine keeps the rows as flat arrays of numbers, and the server
  reads them in place, with no copy and no text to parse.
- **No new dependency.** The binding compiles `cpp/src` with the `cc`
  crate (vendored) from its `build.rs`; `cmake` stays the build for C++
  work. Both take every `.cc` file under `cpp/src`, so there is no second
  list of files.

Inside the engine the aim is **one parameter engine**. Rust has two
(`eval` of `netlist-db` for the model selector, `params` of `netlist-query`
for the queries), a debt that `docs/ARCHITECTURE.md` records, and they
differ in some forms that HSPICE was not asked about. While Rust is the
judge, the C++ selector is compared with `eval` and the C++ queries with
`params`, so one C++ engine cannot pass both where the two differ. Part 2.3
starts by listing those forms and decides: one engine now, with the forms
listed as known differences of the selector comparison, or the two kept
apart until step 5 removes the comparisons, and merged then with the HSPICE
goldens as the only judge.

## How a step is checked

Two engines exist during the migration, and they are compared, not
trusted:

- **The answer comparison.** A Rust tool asks the Rust engine every
  question about a deck (every subckt, every element path, every
  parameter, every net, every page) and prints each question with its
  answer. The C++ tool `spice_query` answers the same questions. A script
  compares them on every deck of the repository, as `parity.py` does for
  the parse today. A query is done when no deck differs. Decks that need a
  later step (DSPF) are listed in the script with the step that removes
  them; the list ends empty.
- **The tests of the public API** (`query/tests/`, 265 tests, with the
  HSPICE goldens) and the end-to-end tests of the server
  (`lsp/tests/session.rs`) are not edited by the migration. They pass
  before a flip on Rust and after it on C++.
- **The tests inside the Rust modules** (98 in `query/src`, 299 in `src`)
  go with their modules. Before a module is deleted, each of its tests is
  either covered by a test of the public API or rewritten as a C++ test;
  the commit that deletes the module says which.
- **Speed and memory.** The gate `query/tests/perf.rs` keeps its bounds,
  and the numbers below must not get worse on the same machine, the two
  engines measured in turn.

| Measure (today, Rust) | Value |
| --- | --- |
| Load of the `gen_big.py` deck | 0.141 s |
| `list_subckts` / `resolve_element` / `net_info` | 0.35 ms / 1.0 ms / 0.30 ms |
| Peak memory: base, 10x instances, 111x instances | 62 MB, 70 MB, 80 MB |
| DSPF included, 8 and 80 parasitics a net | 93 MB, 101 MB |
| DSPF back-annotated, 8 and 80 parasitics a net | 77 MB, 88 MB |
| Physical view of a net of 200,000 parasitics | 0.52 s |
| Parse of the 30 MB deck (`cpp/NOTES.md`, not measured again) | Rust 0.19 s, C++ 0.14 s |

**No product is ever half moved.** While the query engine is ported, the
Rust crates do not change: a `Netlist` that asked C++ for some answers and
Rust for others would load the deck twice. Each reader flips in one commit,
when everything it uses is ready.

## The steps

Each step lists what it adds, what it lets us delete, and its gate.

### Step 0. Guard rails (done)

- `netlist-check` and the hierarchy walk made for it are removed.
- CI builds `cpp/`, runs its tests and runs `parity.py`.
- The baselines above are measured.

### Step 1. The parser serves every reader

What the C++ parser lacks for the readers that will sit on it (list
above, items 1 to 3): text from memory, the public helpers, the data of a
diagnostic.

Gate: unit tests for each; `parity.py` and the kept outputs unchanged;
the parse bench not slower.

- [x] Text from memory: `ParseOptions::supply`, and `decode_text` in
  the public `spice/text.h`.
- [x] The other helpers and the data of a diagnostic: each was made
  public by the step that first needed it, so that none is exported
  without a reader. For the editor (step 4): `.lib` sections as top
  files, the line where the text of a file starts, and the place of a
  syntax error as the Rust parser marks it. For the lowering: the line of
  the first lone CR of a file, the path and the section of an include
  that was not read, the word of an unknown command (the `at` of its
  diagnostic), a diagnostic kind for a model name that starts with a
  digit, and the number of a system error in its message (`No such file
  or directory (os error 2)`, as the Rust parser words it). The limits
  of included text are one class (`deck/include_limits.h`) for the two
  readers of the tree.

### Step 2. The query engine in C++

The engine of `query/src/` moves in the order of its layers. Each part
ends with its queries equal to the Rust ones in the answer comparison.

| Part | Rust modules it replaces (lines) | Queries that become equal |
| --- | --- | --- |
| 2.1 The load and the hierarchy | `lower` 3,200, `rejects` 630, `rcl` 820, `text` 630, `model` 940, `intern`, `names`, `defs`, `hier` 2,800, `subckts` 570, `overview` | `summary`, `diagnostics`, `list_subckts`, `subckt_info`, `subckt_text`, `instances_of` |
| 2.2 Instance paths | `paths` 1,900, `element_info`, `show` | `element_info` |
| 2.3 Parameters | `params` 4,900 (without `cards`), `expr/` 2,300, `other_runs` | `resolve_param`, `resolve_element` |
| 2.4 Model cards | `params/cards`, `params/bins` | `resolve_model` |
| 2.5 Nets | `nets` 1,400, `netkey` 950, `connect_notes` | `net_info`, `trace_net` |
| 2.6 DSPF | `dspf` 5,900 | the DSPF decks in every query; the physical view |

The queries read a model of their own, built from the parse tree by one
walk in the order of the deck, as `lower` builds it in Rust. The levels
that `build_netlist` gives are made for evaluation: they hold the active
branch of an `.if` block and stop at the first `.alter`. The answers need
more: every branch and every `.alter` block (marked as such), and the
order of the lines across the kinds of statement, which decides the
spelling of a name in an answer (its first appearance in the deck) and the
order of the diagnostics. The model is also what a loaded deck keeps in
memory: it must be as small as the Rust one (the memory numbers below),
so it does not point into the parse tree, which is freed after the load.
Whether the evaluation moves onto this model too, so that the engine has
one, is a question for after step 5.

Part 2.3 starts by listing every rule where `params` and the C++ `eval`
differ (the goldens of `query/tests/golden` are that list; see "The
boundary" for the decision it makes). The model selector and the flat
circuit are measured again after it.

Progress of part 2.1:

- [x] The Rust side of the answer comparison: the example `ask` of
  `query/` (98,979 questions on the 455 decks).
- [x] `intern` and `names`, with their unit tests (`cpp/src/query/`,
  `cpp/tests/query_tests.cc`).
- [x] `text`, the reading of a statement byte by byte, with its unit
  tests. Compared once with the Rust functions on 60,000 random texts
  (every function, at every place of each text): the same results.
- [x] The model of the queries and the lowering of the parse tree
  (`cpp/src/query/model.h`, `cpp/src/query/lower/`). Compared once with
  the Rust lowering by a dump of the whole model from both sides (every
  name with its number and spelling, every definition, parameter, card,
  element, pin, text range, option and diagnostic): the same on the 452
  decks without a DSPF file. Not yet there: the lines of an included
  DSPF file (part 2.6), and `rcl`, which the resolution of parameters
  needs (part 2.3).
- [x] `spice_query` and `cpp/tests/answers.py` (run by CI), with the
  answer types (`answers.h`), their JSON (`json.h`) and `subckt_text` as
  the first query: its 2,114 answers and those of `load` are the same on
  the 452 decks. The script prints what it does not compare yet: the
  queries that the C++ engine does not have, and the 3 decks with a DSPF
  file.
- [x] The unit tests of the Rust lowering (`cpp/tests/lower_tests.cc`,
  44 tests).
- [x] `hier`, the analysis of the hierarchy (`cpp/src/query/hier.h`,
  `cpp/src/query/hier/`): the nodes and their copies, the call cycles,
  the expanded totals, and its diagnostics (call cycles, unresolved `X`
  lines, port counts, `m`, duplicate element names, the budget), with the
  tests of the Rust module (`cpp/tests/hier_tests.cc`). `list_subckts`
  and `instances_of` read it: 8,200 answers of `load`, `list_subckts`,
  `subckt_text` and `instances_of` are the same on the 452 decks.
  Measured on the deck of `gen_big.py` (1,000 subckts, 10,000 `X`
  lines), whole process, load only: Rust 0.127 s and 58 MB, C++ 0.127 s
  and 54 MB; on a deck of 30 MB: Rust 0.441 s and 145 MB, C++ 0.415 s and
  132 MB. `list_subckts` on the first deck: 0.347 ms (Rust 0.351 ms).
- [x] The parser of expressions of the queries (`cpp/src/query/expr/`,
  Rust `netlist-expr`), with its tests (`cpp/tests/expr_tests.cc`).
  Compared once with the Rust parser on 1,000,000 random texts (the
  tree with the bits of each number, the message and the place of each
  error, the names that the expression uses): the same results. The
  lowering of the sweeps now reads a name with it (it used the grammar
  of the model selector, which reads `a.b` as a name).
- [x] `rcl`, the reading of the words after the nodes of an R, C or L
  line (`cpp/src/query/rcl.h`, `cpp/tests/rcl_tests.cc`). Compared once
  with the Rust reading on every element line of the 452 decks and of
  400 random decks of R, C and L lines in every form (10,837 readings:
  the model, each parameter with its source and caveats, the reason of a
  rejected line): the same results.
- [x] The value of an expression (`cpp/src/query/expr/eval.h`,
  `builtins.h`), with the tests of the Rust crate. Compared once with
  the Rust evaluation on 3,200,000 random expressions (the bits of each
  value, its caveats, the message of each error, the name that the
  environment had no value for): the same results. `asinh` and `acosh`
  are the C library's on both sides, so their last bits follow it.
- [x] The core of the resolution of parameters (`cpp/src/query/params/`,
  `cpp/tests/params_tests.cc`): which definition of a name wins, the
  value of a name, a text and a function call, the function rules of the
  creation order, the temperature, the limits of a call, and whether
  HSPICE takes an `.if` branch that holds `.connect` statements (the
  load keeps it in `Database::if_taken`). Compared once with the Rust
  resolver, on every instance path (300 a deck at most): each name of
  the deck resolved in the scope of the path, with the bits of its
  value or its reason, its chain and its caveats, each element text of
  the path, the temperature, and the count of the work. The same
  results on the 452 decks, on 1,500 random hierarchical decks (124,138
  names), on 4,000 random decks of the function rules (45,872 paths) and
  on 7 decks that reach each limit. The queries over it (`resolve_param`,
  `resolve_element`, the model cards) and the scopes of a path with
  `top=` come with parts 2.2 and 2.3.
- [x] The nets that `.connect` statements join (`cpp/src/query/connect.h`,
  with the tests of the Rust module in `query_tests.cc`), and the check
  of the forms that HSPICE rejects (`rejects.h`), which closes the
  diagnostics of the load. The load computes both once. With them the
  queries `summary` and `diagnostics` (`overview.h`). The answer
  comparison holds their answers on the 452 decks; run once on 3,000
  random decks of `.connect` statements and rejected forms in every
  shape (103,036 answers, every diagnostic of the check among them): the
  same results. For a deck with a DSPF file these two answers wait for
  part 2.6, which gives the DSPF rows of `summary`, the `dspf_*`
  diagnostics, and the nodes of DSPF blocks that make a `.connect` node
  used.
- [x] `subckt_info`, the last query of part 2.1 (`subckts.h`). The
  answer comparison holds its answers: 15,888 answers on the 452 decks
  are the same; run once on 4,900 random decks (224,700 answers): the
  same results. For a deck with a DSPF file its `parasitics` waits for
  part 2.6.

Progress of part 2.2:

- [x] The walk of an instance path (`cpp/src/query/paths/`, with unit
  tests in `cpp/tests/paths_tests.cc`) and the query `element_info`
  (`element_info.h`). The answer comparison holds its answers, and now
  asks a deck of definitions alone again with one of its subckts as the
  top (`--top`): 21,384 answers on the 452 decks are the same. Run once
  on the 224 decks that the Rust integration tests write and that have
  no DSPF file (19,727 answers), on 1,500 random decks of dotted names,
  shared full names, cycles, `.alter` blocks and `.connect` pins
  (154,578 answers), and on the path shapes of
  `query/tests/hier/walk_cost.rs`: the same results. 300,000 queries on
  a deck of 100,000 elements take 0.93 s (Rust: 1.69 s).
- [x] The search of the hierarchy keeps its contexts and its maps in
  flat arrays (`flat_map.h`). On decks with very many lookup contexts
  the load was two to three times slower than the Rust one; it is now
  as fast or faster (16 levels of pairs: 0.174 s and 64 MB, Rust 0.222 s
  and 79 MB; a chain of 12,000 levels: 0.163 s and 97 MB, Rust 0.209 s
  and 117 MB).
- [x] The load of a flat deck (100,000 resistors at the top level) took
  0.111 s, the Rust one 0.085 s. The table of names now keeps half of
  the hash of a name in its slot, so that it compares no text on a
  collision and grows without reading the names again, and a number
  with no letters after it looks for no scale factor: 0.087 s and 45 MB
  (Rust: 0.081 s and 40 MB). What is left is the growth of the lists:
  a `std::vector` that grows copies its items to new memory, a Rust
  `Vec` grows in place, so the C++ load touches 6,000 more pages of
  memory on this deck. On the decks with a hierarchy the C++ load is
  the faster one (the 16 levels of pairs: 0.16 s, Rust 0.22 s).
- [x] The elements of a DSPF block on a path came with part 2.6. The
  scope of an instance and the scopes of a path with `top=` came with
  their first reader, `resolve_param` (part 2.3).

Progress of part 2.3:

- [x] The queries `resolve_param` and `resolve_element`
  (`cpp/src/query/params/resolve_param.h`, `resolve_element.h`, with
  unit tests in `cpp/tests/resolve_tests.cc`), and what they read: the
  scope of an instance (`paths/instance_scope.h`), the scopes of a path
  with `top=` (`params/scope.h`), the parameters that a line has
  (`element_items.h`), the value of a source at t=0 (`source_t0.h`), the
  multipliers of a path (`path_m.h`). The answer comparison holds their
  answers: 32,147 answers on the 452 decks are the same. Run once on
  the 224 decks that the Rust integration tests write and that have no
  DSPF file (23,284 answers), on 7,400 random decks of parameters,
  R, C and L lines and unsupported forms (1,029,837 answers), and on
  3,000 random decks of element lines (sources with every function,
  `scale=`, TC1 and TC2, `m`, `.option scale`, sweeps, `.alter` blocks;
  793,990 answers, among them wrong paths and wrong names): the same
  results. 12,600 `resolve_element` queries on random elements of a
  deck of 30 MB, with the load: 1.26 s and 133 MB (Rust: 1.69 s and
  145 MB; the load alone 0.39 s and 0.42 s).
- [x] The scope of an instance below a DSPF block came with part 2.6.

Progress of part 2.4:

- [x] The query `resolve_model` (`cpp/src/query/params/resolve_model.h`,
  with unit tests in `cpp/tests/resolve_tests.cc`) and the choice of
  the card of an element (`card_choice.h`). The rules of a bin on
  numbers are those of the model selector, now in one place
  (`cpp/src/models/bin_rules.h`). The answer comparison holds its
  answers: 44,693 answers on the 452 decks are the same. Run once on
  the 224 decks of the Rust integration tests (28,822 answers) and on
  4,000 random decks of cards and bins (limits as numbers, texts and
  quoted numbers, bins without limits, level 72, keys and cards
  defined twice, cards at several levels of a path, `.alter`, `.if`,
  `.prot`, the options of the bins; lists of names, pages and wrong
  cursors; 1,225,196 answers): the same results. 5,883 `resolve_model`
  queries on random MOSFETs of the deck of 30 MB (bins of 147 items,
  a page of 50), with the load: 2.30 s and 133 MB (Rust: 4.25 s and
  145 MB).

Progress of part 2.5:

- [x] The queries `net_info` and `trace_net` (`cpp/src/query/nets/`,
  with unit tests in `cpp/tests/nets_tests.cc`), the pins of a
  definition by net (`net_index.h`) and the rest of the view of the
  nets of a definition (`netkey.h`). The answer comparison holds their
  answers: 97,511 answers on the 452 decks are the same. What a DSPF
  file gives to `net_info` (its `parasitics`, the logical net of a
  `*|NET` block, the parasitic pins of the physical view) comes with
  part 2.6: until then `net_info` is not compared on a deck with a DSPF
  file. With only `parasitics` left out, the decks with a `.option
  sim_dspf` file give the same answers too. Run once on the 224 decks
  of the Rust integration tests (599,741 answers: the same but for the
  `parasitics` and the `summary` of the two decks with a DSPF file) and
  on 2,600 random decks (ports, ground names, `.global`, `.connect` in
  `.if` and `.alter`, instance and net names with a `.`, port count
  mismatches, calls with no definition, call cycles, nested
  definitions, types with no reader, lines that the load skips, decks
  of definitions alone; full node names, wrong names, both views,
  pages, traces of every direction and of depths from 0 to 1,000,000;
  11,545,369 answers): the same results. A trace that stops at 100,000
  steps gives the same answer. On the deck of 30 MB, with the load:
  15,536 `net_info` queries on the nets of random elements, 0.48 s and
  133 MB (Rust: 3.55 s and 145 MB; Rust builds the suggestions of an
  error for each reading of a full name that names no net, the C++
  engine does not); 7,768 `trace_net` queries (1.2 million steps), 1.43
  s and 167 MB (Rust: 4.36 s and 173 MB). One trace of 100,000 steps on
  that deck peaks between 135 and 166 MB from run to run (Rust: 155
  MB): the C++ engine keeps less memory after the load, so the memory
  of the trace is less often inside what the load already used. The
  trace itself needs less: on a small deck with long instance names,
  0.07 s and 29 MB (Rust: 0.14 s and 75 MB).

Progress of part 2.6:

- [x] The format and its reader (`cpp/src/query/dspf/format/`, with
  unit tests in `cpp/tests/dspf_tests.cc`): the lines of a file in
  chunks, the two passes, the classification of the R and C lines of a
  block, a block over the size that is held.
- [x] The files of `.option sim_dspf` (`cpp/src/query/dspf/`): the
  names below the scope, the `*|I` records, the diagnostics, the rows
  of `summary`, the caveats of `subckt_info`, the parasitics of
  `net_info` (also from a level above). The answer comparison holds
  every answer of the decks with such a file: 101,966 answers on the
  452 decks are the same. Run once on the 17 decks of the Rust
  integration tests with a `.option sim_dspf` (a file that is missing,
  a scope that names nothing, a file that changes while it is read;
  9,750 answers): the same results. The load of the decks of the
  memory gate (`gen_dspf.py`, 50,000 nets, back-annotated), with 8 and
  with 80 parasitics a net: 0.33 s and 65 MB, 1.48 s and 68 MB (Rust:
  0.36 s and 77 MB, 1.65 s and 84 MB). The lowering now frees the spare
  room of the small lists of a definition only: the copy of a large
  list was the peak of the load of a deck with one large definition
  (100,000 MOSFET lines: 71 MB, now 60 MB; Rust: 62 MB).
- [x] An included DSPF file. The load (`dspf/included/`): the parser
  gets the file without its parasitic lines, with the line of the file
  of each line it reads (`line_map.h`), and the load holds the blocks,
  not their lines. The answers that need the lines read them again from
  the file (`dspf/reread.h`): the physical view of a net, a node or an
  element that only parasitic lines name (`dspf/element.h`; such an
  element is lowered when it is first asked for and kept, `kept.h`),
  the logical net of a `*|NET` block and of the blocks that `.connect`
  joins (`dspf/logical.h`), a path into a flattened block
  (`paths/flat.h`), and the text of a definition. Unit tests in
  `cpp/tests/included_tests.cc`. The answer comparison now compares
  every query on every deck, and its lists of what is left out are
  gone: 102,966 answers on the 455 decks are the same. Run once on the
  262 decks that the Rust integration tests write (67,149 answers) and
  on the decks of `gen_dspf.py` with each of its options, included and
  back-annotated (8,678 answers): the same results. The Rust unit test
  that counts the held lines a read looks at is not ported (it needs a
  counter in the reader); the gate `perf_physical_view_gate` of
  `query/tests/perf.rs` holds the same bound once the binding is there
  (step 3). On the decks of the memory gate (50,000 nets), the two
  engines measured in turn, the load with 8 and with 80 parasitics a
  net: included 0.40 s and 69 MB, 1.94 s and 69 MB (Rust: 0.45 s and
  92 MB, 1.98 s and 106 MB); back-annotated 0.28 s and 65 MB, 1.25 s
  and 69 MB (Rust: 0.35 s and 77 MB, 1.61 s and 84 MB). The physical
  view of a net of 200,000 parasitics, with the load: 0.84 s and
  137 MB (Rust: 0.93 s and 159 MB). The reader first split the words of
  a line a character at a time through a bounds check, and looked for
  the line ends a byte at a time: 12% slower than Rust on the file of
  80 parasitics a net until both were fixed.

Gate of the step: the answer comparison has no difference and no deck
left out; the C++ unit tests hold what the tests inside the Rust modules
held; `spice_query` meets the numbers of the table.

### Step 3. `netlist-query` becomes the binding

- The C API over the queries.
- `query/src` keeps `api` (the answer types, which gain `Deserialize`)
  and its public functions; each now calls the engine. Everything else
  of `query/src` is deleted.
- `pybind` hands the engine's JSON to Python as it is.

Gate: `query/tests/` passes unedited (but `selector_agree.rs`, which
compares the two Rust engines and has no subject left: its decks join
the C++ tests of the selector); the Python and MCP tests pass; the perf
gate passes with the numbers of the table.

Deleted: nearly all of `query/src` (27,000 lines, and the tests inside
them). `expr/` goes in step 5, with the parser that also uses it.

Done:

- [x] The C header `cpp/include/spice/query.h` (`cpp/src/query/c_api.cc`,
  `c_api_tests`): a loaded deck as a handle, each query as one function
  that answers JSON text, the texts of a caller in place of files.
  `spice_query` asks through it.
- [x] The crate: `build.rs` compiles `cpp/src` with the vendored `cc`
  crate (a build of the crate needs a C++17 compiler; 60 s on the 4-core
  VM, once); `engine.rs` declares the header and gives each answer as the
  engine's JSON; `reply.rs` reads it into the answer types of `api.rs`,
  which gained `Deserialize`; `lib.rs` is the typed `Netlist`, with the
  documentation of each query. 1,900 lines in place of 30,700. The crate
  still names `netlist-db` for the types of the load options
  (`SupplyText`, `LibOverride`, `TitleLine`, `decode_text`), which it
  re-exports as before; they move in step 5.
- [x] `pybind` hands the engine's JSON to Python as it is, and checks
  only what Python can give and the engine cannot take (a negative
  number).
- [x] The gate. `query/tests/` passes unedited: 258 tests, and the 4
  perf gates. `lsp/tests/` passes unedited (30 sessions in 57 s; 60 s on
  the Rust engine). The Python tests (11) and the MCP tests (13) pass.
  `answers.py`: the 102,966 answers that the binding reads into its types
  and writes again are those of `spice_query`, so the types lose no
  field. `selector_agree.rs` is `cpp/tests/selector_tests.cc`, with its
  53 decks: the queries against the C++ model selector.
- [x] The numbers of the table, 15 runs of the gate on each engine in
  turn (the least and the middle one). Load: 0.132 s and 0.141 s (Rust:
  0.132 s and 0.143 s). First `list_subckts`: 0.39 ms and 0.41 ms (Rust:
  0.38 ms and 0.41 ms). First `resolve_element`: 0.61 ms and 0.70 ms
  (Rust: 0.91 ms and 1.20 ms). First `net_info`: 0.32 ms and 0.36 ms
  (Rust: 0.35 ms and 0.40 ms), after the key of ground was made a loop in
  the header: as a call for each pin it cost 0.1 ms on the 40,000 pins of
  the top level. Peak memory: 60 MB, 66 MB and 73 MB (Rust: 61 MB, 70 MB
  and 80 MB). DSPF included: 65 MB and 65 to 74 MB (Rust: 92 MB and
  100 MB); back-annotated: 70 MB and 73 MB (Rust: 77 MB and 88 MB).
  Physical view: 0.47 s to 0.51 s (Rust: 0.53 s to 0.58 s). The gates of
  memory run one at a time (`--test-threads=1`, as the file says): a
  child process starts with the peak of the process that made it, so a
  gate that runs beside a load fails on either engine.
- [x] The tests inside the deleted modules (98). Their C++ tests, by
  module: `lower` in `lower_tests`; `hier` in `hier_tests`; `intern`,
  `names`, `text`, `netkey` in `query_tests`; `params` in `params_tests`
  and `resolve_tests`; `paths` in `paths_tests`; `dspf` in `dspf_tests`
  and `included_tests`. Not rewritten, with what holds their subject:
  the sizes of two structs of the Rust model and its append-only store
  (Rust types; the memory gates), the paging helper of `api.rs` (the
  engine pages: `resolve_tests`, `nets_tests`, `c_api_tests`, and the
  public tests), the quotes of an `.if` condition (the tests of the `.if`
  branches, in `params_tests` and `query/tests/conditionals.rs`), and
  the two counts of the lines that a read of a DSPF block looks at
  (`perf_physical_view_gate`).

- [x] Other compilers. `clang++` builds `cpp/` with no warning and
  passes its tests (two conversions of sign, a C++20 form and a constant
  that only an `assert` read, all of which `g++` takes, were corrected). The release workflow built the Linux
  wheel for musl with `musl-tools`, which has no C++ compiler: it now
  builds with `maturin build --zig` (zig is the C++ compiler and the
  linker), which gives the wheel on the development VM.

Not checked: the release workflow itself (it runs on a release tag); the
musl wheel on a musl system; the macOS wheels (Apple's `clang++`, whose
library must have `std::from_chars` and `std::to_chars` for `double`,
which the parser uses); a build on Windows.

### Step 4. The language server asks the engine

The server read the Rust parse tree to build its index, its outline and
its diagnostics. Each of these readers of the tree moves to the engine,
which keeps what they made as flat tables; the server reads the tables.

Stays in Rust: the protocol, the documents, cancellation, the rules of an
editor (what the word at a place names, where it is defined, what uses
it, the nets and the calls), the texts of hovers and inlay hints, the
`split` command.

Gate: `lsp/tests/session.rs` (30 end-to-end tests) passes unedited; the
time from an edit to the diagnostics on the 30 MB deck is not longer than
before.

The plan first said that the server would ask the engine by position
(the definition of the name at a place, its references, ...), so that
the rules of an editor moved to C++ too. That was not done, for three
reasons. The rules are the front end that the Rust side is kept for.
They are 3,000 lines with 30 end-to-end tests that pass as they are, and
a rewrite would have to show again that no answer changed. And the
reason against the other way, the cost of sending the parse tree to Rust
on every edit, does not hold for tables that are read in place: nothing
is sent.

Done:

- [x] The parser takes `.lib` sections as top files (`TopFile` in
  `spice/parser.h`): an editor shows what each section of a library file
  holds. A file knows the line where its text starts
  (`SourceFile::first_line`).
- [x] The tables (`cpp/src/editor/`, C header
  `cpp/include/spice/editor.h`, `editor_tests`): `names` (the levels, the
  definitions, and what each word of a file was read as), `outline`,
  `faults` (the diagnostics, each with the text that it marks). The tree
  is dropped when they are made.
- [x] The binding `netlist_query::editor` reads them in place.
- [x] The server: `deck.rs` loads a document, `index.rs` gives the
  tables to the lookups, `symbols.rs` and `diagnostics.rs` give texts to
  the engine's entries. `resolve.rs`, `calls.rs`, `nets.rs`, `hover.rs`,
  `inlay.rs` and `fold.rs` are as they were but for the type of a span.
  The server no longer names `netlist-db` or `tokio` (the Rust parser
  needed a runtime).
- [x] The gate. `lsp/tests/` passes unedited (26 unit tests, 30
  sessions, 3 of `split`). While this step was done, `main` gained the
  call tree by `X` line, with one more session; it is merged, and the
  subckt name of an `X` line knows its statement as its pins do (31
  sessions pass). The parse that follows an edit of the 30 MB
  deck, with its outline and its diagnostics, 5 parses, two runs each:
  0.27 s to 0.35 s (on the Rust parser: 0.38 s to 0.57 s).
- [x] Every answer of the old server against the new one. A program
  (not kept) printed what the modules of the server answer about a deck
  in a form that does not depend on the numbers of files, levels and
  definitions: the files, every site, value and include line, what is
  asked and found at every byte of every file, the pin hints, each
  definition with its references, its calls and the nets through its
  ports, the outline and the diagnostics. Three sets of decks:

  | Decks | Same byte for byte | Outline order only | Other |
  | --- | --- | --- | --- |
  | the 455 of the repository | 398 | 57 | 0 |
  | 23,426 texts of the Rust tests (most are wrong on purpose) | 23,331 | 47 | 48 |
  | 8,000 decks of the repository with lines changed at random | 7,668 | 73 | 259 |

  Every one of the 307 other outputs was read by its kind of difference;
  all but three are in the list below, and the three are its last entry.
- [x] A line that is wrong is marked where the Rust parser marked it.
  The C++ parser reported the place where it gave up, which for some
  lines was the separator before the word that is missing and not the
  word. The readers of elements, `.model` and `.data` now say where the
  word should stand (`read_node`, `read_nodes_params` in
  `element/shared.h`; `read_model` and `read_data` take the `Failure`).
  1,433 wrong lines written for this (every kind of element and command,
  cut after each word and with a wrong character in each place) are
  marked the same; `editor_tests` keeps one of each case.

What an editor can see of the change:

- The outline of a level: its subckts, as before, then its other
  entries in the order of the text. The Rust parse tree kept the others
  by kind (models, parameters, functions, elements) between two include
  lines, and the outline followed it. Editors sort the outline
  themselves (VS Code by position, as a default). The entries are the
  same ones, also where a long outline leaves some out (the 30 MB deck:
  the same 20,580, in the same order).
- The diagnostics of a file come in the order of the text (before: in
  the order in which the parser met them, the commands of a level before
  its elements). 259 of the 307 outputs differ in nothing else.
- An include line whose file cannot be read, when the same file is
  included twice: both lines are reported (decision 4). The Rust server
  reported one of them, and a jump from the other line led to the file
  that is not there (7 outputs).
- A `.lib` section that the file does not have was listed twice by the
  Rust server, once as a file with no text; it is listed once (33
  outputs).
- The line where the text of a `.lib` section starts comes from the
  parser. The Rust server took it from the first word that it met, which
  is wrong for a section with no words and for one that starts with an
  include line (5 outputs; the new line is the right one).
- A `K` line (coupled inductors) that is wrong and goes on over several
  lines: the mark is on its first line; the Rust parser marked a word of
  a later line (3 of the 8,000 changed decks). Left as it is.
- The files are parsed on the threads of the engine's loader.

Not checked: an editor on the new server by hand (the sessions of
`lsp/tests/session.rs` speak the protocol as an editor does). On the
30 MB deck the comparison asked at one byte in 10,007 and about one
definition in 997 (every answer about every definition takes hours on
either server), and all of it was the same.

### Step 5. Delete the Rust engine (done)

The owner said to delete it, and to move the C++ code out of `cpp/`.

- [x] The kept outputs replace the comparisons with Rust. Before the
  deletion, each of these was the same from both engines:
  - `tests/expected/*.txt`: what the tools print for the 455 decks of
    the repository (`tests/expected.py`, run by `ctest`).
  - `tests/snippets.json` and `tests/expected/snippets.txt`: the 1,830
    netlist texts that the Rust tests held in their source, and the parse
    of each.
  - `tests/expected/answers.txt`: a digest of every answer of the query
    engine for each deck, from `spice_query` and from the Rust binding
    (`tests/answers.py`, run by CI: 102,966 answers of the binding).
  - `tests/models_cli.py`: the 13 cases of `tests/model_select_cli.rs`,
    on `spice_models`.
  - The number literals: 23,435 of 23,440 generated literals read the same
    in both parsers on the last run; the 5 others are decks of the include
    difference of decision 4.
- [x] Deleted: `src/` (Rust), `expr/`, `macros/`, the Rust examples and
  tests, `tests/*.toml` of `cargo regression`, `cpp/tests/parity.py`,
  `tests/fuzz_values.py`, `.github/workflows/publish.sh`. The workspace is
  `query`, `lsp` and `pybind`.
- [x] Moved: `cpp/CMakeLists.txt`, `cpp/include`, `cpp/src`, `cpp/tests`
  and `cpp/tools` to the root; the decks of the old `tests/` to
  `tests/decks/`; `cpp/README.md` into `docs/ARCHITECTURE.md` and
  `cpp/NOTES.md` to `docs/NOTES.md`.
- [x] The count of MOSFETs by model (`--summary`). The Rust count read an
  instance once and kept its counts; the C++ `model_usage` read every
  instance, and did not end on a deck of 300 million MOSFETs that Rust
  counted in 0.08 s. It was ported before the deletion
  (`src/models/usage.cc`, `src/models/usage/`): 0.10 s for the count on
  that deck, and 0.35 to 0.43 s for the whole command against 0.39 to
  0.50 s in Rust. Its output is the same as the Rust one, byte for byte,
  on that deck and on 7,993 of 8,000 random decks; the 7 others hold a
  parameter on a loop of names (`docs/KNOWN_ISSUES.md`).
  The port found a fault that the Rust count had too: the key of the memo
  held the value of a parameter as an expression reads it, and the
  condition of an `.if` line compares exactly, so two instances with the
  same key could take different branches. The key now holds both values
  where a condition can read them (`tests/usage_tests.cc`, and
  `tests/fuzz.py usage` for random decks).
- [x] The scripts that ran `model_select` run `spice_models`
  (`scripts/verify_params/`, `scripts/parhier_probe.py`,
  `scripts/check_model_usage.py`, `scripts/gen_big_netlist.py`,
  `scripts/hspice_kit/make_kit.py`), and each was run.
- [x] `vendor/` holds the 24 crates that the three crates left need (it
  held 45), and `cargo build --offline` works.
- [x] The workflows: `build.yml` builds and tests the engine at the root,
  `publish.yml` no longer publishes to crates.io, `release.yml` attaches
  the tools, linked statically, in place of the Rust examples.
- [x] `docs/ARCHITECTURE.md`, `docs/KNOWN_ISSUES.md` and the README
  describe the new layout.

What ended with the Rust engine, and has no successor here: the Rust API
of the crate `netlist-db` (the parse tree, `eval`, `models`, the `Builder`
derive of `netlist-macros`, `netlist-expr`), the printer of a netlist as
text (`src/display.rs`), `Subckt::append`, `AST::select_model` (the model
for a name, L and W given by hand), and `src/sim_output`. The C++ engine
gives the parse tree, the parameters, the models and the flat circuit
through `include/spice/`.

Not checked: the release and publish workflows on GitHub (they run on a
tag), a build on macOS or Windows, and an editor by hand.

### After. What the swap is for

The circuit checks (the replacement of CCK) need the topology of the whole
design. It belongs in the engine, beside the hierarchy of step 2, with a
Rust tool on top as a front end. It is not part of this plan.

## Decisions for the owner

1. **The crate `netlist-db` on crates.io.** Step 5 removed its Rust API
   (the parser, `eval`, `models`). Taken with the word to delete: the
   crate ends at its last published version, and nothing here publishes
   to crates.io. The name can still move to the binding later.
2. **`src/sim_output`** (readers of `.mt0`, `.mc0`, `.sw0`; 440 lines; no
   user in the repository). Taken with the word to delete: dropped. It is
   in the history (`0283812`) if a small crate of its own is wanted.
3. **The index of the editor** (step 4). Taken: the engine makes the
   tables and the Rust server keeps the rules that read them (step 4
   says why the rules did not move). Moving them to C++ later is
   possible behind the same tests.
4. **The two include differences** (a missing file included twice; a file
   under two spellings): the plan keeps the C++ behaviour, which does not
   depend on thread timing. The Rust tests that pin the other behaviour,
   if any, change with a note.

## Progress

- [x] Step 0. Guard rails
- [x] Step 1. The parser serves every reader
- [x] Step 2. The query engine in C++ (2.1 to 2.6). One number of the
  table is not met: the load of a flat deck of 100,000 resistors (see
  part 2.2).
- [x] Step 3. `netlist-query` becomes the binding
- [x] Step 4. The language server asks the engine
- [x] Step 5. Delete the Rust engine
