# What the C++ engine did differently from the Rust engine

A record. The Rust engine is the one that the C++ engine replaced. It was
deleted in step 5 of [RETIRING_THE_RUST_ENGINE.md](RETIRING_THE_RUST_ENGINE.md),
and the last commit with it is `0283812`. Its numbers and its behavior can be
measured again only from that commit. The C++ engine changed since then: today's
rules are in the code and in `golden/NOTES.md`, and today's numbers in
`docs/NOTES.md`.

## Behavior

Until the Rust engine was deleted, the two were compared on every deck of the
repository and on the fuzz decks. These are the differences that were known and
accepted.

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
   source line. `tests/tools_cli.py` checks the C++ messages.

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

## Speed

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

The count of the MOSFETs by model (`--summary`) on the same deck, 300 million
MOSFETs, on one machine:

| Work | Rust | C++ |
| --- | --- | --- |
| The count alone | 0.08 s | 0.10 s |
| The whole command (`model_select --summary`, `spice_models --summary`) | 0.39–0.50 s | 0.35–0.43 s |
