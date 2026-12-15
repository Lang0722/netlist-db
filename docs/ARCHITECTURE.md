# Architecture

This file is the map of the repository: what each crate is for, how data
flows from a netlist file to an answer, the rules a change must keep, and the
design debts that are known. Each crate root and each module has a `//!` doc
that states its one job; this file says how they fit together.

## The crates

| Crate | Path | What it is | Depends on |
|---|---|---|---|
| `netlist-expr` | `expr/` | HSPICE number literals and expressions: a parser and an evaluator. Knows nothing about netlists. No dependencies. | — |
| `netlist-macros` | `macros/` | The `Builder` derive (see "Two forms of every statement"). | — |
| `netlist-db` | `src/` | The parser of HSPICE netlists, the netlist it builds, the model selector (which `.model` bin each MOSFET uses), and a walk of the expanded hierarchy for other tools (`expand`). | `netlist-expr`, `netlist-macros` |
| `netlist-query` | `query/` | A query engine over a parsed deck for LLM tools: small questions, JSON answers. An answer holds each of its lists whole; a query over the whole deck answers in pages as long as the caller asks. | `netlist-db`, `netlist-expr` |
| `netlist-check` | `check/` | Static circuit checks, on the topology and the supply voltages. It reads the expanded hierarchy through `netlist_db::expand` and folds it into cells. On the folded design it finds the voltages of the nets (one algorithm, `check/src/flow.rs`) and the topology: the groups of devices that channels connect (`check/src/groups.rs`), when each net of a group is pulled to a supply (`conduct.rs`), and what the group is (`structures.rs`). The checks read the two. It does not use `netlist-query`: a check reads every device of the design, a query reads one path. | `netlist-db` |
| `netlist-lsp` | `lsp/` | A language server for editors (the VS Code extension is in `editors/vscode/`): outline, folds, diagnostics on the wrong word, go to definition, references, hover, and the values of parameters and elements in the text. It reads the parse tree itself for the structure, and asks `netlist-query` for every value (it has no evaluator of its own). One loop over events, as in rust-analyzer: an evaluation is loaded on a thread, and a request that needs it is answered when it arrives. JSON-RPC on standard input and output, written on `serde_json`. `netlist-lsp split` writes a copy of a long file in parts that an editor takes. | `netlist-db`, `netlist-query` |
| `pybind` | `pybind/` | The Python module `netlist_db`: every query of `netlist-query`, answers as JSON. | `netlist-query` |
| `netlist_mcp` | `mcp_server/` | An MCP server (Python) over the Python module. It alone shortens a long answer for a model, and gives the rest through its tool `more`. | `pybind` |

Dependencies point one way: a crate never reaches into the internals of the
crate it uses, and inside `netlist-query` no module cycle exists (the module
map in `query/src/lib.rs` lists the modules in layer order). A parent
module and its children use each other where the children read the types
that the parent holds and the parent re-exports their entry points (`dspf`
and its modules, `model` and `on_demand`, `paths` and `scope`); no two
other modules do. In the whole workspace only two modules use each other
otherwise: `resolve` and `interp` of `src/eval/`, the recursion of the
evaluator (the module doc of `src/eval.rs` says why).

## From a file to an answer

```text
            deck.sp, included files, .lib sections
                           │                   (an included DSPF: the query loader
                           │                   streams it and supplies its text
                           │                   without the parasitic lines)
                 netlist_db::parser            reads each file once, in parallel
                           │
                 netlist_db::parse_tree        per file: statements in segments,
                           │                   texts as Spans into the file text
          ┌────────────────┴──────────────────┐
   Files::build (netlist_build)        netlist_query::lower
          │                                   │
   AST<'s>  (texts as &str)            model  (owned, names interned)
          │                                   │
   eval (parameters) ── models         hier (bindings, copies, diagnostics)
          │                                   │
   model_select (example, CLI)         queries: overview, subckts, element_info,
                                              params, nets  →  api (answers)
                                              │
                                       pybind  →  mcp_server
```

Two consumers read the same parse:

- **The netlist build** (`Files::build` in `src/netlist_build.rs`) walks the
  segments, follows includes, opens `.subckt` bodies and `.if` blocks, and
  makes one `AST<'s>` that borrows its texts from the file texts. The model
  selector (`src/models/`) and its parameter evaluator (`src/eval/`) work on
  that `AST`, and expand the hierarchy as they walk it.
- **The query tool** does not use the `AST`. `query/src/lower/` reads the
  parse tree itself (the span form) and lowers it into an owned model with
  interned names (`query/src/model.rs`), because a query session must outlive
  the parse and stay small: memory follows the input lines, not the expanded
  hierarchy. The hierarchy is analysed once at load (`query/src/hier/`) and
  never expanded; a query walks one instance path (`query/src/paths/`).
- **A DSPF** does not reach the model line by line. The query loader
  gives the parser each included DSPF through `ParseOptions::supply`:
  `query/src/dspf/format/` streams the file (a first pass for the block
  names, then a block at a time), `dspf/included/` hands the parser the
  text without the parasitic lines with a `LineMap` (`model/line_map.rs`)
  that the lowering applies where it makes a place, and holds one
  `DspfNet` per block. A back-annotated file (`dspf/back_annotated/`) goes
  through the same reader. The answers that need the parasitic lines
  (`dspf/reread.rs`, `dspf/element.rs`) read the blocks again from the
  file; a parasitic element that a query names is lowered then and kept
  in the model (`model/on_demand.rs`). The module doc of
  `query/src/dspf.rs` tells this life whole: the format, the two passes
  and their invariant, the sink's contract, what is held, what is read
  again, and the invariants of the on-demand store. The DSPF code sits in
  the layers of the module map: its reader and its load are in `dspf`,
  above the path walk; the model holds only the two extensions that
  every reading of an element needs (`line_map`, `on_demand`).

### Two forms of every statement

The parser never copies text: a parsed statement holds `Span`s (offsets into
its file). Each statement type therefore exists twice: `XBuilder` (texts are
`Span`s, what the parser makes and the query tool reads) and `X<'s>` (texts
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

Parameters and expressions are evaluated in two places:

- `src/eval/` — for the model selector. Its own expression parser and
  arithmetic, a `Scope` per instance level, values only.
- `expr/` with `query/src/params/` — for the query tool. A resolver that
  works on the interned model and gives, with each value, the chain of
  definitions behind it and the caveats.

They implement the same HSPICE scope rules (`.option parhier`, the order of
instance values, `.param` lines and `.subckt` defaults, a text that reads its
own name) and `query/tests/selector_agree.rs` checks that the two tools agree
on MOSFET sizes and bins. The pure bin rules are shared
(`netlist_db::models::bin_rules`, `models::options`).

They are not merged. Where their arithmetic differed, the decks of
`scripts/hspice_kit/engines` measured HSPICE: division by zero (`x*1e28`),
truth (from `1e-28`), `exp` (argument clamped at 80), `log` and `db` at 0
(read as 1e-28), `asin`/`acos` out of range (0), `pow` and `pwr` of a zero
base (0), and `min`/`max` (exactly two arguments). Both engines now give
HSPICE's result in each case, and the tests name the decks. They still
differ in forms that HSPICE was not asked about: parts of the grammar, the
arguments of a statistical function, and where a result that is not finite
stops. The module doc of `src/eval.rs`, "The other engine", lists each
difference that remains. They also differ on `.if`: the selector evaluates
the conditions for each instance, the query tool reads every branch and says
so in a caveat. Unifying them is a behavior decision, not a refactor.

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
  its first appearance, which depends on the order of `intern` calls in
  `query/src/lower/`.
- **Cost is behavior.** The parser, the selector's summary and the query
  loader are linear in the input by design. `query/tests/perf.rs` (ignored by
  default; the README gives the command) gates load time, query time and
  peak memory; `query/src/params/tests.rs` and `query/src/hier/tests.rs` pin
  work counts. Struct sizes in `query/src/model.rs` have tests.
- **A latent bug gets its own commit**, with the golden case or deck that
  shows HSPICE's answer.

## Tests

| What | Where | Run |
|---|---|---|
| Unit tests of a module | next to it: `x/tests.rs`, or `mod tests` in the file | `cargo test -p <crate>` |
| Whole-deck tests of the parser and selector | `src/tests/`, `src/parser/tests/` | `cargo test -p netlist-db` |
| The query tool through its public API | `query/tests/` (`hier/`, `golden/` by topic) | `cargo test -p netlist-query` |
| The two tools agree | `query/tests/selector_agree.rs` | same |
| Speed and memory gates | `query/tests/perf.rs` | see README, "Speed and memory" |
| The `model_select` CLI | `tests/model_select_cli.rs` | `cargo test -p netlist-db` |
| The circuit checks: the folded design, the voltages, the groups and structures, the findings | `check/tests/` (`design.rs`, `checks.rs`, `topology.rs`) | `cargo test -p netlist-check` |
| The language server, as sessions of an editor | `lsp/tests/session.rs` | `cargo test -p netlist-lsp` |
| The copy of a file in parts, read by the parser | `lsp/tests/split.rs` | same |
| Python API, MCP server | `pybind/tests/`, `mcp_server/tests/` | need `maturin` (README, "Install"); not run in CI |

CI (`.github/workflows/build.yml`) runs `cargo fmt --check`, `cargo check`,
`cargo test --release` and `cargo clippy` on `netlist-db`, `netlist-query`,
`netlist-expr` and `netlist-lsp`.

## Known design debts

`docs/KNOWN_ISSUES.md` lists the defects that were seen in the code and left
alone, and `golden/NOTES.md` ("Choices not probed") the rules that no HSPICE
run has confirmed yet. The debts below are structural, known, and were left
because fixing them changes a public type or the data model, not only the
structure:

- **Netlist order is rebuilt in three places.** The parser keeps one list
  per kind of statement in a level, so the order of statements of different
  kinds is recovered afterwards: `BlockPlace` and `in_order`
  (`src/level_order.rs`) for `.if` blocks, the re-definition of later
  `.param` lines in `src/eval/activate.rs`, and the merge by line in
  `query/src/lower/merge.rs`. One ordered sequence per level in the parse
  tree would remove all three.
- **`netlist_query::Netlist` is one struct with many crate-visible fields**,
  filled step by step by the load pipeline, with `impl Netlist` blocks in
  many modules. The hierarchy graph is behind accessors (`Hier`); the rest
  of the model is not.
- **Error conventions differ.** `Files::build` logs and returns a flag, the
  `sim_output` readers log and return no detail, `Subckt::append` returns a
  `String`, and the query tool reads `ParseError`s back out of the parse
  tree. A top file that cannot be read becomes a parse entry that
  `query/src/load.rs` has to recognise.
- **Two parameter engines** (above).
- **Names that collide across crates**: `ParHier`/`Parhier`, two `Scope`s,
  two `Walk`s and `PathLevel`s, two `EvalError`s (one per engine).
