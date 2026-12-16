# Architecture

This file is the map of the repository: what each crate is for, how data
flows from a netlist file to an answer, the rules a change must keep, and the
design debts that are known. Each crate root and each module has a `//!` doc
that states its one job; this file says how they fit together.

The Rust engine is being replaced by the C++ code of `cpp/`:
[RETIRING_THE_RUST_ENGINE.md](RETIRING_THE_RUST_ENGINE.md) is the plan and
its progress. The query engine is already the C++ one (`cpp/src/query/`;
`cpp/README.md` is its map), and `netlist-query` is the binding over it.
The language server reads the tables that the C++ parser makes of a
document (`cpp/src/editor/`). The Rust parser, evaluator and model selector
described here (`netlist-db`, `netlist-expr`) still serve the examples and
the comparisons of the C++ engine with them.

## The crates

| Crate | Path | What it is | Depends on |
|---|---|---|---|
| `netlist-expr` | `expr/` | HSPICE number literals and expressions: a parser and an evaluator. Knows nothing about netlists. No dependencies. | — |
| `netlist-macros` | `macros/` | The `Builder` derive (see "Two forms of every statement"). | — |
| `netlist-db` | `src/` | The parser of HSPICE netlists, the netlist it builds, and the model selector (which `.model` bin each MOSFET uses). | `netlist-expr`, `netlist-macros` |
| `netlist-query` | `query/` | The queries over a deck for LLM tools: small questions, JSON answers. An answer holds each of its lists whole; a query over the whole deck answers in pages as long as the caller asks. A typed binding over the C++ query engine, which its `build.rs` compiles. Its module `editor` is the binding of the tables of a document for the language server. | `cpp/`; `netlist-db` for the types of the load options |
| `netlist-lsp` | `lsp/` | A language server for editors (the VS Code extension is in `editors/vscode/`): outline, folds, diagnostics on the wrong word, go to definition, references, hover, and the values of parameters and elements in the text. It has no parser and no evaluator of its own: the engine parses a document and keeps flat tables of it (the levels, the definitions, what each word was read as, the outline, the diagnostics), which the server reads in place through `netlist_query::editor`, and `netlist-query` computes every value. The rules of an editor (what the word at a place names, where it is defined, what uses it) are the server's. One loop over events, as in rust-analyzer: an evaluation is loaded on a thread, and a request that needs it is answered when it arrives. JSON-RPC on standard input and output, written on `serde_json`. `netlist-lsp split` writes a copy of a long file in parts that an editor takes. | `netlist-query` |
| `pybind` | `pybind/` | The Python module `netlist_db`: every query of `netlist-query`, answers as JSON. | `netlist-query` |
| `netlist_mcp` | `mcp_server/` | An MCP server (Python) over the Python module. It alone shortens a long answer for a model, and gives the rest through its tool `more`. | `pybind` |

Dependencies point one way: a crate never reaches into the internals of the
crate it uses. In the whole workspace only two modules use each other:
`resolve` and `interp` of `src/eval/`, the recursion of the evaluator (the
module doc of `src/eval.rs` says why).

## From a file to an answer

```text
                deck.sp, included files, .lib sections
          │                                    │
 netlist_db::parser (Rust)             cpp/: the parser (C++)
          │                                    │
 netlist_db::parse_tree                  the parse tree
          │                              │                    │
   Files::build              cpp/src/query: lower → model   cpp/src/editor
          │                              │                 (the tables of
       AST<'s>               hier (bindings, copies,         a document)
          │                        diagnostics)               │
 eval (parameters) ── models             │                 editor.h
          │                   the queries  →  JSON            │
 model_select (example, CLI)             │                    │
                              query.h (the C header)          │
                                         │                    │
                              netlist-query (typed answers; `editor`)
                                   │                 │
                           pybind → mcp_server   netlist-lsp
```

Two engines read a deck today:

- **The Rust parser** makes one parse tree per file. The netlist build
  (`Files::build` in `src/netlist_build.rs`) walks the segments, follows
  includes, opens `.subckt` bodies and `.if` blocks, and makes one
  `AST<'s>` that borrows its texts from the file texts. The model selector
  (`src/models/`) and its parameter evaluator (`src/eval/`) work on that
  `AST`, and expand the hierarchy as they walk it.
- **The query engine** is C++ (`cpp/src/query/`). It lowers the parse tree
  of the C++ parser into an owned model with interned names, because a
  query session must outlive the parse and stay small: memory follows the
  input lines, not the expanded hierarchy. The hierarchy is analysed once
  at load and never expanded; a query walks one instance path. A DSPF does
  not reach the model line by line: the load streams it a block at a time
  and gives the parser its text without the parasitic lines, and the
  answers that need those lines read the blocks again from the file.
  `cpp/README.md` has a row for each folder of the engine.
- **The binding** (`query/src/`): `engine.rs` declares the C header
  (`cpp/include/spice/query.h`) and gives each answer as the JSON text that
  the engine writes; `reply.rs` reads it into the answer types of `api.rs`;
  `lib.rs` is the typed `Netlist`. The Python module hands the JSON on as
  it is.
- **A document of the editor** (`cpp/src/editor/`, `query/src/editor.rs`)
  is one parse of a file with what it includes, kept as flat tables; the
  tree is dropped in the engine. The language server reads the tables in
  place: nothing is copied or written as JSON on an edit.

### Two forms of every statement

The parser never copies text: a parsed statement holds `Span`s (offsets into
its file). Each statement type therefore exists twice: `XBuilder` (texts are
`Span`s, what the parser makes) and `X<'s>` (texts
are `&str`, what `Files::build` makes). The second is generated from the
first by `#[derive(Builder)]` (`macros/`), so a built type has no definition
in the source: read its `XBuilder`. The trait is in `src/builder.rs`.

## The layers inside `netlist-db`

- `span`, `err`, `builder`: positions, diagnostics, the span-to-text trait.
- `ast`, `instance`, `parse_tree`: the data — statements, element lines, and
  the per-file parse structure.
- `parser/`: files to parse trees. `mod.rs` is the entry
  (`parse_top_multi_with`); `manager` and `include/` find, read and share
  files; `file_text`, `lines`, `tokens/` are the text and word level;
  `statement`, `record_commands`, `subckt`, `title`, `lib_line`, `prot`,
  `blocks`, `levels` are the statement level; `instance/` holds one module
  per element family.
- `netlist_build`, `level_order`, `display`: parse trees to an `AST`, the
  netlist order of a level with `.if` blocks, and the printer.
- `eval/`: the values of parameters through the hierarchy (the module doc of
  `src/eval.rs` is the specification of the rules, as measured).
- `models/`: the model selector — the list of every MOSFET with its model
  (`walk`), and the counts without visiting each one (`summary`).
- `sim_output/`: readers of HSPICE output files (`.mc0`, `.mt0`, `.sw0`);
  independent of the rest.
- `hierarchy`: `Subckt::append`, an older public walk of internal nodes.

## Two parameter engines, on purpose for now

Parameters and expressions are evaluated in two places of the C++ code, as
they were in Rust:

- `cpp/src/eval/` — for the model selector. Its own expression parser and
  arithmetic, a scope per instance level, values only.
- `cpp/src/query/expr/` with `cpp/src/query/params/` — for the queries. A
  resolver that works on the interned model and gives, with each value,
  the chain of definitions behind it and the caveats.

They implement the same HSPICE scope rules (`.option parhier`, the order of
instance values, `.param` lines and `.subckt` defaults, a text that reads its
own name) and `cpp/tests/selector_tests.cc` checks that the two agree on
MOSFET sizes and bins. The pure bin rules are shared
(`cpp/src/models/bin_rules.h`).

They are not merged. Where their arithmetic differed, the decks of
`scripts/hspice_kit/engines` measured HSPICE: division by zero (`x*1e28`),
truth (from `1e-28`), `exp` (argument clamped at 80), `log` and `db` at 0
(read as 1e-28), `asin`/`acos` out of range (0), `pow` and `pwr` of a zero
base (0), and `min`/`max` (exactly two arguments). Both engines give
HSPICE's result in each case, and the tests name the decks. They still
differ in forms that HSPICE was not asked about: parts of the grammar, the
arguments of a statistical function, and where a result that is not finite
stops. They also differ on `.if`: the selector evaluates the conditions for
each instance, the queries read every branch and say so in a caveat.
Unifying them is a behavior decision, not a refactor.

The Rust copies of the first engine (`src/eval/`, with the selector in
`src/models/`) and the crate `expr/` go with the Rust parser (step 5 of the
plan).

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

## What a change must keep

- **Text is behavior.** Messages, caveats, reasons and diagnostics are read
  by tools and matched by tests: the wording and the order are part of the
  interface.
- **Order is behavior.** Diagnostics come in a documented order
  (`Netlist::diagnostics`). The spelling of a name in an answer is that of
  its first appearance, which depends on the order in which the lowering
  (`cpp/src/query/lower/`) meets the names.
- **Cost is behavior.** The parser, the selector's summary and the query
  loader are linear in the input by design. `query/tests/perf.rs` (ignored by
  default; the README gives the command) gates load time, query time and
  peak memory; `cpp/tests/params_tests.cc` and `cpp/tests/hier_tests.cc` pin
  work counts.
- **A latent bug gets its own commit**, with the golden case or deck that
  shows HSPICE's answer.

## Tests

| What | Where | Run |
|---|---|---|
| Unit tests of a module | next to it: `x/tests.rs`, or `mod tests` in the file | `cargo test -p <crate>` |
| Whole-deck tests of the parser and selector | `src/tests/`, `src/parser/tests/` | `cargo test -p netlist-db` |
| The query tool through its public API | `query/tests/` (`hier/`, `golden/` by topic) | `cargo test -p netlist-query` |
| The C++ engine | `cpp/tests/` (`cpp/README.md`, "Tests") | `ctest --test-dir cpp/build` |
| The queries and the model selector agree | `cpp/tests/selector_tests.cc` | same |
| The answers of every query on every deck, against the kept ones | `cpp/tests/answers.py` | `python3 cpp/tests/answers.py` |
| Speed and memory gates | `query/tests/perf.rs` | see README, "Speed and memory" |
| The `model_select` CLI | `tests/model_select_cli.rs` | `cargo test -p netlist-db` |
| The language server, as sessions of an editor | `lsp/tests/session.rs` | `cargo test -p netlist-lsp` |
| The copy of a file in parts, read by the parser | `lsp/tests/split.rs` | same |
| Python API, MCP server | `pybind/tests/`, `mcp_server/tests/` | need `maturin` (README, "Install"); not run in CI |

CI (`.github/workflows/build.yml`) runs `cargo fmt --check`, `cargo check`,
`cargo test --release` and `cargo clippy` on `netlist-db`, `netlist-query`,
`netlist-expr` and `netlist-lsp`, and the build and the tests of `cpp/`.

## Known design debts

`docs/KNOWN_ISSUES.md` lists the defects that were seen in the code and left
alone, and `golden/NOTES.md` ("Choices not probed") the rules that no HSPICE
run has confirmed yet. The debts below are structural, known, and were left
because fixing them changes a public type or the data model, not only the
structure:

- **Netlist order is rebuilt in two places** of the Rust parser's readers.
  The parser keeps one list per kind of statement in a level, so the order
  of statements of different kinds is recovered afterwards: `BlockPlace`
  and `in_order` (`src/level_order.rs`) for `.if` blocks, and the
  re-definition of later `.param` lines in `src/eval/activate.rs`. One
  ordered sequence per level in the parse tree would remove both.
- **Error conventions differ** in the Rust code. `Files::build` logs and
  returns a flag, the `sim_output` readers log and return no detail, and
  `Subckt::append` returns a `String`.
- **Two parameter engines** (above).
