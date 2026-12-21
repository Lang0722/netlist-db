# Handover: review of the C++ engine for voltage propagation and ERC

Written on 2026-12-21, after a review of the C++ engine (commit `8e2d7fb`)
and the parser fixes that followed it. The question of the review was
whether the repository is a good base for this flow: parse a large netlist,
set a few voltage sources, propagate the voltages through the topology, and
run electrical rule checks (ERC).

The short answer: the parser and the code quality are good. The flat circuit
is not ready yet: it has gaps that make a rule checker silently wrong. They
are listed below, each with a deck that shows it.

## What was checked, and how

| Check | Result |
|---|---|
| Release build, `-Wall -Wextra -Wpedantic -Wconversion` | no warning |
| `ctest` | 599 of 599 pass (590 before the fixes) |
| `tests/answers.py` | 455 of 455 decks give the kept answers |
| AddressSanitizer and UBSan, the C++ tests | pass, no report |
| ThreadSanitizer, the C++ tests without the language server, and a parallel parse of a large deck | pass, no report |
| `tests/fuzz.py mutations` and `circuit` under the sanitizer build | 6,000 and 1,000 decks, no crash or hang |
| Function size (`lizard`) | 2,224 functions, 12 lines on average; 77 (3%) above a complexity of 15; the longest is 149 lines |
| A prototype of the use case on the public headers | works (see "The prototype") |

The Python module and the MCP server were not built or tested in this
review.

## What was fixed

All on `main`, one commit each, with tests in `tests/unit_test.cc` and
`tests/language_test.cc`. None of the new rules was run on HSPICE: each has
an entry in `golden/NOTES.md`, "Choices not probed".

| Commit | Change |
|---|---|
| `951fbc8` | `.lib 'file' tt` loads the section named exactly `tt`. Before, a section `tt-lv` or `tt.hv` later in the file was loaded instead. |
| `11d1e2e` | A `.lib` line that is neither a call nor a definition (`.lib "m.lib" "tt"`, `.lib "m.lib"`) is a syntax error on its own line. Before, it was taken as a section definition and hid every line up to the next `.endl`, with no diagnostic. |
| `b11c6e7` | A `.variation ... .end_variation` block (and `.design_exploration`) is kept as one command with its text. Before, its lines (`nmos nch vth0=...`) were read as element lines and became devices. |
| `231b556` | Many `.lib` lines are read in linear time: 40,000 `.lib name` lines with no `.endl` in 0.1 s (about 20 s before), 40,000 sections of one library in 0.6 s. |
| `625b326` | `parse_deck({"a.sp", "b.sp"})` compiles. Before, the call was ambiguous. |
| `0b6e244` | A closed `.variation` block is the warning `UnreadBlock`, so a PDK library that holds one does not set `Netlist::has_errors`. A block with no closing line takes the rest of the file and is an error. |

## Open: the parser

1. **A call cannot name a section whose name holds `-` or `.`.**
   `.lib 'm.lib' tt-lv` is the error "text after the end of the statement":
   the call reads its section with `read_key` (`src/parse/lib_line.cc`),
   and the definition takes the whole word. Not silent. HSPICE not asked.
2. **`.ends wrongname` closes the innermost body with no diagnostic**
   (`dot_ends`, `src/parse/file_parser.cc`). HSPICE not asked.
3. **A `+` in the middle of a line is read as a continuation mark**
   (`src/scan/separators.cc`): `r1 +n1 b 1k` has the node `n1`. HSPICE not
   asked.
4. **`src/deck/lib_file.cc` knows only `.lib` as the start of a section**,
   and the parser also takes the short form `.li`. Read in the code only.
5. **A span longer than 4 GiB is cut** (`Span::len` is 32 bits: the text of
   a `.subckt` body over 4 GiB), and line numbers wrap after 2^32 lines.
6. **`spice_dump` runs out of memory on tens of thousands of `.alter`
   lines**: it prints `Alter::raw`, which goes to the end of the file, for
   each one (`tools/spice_dump.cc`). The parse itself takes 0.03 s.
7. **A trap for a reader of the parse tree**: in `R1 a b rmod w=1u l=10u`
   the model name is `Passive::value`, not `Passive::model` (the reading is
   decided later, in `src/elab/rcl_line.cc`), and in `J1 d g s jmod` the
   model name is among the nodes of the `OtherElement`. A rule checker
   should read the flat circuit, not the tree.

## Open: the flat circuit (what ERC needs)

Each deck below was run with `build/spice_elab --list deck.sp`. Line 1 of a
deck is its title.

1. **A source with only a function of time has `dc=0`.** A supply written
   as PWL or PULSE propagates 0 V. `src/elab/devices.cc` (`source`) never
   calls `source_value_at_t0` (`src/elab/source_t0.h`), which the query
   layer uses: `resolve_element V5` answers 0.4.

   ```
   * t
   V5 n5 0 pwl(0 0.4 1n 1)
   V6 n6 0 pulse(0.3 1 1n 1n 1n 5n 10n)
   R1 n5 n6 1
   ```

   Both sources print `dc=0e0`; 0.4 and 0.3 are expected (golden
   `src_fn_nodc`).

2. **A MOSFET with no model card has L=0, W=0 and no type.** `Elaborator::mosfet`
   sets `MosfetDevice::l`, `w` and `nf` only when a model is chosen. A size
   written as `l=` or `w=` is still among the `params` of the device, before
   `.option scale`; a size given by place is nowhere. Every transistor of a
   netlist that is loaded without its PDK models is like this.

   ```
   * t
   M1 d g s b undef l=1u w=2u nf=4
   M2 d g s b undef 1u 2u
   ```

   Both print `l=0e0 w=0e0 nf=1e0`; `M2` has no parameter at all.

3. **An X line with no definition of its subckt is left out**, with an
   error, and so are its connections: a node that only that line names does
   not exist. This is a black box, or a PDK device written as an X line.

   ```
   * t
   Xnone a onlyhere nodef
   R1 a b 1
   ```

4. **A line of another letter (J, T, U, W, S, B, O, P) joins no node**, with
   a warning (`Elaborator::other`), though the parser keeps its words
   (`OtherElement::nodes`).

5. **A port written twice drops a connection, with no diagnostic.** The
   last one wins (`join_port`, `src/elab/elaborator.cc`).

   ```
   * t
   .subckt dup p p q
   R1 p q 1
   .ends
   Xd a b c dup
   ```

   `Xd.R1` is on `b` and `c`; `a` has no pin. HSPICE rejects a definition
   with a duplicate node (the text is in golden `connect_two_ports`); this
   form was not run.

6. **`.connect 0 p`, with `p` a port, takes the node of the X line off the
   instance, with no diagnostic.**

   ```
   * t
   .subckt tie p
   .connect 0 p
   R1 p x 1
   .ends
   X1 a tie
   V1 a 0 2
   ```

   `X1.R1` is on `0` and `X1.x`: the short of `a` to the ground cannot be
   seen. A port that is named `gnd` gets a warning for the same thing.

7. **The elaboration takes decks that the query layer rejects**: `m=0`, a
   negative `m`, two lines of one name at a level. No error is given, and
   the circuit has devices with `m=0` or two devices of one path. The
   query `diagnostics` gives the errors `m_not_positive` and
   `duplicate_element` for the deck below.

   ```
   * t
   .subckt s a b
   R1 a b 1
   .ends
   X1 a s0 s m=0
   R2 a 0 1
   R2 a 0 2
   ```

8. **The rules of nets are written twice**: `Elaborator::node_of`
   (`src/elab/elaborator.cc`) for the flat circuit, and `InstanceNets`
   (`src/elab/instance_nets.cc`) for the queries. They give different pins
   for a net in three cases: a port written twice, two `.global` names that
   a top-level `.connect` joins, and a line of another letter.

9. **The `scale=` of an R or C line is not applied to its value**:
   `R1 a 0 1k scale=2` has the value 1e3 with `scale` as a parameter beside
   it, and `resolve_element` answers 2e3 (golden `elem_scale_cl`).

10. **Only devices are counted against `ElabOptions::max_devices`.** A
    small deck of instances with no device (2^35 of them) ends with
    `std::bad_alloc`.

11. **No index and no lookup.** `Circuit` has the nodes and eleven lists of
    devices. A checker has to make its own table from a node to its pins,
    and its own maps from names to nodes and devices. A full name is not a
    key: a top-level node written `X1.n` and the node `n` of `X1` have the
    same `node_name`.

12. **The circuit is flat only.** Measured on a generated deck
    (`scripts/gen_big_netlist.py bigs --small --mos 0`): 14.4 million
    devices in 11.4 s on one thread, and 3.0 GB with the prototype's graph,
    about 210 bytes a device. So about 70 million devices fit in 16 GB. The
    default limit is 20 million.

13. **Python has no flat circuit**: the module gives the JSON queries only.

A second top file with the supplies works today, with no change to the
design netlist: `parse_deck({"design.sp", "supplies.sp"})`.

## Open: structure and tooling

- **The layers are not those of `ARCHITECTURE.md`.** It says that a folder
  uses only the folders above it. The parser folders do. `hier`, `models`,
  `elab` and `dspf` include each other: `models/rows.cc` → `hier/walk.h` →
  `models/selector.h`; `hier/facts.h` → `elab/value_checks.h`;
  `hier/path.cc` → `dspf/files.h`. Nothing checks the rule: the whole of
  `src/` is one library.
- **Over half of the code is not the parser or the circuit**: the query
  layer, the language server, DSPF and the editor tables are about 23,000 of
  47,000 lines.
- **No `.clang-format`, no `clang-tidy`, no sanitizer job in CI.** The
  sanitizer builds of this review are the commands of `ARCHITECTURE.md`,
  "Tests".
- **No `install()` for the library and its headers.** Another project uses
  the target `spice` through `add_subdirectory`.
- **`Circuit` holds views of the `Deck` and the `Netlist`**, which must
  outlive it and must not move. Nothing owns the three together, as the
  query `Session` does for the queries.

## The prototype

About 100 lines on `spice/parser.h`, `spice/netlist.h` and
`spice/circuit.h`. It is not in the repository. Its steps:

1. `parse_deck`, `build_netlist`, `elaborate`.
2. A table from each node to the nodes it conducts to: both ends of each
   resistor, and the drain and source of each MOSFET.
3. Seeds: the ground at 0 V, and each V source with one end on the ground
   at its `dc`. A seed is fixed.
4. A work list that widens the range `[low, high]` of each node from its
   neighbors.
5. One rule: a gate whose range goes above the highest of its drain, source
   and bulk.

On a deck with two supply domains it found the two transistors of the
receiver that are driven from the higher domain, each with its path
(`c.device_path`), its type (`c.models[m.model].type()`), and its file and
line (`m.line->file->path`, `m.line->name_span().line`). On the 14.4
million devices of the generated deck the graph and the propagation took
0.7 s after the elaboration. The gaps 1, 2 and 11 above are what it had to
work around.

## Recommended order

1. Make the flat circuit trustworthy: items 1 to 7 and 9 of "the flat
   circuit". Items 5 and 6 need an HSPICE run first.
2. Add a small public layer for connectivity: a table from a node to its
   pins, one way to visit every device and its terminals, lookup of a node
   and a device by name, and one object that owns the deck, the netlist and
   the circuit.
3. Make the elaboration and the queries share one implementation of the
   rules of nets (item 8).
4. Add `.clang-format` and a sanitizer job to CI; split the library into a
   core, the query layer and the language server, so that the layers are
   checked by the build.
5. The open items of the parser, each after an HSPICE run where it says
   "HSPICE not asked".
