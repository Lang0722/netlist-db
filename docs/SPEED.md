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
python3 tests/perf/gen_chip.py /tmp/big
build/spice_bench --repeat 10 /tmp/big/chip.sp
build/spice_elab --subckt CLUSTER /tmp/big/chip.sp
```

| Work | Time | Peak memory |
| --- | --- | --- |
| The parse (`spice_bench`) | 0.07 s | 102 MB (10 parses) |
| The parse on one thread (`--threads 1`) | 0.08 s | 106 MB |
| The parse and the circuit (`spice_elab`) | 0.26 s | 119 MB |
| The same, and the count of the MOSFETs by model (`spice_models --summary`) | 0.26 s | 119 MB |

The circuit keeps each different cell once, so the time and the memory follow
the cells, not the devices:

| Block | Devices | Nodes | Instances | Cells | Time after the parse |
| --- | --- | --- | --- | --- | --- |
| `CORE_LIT` | 429,174 | 184,829 | 68,655 | 391 | 0.03 s |
| `CORE_BIG` | 2,206,418 | 991,563 | 328,589 | 502 | 0.09 s |
| `CLUSTER` | 27,657,278 | 11,659,428 | 4,529,085 | 583 | 0.14 s |
| the chip | 300,000,216 | 121,709,351 | 52,659,951 | 674 | 0.18 s |

What visits every device takes time for each one, and no memory: 8.7 s for the
300 million MOSFETs with the numbers of their nodes
(`Circuit::for_each_instance`), and 0.45 s for each million of rows of
`spice_models`, which writes the path, the size and the model of each MOSFET.

Decks where little repeats, one million MOSFETs each:

| Deck | The parse | The circuit | Peak memory |
| --- | --- | --- | --- |
| one flat subckt of 1,000,000 MOSFET lines, each with ten values of its own | 1.2 s | 0.8 s | 1.53 GB |
| 1,000,000 instances of a subckt with one MOSFET, each with another width | 0.35 s | 2.5 s | 1.61 GB |

The second one is the worst case: each instance is a cell of its own.

A deck of 300,000 parameters, each an expression of the one before, takes 0.72 s
(`spice_eval`).

What makes it fast, and must stay so:

- The text of a file is read once into one string, and the tree points
  into it (`Span`). A statement allocates only the vectors of its record.
- The readers work on bytes with tables (`src/text/chars.cc`); only a
  byte from 0x80 up takes the slow Unicode path.
- A file is parsed once, a `.lib` file is read once, and files are parsed
  in parallel.
- A later read of the deck parses only the files that have changed (below).
- The text of an expression is parsed once for a netlist, however many
  instances evaluate it, and a value is computed once for a level.
- All the instances of a subckt share its `.param` statements
  (`ParamScope::use_shared`); an instance holds only what its X line
  passes and the values it has computed.
- Each different cell is read once, however many instances it has
  (`src/hier/cells.h`), and the models of a level are looked up once
  (`src/models/selector.h`).
- Whether the cards of a cell read its parameters is known from the first value
  that does (`src/hier/reads.h`). A transistor of a PDK has dozens of cards, and a
  netlist uses a few of the transistors. The gate has 50 that nobody uses, with
  256,000 expressions in their cards: the circuit takes 4 ms, and it took 0.3 s
  when each of them was parsed for that.

Before a change in `src/text/`, `src/scan/`, `src/hier/walk.cc` or
`src/models/`, measure; after it, measure again.

## Reading a netlist again

The workbench compares a netlist with an older version of it, an agent asks
after an edit, a letter is typed in an editor: the netlist is read again, and
most often its models are the same. They are not parsed again
(ARCHITECTURE.md, "How a deck is read again"). The gate has a netlist of a few
lines with 30 MB of model cards, and a change of one line of the netlist. The
numbers are from 2027-01-02, on the cloud machine with 4 cores that is named
below:

| What is read | Time |
| --- | --- |
| all of it, the first time | 0.38 s |
| the text of each file, to compare it: the models were written just now | 0.07 s |
| only the netlist: the disk shows that nobody has written the models since | 5 ms |

With 100 MB of models in five corners, of which the netlist takes one, the
workbench finds what is different from an older version in 0.02 s. It was 0.73 s
when each comparison parsed them. A netlist that is saved is drawn anew after
0.16 s, with what is different in it, and it was 2.2 s. Only the first save after
the netlist is opened takes 0.6 s: the second of the two programs that take turns
reads the models then.

Whether a netlist has to be read again is known in 1 ms. In a flat one of 30 MB,
with 600,000 transistors, it takes 30 ms when it was written just now, as its text
is compared then.

## The load of a query session

The gate has a deck of 1,000 subckts with 102 devices each, called 10 times each:
10,000 instances, 1.02 million devices when expanded, 114,000 lines
(`tests/perf/gen_big.py`).

| Measure | Result | Gate |
| --- | --- | --- |
| Load | 0.04 s | < 1 s |
| `list_subckts`, by copies (the first question: it makes the circuit) | 3.2 ms | < 10 ms |
| `element_info` / `resolve_element` / `net_info`, first time | 0.8 / 0.6 / 0.2 ms | < 10 ms |
| `devices`, 50 of them from the middle of the 1.02 million on | 0.08 ms | < 10 ms |
| `devices` of one kind, the last page | 1.7 ms, each time | < 10 ms |
| any of the others again | < 0.1 ms | < 10 ms |
| Peak memory | 87 MB | |
| Peak memory with one more level: 10 times the instances, 10% more lines | 97 MB (1.12 times) | < 1.3 times |
| Peak memory of 1.11 million instances, against the same lines not used | 108 MB, against 106 MB | < 1.1 times |

The memory follows the lines, not the expanded hierarchy. A flat deck of one
million resistors loads in 0.19 s with 317 MB.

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

## The questions about signals

These numbers are from 2027-01-01, on a cloud machine with 4 cores (Xeon, 2.1
GHz), where the parse and the circuit of the chip take about twice as long as
above. The first deck is that chip of 300 million MOSFETs. The second one is
flat, as Calibre extracts it from a layout: 200,000 MOSFETs in one level with
1.1 million resistors and 400,000 capacitors, 86 MB.

```bash
python3 tests/perf/gen_extraction.py 10000 /tmp/extraction.sp
```

| Question | The chip | After the layout |
| --- | --- | --- |
| The load | 0.2 s | 1.5 s |
| The circuit, once | 0.35 s | 3.9 s |
| The tables of its cells, once: the first of these questions | 0.15 s | 1.4 s |
| `net_summary` of the supply | 241 million pins, 0.02 s | 240,002 pins, 0.45 s |
| `level_info` of the largest level | 240 lines, 1 ms | 200,000 lines, 0.45 s (1.7 s the first time) |
| `trace_signal` of the clock, forward | 158,560 steps, 1.6 s | 40,000 steps, 1.3 s |
| `trace_signal` of a register, back | | 12 ms |
| `devices` with the gate on the clock | 120,250 of them, 2 ms | 20,000 of them, 0.1 s |
| Peak memory | 0.5 GB | 1.4 GB |

What makes it fast, and must stay so:

- What a cell does to a signal, and what it has on a net, is computed once for
  the cell. Only the nets and the instances on the way of a trace are made.
- The answer about each net is kept for the trace, also that of a question which
  asks about other nets: whether a latch drives a net depends on what writes the
  latch, through a whole row of registers (`Feeds::drives_out`).
- A trace forward from a net asks back from each net that could follow. So the
  cost is that of the pins on the nets of the trace, not that of the circuit.

The gate has such a row of 5,000 registers (80,000 MOSFETs in one level) and an
extraction of 1,000 registers; each question answers in less than 1 s.
