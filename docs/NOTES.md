# Speed and memory

What was measured, how to measure it again, and what makes it fast. All the
numbers of this file are from 2026-12-23, on an Apple M1 Pro (8 cores, 16 GB),
with a release build. Each is the middle one of three runs or more. The memory is
the highest of the process.

The gate `tests/perf/perf_gate.cc` checks the numbers that must not get worse:
`timeout 300 build/spice_perf` (a release build; `ctest` does not run it).

## The parse, the circuit and the models

The deck is a generated chip of 300 million MOSFETs: 31 MB of text in 10 files,
with its includes and `.lib` sections.

```bash
python3 scripts/gen_big_netlist.py /tmp/big
build/spice_bench --repeat 10 /tmp/big/chip.sp
build/spice_elab --subckt CLUSTER /tmp/big/chip.sp
```

| Work | Time | Peak memory |
| --- | --- | --- |
| The parse (`spice_bench`) | 0.065 s | 101 MB (10 parses) |
| The parse on one thread (`--threads 1`) | 0.075 s | 100 MB |
| The parse and the count of the MOSFETs by model (`spice_models --summary`) | 0.15 s | 94 MB |
| The parse and the circuit (`spice_elab`) | 0.24 s | 118 MB |

The circuit keeps each different cell once, so the time and the memory follow
the cells, not the devices:

| Block | Devices | Nodes | Instances | Cells | Time after the parse |
| --- | --- | --- | --- | --- | --- |
| `CORE_LIT` | 429,174 | 184,829 | 68,655 | 391 | 0.03 s |
| `CORE_BIG` | 2,206,418 | 991,563 | 328,589 | 502 | 0.08 s |
| `CLUSTER` | 27,657,278 | 11,659,428 | 4,529,085 | 583 | 0.12 s |
| the chip | 300,000,216 | 121,709,351 | 52,659,951 | 674 | 0.17 s |

What visits every device takes time for each one, and no memory: 8.5 s for the
300 million MOSFETs with the numbers of their nodes
(`Circuit::for_each_instance`), and 0.6 s for each million of rows of
`spice_models`, which writes the path, the size and the model of each MOSFET.

Decks where little repeats, one million MOSFETs each:

| Deck | The parse | The circuit | Peak memory |
| --- | --- | --- | --- |
| one flat subckt of 1,000,000 MOSFET lines, each with ten values of its own | 1.1 s | 1.2 s | 1.64 GB |
| 1,000,000 instances of a subckt with one MOSFET, each with other values | 0.5 s | 2.8 s | 1.80 GB |

The second one is the worst case: each instance is a cell of its own. (Until
2026-12-23 the circuit was a list of the flat devices. It took 1.04 s and 2.3 s
for these two, and `CLUSTER` stopped at the limit of 20 million devices after 22 s,
with 8.2 GB.)

A deck of 300,000 parameters, each an expression of the one before, takes 0.66 s
(`spice_eval`).

What makes it fast, and must stay so:

- The text of a file is read once into one string, and the tree points
  into it (`Span`). A statement allocates only the vectors of its record.
- The readers work on bytes with tables (`src/text/chars.cc`); only a
  byte from 0x80 up takes the slow Unicode path.
- A file is parsed once, a `.lib` file is read once, and files are parsed
  in parallel.
- The text of an expression is parsed once for a netlist, however many
  instances evaluate it, and a value is computed once for a level.
- All the instances of a subckt share its `.param` statements
  (`ParamScope::use_shared`); an instance holds only what its X line
  passes and the values it has computed.
- The walk over the MOSFETs looks up the models of a level once for an
  instance, not for each MOSFET, and builds the path of a row in place.

Before a change in `src/text/`, `src/scan/`, `src/hier/walk.cc` or
`src/models/`, measure; after it, measure again.

## The load of a query session

The gate has a deck of 1,000 subckts with 102 devices each, called 10 times each:
10,000 instances, 1.02 million devices when expanded, 114,000 lines
(`tests/perf/gen_big.py`).

| Measure | Result | Gate |
| --- | --- | --- |
| Load | 0.04 s | < 1 s |
| `list_subckts`, by copies (the first question: it computes the facts of the hierarchy) | 3.1 ms | < 10 ms |
| `element_info` / `resolve_element` / `net_info`, first time | 0.5 / 0.06 / 0.2 ms | < 10 ms |
| `devices`, 50 of them from the middle of the 1.02 million on | 0.08 ms | < 10 ms |
| `devices` of one kind, the last page | 1.8 ms, each time | < 10 ms |
| any of the others again | < 0.1 ms | < 10 ms |
| Peak memory | 57 MB | |
| Peak memory with one more level: 10 times the instances, 10% more lines | 67 MB (1.17 times) | < 1.3 times |
| Peak memory of 1.11 million instances, against the same lines not used | 76 MB, against 75 MB | < 1.1 times |

The memory follows the lines, not the expanded hierarchy. A flat deck of one
million resistors loads in 0.15 s with 332 MB.

**DSPF files.** `tests/perf/gen_dspf.py` writes files as StarRC does, with one
MOSFET for each net. An included file is read in the load, and a file of
`.option sim_dspf` at the first question that needs it. The load and the question
`summary`:

| File | Included | Back-annotated |
| --- | --- | --- |
| 100 MB: 200,000 nets, 8 parasitics each | 0.9 s, 214 MB | 0.85 s, 197 MB |
| 307 MB: 600,000 nets, 8 parasitics each | 3.1 s, 683 MB | 2.9 s, 566 MB |
| 677 MB: 200,000 nets, 80 parasitics each | 5.4 s, 213 MB | 4.0 s, 196 MB |

The memory follows the nets and the devices: ten times the parasitic lines take
no more of it. The gate checks this on two files of 50,000 nets. It also asks the
physical view of a net of 200,000 parasitics, which reads its block again: 0.2 s,
and the gate allows 3 s.
