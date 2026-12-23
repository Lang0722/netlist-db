# The comparison rounds with HSPICE

These scripts wrote and compared the decks of the section "Comparison rounds with
HSPICE as the reference" in `golden/NOTES.md`. That file is in the git history, and
its rules are in `docs/HSPICE.md`. The scripts are work tools, not a test suite.
They are kept as they were run, as the record of what HSPICE was asked: do not
rewrite them to share code.

They ran the Rust engine, which is deleted (the last commit with it is
`0283812`): the binary `model_select` of the Setup and the Rust test files
that the table names (`src/tests/*.rs`, `src/eval/tests.rs`,
`tests/model_select_cli.rs`, `src/models/bins.rs`) are files of that commit.
`build/spice_models` prints the same rows on stdout and can stand for
`model_select` (`all.sh OUTDIR build/spice_models`, `rows.py KITDIR
build/spice_models`), but its stderr does not have the text "the netlist has
errors" that `rows.py` and `cmp_list.py` look for, so they do not see an error
of the netlist with it.

## Setup

1. Set `NDB_ROUNDS` to a work folder with free disk.
2. Link this folder there: `ln -s "$PWD" "$NDB_ROUNDS/hard"`.
3. Copy `vmrun.ps1`, `vmback.ps1` and `vmone.ps1` to `tmp/xfer/` of the clone. The
   folder `tmp/` is ignored by git.
4. Check the path `\\Mac\Home\Project\netlist-db-hspice-test` in `vm.sh` and in the
   `.ps1` files. It is how the VM sees the clone.
5. Build the binary: `CARGO_TARGET_DIR=$NDB_ROUNDS/target cargo build --release
   --example model_select`.
6. For `exprs.py`, also copy `zz_eval.rs` to `examples/` and build that example.

`vm.sh` reaches the VM through `prlctl` only. It removes the licence lines (`lic:`)
from each listing that it brings back. Do not store those lines.

## One round

```
python3 $NDB_ROUNDS/hard/forms45.py $NDB_ROUNDS/f45
$NDB_ROUNDS/hard/vm.sh push f45 $NDB_ROUNDS/f45
$NDB_ROUNDS/hard/vm.sh run f45 4 150
$NDB_ROUNDS/hard/vm.sh back f45 $NDB_ROUNDS/f45
python3 $NDB_ROUNDS/hard/rows.py $NDB_ROUNDS/f45
```

A round `fN` is the output folder of `formsN.py` (`forms.py` wrote `f1`). The rounds
`r2` to `r5` are seeds of `pdk.py`; a deck `s1218` is seed 1218 of `pdk.py`.
`all.sh` lists every round folder. The results (`results/*.lis`) were never stored
in the repository: only the generators are here.

## The files

"Re-run" says whether the script runs from this repository alone, HSPICE aside.
Every round needs HSPICE on the VM of the Setup to give results; "yes" means that the
script writes its decks (or does its work) with Python 3 and nothing that is not
here. The fourth column gives the section of `golden/NOTES.md` (all under
"Comparison rounds with HSPICE as the reference" unless named otherwise) and the
deck names of the round that NOTES or the Rust tests cite. "No deck named" means
that neither names a deck of the round: its findings, if any, are only in the
general text of that NOTES section.

### Rounds of line forms

| File | Round | What it probed (from the file) | Findings recorded in | Re-run |
|---|---|---|---|---|
| `forms.py` | f1 | small decks, each one question to HSPICE | NOTES "Differences that stay" (`inc_*`, `m_name_dup*`, `x_dup_name`, `model_redefined*`, `subckt_redefined*`, `o_title_*`, `p_func_same_as_param`, `mdl_lv49_bins`); `tests/query_cards_test.cc` (`mdl_dup_keys`) | yes |
| `forms2.py` | f2 | the rules of `.if`, of `.option` values, and the other open forms | NOTES (`if2_str`, `if2_nested_300`); `src/tests/if_blocks.rs` (`if2_*`), `tests/query_golden_temperature_test.cc` (`t_tnom_op`) | yes |
| `forms3.py` | f3 | equality tolerance, order of `.param` and `.if`, option forms, abbreviations, depth | NOTES (`dp_if_1000`); `src/eval/tests.rs` (`cmp_if`, `cmp_ternary`), `src/tests/if_blocks.rs` (`ord_*`), `tests/model_select_cli.rs` (`oph_flag`) | yes |
| `forms4.py` | f4 | tolerance of comparisons, more short keywords, depth, FinFET levels | NOTES (`dp_loc_*`, `ff_73_*`); `src/tests/selector_rules.rs` (`dp_loc_*`), `tests/query_golden_temperature_test.cc` (`ab_temp_*`) | yes |
| `forms5.py` | f5 | thresholds and rules that the fixes need | `src/eval/tests.rs` (`tr_ternary`, `xo_param_body`), `tests/query_golden_evaluation_test.cc` (`eq_edge`) | yes |
| `forms6.py` | f6 | which contexts compare with a tolerance; division by small values | `src/eval/tests.rs` (`v_param_lt`) | yes |
| `forms7.py` | f7 | FinFET bins (level 72), `wl` values, `log(0)` | NOTES "Rules that the code now follows" (FinFET bins); `src/tests/selector_rules.rs` (`g_log0`), `src/models/bins.rs` (`w_sheet_w`) | yes |
| `forms8.py` | f8 | the open questions of the fixes | NOTES (`mc_macmod*`, `z_l0_xl`, `z_w0_lv1`); `src/tests/line_forms.rs` (`in_over_plus`), `src/tests/selection.rs`, `src/models/bins.rs`, `tests/query_golden_temperature_test.cc` (`sv_hertz`) | yes |
| `forms9.py` | f9 | words after a list value, FinFET bins with both kinds of limit, nested sections, `hertz` in a condition, DEFL 0 | `src/tests/line_forms.rs` (`lt_*`) | yes |
| `forms10.py` | f10 | size options of 0 or below, `.lib` definitions in a deck, the first run of `.alter` decks | NOTES (`al_inside_inc`) | yes |
| `forms11.py` | f11 | which values a condition reads under `parhier=global`, the 4th word naming a model, empty listings | no deck named | yes |
| `forms12.py` | f12 | reduce deck `s1218`, where HSPICE chose another `.if` branch | NOTES "`.if` order" (`s1218`) | yes |
| (none) | f13 | no generator in the repository: `forms13.py` was never committed | NOTES "`.if` order" (round f13) | no |
| `forms14.py` | f14 | `.if` blocks with a quoted condition and `.elseif`, for many orders of instances | NOTES "`.if` order" (`q_FIE_quoted`, rounds f13 to f16) | yes |
| `forms15.py` | f15 | the 4th word names a model and values follow the 5th word; orders of instances with an `.elseif` branch first | NOTES "`.if` order" | yes |
| `forms16.py` | f16 | the matrix of the 4th and 5th words naming models; all orders of 3 and 4 instances for a condition in quotes | NOTES "`.if` order" | yes |
| `forms17.py` | f17 | a word that names a model, in a deck with an `.if` block | NOTES "The fourth word" | yes |
| `forms18.py` | f18 | the 4th word names bins that do not hold the size | NOTES "The fourth word" | yes |
| `forms19.py` | f19 | the 4th word names a model that another line uses | NOTES "The fourth word" | yes |
| `forms20.py` | f20 | which forms of a condition lose track of a value (order F, I, E) | NOTES "`.if` order" (round f20) | yes |
| `forms21.py` | f21 | groups and bare expressions as values on an M line | `src/tests/line_forms.rs` (`gv_*`) | yes |
| `forms22.py` | f22 | when does a 4th word that names a model win? | NOTES "The fourth word" (`t_param_b`) | yes |
| `forms23.py` | f23 | groups and bare expressions with more forms (and `.if` orders, `gz_*`) | NOTES "`.if` order" (round f23); `src/tests/line_forms.rs` (`gx_*`) | yes |
| `forms24.py` | f24 | what follows a `)`, odd bare words, keys after values | `src/tests/line_forms.rs` (`hx_*`) | yes |
| `forms25.py` | f25 | a key after a value that is an expression | `src/tests/line_forms.rs` (`kx_*`) | yes |
| `forms26.py` | f26 | an expression at a place against an expression key | `src/tests/line_forms.rs` (`ky_*`) | yes |
| `forms27.py` | f27 | duplicate keys of two kinds, words before the keys, `wl` | `src/tests/line_forms.rs`, `src/tests/selection.rs` (`ma_*`, `mb_*`, `mc_*`) | yes |
| `forms28.py` | f28 | an expression with an exponent, on the M line | no deck named | yes |
| `forms29.py` | f29 | the expression on a 2-word line, in a subckt, with `scale`, against other lines | no deck named | yes |
| `forms30.py` | f30 | a group after the model and a value after the group | NOTES "A group right after the model" | yes |
| `forms31.py` | f31 | a group right after the model, and another line uses the model | NOTES "A group right after the model" | yes |
| `forms32.py` | f32 | decks where HSPICE leaves an empty listing | NOTES "Listings of 0 bytes" (`c5_gl`) | yes |
| `forms33.py` | f33 | `scalm` and `scale` against `nfin` limits | NOTES "FinFET under `.option scalm`" | yes |
| `forms34.py` | f34 | W on the line of a FinFET bin, with `scalm` | NOTES "FinFET under `.option scalm`" | yes |
| `forms35.py` | f35 | W of a FinFET line against `scalm` | NOTES "FinFET under `.option scalm`" | yes |
| `forms36.py` | f36 | order of FinFET lines under `scalm` | NOTES "FinFET under `.option scalm`" (round f36) | yes |
| `forms37.py` | f37 | random `.if` conditions, and some open forms | NOTES "`.if` truth" (`i0058`, `i0072`) | yes, after the Setup (it runs `$NDB_ROUNDS/hard/fuzz.py`) |
| `forms38.py` | f38 | `.if` against `.param` for a few expressions | NOTES "`.if` truth" (`a00`, `t08`) | yes |
| `forms39.py` | f39 | a group with spaces after a key of an M line, a lone operator word, `.param` forms | `src/tests/line_forms.rs` | yes |
| `forms40.py` | f40 | signs and groups as words of an M line | no deck named | yes |
| `forms41.py` | f41 | random words after the model of an M line | no deck named | yes |
| (none) | f42 | no generator in the repository: `forms42.py` was never committed | not cited | no |
| `forms43.py` | f43 | long chains of parameters | NOTES "Rules that the code now follows" (chains) and "Differences that stay" (`d_100`); `src/tests/line_forms.rs` | yes |
| `forms44.py` | f44 | where a top model goes out of reach | NOTES "Differences that stay" (a model more than 99 levels above the MOSFET; no deck named) | yes |
| `forms45.py` | f45 | the depth rule of `parhier=global`, loops of parameters, `temper` at the end of a chain, a lone `+` in the node list, the reach of a model | NOTES "Depth under `parhier=global`" (`g_top_32`, `g_self_33`, `l_top_96`); `src/tests/line_forms.rs`, `src/tests/selector_rules.rs` | yes |
| `forms46.py` | f46 | the reach of a name, read from a deep level | NOTES "Depth under `parhier=global`" (`g_read_32`, `l_read_32`) | yes |
| `forms47.py` | f47 | the forms and limits of the parser repairs: `\` after `$` in a name, the end of `.prot freelib`, non-UTF-8 bytes, long expressions, fan-out of functions, chains and diamonds of includes | NOTES "Round 47"; `src/tests/repairs.rs` | yes |

### Other generators

| File | What it does (from the file) | Findings recorded in | Re-run |
|---|---|---|---|
| `pdk.py` | seeded random PDK-style decks (corner libraries, binned models, wrapper subckts with `.if`, mixed line forms); usage `pdk.py OUTDIR FIRST_SEED COUNT [PREFIX]` | rounds `r2` to `r5`; NOTES (`s1218`, `s2148`, `s3216`, round `r4`) | yes |
| `fuzz.py` | seeded random expressions, one per line | input of `forms37.py`; with `exprs.py` | yes |
| `exprs.py` | writes decks of `.param` expressions read through `.meas` (`write`), and compares the `.ms0` values with `zz_eval` (`cmp`) | `src/eval/tests.rs` ("rounds of random expressions through `.meas`"); NOTES "Value limits" | `write`: yes; `cmp` needs `zz_eval` built (Setup step 6) |
| `e1.txt` to `e5.txt`, `e7.txt` | lists of expressions for `exprs.py` (there is no `e6.txt`) | as `exprs.py` | yes |
| `zz_eval.rs` | a scratch example (its own first line says it is not meant for the repository): prints the value of each top-level `.param` with `src/eval.rs`; `exprs.py cmp` runs it | as `exprs.py` | yes: it builds against the library of commit bcbc532 when copied to `examples/` |
| `mods.py` | large decks of one unusual shape each (2,000 bins, a 50k chain, 20k subckts, 100k fan-out, 64 `.if` blocks, global) | NOTES "Large decks" (`mods.py`, `deep200`) | yes |
| `bust.py` | a deck where each leaf MOSFET has its own L, so no cache can merge leaves (plain or `.if`), with closed-form `expected.tsv` | NOTES "Large decks" (`bust.py`) | yes |
| `flat.py` | a flat deck of N MOSFET lines | NOTES "Large decks" | yes |
| `mk.py` | turns decks of `../../gen_big_netlist.py` into decks that HSPICE runs with no analysis (models simplified) | NOTES "Large decks" (11k to 300M) | yes |

### Reduction of a deck through HSPICE

| File | What it does (from the file) | Findings recorded in | Re-run |
|---|---|---|---|
| `dd.py` | reduces a deck through HSPICE: removes statements while the listing still matches a pattern (calls `vm.sh` for each step) | the reduced decks behind NOTES "`.if` order" and "A group right after the model" | only with the VM |
| `reduce1218.py` | text variations of deck `s1218` | NOTES "`.if` order" (`s1218`) | no: reads `$NDB_ROUNDS/r2/decks/s1218.sp`, `s1218_cells.inc` and `s1218_pdk.l`, which are not stored (`pdk.py` seed 1218 may write them again; not checked) |
| `reduce2148.py` | text variations of the reduced deck `s2148` | NOTES "A group right after the model" (`s2148`) | no: reads `$NDB_ROUNDS/dd3/reduced.sp`, an output of `dd.py` that is not stored |
| `reduce3214.py` | text variations of the reduced deck `s3214` (FinFET card, `scalm`, `defl`, `defw`) | NOTES "FinFET under `.option scalm`" (no deck named) | yes: the decks are in the file |

### Comparison and views of the results

| File | What it does (from the file) | Re-run |
|---|---|---|
| `cmp_list.py` | compares the HSPICE `.option list` table with `model_select`, deck by deck and MOSFET by MOSFET | yes, on stored results |
| `all.sh` | runs `cmp_list.py` on every round folder of `$NDB_ROUNDS` (zsh) | yes, on stored results |
| `rows.py` | one row per deck: the M lines, HSPICE's and netlist-db's L and W. It reads the stderr text "the netlist has errors" of `model_select` (`tests/model_select_cli.rs` pins it) | yes, after the Setup |
| `show.py` | one line per deck: what HSPICE did | yes, on stored results |
| `cmp_read.py` | a short view of the decks `cmp_ternary` and `cmp_if` of `forms3.py` | yes, on stored results |
| `per_sub.py` | per-subckt counts of a deck of `gen_big_netlist.py`, checked with `../../check_model_usage.py` | yes |

### Running decks on the VM

| File | What it does | Re-run |
|---|---|---|
| `vm.sh` | `push`, `run` and `back` a deck folder to and from the VM through `prlctl` (zsh); drops the `lic:` lines | only on the machine it ran on: it hard-codes the share `\\Mac\Home\Project\netlist-db-hspice-test` |
| `vmrun.ps1` | on the VM: runs HSPICE on each deck with a deadline and a memory cap | as `vm.sh` (same share path, and `C:\synopsys\Hspice_P-2019.06-SP1-1`) |
| `vmback.ps1` | on the VM: packs the results for the host | as `vm.sh` |
| `vmone.ps1` | on the VM: runs one deck of a kit | as `vmrun.ps1` |
