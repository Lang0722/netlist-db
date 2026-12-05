# Handover: the HSPICE runs that are owed

For the agent (or person) who can run HSPICE P-2019.06. Features were added
without access to HSPICE. Each one follows the manual where it could be
read, and a stated choice elsewhere. This file says what to run, how to read
the results, and what to do with them. When a kit is done, delete its
section here; when all are done, delete this file.

## What this repository needs from a run

The reference of this code is HSPICE itself, measured (`docs/ARCHITECTURE.md`,
"Where the behavior comes from"). A rule that was not measured is a choice:
it is listed in `golden/NOTES.md`, "Choices not probed", and where an answer
of the query tool depends on it, the answer says so in a caveat ("not
probed"). A run turns a choice into a finding. For each deck:

1. Run it and keep the listing next to the deck (`hspice.lis`).
2. Compare what HSPICE did with what the kit's README says netlist-db
   answers ("Today" / "netlist-db reads").
3. **They agree:** move the bullet of that choice in `golden/NOTES.md` from
   "Choices not probed" to "Findings", under its topic, naming the deck;
   take "not probed" out of the caveat or diagnostic text that the choice
   put into answers (grep the phrase in `query/src`); where the deck is
   worth keeping as a regression, move its folder to `golden/cases/` with an
   `expected.json` (below).
4. **They differ:** change the code so that the tool gives HSPICE's answer,
   with a test that names the deck; then do step 3. One commit per finding:
   a change of behavior does not share a commit with anything else.
5. Take the row out of the kit's README table, or the whole kit folder when
   every deck of it has moved or is settled.

A deck that HSPICE rejects is a result, not a failure: the error text of
the listing is the finding.

## How to run a deck

`golden/tools/run_hspice.sh <case folder>` copies the folder to the Windows
VM, runs `hspice.exe -i deck.sp -o hspice` there, and writes `hspice.lis`
into the folder (read the header of the script: it goes through `prlctl`
only, and every call has a timeout). A run takes about 31 s, 30 of them for
the licence, so run folders in parallel:

```
ls -d scripts/hspice_kit/unquoted_ternary/ut_*/ | xargs -P 10 -n 1 golden/tools/run_hspice.sh
```

A folder becomes a golden case with
`python3 golden/tools/lis2json.py <folder>/hspice.lis <case> -o <folder>/expected.json`
and `python3 golden/tools/lis2json.py --selftest`
(`golden/NOTES.md`, "The golden cases and how to regenerate them"). The
tests read every folder of `golden/cases/` and need both files there, so
move a folder only when it has them.

## The kits, in the order of their weight

### 1. Conditional values without quotes — `scripts/hspice_kit/unquoted_ternary/`

12 decks (`ut_*`). The owner's decks write `.param x = a > b ? 1 : 2` with
no quotes, so this is in use. The parser now reads such a value whole after
the `=` of any `key=value` (`src/parser/tokens/values.rs`, module doc). The
README has one row per deck: the question and the resistor values that
netlist-db gives. Read the `.op` element values of the listing.

Also run four decks of an old round, whose listings were not stored:

```
python3 scripts/hspice_kit/rounds/forms24.py <outdir>
```

and from `<outdir>/decks/`: `hx_53` (`w=2<3`), `hx_54` (`w=2>3`), `hx_59`
(`w=2?3:4`), `hx_60` (`w=k?j:1`), each an `M` line. They were errors in
netlist-db before and are values now (`w=2` for the first three, `w=3u` for
`hx_60`). The notes of that round suggest that HSPICE gave a value for
`hx_53` and `hx_59` and may have stopped on `hx_54` and `hx_60`. If HSPICE
stops on an unquoted conditional on an `M` line, the tool must give its
error there again (`golden/NOTES.md`, "Choices not probed", the bullet on
round f24).

### 2. `.connect` — `scripts/hspice_kit/connect/`

25 decks (`connect_*`). The statement is parsed (`src/parser/record_commands.rs`),
and the query tool joins the nodes in `net_info`, `trace_net` and
`element_info` (`query/src/netkey/joined.rs`, `query/src/nets/joined.rs`).
Six rules follow the manual as it was remembered, not read; the rest are
choices. The README says how a listing answers (the node table of `.option
node` and the `.op` voltages of a resistor divider) and has one row per
deck. The questions with the most weight: which name stays for each order of
a chain (`connect_chain*`, `connect_second_kept`, `connect_first_replaced`),
ground and `.global` names on either side, two ports of one subckt
(`connect_two_ports`: the tool gives an Error), a hierarchical name
(`connect_hier_name`), `.if` branches, the `.alter` block, and whether
`.conn` is a short form.

### 3. Hierarchical DSPF — `scripts/hspice_kit/dspf_hier/`

9 folders (`hier_*`), each a pre-layout `deck.sp` with `.option sim_dspf`
and its `.dspf` file. The query tool resolves the names of a DSPF below the
scope of `.option sim_dspf`: a `*|NET` or `*|I` name with the `*|DIVIDER`
in it is a path of instances (`query/src/dspf.rs`, `query/src/paths/below.rs`),
and a net that crosses levels is found under its top-most name. HSPICE was
measured only for a flat DSPF (`golden/cases/dspf_backannot`). The README
of the kit has one row per deck with the question and where the listing
answers it ("Nets expanded", the "no match for net" warnings, the node
table of `.option node`). The questions: a path of one and of two levels
(`hier_one_level`, `hier_two_levels`), the scope as an instance and as a
definition used twice (`hier_scope_instance`, `hier_scope_twice`), a path
through an instance that is not there (`hier_missing_instance`), a divider
other than `/` (`hier_divider`), letter case (`hier_case`), a device letter
in front of a path (`hier_device_letter`), and a net named from above and
asked below (`hier_net_from_above`).

The query tool also answers a hierarchical path in a DSPF that is included
as the netlist (`xtop.xb0.xi0.mn1` for the flattened `xtop.mxb0/xi0/mn1`,
`query/src/paths/flattened.rs`). That is a convenience of the tool, not an
HSPICE rule, so no deck asks about it.

If the owner can give a few lines of a real StarRC file (the header, one
`*|NET` block of a net inside a sub-instance, and its lines of the instance
section), check the names of that file against what the tool resolves
first: StarRC's own naming rules were not read (its manual could not be
fetched), and a real file shows them.

### 4. A `.param` item with no value — `scripts/hspice_kit/param_no_value/`

7 decks (`pn_*`). The owner asked that a `.param` item with a name and no
value (`.param a`, `.param a=`, `a` of `.param b=2k a= c=3k`) be skipped
with a warning, not make its statement an error that loses every item of
it. The parser now does so (`src/parser/tokens/assignments.rs`, module
doc), and reads a word that a lone `=` follows as the key of the next
item. The README has one row per deck: the question and the resistor
values that netlist-db gives. Read whether HSPICE stops, its warnings, and
the `.op` values of `rb` and `rc`; `pn_used` asks whether the name is
defined (as 0) or the deck stops when a resistor reads it; `pn_plus_mid`
asks about `.param x = b + c`, which stays an Error in netlist-db.

### 5. `$name` and `~` in include paths, and `;` — `scripts/hspice_kit/path_forms/`

6 decks (`pf_*`). The parser reads the path of an `.include` or `.lib`
line as written (`src/parser/include/mod.rs`): no environment variable and
no `~` is replaced, and a file that is not found is the Error
`file_unreadable`. A deck that names its model library through a variable
(`.lib '$PDK_DIR/models.lib' tt`) therefore loads without its models. No
deck needs a variable to be set: two hold a folder that is literally
named `$pf_dir` (does HSPICE open it?), three name a file that is not
there and ask for the path in the error text of the listing
(`$pf_unset_var`, `$installdir`, `~`). `pf_semicolon` asks whether `;`
starts a comment (netlist-db: two Errors). The README has one row per
deck. If HSPICE replaces `$name`, the parser needs the rule (the form of
the name, an unset variable) before it follows it: the README says which
deck to run next.

### 6. Not a kit: the two expression engines

The query tool evaluates expressions with `expr/`, the model selector with
`src/eval/`, and they differ in results for `x/0`, the truth of a tiny
value, `exp` of a large argument, `log` at 0, `asin`/`acos` out of range,
`pow(0,-1)`, and `min`/`max` of more than two arguments (the module doc of
`src/eval.rs`, "The other engine", lists each). `src/eval` records its rules
as measured (the `e*` and `x*` deck lists of the rounds); `expr` was never
compared. One deck with a `.param` and a resistor for each difference tells
which engine is right. Unifying them is the owner's decision
(`docs/ARCHITECTURE.md`, "Two parameter engines").

## Before each commit

```
cargo test --release -p netlist-db -p netlist-query -p netlist-expr -p netlist-lsp
cargo fmt --all -- --check
cargo clippy --all-features -p netlist-db -p netlist-query -p netlist-expr -p netlist-lsp
cargo doc --no-deps -p netlist-db -p netlist-query -p netlist-expr -p netlist-lsp
timeout 300 cargo test --release -p netlist-query --test perf -- --ignored --test-threads=1 --nocapture
```

CI pins Rust 1.88 (`.github/workflows/build.yml`): no language feature
newer than that. Message, caveat and diagnostic texts are matched by tests
and read by tools: change one only where a finding requires it.
`docs/KNOWN_ISSUES.md` lists defects that were seen and left alone; a run
may settle some of them (the items marked "HSPICE not asked").
