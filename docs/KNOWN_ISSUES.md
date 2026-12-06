# Known issues

Found by reading the code during the restructuring and the feature work of
December 2026. None is fixed: a change of behavior gets its own commit, with
the golden case or deck that shows what HSPICE does (`docs/ARCHITECTURE.md`,
"What a change must keep"). Each is marked **read** (seen in the code) or
**inferred** (follows from the code, not triggered). Take an item off this
list in the commit that fixes it.

The choices that were made without an HSPICE run are not here: they are in
`golden/NOTES.md`, "Choices not probed", each with its probe deck, and
`scripts/hspice_kit/HANDOVER.md` says how to run them.

## Parser and netlist build (`netlist-db`)

1. **Race on a failed include** (inferred). `src/parser/include/read.rs`
   claims a file before reading it and releases the claim only after the
   read fails (I/O error, missing `.lib` section). A second include of the
   same file that arrives in between gets an empty parse and no error.
2. **Errors past the nesting limit are dropped** (read).
   `src/netlist_build.rs`: inside `.if` blocks nested deeper than
   `MAX_NESTING`, the errors of the statements are skipped; only one
   `NestingTooDeep` is reported.
3. **`.if` state crosses top files** (read). `Files::build` shares one
   target across all top files: a block left open in top file 1 takes in
   top file 2. Possibly intended.
4. **Panics in error handling** (read). `From<nom::Err>` for `ParseError`
   panics on `Incomplete`; the report slices the file text at an error
   position with no char-boundary check (a position inside a multi-byte
   character panics while logging); `ParseErrorInner::Unknown` prints the
   `Span` debug struct.
5. **`roots.dedup()` removes only adjacent duplicates** (read),
   `src/parser/mod.rs`.
6. **`.daa` counts as `.data` when looking for `.enddata`** (read). The
   regex `dat?a?` in `src/parser/record_commands.rs` is wider than
   `canonical_cmd`.
7. **`K1 L1 L2 k=0.5 k=0.9`** (read): the second `k=` stays as an ordinary
   parameter with no error (`src/parser/instance/mutual.rs`). HSPICE not
   asked.
8. **`Subckt::append`** (read, `src/hierarchy.rs`): the order of
   `internal_nodes` changes from run to run (a `std` `HashMap` with a random
   hasher); after an `Err` the caller's path vectors keep stale entries.
9. **Which parse wins for a file that is both a top file and included**
   depends on which task claims it first (inferred).

10. **The printer writes `keep='a' >='b'`** for a value followed by a
    name that starts with `>=` (read, `src/display.rs`).

## Model selector (`netlist-db`)

11. **Finite check only at the end** (read, `src/eval/`). An intermediate
    infinity passes through a comparison: `1e200*1e200 == 1` is 1; a NaN
    from `fmod(5,0)` can become 0 or 1; a `.if` with an infinite value is
    true.
12. **`1 - - - 2` parses** (read): the three-sign rule checks contiguous
    characters only. HSPICE not asked.
13. **A call too deep of a function named like a passed value is read as a
    loop of that value** (read, `src/eval/resolve.rs`), so its text is
    evaluated one level up. Example: `parhier=local`, `w(x)='w(x)'` in the
    child, `w(x)='x'` above, a line passing `w='w(1)'` gives 1 instead of an
    error. A test pins the present result. HSPICE not asked.
14. **"depends on itself"** is also the message when the stack budget
    stopped the evaluation (read).
15. **The call memo is keyed by the identity of a function definition**
    (read): correct only because a definition appears at most once on an
    instance path and the memo is cleared at each outermost evaluation.

## Query tool (`netlist-query`)

16. **The two expression engines differ in results** (read). `x/0`, the
    truth of a tiny value, `exp` of a large argument, `log` at 0,
    `asin`/`acos` out of range, `pow(0,-1)`, `min`/`max` of more than two
    arguments: the query tool reports no value or another value where the
    selector gives the number its doc says was measured on HSPICE. The
    module doc of `src/eval.rs` lists every difference.
17. **No far-read caveat** (inferred): the selector records a read more
    than 31 levels above the reader (`HSPICE_READ_REACH`); the query tool
    does not.
18. **Duplicate `swept` entries** (read, `query/src/lower/sweeps.rs`): a
    file with a `.data` block that is included twice records the block
    twice, so the sweep caveat can repeat.
19. **A MOSFET rejected for more than 7 nodes is not in `skipped`** (read,
    `query/src/lower/elements.rs`): `nets` treats the line as absent instead
    of "pins unknown".
20. **Skipped elements on a `+` line are missed** (inferred): the first
    word of the error line is read through a helper that cuts lines at 120
    characters and does not go back to the start of the statement.
21. **`(2u)` is an expression when a MOSFET line is re-read** (inferred),
    a number in the parser: under "plain numbers before expressions" the
    winning value can differ.
22. **An element takes the spelling of a same-named node** (read): the
    element name is interned after its nodes (`R1 r1 0 1k` shows `r1`).
23. **Two cards of one name at one level**: the selector uses the last, the
    query tool the first (read). HSPICE rejects such a deck.
24. **`.option` items in inactive `.if` branches** are read by the query
    tool, not by the selector (read); **`.option wl`** is searched in a
    different order by the two (read): they can disagree when two levels or
    a top-level `.if` branch set it.
25. **The parasitics of a block count in one definition** (inferred,
    `query/src/dspf/included.rs`): a block whose lines a `.SUBCKT` line inside it
    splits between two definitions counts all its parasitics in the
    definition of its first parasitic line (before the stream, the
    expanded totals counted each line where it was, and the block's
    totals went to the first one).
26. **A quoted `.temp '25'`** keeps its quotes in the stored text
    (inferred, not verified).

27. **The query tool cuts a value at a `$` inside a name** (read):
    `.param x=a$b*2` reads `a` there and `a$b*2` in the parser.
28. **On an `M` line, `w=2<3` shows `2` as its text in the chain**, not
    `2<3` (read): a word that starts with a number is read as that number.
29. **The Warnings of a `.connect` form** (`connect_same_node`,
    `connect_hier_name`, `connect_unused`) **are given for every
    definition**, not only for those that the top level reaches (read;
    the Error `connect_ports` is given on instance paths only). Not
    probed.

## Scripts and CI

30. **`scripts/hspice_kit/cards/make_cards_kit.py` deletes the stored HSPICE
    results** (`kit/results/`) when it remakes the kit — and that is the
    command the stale-kit message of `query/tests/cards_kit.rs` gives. The
    README now says to restore them with `git checkout`.
31. **`scripts/hspice_kit/cards/kit/run_cards.ps1`** does not parse in Windows PowerShell 5.1
    (already recorded in `golden/NOTES.md`).
32. **`.github/workflows/publish.sh`** rewrites only the `netlist-macros`
    dependency; the root crate keeps `netlist-expr = { path = "expr" }`
    without a version, which crates.io rejects.
33. **`.github/workflows/publish.yml`** uploads wheels named `netlist_db` to
    PyPI on a `v*` tag — the name of the upstream project.
34. **CI never builds `pybind` or runs the Python and MCP tests**; the
    coverage job runs `--workspace`, which includes the pyo3 library, and
    excludes a `dev/` folder that does not exist.
35. **`cargo regression`** (README, `tests/*.toml`) is not run by CI;
    `tests/test.ic0` is referenced by nothing.

## Query tool: what the DSPF stream does not keep

Since an included DSPF is read as a stream (`query/src/dspf/`), the
model holds no parasitic element. Some answers needed one element per
parasitic line, which the load no longer keeps; these are left as they are
(none of the decks of the repository or of `query/tests/dspf.rs` shows
them).

36. **No `duplicate_element` or `m_not_positive` for a parasitic line**
    (read): two parasitic lines with one name, a parasitic line with the
    name of a device, or one with `m=0`, are not reported; the walk of a
    name that is both a device and an earlier parasitic line gives the
    device. Each needs a set of the parasitic names.
37. **No parse error for a malformed parasitic line** (read): the parser
    never sees a parasitic line, so a line it would reject (`C1 a b {x}`)
    gives no diagnostic and is counted as a parasitic.
38. **The spelling of a name that only parasitic lines and a later line
    write** (inferred): a name is spelled as its first appearance; a node
    or element named first on a parasitic line and again, in another
    letter case, on a line that the parser reads now takes the second
    spelling. A name that only parasitic lines write takes the spelling of
    the line that a query reads.
39. **Which nodes of a block are nodes of the netlist depends on the
    order of the file** (inferred, `query/src/dspf/included/read.rs`): a
    node of a parasitic line is held as a node of the block (so the
    logical net of the name is the block) when a line that the parser
    reads names it before the block ends: a line outside the blocks
    (anywhere in the file: the first pass reads them), or a device line
    inside this block or an earlier one. A node that only a device line of
    a later block names is not held, and its name answers as its own net.
    The first pass cannot collect those words: which R and C lines are
    devices is known only once a block is classified, in the second.
    Likewise a sub-node of a block that only another file of the deck
    names is answered as that file's net.
40. **The close names of a "not found" answer** (inferred) include the
    nodes and elements of the parasitic lines that the deck has nowhere
    else; a name that the deck has elsewhere but that only parasitic lines
    touch in the definition is not among them.
41. **A back-annotated DSPF is decoded as the parser decodes a file**
    (read): before the stream it was read with `from_utf8_lossy` and split
    at LF only, so a file with lone CR line ends, `\` joins, `//` comments
    or bytes that are not UTF-8 in its names reads differently now (as an
    included DSPF always did).
42. **A block with no parasitic line belongs to the file's first
    definition** (read, `query/src/dspf/included.rs`): a block whose lines
    are all records, or whose R and C lines are all devices, goes to the
    definition of the first `.SUBCKT` of the file, or to the top level,
    not to the definition that holds its `*|NET` line (a DSPF of top-level
    lines included in a subckt gives such a block to the top level). The
    levels that the file flattens in a definition come from the parasitic
    lines of all its blocks, so such a block hides none of them.
43. **A remembered miss outlives a change of the file** (read,
    `query/src/model/on_demand.rs`): a name that named no parasitic line
    is answered "not found" again from memory, also after the file
    changed, where a new read would give `SourceChanged`.
44. **The parasitics above a level climb by the `.connect` net of a port**
    (read, `query/src/dspf/lookup.rs`): `trace_net` and `is_port` read a
    port as on the logical net that holds it, but the lookup of the block
    of a net at the level above goes up through the ports on the net's own
    `.connect` net: a port that is a node of a DSPF net of another name
    does not lead that net to the block above.
