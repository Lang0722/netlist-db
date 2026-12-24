# Known issues

What is wrong or missing, known, and left alone: this is the one list. Each
item was run on a small deck with the tools of `build/` on 2026-12-23, unless
it says that it was only read in the code.

A change of behavior gets its own commit, with the deck that
shows what HSPICE does (`docs/ARCHITECTURE.md`, "What a change must keep").
The commit that fixes an item takes it off this list.

The choices that were made without an HSPICE run are not here: they are in
`docs/HSPICE.md`, "Choices not probed". `tests/hspice.py` lists the decks where
HSPICE and netlist-db differ, by the reason.

## The parser

- **A `.subckt` line with an error after its ports loses its body**
  (`dot_subckt`, `src/parse/file_parser.cc`): `.subckt s a b w=1 l=2 c` gives
  one error, and the lines up to `.ends` are skipped with it. An element line
  with such an error keeps its nodes. In 65,870 real netlists, 16 `.subckt`
  lines have an error of this kind.
- **The tree does not tell the model name of every line.** An R, C or L line
  has its words as written (`Passive::word`, `more_words`): only the cards that
  it can use tell which one is the model (`src/elab/rcl_line.cc`). Read
  the circuit, not the tree, where the model matters.
- **A span longer than 4 GiB is cut** (`Span::len` has 32 bits: the text of a
  `.subckt` body over 4 GiB), and line numbers wrap after 2^32 lines. Read in
  the code only.
- **Many `(` or `{` that do not close take the square of the line length** on an
  M, V or I line and a `.model` line (`group_len`, `src/scan/values.cc`): each
  one is looked for to the end of the statement. A line with 10,000 of them
  takes 0.5 s. Only a damaged line has this form.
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
- **A top-level function that no text calls is not checked.** HSPICE rejects a
  statistical function in its body (`stat_func_unused`). It checks nothing else
  there (`eff_func_undef_name`), and nothing in such a function of a subckt
  (`eff_func_stat_body`).
- **The cards of the bins that no line uses are not checked.** HSPICE rejects a
  `level` that is no plain number in each bin `n.N` of a name `n` that a line
  uses. The circuit has the cards in use only.
- **The editor takes the model of an M line from the parser alone**
  (`Names::mosfet`, `src/editor/names.cc`). The parser cannot see which words
  name a model, so on `m1 d g 0 0 a b w=1u` with a card `a` and a card `b` it
  marks `b`, and the circuit takes `a` (deck `mos_two_models`). The references
  on the card `a` do not give the line.

## The circuit

What a rule checker or a simulator needs and does not have yet
(`docs/HANDOVER.md` says which come first).

- **The files that a W, S, B or L line names are not read** (`rlgcfile=`,
  `tstonefile=`, an IBIS file, a `reluctance` file), so nothing compares the
  nodes of an S line with the ports of its data (`sline_node_count`,
  `sline_many_nodes`).
- **Rare forms of the element lines that HSPICE has.**
  - `vcr`, `vccap`, `npwl`, `ppwl` and the gates (`and`, `or`, ...) are a `pwl`
    source in the circuit. Their word is in the line only
    (`ControlledSource::keyword` and `function`).
  - The function `vmrf` of a V or I line (a carrier with a bit stream) and a
    `rj=` with more than one number on a P line are an error.
  - `dc 2` after `hb`, `hbac` or `snac` is the DC value here. HSPICE does not
    read it there, only `dc=2` (`rf_hbac_dc`).
  - A K line cannot name an L line with `reluctance` or `transformer_nt=`
    (`l_nt_of_mutual`).
- **An F, H or K line finds no element of the instances above it**: in a body,
  `F1 a 0 V1 2` gives an error when the body has no `V1`. HSPICE looks for the
  source in the caller, then in the caller of that, to the top level
  (`f_source_of_caller`, `f_source_caller_and_top`). A K line finds the path
  `X1.L1` from its own level only, and HSPICE also from the top level
  (`k_path_from_top`). The instances of a cell can then name other elements, so
  the cells must know it. No line of 65,870 real netlists needs it.
- **A name with `*` in an `.ic` or a `.nodeset` names no node**: `.ic v(n*)=0.1`
  gives a warning. In HSPICE it is every node whose name fits (`ic_wildcard`).
  No line of 65,870 real netlists has one.
- **A `.data` block is looked for in more places than HSPICE looks**
  (`Planner::data_block`, `src/elab/analysis_plans.cc`): at the top level with
  the branches that are taken, then in the body of any subckt, also of one that
  no line calls (HSPICE stops: `data_in_unused_body`). Its rows are computed at
  the top level, so a row that reads a parameter of the body is an error here
  (`data_body_param`). Two blocks with one name in two levels are no error
  (HSPICE stops: `data_twice_body`, `data_twice_bodies`). No `.data` block of
  60,572 real netlists is in a body.
- **`runlvl=(t1 r1 ...)` and `tempvec=(t1 temp1 ...)` of a `.tran` line stay
  text**: they are in `Analysis::params`, and an `AnalysisPlan` does not have
  them (`tran_tempvec`).
- **An output line or a measure in the body of a subckt is a warning**, and is
  not in `Circuit::outputs` or `Circuit::measures`. HSPICE reads it in each
  instance (`out_in_a_body`). Of 65,870 real netlists, 8 have one.
- **Nothing checks which values an element has**: `gm(m1)` stays an output, and
  `par('foo(m1)')` an expression. HSPICE leaves the first one out with a warning
  (`out_mos_gm`), and stops at the second one.
- **The circuit at a point of a sweep is made from the start** (`elaborate` with
  `ElabOptions::point`), also where the loop changes only a few of its values.
- **The `scale=` of an R, C or L line is not applied to its value**:
  `R1 a 0 1k scale=2` has the value 1e3 with `scale` as a parameter beside it,
  as a simulator takes it. `resolve_element` answers the effective value, 2e3
  (decks `src_delay_scale`, `elem_scale_cl`).
- **Two nodes of two different instances can have one full name**, and stay
  apart: the node `n` of `xb` in `xa`, and the node `n` of a top-level instance
  that is named `xa.xb`. HSPICE makes them one node (deck
  `node_dotted_two_splits_a`). It needs a `.` in an instance name. A node that a
  line names from outside its instance (`Xb.vreg`) is joined. A look-up by the
  name (`CircuitIndex::find_node`) gives the node of the instance that HSPICE
  makes first.
- **The queries keep a top-level net `x1.n` apart from the net `n` of `x1`**,
  with a caveat (`docs/QUERIES.md`, "Limits"). The circuit joins them.
- **Python has no circuit**: the module gives the JSON queries only.

## DSPF files

An included DSPF is read as a stream (`src/dspf/`), and the netlist holds no
parasitic line. The first four items come from this.

- **No `duplicate_element` or `m_not_positive` for a parasitic line**: the
  circuit has the elements of the netlist, and a parasitic line is none.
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
