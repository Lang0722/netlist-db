# Notes on speed and on the differences from the Rust engine

What `ARCHITECTURE.md` leaves out: the measurements of the C++ engine,
and what it does differently from the Rust engine it replaced. The Rust
engine was deleted in step 5 of `history/RETIRING_THE_RUST_ENGINE.md`; the last
commit with it is `0283812`. Its numbers and its behavior are kept here
as a record: they can be measured again only from that commit.

## Performance

The goal was the speed of the Rust engine. Measured on the deck of
`scripts/gen_big_netlist.py` (30 MB, 200,000 lines, 10 files with its
includes and `.lib` sections), 4 cores, g++ 13 `-O3` and rustc 1.97
`--release`.

The parse, 40 parses each, the two tools run in turn:

| Parser | Median | Best | Peak memory (one parse) |
| --- | --- | --- | --- |
| Rust (`bench_parse`) | 0.19 s | 0.15 s | 101 MB |
| C++ (`spice_bench`) | 0.14 s | 0.12 s | 86 MB |
| C++, `--threads 1` | 0.18 s | 0.13 s | 86 MB |

Both tools timed the parse alone, and both gave the same dump of this
deck. The machine was shared, so read the numbers as "the same speed or a
little faster", not as an exact ratio. To measure the C++ side again:

```bash
python3 scripts/gen_big_netlist.py /tmp/big
build/spice_bench --repeat 10 /tmp/big/chip.sp
```

`bench_parse`, `model_select` and `dump_eval` in these tables were the
tools of the Rust engine (its `examples/`).

The stages after the parse, one run each:

| Work | Rust | C++ |
| --- | --- | --- |
| The model of each MOSFET of that deck: 300 million rows (`model_select`, `spice_models`) | 166 s | 159 s |
| The same for one block of it, 429,000 MOSFETs (`--subckt CORE_LIT`) | 0.23 s | 0.23 s |
| 300,000 parameters, each an expression of the ones before (`dump_eval`, `spice_eval`) | 6.6 s | 3.7 s |

The rows and the values were the same on both sides.

The elaboration (`spice_elab --subckt NAME` on the same deck, on another
machine; the Rust engine had no elaboration). The circuit keeps each
different cell once, so the time and the memory follow the cells, not the
devices. Most of the peak is the parse (30 MB of text):

| Block | Devices | Nodes | Instances | Cells | Time | Peak memory |
| --- | --- | --- | --- | --- | --- | --- |
| `CORE_LIT` | 429,174 | 184,829 | 68,655 | 391 | 0.03 s | 104 MB |
| `CORE_BIG` | 2,206,418 | 991,563 | 328,589 | 502 | 0.08 s | 113 MB |
| `CLUSTER` | 27,657,278 | 11,659,428 | 4,529,085 | 583 | 0.12 s | 120 MB |
| the chip | 300,000,216 | 121,709,351 | 52,659,951 | 674 | 0.16 s | 125 MB |

To go through the 300 million MOSFETs with the numbers of their nodes
(`Circuit::for_each_instance`) takes 8.7 s and no memory. Until 2026-12-23
the circuit was a list of the flat devices: `CLUSTER` stopped at the limit
of 20 million devices after 22 s, with 8.2 GB.

The two forms on decks where little repeats (one million MOSFETs, times
without the parse):

| Deck | Flat lists | Cells |
| --- | --- | --- |
| one flat subckt of 1,000,000 MOSFET lines, each with ten values of its own | 1.04 s, 1.89 GB | 1.11 s, 1.58 GB |
| 1,000,000 instances of a subckt with one MOSFET, each with other values | 2.3 s, 1.11 GB | 3.1 s, 1.68 GB |

The second one is the worst case: each instance is a cell of its own.

`spice_models --summary` does not walk every MOSFET: it counts a subckt
once for each set of values that its count can depend on
(`model_usage`, `src/models/usage.cc`; the argument that this gives the
tally of the list is at the top of `src/hier/cells.cc`). On the same deck, 300
million MOSFETs, on one machine:

| Work | Rust | C++ |
| --- | --- | --- |
| The count alone | 0.08 s | 0.10 s |
| The whole command (`model_select --summary`, `spice_models --summary`) | 0.39–0.50 s | 0.35–0.43 s |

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

## What the C++ engine does differently from the Rust engine

The Rust engine is the one that the C++ engine replaced (deleted in
step 5; the last commit with it is `0283812`). Until then the two were
compared on every deck of the repository and on the fuzz decks. These
are the differences that were known and accepted.

### The parser

The two parsers gave the same dump, with these differences:

1. **A file that cannot be read, or a `.lib` section that is not found,
   included more than once.** C++ reports the error on every include line
   of it. Rust reported it on one of them and gave the others an empty
   file; which one depended on the timing of its threads.
2. **One file reached under several spellings of its path**
   (`sub/../a.sp` and `a.sp`). C++ names the file by the first include
   line in the order of the deck. Rust named it by the line that a thread
   read first, which could change from run to run.
3. **The order of `.option search` folders.** C++ takes them in the order
   of the text. Rust took the options of a level before those inside
   its `.subckt` bodies.
4. **Letter case.** C++ folds ASCII letters only when it compares the
   names of commands and of `.lib` sections; Rust folded Unicode letters
   too.
5. **The `at` of a `Syntax` diagnostic** (the place where the reading
   stopped) could differ. The place of the statement was the same.

`src/text/unicode_tables.inc` holds the Unicode classes that Rust's
`char` methods used (white space: White_Space; letters: Alphabetic;
digits: the general categories Nd, Nl and No), so that the C++ readers
class a character as the Rust parser did. It is made by
`tools/gen_unicode_tables.py` from the files of the Unicode Character
Database (how to run it is at its top); from Unicode 17.0.0 it gives the
tables that Rust 1.97 gave.

### Parameters and models

`spice_eval` and `spice_models` printed the same lines on stdout as the
Rust tools `dump_eval` and `model_select`, and ended with the same
status. The differences:

1. **How deep an evaluation goes before it starts again from the far
   name.** Rust measured the stack it had used; C++ counts steps
   (`kMaxEvalNesting`, `src/eval/limits.h`), so that the same deck gives
   the same result on every machine. The values were the same; only a
   deck with a loop through hundreds of parameters took a different
   time.
2. **`asinh`, `acosh`, `atanh`** use the C++ library and Rust had its own
   formulas: the last bit of a result could differ. The fuzz decks left
   them out.
3. **Subckt names** are compared in ASCII lower case; Rust folded Unicode
   letters too.
4. **Messages on stderr.** The tools report the problems of a netlist on
   stderr. C++ prints one line a problem; Rust printed a quote of the
   source line. `tests/models_cli.py` checks the C++ messages.

The parser, the parameters and the model selection are not checked
against HSPICE itself: the C++ code follows the Rust code that it
replaced, and that code followed what was measured on HSPICE
(`scripts/hspice_kit`). The kept outputs (`tests/expected/`) hold the
result of that comparison.

### The elaboration

The Rust engine made no circuit, so there is nothing to compare
with on that side. The query engine (`src/query/`) answers questions
about one element at a time, with rules measured on HSPICE, and
`golden/cases` holds what HSPICE printed for 260 small decks.
`tests/golden.py` compares the circuit with those listings, and lists the
decks where the circuit is known to differ, each with its reason (`KNOWN`
in the script).
