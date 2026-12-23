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

The gaps of the circuit for rule checks, and the parser items left open
by the review of 2026-12-21, are in `docs/HANDOVER.md`.

## Parser and netlist build

1. **`.if` state crosses top files.** `Builder::run` in
   `src/netlist/build.cc` shares one target across all top files, and
   closes the open blocks only after the last one. A block left open in
   top file 1 takes in top file 2, with no error: `t1.sp` =
   `.param a=1` / `.if (a==2)` / `.param x=10` and `t2.sp` = `.param y=20`
   / `.endif` leave `x` and `y` undefined. Alone, each file gets its error
   (`.endif is missing`, `.endif with no open .if`). Possibly intended.
   The same holds for `.alter`, with no message: after an `.alter` line in
   top file 1, the statements of top file 2 belong to that run, so the
   first run does not have them.
## Evaluator and model selector

2. **Finite check only at the end.** `Evaluation::eval_text` in
   `src/eval/evaluation.cc` checks the value of a whole expression, not
   its parts. An intermediate infinity passes through a comparison:
   `'1e200*1e200 == 1'` is 1 and `'1e200*1e200 > 1'` is 0. A NaN from
   `fmod(5,0)` becomes 0 or 1: `'fmod(5,0) != 1'` is 1, and
   `'fmod(5,0) ? 7 : 8'` is 8. `.if (1e200*1e200)` takes the branch: a
   condition rejects only a NaN (`ParamScope::condition`,
   `src/eval/scope.cc`), so `.if (fmod(5,0))` is an error.
3. **`'1 - - - 2'` parses** (it is -1, as is `'1 -- - 2'`; `'1---2'` is
   an error): the three-sign rule of `src/eval/expr.cc` stops contiguous
   characters only. HSPICE not asked.
4. **`spice_models --summary` can name one more read from far above
   than the list does**, and can give a smaller number of levels for a
   read that both name (`src/hier/cells.cc`). The keys of the cell walk
   evaluate the bindings of what an instance could read, and an
   instance whose key is known is not read again. The
   names that the list gives are always among those that the count
   gives (`tests/fuzz.py usage` checks this). The Rust count did the
   same.

## Query engine

5. **The parasitics of a block count in one definition**
   (`src/dspf/read.cc`, `src/dspf/included.cc`): the definition of
   a block is that of its first parasitic line. A block that starts at
   the top level and has a `.SUBCKT` line inside it counts all its
   resistors and capacitors at the top level; `subckt_info` of that
   subckt has `"parasitics": null`, though `subckt_text` shows the
   lines.
6. **On an `M` line, `w=2<3` is 2**: a word that starts with a number
   is read as that number (`plain_word`, `src/element/shared.cc`);
   `resolve_element` shows the text `2<3` with the value 2, and
   `spice_models` has W=2.
7. **`.temp (50)` is a syntax error**, and the statement is skipped:
   `resolve_param temper` answers the default 25 with "no `.temp` line
   in the first run". Whether HSPICE takes the form was not checked.
## Scripts and CI

8. **`scripts/hspice_kit/cards/kit/run_cards.ps1`** does not parse in
   Windows PowerShell 5.1 (recorded in `golden/NOTES.md` and in the
   README of the kit).
9. **`.github/workflows/publish.yml`** uploads wheels named
   `netlist_db` to PyPI on a `v*.*.*` tag: the name of the upstream
   project.
## Query engine: what the DSPF stream does not keep

An included DSPF is read as a stream (`src/dspf/`): the model
holds no parasitic element. Some answers needed one element per
parasitic line, which the load does not keep; these are left as they are
(none of the decks of the repository or of `tests/query_dspf_test.cc` shows
them).

10. **No `duplicate_element` or `m_not_positive` for a parasitic line.**
    The parser never gets a parasitic line
    (`src/dspf/format/scanner.cc`), and the checks read the elements of
    the netlist only (`src/query/diagnostics.cc`). Two parasitic lines
    with one name, a parasitic line with the name of a device, or one
    with `m=0`, are not reported.
11. **No parse error for a malformed parasitic line**: a line that the
    parser would reject (`C1 a b {x}`) gives no diagnostic and is
    counted as a parasitic.
12. **Which nodes of a block are nodes of the netlist depends on the
    order of the file** (`named_outside`, `src/dspf/read.cc`): a node of a parasitic line is held as a node of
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
13. **A back-annotated DSPF is decoded as the parser decodes a file**
    (`src/dspf/back_annotated.cc`,
    `src/dspf/format/lines.h`): lone CR line ends, `\` joins and
    `//` comments read as in a deck. No `lone_cr` warning is given for
    such a file. Names with bytes that are not UTF-8 were not run.
14. **The parasitics above a level climb by the `.connect` net of a
    port** (`ports_above`, `src/query/net_parasitics.cc`): `trace_net` and
    `is_port` read a port as on the logical net that holds it
    (`logical_net`, `src/dspf/logical.h`), but the lookup of the
    block of a net at the level above goes up through the ports on the
    net's own `.connect` net. Read in the code only: no deck was found
    where this changes an answer, and it may not be reachable for an
    included DSPF.
