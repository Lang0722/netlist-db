# spice — the HSPICE netlist front end in C++

A C++17 library that reads an HSPICE deck (the top files and every file
they include) into a parse tree, in parallel. It is a port of the Rust
parser of this repository (`src/parser/`), written by hand: no lex, no
yacc, no other library, no exceptions.

```cpp
#include "spice/parser.h"

spice::Deck deck = spice::parse_deck({"top.sp"});
for (const auto& file : deck.files) {
    for (const spice::Passive& r : file->root.resistors) {
        std::string_view name = spice::text_of(file->text, r.name);
        ...
    }
    for (const spice::Diagnostic& d : file->root.diagnostics) { ... }
}
```

The parse never fails as a whole. A statement that does not read, or a
file that cannot be opened, becomes a `Diagnostic` in the tree, and
everything else is still there.

## Status

| Part | State |
| --- | --- |
| Parser: text, statements, elements, `.subckt`, `.lib`, `.include`, `.option search`, `.prot`, `.alter`, title line | done, same output as the Rust parser |
| Expressions (`'a*2'`, `.param f(x)=...`) | **not started**: kept as text |
| Parameter evaluation, model selection | **not started** |
| Elaboration (flat circuit for an engine) | **not started** |

So today this is the parser only. The tree has every statement as it is
written, with nothing evaluated: that is the input of the next stages.

## Build and test

```bash
cmake -S cpp -B cpp/build
cmake --build cpp/build -j
ctest --test-dir cpp/build
```

This builds the library `libspice.a` and three programs:

| Program | Use |
| --- | --- |
| `spice_dump deck.sp` | prints the parse, one record a line |
| `spice_bench deck.sp` | prints the time and the memory of a parse |
| `unit_tests` | the unit tests |

`spice_dump` is the first tool to reach for when a deck is read in a way
you did not expect.

## Where things are

The code is in layers. A folder uses only the folders above it in this
table.

| Folder | What it holds |
| --- | --- |
| `include/spice/` | The public API: `parser.h` (`parse_deck`), `tree.h` (the parse tree), `diagnostic.h`, `span.h` |
| `src/text/` | Bytes to text (`decode`: UTF-8, line ends, `\` lines) and classes of characters (`chars`) |
| `src/scan/` | The small readers: numbers, names, values, separators, lines. `cursor.h` is the place to start |
| `src/*.h` | What all folders share: every error message (`messages`), the names of dot commands (`command_names`), why a statement failed (`failure.h`) |
| `src/element/` | One file for each family of element lines (R/C/L, V/I, M, Q/D, X, E/F/G/H, K) |
| `src/parse/` | One file: its statements (`file_parser`), `.subckt` and `.data` blocks, the title line, `.prot` |
| `src/deck/` | Many files: the loader, the pool of threads, paths, `.lib` sections, the final order |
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

Then run the tests and update the expected dumps (below).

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
| `tests/expected.py` | the dump of every deck of the repository (441 decks, 3 modes) against `tests/expected/` | Python |
| `tests/parity.py` | the same dumps against the Rust parser | Rust build |
| `tests/fuzz.py` | random small decks against the Rust parser | Rust build |

`ctest` runs the first two. After a wanted change of the parse:

```bash
python3 cpp/tests/expected.py --update
```

and read the diff of `tests/expected/` before you commit it.

To compare with the Rust parser:

```bash
cargo build --release --example dump_parse
python3 cpp/tests/parity.py
python3 cpp/tests/fuzz.py literals
python3 cpp/tests/fuzz.py mutations --count 20000 --seed 1
```

To run with the sanitizers, make a second build and point the scripts at
it:

```bash
cmake -S cpp -B cpp/build-asan -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -O1"
cmake --build cpp/build-asan -j
SPICE_DUMP=cpp/build-asan/spice_dump python3 cpp/tests/expected.py
```

(`-fsanitize=thread` for the thread sanitizer.)

## Performance

The goal is the speed of the Rust parser. Measured on the deck of
`scripts/gen_big_netlist.py` (30 MB, 200,000 lines, 10 files with its
includes and `.lib` sections), 4 cores, g++ 13 `-O3` and rustc 1.97
`--release`, 40 parses each, the two tools run in turn:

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

What makes it fast, and must stay so:

- The text of a file is read once into one string, and the tree points
  into it (`Span`). A statement allocates only the vectors of its record.
- The readers work on bytes with tables (`src/text/chars.cc`); only a
  byte from 0x80 up takes the slow Unicode path.
- A file is parsed once, a `.lib` file is read once, and files are parsed
  in parallel.

Before a change in `src/text/` or `src/scan/`, measure; after it, measure
again.

## Differences from the Rust parser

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
