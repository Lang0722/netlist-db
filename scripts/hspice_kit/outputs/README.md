# Probes: the output lines and the measures

What does HSPICE read in a `.print`, `.probe`, `.plot`, `.graph` or `.meas` line, and
what does it do with the rest? The decks here asked HSPICE P-2019.06 on 2026-12-23. The
first line of a deck is its question, and `hspice.lis` is the answer. `golden/NOTES.md`, "Outputs and measures", gives the rules that the answers
show, with the deck of each.

How a deck shows its answer:

- an output that HSPICE reads is a column of the `.print` table, and one that it
  ignores is not there;
- `ignored` in a `**warning**` line is about one output, the rest of the line, or the
  whole line: the columns show which;
- the result of a measure is a line `m1=   5.0000n` at the end of its analysis, or
  `failed`;
- `**error**` stops the deck.

`tests/golden.py` compares each deck with netlist-db as it does for
`scripts/hspice_kit/analyses`: whether the deck stops, its nodes, its devices, and how many
outputs its `.print` tables have.
`golden/tools/run_hspice.sh <folder>` runs one again.
