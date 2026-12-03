# netlist-db: HSPICE probes of `.connect`

These decks ask HSPICE what `.connect node1 node2` does. They were not run:
the rules of `.connect` in netlist-db (the parser statement, the load
diagnostics `connect_*`, and the nets that `net_info`, `trace_net` and
`element_info` join) come from the HSPICE manual, as far as it is known,
and from choices where the manual says nothing. `golden/NOTES.md`,
"Choices not probed", `.connect`, lists each choice with the deck here that
settles it. When a deck has run, move its finding to NOTES "Findings",
change the code where HSPICE differs, and take the choice off the list.

Round f1 (`../rounds/forms.py`, deck `o_connect`: `.connect d e` before a
MOSFET on `e`) once asked HSPICE about a `.connect` line. Its listing was
not stored (see `../rounds/README.md`), and NOTES records no finding for
it, so it settles nothing here.

## Run

Each folder is one case in the layout of `golden/cases/` (a `deck.sp`).
`golden/tools/run_hspice.sh` runs one folder on the owner's Windows VM and
writes `hspice.lis` next to the deck (see the top of that script):

```
for d in scripts/hspice_kit/connect/connect_*/; do golden/tools/run_hspice.sh "$d"; done
```

They are not golden cases: the tests read every folder of `golden/cases/`
and need its `expected.json`, which these do not have. A deck whose answer
is worth keeping can move there once it has run (with `golden/tools/lis2json.py`
for its `expected.json`).

## How a listing answers

Each deck has `.option node` (the node table: the nodes that exist, and
the elements on each) and an `.op` (the voltage of each node). Two nodes
that `.connect` joins are one row of each table, under the name that
HSPICE keeps; apart, they are two rows with different voltages. The
circuits are dividers of 2 V through 1k resistors, so a joined node gives
another voltage than the same node apart:

- `DIV` (`connect_basic` and others): `v1 a 0 2`, `r1 a 0 1k`, `r2 b c 1k`,
  `r3 c 0 1k`. Joined `a`-`b`: v(c) = 1 V. Apart: `b` and `c` are at 0 V.
- `TRI` (the chains): `v1 a 0 2`, `r1 b x 1k`, `r2 c x 1k`, `r3 x 0 1k`.
  `a`, `b`, `c` joined: v(x) = 1.3333 V; only `a`-`b`: v(x) = 1 V.

The listing's warnings and errors answer the forms that HSPICE may
reject.

## The decks

"Today" is what netlist-db answers (commit of this kit): the load
diagnostics, and `net_info` of the nodes.

| Deck | Question | Today |
|---|---|---|
| `connect_basic` | Does `.connect a b` join `a` and `b`, and which name stays? | one net `a` (`net_info(b)` answers for `a`, with a caveat) |
| `connect_chain` | `.connect a b`, `.connect b c`: which name stays? | one net `a` |
| `connect_chain_rev` | The chain in the other order (`.connect b c`, `.connect a b`) | one net `a` |
| `connect_second_kept` | `.connect a b`, `.connect c b` | one net `c` (`c` replaces `b`, which is `a` by then) |
| `connect_first_replaced` | `.connect a b`, `.connect c a` | one net `c` |
| `connect_repeated` | A statement written twice | one net `a`, no diagnostic |
| `connect_same_node` | `.connect a a` | Warning `connect_same_node`; nothing joined |
| `connect_case` | Names that differ only in letter case (`.connect Nb nb`) | one name (names are read in any letter case): Warning `connect_same_node` |
| `connect_ground_first` | `.connect 0 n`: is `n` ground? | `n` is ground (`net_info(n)` answers for `0`) |
| `connect_ground_second` | `.connect n 0`: by the manual `n` replaces ground; is `n` ground, or an error? | `n` is ground: ground keeps its name |
| `connect_global` | A node of a subckt connected to a `.global` name | the node is the `.global` net (`is_global`), at every level |
| `connect_two_globals` | `.connect vdd vss` (both `.global`) in a subckt: one net at every level? | one net `vdd` in that subckt only, with a caveat that HSPICE can join them everywhere |
| `connect_port_internal` | `.connect n p`, `p` a port, `n` internal: is `n` the port's net? | `n` is the port's net (`is_port`); the trace goes up through the port |
| `connect_two_ports` | Two ports of one subckt (`.connect p q`): does HSPICE reject the definition ("subcircuit definition duplicates node")? | Error `connect_ports` (on instance paths, first run, counted in the note of the expanded totals); the answers still join the two ports |
| `connect_unused_node` | `.connect a zz`, with `zz` on no element line | `zz` joins `a`; a caveat says that nothing uses `zz` |
| `connect_hier_name` | `.connect m x1.n` at the top level (a node of instance `x1`, which the manual forbids) | Warning `connect_hier_name`; `x1.n` is read as a top-level name, so `m` is not joined to the node `n` of `x1` |
| `connect_subckt_twice` | A `.connect` in a subckt that two instances use | each instance joins its own nodes (`x1.n`, `x2.n` are the port `p` of each) |
| `connect_if_false` | A `.connect` in the branch of an `.if` that is not taken | joined anyway (the query layer reads every branch), with a caveat |
| `connect_if_true` | The same, in the branch that is taken | joined |
| `connect_alter` | A `.connect` in an `.alter` block, with `.print dc v(1) v(cc)`: the manual says that the second run has one node, `v(1)` is not printed and `v(cc)` is | the first run, not joined, with a caveat that names the `.alter` statement |
| `connect_one_name` | `.connect a` | Error `connect_form`; the line is skipped |
| `connect_three_names` | `.connect a b c` | Error `connect_form`; the line is skipped |
| `connect_key_value` | `.connect a=b` | Error `connect_form`; the line is skipped |
| `connect_short_form` | `.conn a b`: a short form of `.connect`, or an unknown command? | an unknown command (Error `unknown_command`); nothing joined |
| `connect_dspf` | A `.connect` in a subckt that is a DSPF (golden `dspf_included` with `.connect Y yy` and a resistor on `yy`) | the DSPF net `Y` holds `yy` and its resistor, with a caveat that the two meet |

For `connect_alter` the `.print` of each run answers: the manual says that
the second run prints `v(cc)` and not `v(1)`. The deck has a `.dc` of one
point so that `.print` prints.
