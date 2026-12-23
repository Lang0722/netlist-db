# Probes: forms of real netlists

Netlists that people have use forms that no golden case has. The decks here asked
HSPICE P-2019.06 about them on 2026-12-23, one question for each deck, and each
folder holds its `hspice.lis`. `tests/golden.py` compares each deck with netlist-db.
The decks have no `expected.json`. `golden/tools/run_hspice.sh <folder>` runs one
again.

## The decks

| Deck | Form | HSPICE |
|---|---|---|
| `rn_backslash` | `u.gen\[6\].b`, `\$93` | a `\` before such a character is not a part of the name: `r\[2\]` is `r[2]` |
| `rn_others` | `a&b`, `c?d`, `e;f` | `&`, `?` and `;` are characters of a name |
| `rn_node_digits` | the nodes `3` and `3n5` | two nodes, though section 4.9 of IBIS-ISS 1.0 says that the letters are ignored |
| `rn_node_zero` | the node `0x` | a node of its own, and not ground |
| `rn_quoted_area` | `d1 a 0 dio '2*k'` | the expression is the area |
| `rn_apostrophe` | the node `n1'` | stops: the `'` opens an expression |
| `rn_control` | `.control` … `.endc` | ignores the two lines alone, and stops at the first line between them that is no line of a netlist |
| `rn_no_card_m`, `rn_no_card_d`, `rn_no_card_q` | an `M`, `D` or `Q` line whose model has no card | stops |
| `rn_card_type` | `d1 a 0 nch` with `.model nch nmos` | stops |
| `rn_header_left` | `.subckt s a b w=1 l=2 c` | stops: a syntax error |
| `rn_tran_one` | `.tran 10n` | stops |
| `rn_tran_three` | `.tran 1n 10n 4n` | the third number is the start, with a warning |
| `rn_tran_four` | `.tran 1n 10n 4n 0.5n` | the third number is the start; the fourth is ignored, though the reference manual says that it is the largest step |
| `rn_tran_keys` | `.tran step=1n stop=10n start=4n` | the same as `.tran 1n 10n start=4n` |
| `rn_tran_parens` | `.tran 1n 10n (sweep k 1 2 1)` | the parentheses are ignored |
| `rn_tran_key` | `.tran 1n 10n method=gear` | stops: `gear` is no parameter |
| `rn_dc_short` | `.dc v1 0 1` | stops |
| `rn_dc_param` | `.dc param k 1 2 1` | stops |
| `rn_ac_one` | `.ac 1k` | stops |
