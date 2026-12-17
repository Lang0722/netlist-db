# netlist-db: HSPICE probes of `.connect`

These decks ask HSPICE what `.connect node1 node2` does. HSPICE
P-2019.06-SP1-1 ran every deck on 2026-12-06; each listing is next to its
deck (`hspice.lis`). The rules of `.connect` in netlist-db (the parser
statement, the load diagnostics `connect_*`, and the nets that
`net_info`, `trace_net` and `element_info` join) follow these listings.
`golden/NOTES.md`, "Nodes and nets", has each finding; "Choices not
probed", `.connect`, has what no deck settles. `tests/query_connect_test.cc`
(`Connect.ProbeKitAnswers`) loads every deck and checks the answer of the table
below.

The `connect_*` decks came first; `connect2_*` and `connect3_*` follow up
what their listings left open (which name stays, ground, `.global` names,
names that nothing uses, `.if` branches, short forms).

Round f1 (`../rounds/forms.py`, deck `o_connect`: `.connect d e` before a
MOSFET on `e`) once asked HSPICE about a `.connect` line. Its listing was
not stored (see `../rounds/README.md`), and NOTES records no finding for
it.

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

"HSPICE" is what the listing says (its Info, warning and error lines, and
the node table); "netlist-db" is what the tool answers now (the load
diagnostics, and `net_info` of the nodes). They agree on every deck.

| Deck | Question | HSPICE | netlist-db |
|---|---|---|---|
| `connect_basic` | Does `.connect a b` join `a` and `b`, and which name stays? | `Node b is replaced by node a`: one node `a` | one net `a` (`net_info(b)` answers for `a`, with a caveat) |
| `connect_chain` | `.connect a b`, `.connect b c` | one node `a` | one net `a` |
| `connect_chain_rev` | `.connect b c`, `.connect a b` | `Node b is replaced by node a`, but one node `b` | one net `b` |
| `connect_second_kept` | `.connect a b`, `.connect c b` | one node `a` | one net `a` |
| `connect_first_replaced` | `.connect a b`, `.connect c a` | one node `a` | one net `a` |
| `connect2_two_groups` | `.connect a b`, `.connect c d`, `.connect b d` | one node `a` | one net `a` |
| `connect2_groups_rev` | The same, joined by `.connect d b` | one node `a`: the older group | one net `a` |
| `connect2_group_sizes` | `{a,b}` and `{c,d,e}`, joined by `.connect a d` | one node `a`: the size does not count | one net `a` |
| `connect_repeated` | A statement written twice | two Info lines, one node `a` | one net `a`, no diagnostic |
| `connect_same_node` | `.connect a a` | `Node a is replaced by node a`, nothing joined | Warning `connect_same_node`; nothing joined |
| `connect_case` | `.connect Nb nb` | `Node nb is replaced by node Nb` (one name), nothing joined | Warning `connect_same_node`; nothing joined |
| `connect_ground_first` | `.connect 0 n` | `n` is ground | `n` is ground |
| `connect_ground_second` | `.connect n 0` | `Node 0 is replaced by node n`, `No connections on ground node`, aborted | Error `connect_ground`; `n` is read as ground |
| `connect3_ground_joins_group` | `.connect a b`, then `.connect 0 a` | `Node a is replaced by node 0`, but ground is replaced: aborted | Error `connect_ground` |
| `connect3_ground_group_second` | `.connect 0 a`, then `.connect b a` | `b` is ground | `b` is ground |
| `connect_global` | `.connect n vdd` in a subckt where no element uses `vdd` | `Node vdd defined in .connect is invalid`, nothing joined | Warning `connect_unused`; nothing joined |
| `connect_two_globals` | `.connect vdd vss` in a subckt where no element uses them | `Node vdd defined in .connect is invalid`, nothing joined | Warning `connect_unused`; nothing joined |
| `connect2_global_used` | `.connect n vdd` in a subckt whose elements use `vdd` | `Node vdd is replaced by node n`: `vdd` is the local `x1.n`, not the `.global` net | in `x1`, `vdd` is the net `n`, not `.global` |
| `connect3_global_joins_group` | `.connect n m`, then `.connect vdd n`, in a subckt | `vdd` is the local `x1.n` | in `x1`, `vdd` is the net `n` |
| `connect3_global_first` | `.connect vdd n` in a subckt | `n` is the `.global` net `vdd` | in `x1`, `n` is the `.global` net `vdd` |
| `connect2_two_globals_used` | `.connect vdd vss` in a subckt whose elements use both | `Node vss is replaced by node vdd` in the subckt only; the top `vss` stays apart | in `x1`, `vss` is the net `vdd`; the top `vss` is its own net |
| `connect_port_internal` | `.connect n p`, `p` a port | `Node p is replaced by node n`: `n` is on the parent's net | `n` is the port's net (`is_port`) |
| `connect_two_ports` | `.connect p q`, two ports | `subcircuit definition has duplicate node p`, aborted | Error `connect_ports` |
| `connect_unused_node` | `.connect a zz`, `zz` on no element | `Node zz defined in .connect is invalid`, nothing joined | Warning `connect_unused`; nothing joined |
| `connect2_unused_first` | `.connect zz a` | the same | the same |
| `connect3_through_unused` | `.connect a zz`, then `.connect zz b` | two such warnings, nothing joined | two Warnings `connect_unused`; nothing joined |
| `connect3_used_by_x` | `.connect a b`, `b` on an `X` line only | one node `a` | one net `a` |
| `connect_hier_name` | `.connect m x1.n` at the top level | no message, nothing joined | Warning `connect_hier_name`; nothing joined |
| `connect_subckt_twice` | A `.connect` in a subckt that two instances use | each instance joins its own nodes | each instance joins its own nodes |
| `connect_if_false` | A `.connect` in an `.if` branch that is not taken | nothing joined | nothing joined |
| `connect_if_true` | The same, in the branch that is taken | joined | joined |
| `connect2_if_false_used` | `.if (p>0)` `.connect a c` `.else` `.connect a b`, `p=0` | `a`-`b` joined, `c` apart | `a`-`b` joined, `c` apart |
| `connect_alter` | A `.connect` in an `.alter` block | first run: apart; second run: `Node 1 is replaced by node cc`, `v(1)` not printed | the first run, with a caveat that names the statement |
| `connect_one_name` | `.connect a` | syntax error, aborted | Error `connect_form`; the line is skipped |
| `connect_three_names` | `.connect a b c` | syntax error, aborted | Error `connect_form` |
| `connect_key_value` | `.connect a=b` | syntax error, aborted | Error `connect_form` |
| `connect3_co` | `.co a b` | read as `.connect` | read as `.connect` |
| `connect2_con` | `.con a b` | read as `.connect` | read as `.connect` |
| `connect_short_form` | `.conn a b` | read as `.connect` | read as `.connect` |
| `connect2_connec` | `.connec a b` | read as `.connect` | read as `.connect` |
| `connect3_connects` | `.connects a b` | `unknown command ".connects" is ignored` | Warning `unknown_command` |
| `connect_dspf` | A `.connect Y yy` in a subckt that is a DSPF | `Node yy is replaced by node Y` | the DSPF net `Y` holds `yy` and its resistor, with a caveat that the two meet |

For `connect_alter` the `.print` of each run answers: the manual says that
the second run prints `v(cc)` and not `v(1)`. The deck has a `.dc` of one
point so that `.print` prints.
