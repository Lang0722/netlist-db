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
| Model selection: the model or the bin of each MOSFET through the hierarchy | done, same rows as Rust. **To be reworked** when the simulator exists (see below) |
| The memoized count of models (Rust `summary`), the query engine, the LSP, the Python binding | not ported |
| Elaboration: the flat circuit (instances, nodes, devices with their values, model cards) | done. Checked against HSPICE on the golden decks and against the model selection; no Rust code to compare with (see below) |
| Device equations (currents, charges, derivatives) and the matrix | **not started, on purpose**: the circuit is their input |

"Same as Rust" is what the tests below measure, with the differences
listed at the end. It is not a proof.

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
| `unit_tests`, `eval_tests`, `elab_tests` | the unit tests |

These tools are the first thing to reach for when a deck is read in a way
you did not expect: `spice_dump` for the syntax, `spice_eval` for a value,
`spice_models` for a model.

## Where things are

The code is in layers. A folder uses only the folders above it in this
table.

| Folder | What it holds |
| --- | --- |
| `include/spice/` | The public API, one header for each stage: `parser.h` and `tree.h` (the parse), `netlist.h` (the netlist), `eval.h` (parameters), `levels.h` (the parameters of a netlist level), `models.h` (MOSFET models), `circuit.h` (the flat circuit); `diagnostic.h`, `span.h` |
| `src/text/` | Bytes to text (`decode`: UTF-8, line ends, `\` lines), classes of characters (`chars`), numbers to text (`number_text`) |
| `src/scan/` | The small readers: numbers, names, values, separators, lines. `cursor.h` is the place to start |
| `src/*.h` | What all folders share: every error message (`messages`), the names of dot commands (`command_names`), why a statement failed (`failure.h`) |
| `src/element/` | One file for each family of element lines (R/C/L, V/I, M, Q/D, X, E/F/G/H, K) |
| `src/parse/` | One file: its statements (`file_parser`), `.subckt` and `.data` blocks, the title line, `.prot` |
| `src/deck/` | Many files: the loader, the pool of threads, paths, `.lib` sections, the final order |
| `src/eval/` | Parameters: the expression parser (`expr`), the arithmetic of HSPICE (`math`), the levels of parameters (`scope`, `scope_data`), one evaluation (`evaluation`) |
| `src/netlist/` | From the parse to one netlist (`build`), and its parameters level by level (`levels`) |
| `src/models/` | Model selection: the MOSFET line (`mos_line`), the models of a level and the choice of a bin (`selector`, `bin_rules`), the list of MOSFETs with their models (`rows`) |
| `src/hier/` | The walk down the hierarchy (`walk`): one instance after the other, for a reader that derives from it |
| `src/elab/` | Elaboration: instances, nodes and model cards (`elaborator`), one function for each kind of device (`devices`), how HSPICE reads an R, C or L line (`rcl_line`), the model of a line that is not a MOSFET (`card_finder`), names (`circuit`) |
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
- **A statement that fails fills a `Failure`** (`parse/failure.h`) and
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
| `tests/expected.py` | the output of `spice_dump` (3 modes), `spice_eval`, `spice_models` (list and `--summary`) and `spice_elab` (counts and `--list`) on every deck of the repository and of `tests/decks/` (455 decks), against `tests/expected/` | Python |
| `tests/golden.py` | the circuit against HSPICE: the value of each resistor and the counts of the 188 decks of `golden/cases` that HSPICE ran. 173 are the same; 15 are known differences, each with its reason in the script | Python |
| `tests/parity.py` | the same outputs against the Rust tools | Rust build |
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
cpp/build-asan/unit_tests && cpp/build-asan/eval_tests
SPICE_DUMP=cpp/build-asan/spice_dump SPICE_EVAL=cpp/build-asan/spice_eval \
  SPICE_MODELS=cpp/build-asan/spice_models python3 cpp/tests/expected.py
```

(`-fsanitize=thread` for the thread sanitizer. Only the parse uses
threads.)

## Performance

The goal is the speed of the Rust code. Measured on the deck of
`scripts/gen_big_netlist.py` (30 MB, 200,000 lines, 10 files with its
includes and `.lib` sections), 4 cores, g++ 13 `-O3` and rustc 1.97
`--release`.

The parse, 40 parses each, the two tools run in turn:

| Parser | Median | Best | Peak memory (one parse) |
| --- | --- | --- | --- |
| Rust (`bench_parse`) | 0.19 s | 0.15 s | 101 MB |
| C++ (`spice_bench`) | 0.14 s | 0.12 s | 86 MB |
| C++, `--threads 1` | 0.18 s | 0.13 s | 86 MB |

Both tools time the parse alone, and both give the same dump of this
deck. The machine was shared, so read the numbers as "the same speed or a
little faster", not as an exact ratio. To measure again:

```bash
python3 scripts/gen_big_netlist.py /tmp/big
cargo build --release --example bench_parse
target/release/examples/bench_parse --repeat 10 /tmp/big/chip.sp
cpp/build/spice_bench --repeat 10 /tmp/big/chip.sp
```

The stages after the parse, one run each:

| Work | Rust | C++ |
| --- | --- | --- |
| The model of each MOSFET of that deck: 300 million rows (`model_select`, `spice_models`) | 166 s | 159 s |
| The same for one block of it, 429,000 MOSFETs (`--subckt CORE_LIT`) | 0.23 s | 0.23 s |
| 300,000 parameters, each an expression of the ones before (`dump_eval`, `spice_eval`) | 6.6 s | 3.7 s |

The elaboration (`spice_elab --subckt NAME` on the same deck; no Rust side):

| Block | Devices | Nodes | Instances | Time | Peak memory |
| --- | --- | --- | --- | --- | --- |
| `CORE_LIT` | 429,174 | 184,829 | 68,655 | 0.43 s | 213 MB |
| `CORE_BIG` | 2,206,418 | 991,563 | 328,589 | 2.6 s | 1.1 GB |
| `CLUSTER`, stopped at the limit | 20,000,000 | 8,960,295 | 2,995,603 | 22 s | 8.2 GB |

That is about 1 microsecond and 400 bytes for each device, twice the time
of the model selection alone. The memory is the first thing to improve
when a simulator needs more: the lists double as they grow, and a
parameter keeps its name as a view of the text (24 bytes).

The rows and the values are the same on both sides. One thing is slower
in C++ by design: `spice_models --summary` counts by walking every
MOSFET, and Rust has a memoized count that does not (0.06 s for the whole
deck; the C++ count takes as long as the list). That count was not
ported, because the simulator will expand the hierarchy itself.

What makes it fast, and must stay so:

- The text of a file is read once into one string, and the tree points
  into it (`Span`). A statement allocates only the vectors of its record.
- The readers work on bytes with tables (`src/text/chars.cc`); only a
  byte from 0x80 up takes the slow Unicode path.
- A file is parsed once, a `.lib` file is read once, and files are parsed
  in parallel.
- The text of an expression is parsed once for a netlist, however many
  instances evaluate it, and a value is computed once for a level.
- All the instances of a subckt share its `.param` statements
  (`ParamScope::use_shared`); an instance holds only what its X line
  passes and the values it has computed.
- The walk over the MOSFETs looks up the models of a level once for an
  instance, not for each MOSFET, and builds the path of a row in place.

Before a change in `src/text/`, `src/scan/`, `src/hier/walk.cc` or
`src/models/`, measure; after it, measure again.

## Differences from the Rust code

### The parser

The two parsers give the same dump on every deck of the repository and
on the fuzz decks, with these known differences:

1. **A file that cannot be read, or a `.lib` section that is not found,
   included more than once.** C++ reports the error on every include line
   of it. Rust reports it on one of them and
   gives the others an empty file; which one depends on the timing of its
   threads.
2. **One file reached under several spellings of its path**
   (`sub/../a.sp` and `a.sp`). C++ names the file by the first include
   line in the order of the deck. Rust names it by the line that a thread
   reads first, which can change from run to run.
3. **The order of `.option search` folders.** C++ takes them in the order
   of the text. Rust takes the options of a level before those inside
   its `.subckt` bodies.
4. **Letter case.** C++ folds ASCII letters only when it compares the
   names of commands and of `.lib` sections; Rust folds Unicode letters
   too.
5. **The `at` of a `Syntax` diagnostic** (the place where the reading
   stopped) can differ. The place of the statement is the same.

`src/text/unicode_tables.inc` holds the Unicode classes that Rust's
`char` methods use (white space, letters, digits). It is made by
`tools/gen_unicode_tables.rs`.

### Parameters and models

`spice_eval` and `spice_models` print the same lines on stdout as
`dump_eval` and `model_select`, and end with the same status, on every
deck of the repository and on the fuzz decks. Known differences:

1. **How deep an evaluation goes before it starts again from the far
   name.** Rust measures the stack it has used; C++ counts steps
   (`kMaxEvalDepth`), so that the same deck gives the same result on
   every machine. The values are the same; only a deck with a loop
   through hundreds of parameters takes a different time.
2. **`asinh`, `acosh`, `atanh`** use the C++ library and Rust has its own
   formulas: the last bit of a result can differ. The fuzz decks leave
   them out.
3. **Subckt names** are compared in ASCII lower case; Rust folds Unicode
   letters too.
4. **Messages on stderr.** The tools report the problems of a netlist on
   stderr, each side in its own format: one line a problem in C++, a
   quote of the source line in Rust. The tests do not compare them.
5. **The count of models** (`--summary`) is a plain walk in C++ (see
   Performance). The numbers are the same.

The parser, the parameters and the model selection are not checked
against HSPICE itself: the C++ code follows the Rust code, and the Rust
code follows what was measured on HSPICE (`scripts/hspice_kit`).

### The elaboration

Rust has no flat circuit. Its query crate (`query/`) answers questions
about one element at a time, with rules measured on HSPICE, and
`golden/cases` holds what HSPICE printed for 260 small decks.
`tests/golden.py` compares the circuit with those listings. What it
found:

1. **Functions under `parhier=local`.** HSPICE keeps, for a text that
   calls a `.param` function, the function that an instance created
   earlier found (`func_sticky_local` in `golden/NOTES.md`). The
   evaluator here takes the nearest function for each instance, as the
   Rust `eval` does, so the Rust model selection has the same difference
   (8 golden decks). The Rust query crate follows HSPICE.
2. **Two instances with the same full name** (an X line named `xa.xb`):
   HSPICE gives the name to one; the circuit holds both (4 decks).
3. Three decks differ in the parser, as in Rust: a capacitor line that
   the parser rejects, a `.prot` region, a dot command on the first line.
4. HSPICE prints the resistance that it simulates: the value, times the
   `scale` of the line, divided by the multiplier. The circuit keeps the
   three apart (`value`, the parameter `scale`, `m`).
