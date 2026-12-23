# Probes: the analyses of a deck, `.ic` and `.nodeset`

What do the words of a `.dc`, `.ac`, `.tran`, `.op` or `.temp` line say, and which
node does an `.ic` or a `.nodeset` set? The decks here asked HSPICE P-2019.06 on
2026-12-23, one question for each deck. The first line of a deck is its question,
and `hspice.lis` is the answer. `golden/NOTES.md`, "Analysis lines", gives the rules
that the answers show, with the deck of each.

How a deck shows its answer:

- the points of an analysis are the rows of its `.print` table;
- a parameter or a source that an analysis changes is in the values of the table;
- an `.ic` holds the node in the operating point, so the `.op` table shows it. A
  `.nodeset` only guides the solver: its decks have two stable states, and the
  table shows which one HSPICE found.

`tests/golden.py` compares each deck with netlist-db: whether the deck stops, its
nodes, its devices, the values of its resistors, and the points of its `.print`
tables with the plans of its analyses. The decks have no
`expected.json`. `golden/tools/run_hspice.sh <folder>` runs one again.
