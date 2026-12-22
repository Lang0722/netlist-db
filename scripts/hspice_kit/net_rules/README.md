# Probes: what net a node name is

A name in a subckt can be a port, a name of ground, a `.global` name, and a
name that `.connect` joins, all at one time. The decks here asked HSPICE
P-2019.06 which of them wins, on 2026-12-22, one question per deck, and
each folder holds its `hspice.lis`. The rule that fits all of them is at
the top of `src/netlist/level_nets.h`, the one place that has it.

They are not golden cases: they have no `expected.json`.
`tests/net_rules_test.cc` checks that the elaborator, the queries and the
language server each give the net of the listing.
`golden/tools/run_hspice.sh <folder>` runs a deck.

## The decks

"The X line's node": the node that the X line connects to the port.

| Deck | Form | HSPICE |
|---|---|---|
| `nr_port_gnd` | a port named `gnd`, on a node that is not ground | `gnd`, `gnd!` and `0` in the instance are the X line's node |
| `nr_port_0` | a port named `0` | `0` and `gnd` in the instance are the X line's node |
| `nr_port_gnd_tied` | a port `gnd` tied to ground, a port `vdd` with the name of a `.global` net | the ports are the X line's nodes |
| `nr_port_gnd_nested_leaf` | an instance inside an instance that has a port `gnd` | in the inner instance `0` and `gnd` are ground |
| `nr_port_gnd_nested_pass` | the port `gnd` passed on as `gnd` and as `0` | both pass the X line's node |
| `nr_port_gnd_nested` | as `nr_port_gnd_nested_leaf`, with inner subckt `t` | stops: the definition of `t` is not found (not explained; the `_leaf` deck asks the question again) |
| `nr_sub_global_port` | `.connect vdd p` in a subckt, `vdd` a `.global` name, `p` a port | both are the X line's node |
| `nr_sub_port_global` | `.connect p vdd` | the same |
| `nr_sub_ground_port` | `.connect 0 p` in a subckt | `0` in the instance is the X line's node |
| `nr_sub_ground_port_float` | the same, with the X line's node behind a resistor | the same |
| `nr_sub_ground_port_nested` | the same, with an instance inside | in the inner instance `0` is ground |
| `nr_top_two_globals` | `.connect g1 g2` at the top level, two `.global` names | `g2` is `g1` at every level |
| `nr_top_ground_global` | `.connect 0 g1` at the top level | `g1` is ground at every level |
| `nr_top_local_global` | `.connect n g1` at the top level, `n` a local name | joined at the top level only: `g1` in the subckts is another net |
| `nr_top_chain_globals` | `.connect n g1`, then `.connect g1 g2` | joined at the top level only: `g1` and `g2` in the subckts are two other nets |
| `nr_port_twice` | `.subckt dup p p q` | stops: `subcircuit definition has duplicate node p` |

netlist-db gives the net of HSPICE for all the decks that HSPICE ran. It
gives no diagnostic for `nr_port_twice` yet: the first of the two nodes is
the port (`docs/HANDOVER.md`, "Open: the flat circuit").
