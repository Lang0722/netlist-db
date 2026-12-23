# Known issues

What is wrong or missing, known, and left alone: this is the one list. Each
item was run on a small deck with the tools of `build/` on 2026-12-23, unless
it says that it was only read in the code.

A change of behavior gets its own commit, with the golden case or deck that
shows what HSPICE does (`docs/ARCHITECTURE.md`, "What a change must keep").
The commit that fixes an item takes it off this list.

The choices that were made without an HSPICE run are not here: they are in
`golden/NOTES.md`, "Choices not probed", each with its probe deck. The decks
that HSPICE rejects and netlist-db reads are there too ("Known differences").

## The parser

- **`.ends wrongname` closes the innermost body with no diagnostic**
  (`dot_ends`, `src/parse/file_parser.cc`). HSPICE not asked.
- **A `+` in the middle of a line is read as a continuation mark**
  (`src/scan/separators.cc`): `r1 +n1 b 1k` has the node `n1`, with no
  diagnostic. HSPICE not asked here. In a `.param` line it ignores an extra
  `+` with a warning (`pn_plus_mid`), so the reading may be right.
- **`.temp (50)` is a syntax error**, and the statement is skipped, so the
  temperature is the default 25. HSPICE not asked.
- **On an `M` line, `w=2<3` is 2**: a word that starts with a number is read
  as that number (`plain_word`, `src/element/shared.cc`).
- **The tree does not tell the model name of every line.** An R, C or L line
  has its words as written (`Passive::word`, `more_words`): only the cards that
  it can use tell which one is the model (`src/elab/rcl_line.cc`). In
  `J1 d g s jmod` the model name is among the nodes of the `OtherElement`. Read
  the circuit, not the tree, where the model matters.
- **A span longer than 4 GiB is cut** (`Span::len` has 32 bits: the text of a
  `.subckt` body over 4 GiB), and line numbers wrap after 2^32 lines. Read in
  the code only.
- **`spice_dump` writes a very long output for a deck with thousands of
  `.alter` lines**: it prints `Alter::raw`, which goes to the end of the file,
  for each one (`tools/spice_dump.cc`): 255 MB for 4,000 lines. The parse
  itself is linear.

## Expressions and model selection

- **A value is checked to be finite only at the end** (`eval_text`,
  `src/eval/evaluation.cc`): the whole expression, not its parts. So an
  infinity passes through a comparison (`'1e200*1e200 == 1'` is 1, and
  `'1e200*1e200 > 1'` is 0), and a NaN becomes 0 or 1 (`'fmod(5,0) != 1'` is 1,
  `'fmod(5,0) ? 7 : 8'` is 8). A condition rejects only a NaN
  (`ParamScope::condition`), so `.if (1e200*1e200)` takes its branch.
- **`'1 - - - 2'` parses** and is -1, but `'1---2'` is an error: the rule of
  three signs (`src/eval/expr.cc`) sees only signs with no space between them.
  HSPICE not asked.
- **`spice_models --summary` can name one more read from far above than the
  list does**, and can give a smaller number of levels for a read that both
  name (`src/hier/cells.cc`): the keys of the cell walk evaluate what an
  instance could read. The names that the list gives are always among them
  (`tests/fuzz.py usage` checks this).
- **The query `diagnostics` does not name a line whose model card is missing or
  of another type** (`Q1 c b e nomod`). `resolve_model` says it for the line,
  and the circuit has an error for each one.

## The circuit

What a rule checker or a simulator needs and does not have yet
(`docs/HANDOVER.md` says which come first).

- **An X line with no definition of its subckt is left out**, with an error,
  and so are its connections: a node that only this line names does not exist.
  It can be a black box, or a PDK device written as an X line.

  ```
  * t
  Xnone a onlyhere nodef
  R1 a b 1
  ```

- **A line of another letter (J, T, U, W, S, B, O, P) joins no node**, with a
  warning (`Elaborator::other`): the parser does not know which of its words
  are nodes. The words are in `OtherElement::nodes`.
- **The `scale=` of an R, C or L line is not applied to its value**:
  `R1 a 0 1k scale=2` has the value 1e3 with `scale` as a parameter beside it,
  as a simulator takes it. `resolve_element` answers the effective value, 2e3
  (golden `src_delay_scale`, `elem_scale_cl`).
- **No table from a node to its pins, and no look-up of a node by its name.**
  `Circuit` has `for_each_instance`, which visits every device, and
  `find_instance`, which finds an instance by its path. A caller has to make its
  own table and its own map.
- **Two nodes of two different instances can have one full name**, and stay
  apart: the node `n` of `xb` in `xa`, and the node `n` of a top-level instance
  that is named `xa.xb`. HSPICE makes them one node (golden
  `node_dotted_two_splits_a`). It needs a `.` in an instance name. A node that a
  line names from outside its instance (`Xb.vreg`) is joined, but a *port* or a
  `.global` name written that way (`Xb.a`) is a node of its own. HSPICE not
  asked about these two.
- **The queries keep a top-level net `x1.n` apart from the net `n` of `x1`**,
  with a caveat (README, "Limits"). The circuit joins them.
- **`Circuit` holds views of the `Deck` and the `Netlist`**, which must outlive
  it and must not move. Nothing owns the three together, as the query `Session`
  does for the queries.
- **Python has no circuit**: the module gives the JSON queries only.

## DSPF files

An included DSPF is read as a stream (`src/dspf/`), and the netlist holds no
parasitic line. The first four items come from this.

- **No `duplicate_element` or `m_not_positive` for a parasitic line**: the
  checks read the elements of the netlist (`src/query/diagnostics.cc`).
- **No parse error for a parasitic line that the parser would reject**
  (`C1 a b {x}`): it is counted as a parasitic, and the sum of the values is
  `null` with a caveat.
- **The parasitics of a block count in one definition**, that of its first
  parasitic line (`src/dspf/read.cc`, `src/dspf/included.cc`). A block that
  starts at the top level and has a `.SUBCKT` line inside it counts all its
  resistors and capacitors at the top level, and `subckt_info` of that subckt
  has `"parasitics": null`.
- **Which nodes of a block are nodes of the netlist depends on the order of the
  file** (`named_outside`, `src/dspf/read.cc`). A node of a parasitic line is
  held as a node of its block when a line that the parser reads names it before
  the block ends. So with the block of `A` (`R1 A A:5 10`) before the block that
  holds the device `RDEV A:5 qq 100`, `net_info x1 A:5` is the net `A:5`. With
  the blocks in the other order it is the net `A`.
- **No `lone_cr` warning for a file of `.option sim_dspf`**, though its lines
  are read as the parser reads them (`src/dspf/back_annotated.cc`). Names with
  bytes that are not UTF-8 were not run.
- **The search for a block at the levels above goes up by the `.connect` net of
  a port** (`ports_above`, `src/query/net_parasitics.cc`), and `trace_net` goes
  by the logical net that holds the port. Read in the code only: no deck was
  found where this changes an answer.

## The repository

- **`.github/workflows/publish.yml` uploads wheels named `netlist_db` to PyPI**
  on a `v*.*.*` tag: the name of the upstream project.
- **No `.clang-format`, no `clang-tidy` and no sanitizer job in CI.** The
  commands of the sanitizer builds are in `docs/ARCHITECTURE.md`, "Tests".
- **No `install()` for the library and its headers.** Another project uses the
  target `spice` through `add_subdirectory`.
