# Probes: forms of real netlists

Netlists that people have use forms that no golden case has. The decks here ask
HSPICE about them, one question for each deck. **They did not run yet**: no
folder has an `hspice.lis`. What netlist-db does until then is a choice, and
`golden/NOTES.md` says it in "Choices not probed".

They are not golden cases: they have no `expected.json`.
`golden/tools/run_hspice.sh <folder>` runs a deck.

## The decks

| Deck | Form | The question | netlist-db now |
|---|---|---|---|
| `rn_backslash` | `u.gen\[6\].b`, `\$93` | is a `\` a character of a name, also before a `$` | yes |
| `rn_others` | `a&b`, `c?d`, `e;f` | are `&`, `?` and `;` characters of a name | yes |
| `rn_node_digits` | the nodes `3` and `3n5` | are they one node, as section 4.9 of IBIS-ISS 1.0 says | two nodes |
| `rn_node_zero` | the node `0x` | is it ground | a node of its own |
| `rn_quoted_area` | `d1 a 0 dio '2*k'` | is an expression in quotes read in the place of the area | yes: the area is 3 |
| `rn_apostrophe` | the node `n1'` | is it a name, or does it open an expression | the line has an error |
| `rn_control` | `.control` … `.endc` | does HSPICE ignore the two lines alone, or all of the block | one error for the block, and the block is skipped |
| `rn_no_card_m`, `rn_no_card_d`, `rn_no_card_q` | an `M`, `D` or `Q` line whose model has no card | does the deck stop | the error `unresolved_model` |
| `rn_card_type` | `d1 a 0 nch` with `.model nch nmos` | does the deck stop | the error `unresolved_model` |
| `rn_header_left` | `.subckt s a b w=1 l=2 c` | is `c` a port, or does the deck stop | an error, and the body is skipped |
