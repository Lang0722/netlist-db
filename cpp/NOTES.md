# spice — notes on speed and on the differences from the Rust code

What `README.md` leaves out: the measurements, and the known differences
between this code, the Rust code of the repository and HSPICE.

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

The parser, the parameters and the model selection are not checked
against HSPICE itself: the C++ code follows the Rust code, and the Rust
code follows what was measured on HSPICE (`scripts/hspice_kit`).

### The elaboration

Rust has no flat circuit. Its query crate (`query/`) answers questions
about one element at a time, with rules measured on HSPICE, and
`golden/cases` holds what HSPICE printed for 260 small decks.
`tests/golden.py` compares the circuit with those listings, and lists the
decks where the circuit is known to differ, each with its reason (`KNOWN`
in the script).
