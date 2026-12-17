# Known issues

Found by reading the code during the restructuring and the feature work of
December 2026. None is fixed: a change of behavior gets its own commit, with
the golden case or deck that shows what HSPICE does (`docs/ARCHITECTURE.md`,
"What a change must keep"). Take an item off this list in the commit that
fixes it.

The list was first written about the Rust engine. It was checked again on
2026-12-16 against the C++ engine (`src/`, `include/`), each item with a
small deck and the tools of `build/`, unless the item says that it was only
read in the code. The items that the C++ engine does not have are gone;
the numbers changed.

The choices that were made without an HSPICE run are not here: they are in
`golden/NOTES.md`, "Choices not probed", each with its probe deck. The
same file says how to run a deck ("The golden cases and how to regenerate
them").

## Parser and netlist build

1. **Errors past the nesting limit are dropped.** `src/netlist/build.cc`
   (`cond_line`, `end_segment`): inside `.if` blocks nested deeper than
   `kMaxNesting` (256), the statements are not added and their diagnostics
   are not reported; only one "nested deeper than 256 levels" error is
   given. The same lines two levels deep give their syntax errors and
   warnings. The query engine does not have this: its `diagnostics` lists
   the syntax errors of such lines.
2. **`.if` state crosses top files.** `Builder::run` in
   `src/netlist/build.cc` shares one target across all top files, and
   closes the open blocks only after the last one. A block left open in
   top file 1 takes in top file 2, with no error: `t1.sp` =
   `.param a=1` / `.if (a==2)` / `.param x=10` and `t2.sp` = `.param y=20`
   / `.endif` leave `x` and `y` undefined. Alone, each file gets its error
   (`.endif is missing`, `.endif with no open .if`). Possibly intended.
3. **Only an adjacent duplicate of a search folder is dropped.**
   `src/deck/loader.cc`: top files in the folders `a`, `b`, `a` give the
   folders `a`, `b`, `a`. Read in the code only. The effect is that a
   folder is tried twice (`src/deck/paths.cc`); the first hit wins either
   way.
4. **`.daa` counts as `.data` when looking for `.enddata`.**
   `has_enddata` in `src/parse/records.cc` takes `da`, `dat`, `daa` and
   `data`, though `.daa` is no short form of `.data`. A `.daa foo` line
   inside a `.data` block ends the values there (the block has none, and
   the line is a syntax error); `.dab foo` does not.
5. **`K1 L1 L2 k=0.5 k=0.9`**: the second `k=` stays as an ordinary
   parameter with no error (`src/element/mutual.cc`: only the first `K=`
   is the coupling). HSPICE not asked.

## Evaluator and model selector

6. **Finite check only at the end.** `Evaluation::eval_text` in
   `src/eval/evaluation.cc` checks the value of a whole expression, not
   its parts. An intermediate infinity passes through a comparison:
   `'1e200*1e200 == 1'` is 1 and `'1e200*1e200 > 1'` is 0. A NaN from
   `fmod(5,0)` becomes 0 or 1: `'fmod(5,0) != 1'` is 1, and
   `'fmod(5,0) ? 7 : 8'` is 8. `.if (1e200*1e200)` takes the branch: a
   condition rejects only a NaN (`ParamScope::condition`,
   `src/eval/scope.cc`), so `.if (fmod(5,0))` is an error.
7. **`'1 - - - 2'` parses** (it is -1, as is `'1 -- - 2'`; `'1---2'` is
   an error): the three-sign rule of `src/eval/expr.cc` stops contiguous
   characters only. HSPICE not asked.
8. **A call too deep of a function named like a passed value is read as a
   loop of that value** (`Evaluation::stopped_in_loop_of`,
   `src/eval/evaluation.cc`), so its text is evaluated one level up.
   Example: `parhier=local`, `.param w(x)='w(x)'` in the child,
   `.param w(x)='x'` above, an X line passing `w='w(1)'`: a MOSFET with
   `w='w'` in the child gets W=1 instead of an error. `tests/eval_test.cc`
   pins the present result. HSPICE not asked.
9. **"depends on itself" is also the message when the call depth stopped
   the evaluation.** `kMaxCallDepth` is 64 (`src/eval/limits.h`). With 80
   functions `f{i}(x)='f{i-1}(x)+1'` and no recursion, `'f60(0)'` is 61
   and `'f70(0)'` gives "parameter `f5` depends on itself".
10. **The call memo is keyed by the address of a function definition**
    (`Evaluation::Call`, `src/eval/evaluation.h`), and all the instances
    of a subckt share one definition (`src/eval/scope_data.h`). This is
    correct only because an evaluation goes up one instance path and
    every public call of `ParamScope` starts a new memo. No fault was
    seen: two instances with `p=3` and `p=5` of a subckt with
    `.param f(x)='x*p'` give 6 and 10.
11. **A value passed and a parameter that read each other: the result
    depends on which is read first.** `Evaluation::follow`
    (`src/eval/evaluation.cc`) computes a value passed whose text leads
    back to it "as a whole, above", but only when the evaluation started
    at the value passed. Values start there: the walk computes each value
    passed when it makes an instance (`src/hier/walk.cc`). The condition
    of an `.if` line has its own cache and can start at the other name;
    it then gives "depends on itself". In the deck below, `w` of `rep1`
    is 1e-6 for a MOSFET with `W=w`, and the condition cannot be
    computed:

    ```
    * a value passed and a parameter that read each other
    .option parhier=local
    .param w=5e-7 l=1u
    .model pch pmos
    .subckt inv a b
    .if (w>1e-9)
    M20 a b a a pch W=0.25u L=2u
    .endif
    .ends
    .subckt rep1 a b
    .param w='l*2'
    X1 a b inv
    .ends
    X1 a b rep1 l='w'
    ```

    `spice_models` gives the error "the `.if` condition `w>1e-9` cannot
    be computed (parameter `w` depends on itself)" for `X1.X1`.
    `spice_models --summary` counts the MOSFET: the keys of its memo read
    the value passed first, also as a condition reads it
    (`src/hier/count.cc`). The facts of the hierarchy
    (`src/hier/facts.h`) come from the same walk and count that block
    too. `tests/fuzz.py usage` skips the decks with this error for that
    reason. HSPICE not asked.
12. **`spice_models --summary` can name one more read from far above
    than the list does**, and can give a smaller number of levels for a
    read that both name (`src/hier/count.cc`). The keys of its memo
    evaluate the bindings of what an instance could read, and an
    instance whose counts come from the memo is not read again. The
    names that the list gives are always among those that the count
    gives (`tests/fuzz.py usage` checks this). The Rust count did the
    same.

## Query engine

13. **No far-read caveat.** The selector and the elaboration record a
    read more than 31 levels above the reader (`kHspiceReadReach`,
    `src/eval/scope_data.cc`), and `spice_models` warns of it. Nothing
    under `src/query/` does: `resolve_element`, `resolve_param` and
    `resolve_model` give the value with no caveat.
14. **The sweep caveat of a temperature can come twice.** A file with a
    `.data` block that is included twice records the block twice
    (`Lowering::data_blocks`, `src/query/lower/sweeps.cc`). Most answers
    give each caveat once (`src/query/params/graph.cc`). The temperature
    caveat of `resolve_element` does not
    (`src/query/params/resolve_element.cc`): with `.tran ... sweep
    data=d2` over `temp` and a resistor with `tc1=`, "`temp` is swept by
    `.tran`" is there twice.
15. **A MOSFET rejected for more than 7 nodes is not in `skipped`**
    (`too_many_mos_nodes`, `src/query/lower/elements.cc`): the error
    `node_count` is given, but `net_info` of a net of that line has
    `"connectivity_incomplete": false`. A line that the parser rejects
    (`m2 n1 n2`) is in `incomplete_due_to`.
16. **An element takes the spelling of a same-named node**: the element
    name is interned after its nodes (`finish_element`,
    `src/query/lower/elements.cc`). `R1 r1 0 1k` answers with the path
    `r1`.
17. **Two cards of one name at one level**: the selector and the
    elaboration use the last (`src/models/selector.cc`,
    `src/elab/card_finder.cc`), the query engine the first, with the
    Error `duplicate_model` (`src/query/lower/statements.cc`). HSPICE
    rejects such a deck.
18. **`.option` items in inactive `.if` branches** are read by the query
    engine (`Lowering::option`, `src/query/lower/statements.cc`), not by
    the selector (`model_options`, `src/models/options.cc`): with
    `.option scale=0.5` in a branch that is not taken, `resolve_model`
    selects with L and W halved. **`.option wl`** is searched in a
    different order by the two (`option_wl` in `src/models/options.cc`,
    `src/query/lower/prepass.cc`): they disagree when a top-level `.if`
    branch sets `wl` and a subckt sets `wl=0`.
19. **The parasitics of a block count in one definition**
    (`src/query/dspf/included/read.cc`, `attach.cc`): the definition of
    a block is that of its first parasitic line. A block that starts at
    the top level and has a `.SUBCKT` line inside it counts all its
    resistors and capacitors at the top level; `subckt_info` of that
    subckt has `"parasitics": null`, though `subckt_text` shows the
    lines.
20. **A quoted `.temp` keeps its quotes in one form**
    (`Lowering::temp`, `src/query/lower/statements.cc`). `.temp '25'`
    shows the text `25`. `.temp '25',75` shows `'25'`: for a list the
    text is the first of the parser's `.temp` values (`Command::values`)
    with its quotes. The value is 25 in both.
21. **The query engine cuts a value at a `$` inside a name**
    (`one_line`, `src/query/text.cc`): for `.param x=a$b*2`,
    `resolve_param x` reads `a` (3 when `a=3`), and `spice_eval` reads
    `a$b*2` (10 when `a$b=5`).
22. **On an `M` line, `w=2<3` shows `2` as its text in the chain**, not
    `2<3`: a word that starts with a number is read as that number
    (`plain_word`, `src/element/shared.cc`), and the query engine shows
    the number. `spice_models` also has W=2.
23. **The Warnings of a `.connect` form** (`connect_same_node`,
    `connect_hier_name`, `connect_unused`) **are given for every
    definition**, also for one that the top level does not reach
    (`src/query/lower/statements.cc`, `src/query/rejects.cc`). The Error
    `connect_ports` is given on instance paths only. Not probed.
24. **`.temp "25"` (double quotes) gets the caveat "the deck sets more
    than one temperature"**, with the value 25. Not checked against
    HSPICE.
25. **`.temp (50)` is a syntax error**, and the statement is skipped:
    `resolve_param temper` answers the default 25 with "no `.temp` line
    in the first run". Whether HSPICE takes the form was not checked.
26. **`spice_query` does not flush its answers when stdout is a pipe**
    (`tools/spice_query.cc`): a program that asks one question and waits
    for the answer gets it only when the buffer is full or stdin closes.
    `stdbuf -oL` helps.

## Scripts and CI

27. **`scripts/hspice_kit/cards/make_cards_kit.py` deletes the stored
    HSPICE results** (`kit/results/`) when it remakes the kit, and that
    is the command the stale-kit message of `query/tests/cards_kit.rs`
    gives. The README says to restore them with `git checkout`.
28. **`scripts/hspice_kit/cards/kit/run_cards.ps1`** does not parse in
    Windows PowerShell 5.1 (recorded in `golden/NOTES.md` and in the
    README of the kit).
29. **`.github/workflows/publish.yml`** uploads wheels named
    `netlist_db` to PyPI on a `v*.*.*` tag: the name of the upstream
    project.
30. **CI never builds `pybind` or runs the Python and MCP tests**
    (`.github/workflows/build.yml` checks and tests `netlist-query` and
    `netlist-lsp`). The coverage job runs `--workspace`, which includes
    the pyo3 library.

## Query engine: what the DSPF stream does not keep

An included DSPF is read as a stream (`src/query/dspf/`): the model
holds no parasitic element. Some answers needed one element per
parasitic line, which the load does not keep; these are left as they are
(none of the decks of the repository or of `query/tests/dspf.rs` shows
them).

31. **No `duplicate_element` or `m_not_positive` for a parasitic line.**
    The parser never gets a parasitic line
    (`src/query/dspf/format/scanner.cc`), and the checks read the
    elements of the model only (`src/query/rejects.cc`). Two parasitic
    lines with one name, a parasitic line with the name of a device, or
    one with `m=0`, are not reported; a name that is both a device and
    an earlier parasitic line answers as the device
    (`src/query/dspf/element.cc`). `element_info` of a parasitic line
    with `m=0` does carry the caveat that names the diagnostic
    `m_not_positive`, but there is no such diagnostic.
32. **No parse error for a malformed parasitic line**: a line that the
    parser would reject (`C1 a b {x}`) gives no diagnostic and is
    counted as a parasitic. Naming it gives an error: `element_info`
    answers `bad_argument`, "a parasitic line, cannot be read as an
    element".
33. **The spelling of a name that parasitic lines write** (`kept_sym`,
    `src/query/dspf/element.cc`): a name that the deck also has takes
    the deck's spelling (a node `A:X1` of a parasitic line shows as
    `a:x1` when a device line writes that). A name that only parasitic
    lines write takes the spelling of the line that a query read first:
    with `R2 A:X1 A:Y2` and `R3 a:y2 M1:G`, asking R3 then R2 gives
    `a:y2` for both, and asking R2 then R3 gives `A:Y2` for both.
34. **Which nodes of a block are nodes of the netlist depends on the
    order of the file** (`src/query/dspf/included/read.cc`,
    `named_outside`): a node of a parasitic line is held as a node of
    the block (so the logical net of the name is the block) when a line
    that the parser reads names it before the block ends: a line outside
    the blocks (anywhere in the file: the first pass reads them), or a
    device line inside this block or an earlier one. A node that only a
    device line of a later block names is not held, and its name answers
    as its own net: with block A (`R1 A A:5 10`) before block B (device
    `RDEV A:5 qq 100`), `net_info x1 A:5` is the net `A:5`; with the
    blocks swapped it is the net `A`. Likewise a sub-node of a block
    that only another file of the deck names is answered as that file's
    net.
35. **The close names of a "not found" node** (`src/query/dspf/reread.cc`)
    include the nodes of the parasitic lines that the deck has nowhere
    else; a node that the deck has elsewhere but that only parasitic
    lines touch in the definition is not among them (`A:elsewherf` gets
    no suggestion, though `A:elsewhere` answers). Elements have no such
    filter: a parasitic line is suggested also when the deck has an
    element of that name at another level.
36. **A back-annotated DSPF is decoded as the parser decodes a file**
    (`src/query/dspf/back_annotated/attach.cc`,
    `src/query/dspf/format/lines.h`): lone CR line ends, `\` joins and
    `//` comments read as in a deck. No `lone_cr` warning is given for
    such a file. Names with bytes that are not UTF-8 were not run.
37. **A block with no parasitic line belongs to the file's first
    definition** (`holders`, `src/query/dspf/included/attach.cc`): a
    block whose lines are all records, or whose R and C lines are all
    devices, goes to the definition of the first `.SUBCKT` of the file,
    or to the top level, not to the definition that holds its `*|NET`
    line. With a file that has the blocks A (in `s1`) and C (records
    only, in `s2`), `net_info x2 C` has `"parasitics": null`, and
    `net_info x1 C` answers with the capacitance of C, though `s1` has
    no net C.
38. **A remembered miss outlives a change of the file**
    (`src/query/kept.h`, `src/query/dspf/element.cc`): a name that named
    no parasitic line is answered "not found" again from memory, also
    after the file changed, where a new name gets `source_changed`. A
    parasitic line found before the change is still answered after it.
39. **The parasitics above a level climb by the `.connect` net of a
    port** (`ports_above`, `src/query/dspf/lookup.cc`): `trace_net` and
    `is_port` read a port as on the logical net that holds it
    (`ports_on_net`, `src/query/dspf/logical.h`), but the lookup of the
    block of a net at the level above goes up through the ports on the
    net's own `.connect` net. Read in the code only: no deck was found
    where this changes an answer, and it may not be reachable for an
    included DSPF.
