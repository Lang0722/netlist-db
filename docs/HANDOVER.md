# Handover: review of the C++ engine for voltage propagation and ERC

Written on 2026-12-21, after a review of the C++ engine (commit `8e2d7fb`)
and the parser fixes that followed it; every claim was run again on
2026-12-22. The question of the review was whether the repository is a good
base for this flow: parse a large netlist, set a few voltage sources,
propagate the voltages through the topology, and run electrical rule checks
(ERC).

The short answer: the parser and the code quality are good. The flat circuit
holds the data that the flow needs, also for 14 million transistors, but it
has gaps that make a rule checker wrong, most of them with no message. They
are listed below, each with a deck that shows it. Nothing in the repository
propagates a voltage or checks a rule yet.

The second check corrected the first version of this note:

- It said to give the supplies as the second top file. After a design with
  an `.alter` block that loses every supply, with no message. They go
  **first** ("Setting the voltages today").
- It missed the gap that matters most for this flow: a source cannot drive a
  net inside an instance (item 1 of "the flat circuit").
- It called the prototype working. On the large deck, nearly all the reports
  of its rule are false ("The prototype").
- About 30 million transistors fit in 16 GB, not 70 million (item 13).

## What was checked, and how

| Check | Result |
|---|---|
| Release build, `-Wall -Wextra -Wpedantic -Wconversion` | no warning |
| `ctest` | 600 of 600 pass (590 before the fixes) |
| `tests/answers.py` | 455 of 455 decks give the kept answers |
| CI of `main` at `1ba02e5` | the three jobs pass, with the Python module and the MCP server |
| Before the fixes against after: the parse tree and the flat circuit of the 481 decks of the repository | the same |
| Before the fixes against after: the parse tree of 12,000 random decks | differs only in the forms that the fixes are about |
| AddressSanitizer and UBSan: the C++ tests, and 4,000 decks of `tests/fuzz.py` (its three modes) | pass, no report |
| ThreadSanitizer: the C++ tests without the language server, and a deck of 400 includes and 100 calls of library sections | pass, no report |
| `build/spice_perf`, the gate of speed and memory | 5 of 5 pass |
| Function size (`lizard`, on `src`, `include` and `tools`) | 2,199 functions, 13 lines on average; 77 above a complexity of 15, 14 of them in the parser folders; the longest is 149 lines |
| A prototype of the use case on the public headers | see "The prototype" |

## What was fixed

One commit each, with tests in `tests/unit_test.cc` and
`tests/language_test.cc`. None of the new rules was run on HSPICE: each has
an entry in `golden/NOTES.md`, "Choices not probed".

| Commit | Change |
|---|---|
| `951fbc8` | `.lib 'file' tt` loads the section named exactly `tt`. Before, a section `tt-lv` or `tt.hv` later in the file was loaded instead. |
| `11d1e2e` | A `.lib` line that is neither a call nor a definition (`.lib "m.lib" "tt"`, `.lib "m.lib"`) is a syntax error on its own line. Before, it was taken as a section definition and hid every line up to the next `.endl`, with no diagnostic. |
| `b11c6e7` | A `.variation ... .end_variation` block (and `.design_exploration`) is kept as one command with its text. Before, its lines (`nmos nch vth0=...`) were read as element lines and became devices. |
| `231b556` | Many `.lib` lines are read in linear time: 40,000 `.lib name` lines with no `.endl` in 0.1 s (12 s before), 40,000 calls of the sections of one library in 0.7 s (9 s before). |
| `625b326` | `parse_deck({"a.sp", "b.sp"})` compiles. Before, the call was ambiguous. |
| `0b6e244` | A closed `.variation` block is the warning `UnreadBlock`, so a PDK library that holds one does not set `Netlist::has_errors`. A block with no closing line takes the rest of the file and is an error. |
| `9e7c5ba` | `.lib tt,` defines `tt`. `951fbc8` had made the comma a part of the name. |

One effect of `11d1e2e` to know: `.lib 'tt'`, a definition with its name in
quotes, is a syntax error now. A call of such a section has never found it.
But a file of such sections that is included, not called, had its sections
skipped, and now the lines of all of them are read, with an error at each.
HSPICE not asked.

## Setting the voltages today

The library has no call that sets a voltage. A deck of V lines does it, as a
top file of its own, with no change to the design netlist:

```cpp
Deck deck = parse_deck({"supplies.sp", "design.sp"});
```

The text can also come from memory, with no file on disk:

```cpp
ParseOptions options;
options.supply = [&](const std::string& path, SuppliedText& supplied) {
    if (path != "supplies") return false; // the parser reads the file
    supplied.text = decode_text("* supplies\nvvdd vdd 0 1.2\nvvss vss 0 0\n");
    return true;
};
Deck deck = parse_deck({"supplies", "design.sp"}, options);
```

It works for the nets of the top level and for `.global` nets. Each of these
goes wrong without an error:

- **The supplies must be the first file.** The statements after an `.alter`
  line belong to that run, also those of the next top file (`Builder::run`,
  `src/netlist/build.cc`, as for `.if` in `docs/KNOWN_ISSUES.md`, 2). After a
  design with an `.alter` block, every supply is lost, with no message.
- **Line 1 is the title.** A V line on line 1 is not read; the only sign is
  the warning "The title line is also an element".
- **A design of definitions only** (a CDL or LVS netlist) needs an X line of
  its top cell in the supplies. Without it the circuit has no device, with
  no message.
- **A ground net needs a source** when its name is not `0`, `gnd`, `gnd!` or
  `ground`. Without one, the voltages of other nets reach it.
- **A net inside an instance** cannot be driven: item 1 of "the flat
  circuit".

## Open: the parser

1. **A call cannot name a section whose name holds `-` or `.`.**
   `.lib 'm.lib' tt-lv` is the error "text after the end of the statement":
   the call reads its section with `read_key` (`src/parse/lib_line.cc`),
   and the definition takes the whole word. Not silent. HSPICE not asked.
2. **`.ends wrongname` closes the innermost body with no diagnostic**
   (`dot_ends`, `src/parse/file_parser.cc`). HSPICE not asked.
3. **A `+` in the middle of a line is read as a continuation mark**
   (`src/scan/separators.cc`): `r1 +n1 b 1k` has the node `n1`, with no
   diagnostic. HSPICE not asked here; in a `.param` line it ignores an extra
   `+` with a warning (`pn_plus_mid`), so the reading may be right.
4. **`src/deck/lib_file.cc` knows only `.lib` as the start of a section**,
   and the parser also takes the short form `.li`: a call of a section that
   `.li tt` opens is the error "Can NOT find section [tt]".
5. **A span longer than 4 GiB is cut** (`Span::len` is 32 bits: the text of
   a `.subckt` body over 4 GiB), and line numbers wrap after 2^32 lines.
6. **`spice_dump` runs out of memory on tens of thousands of `.alter`
   lines**: it prints `Alter::raw`, which goes to the end of the file, for
   each one (`tools/spice_dump.cc`): 255 MB of output for 4,000 lines. The
   parse of 20,000 takes 0.01 s.
7. **A trap for a reader of the parse tree**: in `R1 a b rmod w=1u l=10u`
   the model name is `Passive::value`, not `Passive::model` (the reading is
   decided later, in `src/elab/rcl_line.cc`), and in `J1 d g s jmod` the
   model name is among the nodes of the `OtherElement`. A rule checker
   should read the flat circuit, not the tree.

## Open: the flat circuit (what ERC needs)

Each deck below was run with `build/spice_elab --list deck.sp`. Line 1 of a
deck is its title. Items 1, 2, 6, 7, 8 and 10 give no message; 3 and 4 give
an error, and 5 a warning.

1. **A source cannot drive a net inside an instance.** HSPICE joins the
   nodes that have one full name, so `V1` below drives the net `vreg` of
   `Xb` (measured with a source: golden `node_dotted_collision`).

   ```
   * t
   .subckt block a y
   R1 a vreg 1
   R2 vreg y 1
   .ends
   Xb a y block
   V1 Xb.vreg 0 1.2
   ```

   The flat circuit has two nodes named `Xb.vreg`: `V1` is on one, and the
   resistors are on the other. The queries keep them apart too, with a
   caveat (README, "Limits").

2. **A source with only a function of time has `dc=0`.** A supply written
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
   `src_fn_nodc`, `src_forms`). For a rule check the value at t=0 is not
   enough: a clock `pulse(0 0.9 ...)` is at 0 V there. The check needs the
   lowest and the highest value, and the circuit keeps the arguments as
   text only.

3. **A MOSFET with no model card has L=0, W=0 and no type.** `Elaborator::mosfet`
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

4. **An X line with no definition of its subckt is left out**, with an
   error, and so are its connections: a node that only that line names does
   not exist. This is a black box, or a PDK device written as an X line.

   ```
   * t
   Xnone a onlyhere nodef
   R1 a b 1
   ```

5. **A line of another letter (J, T, U, W, S, B, O, P) joins no node**, with
   a warning (`Elaborator::other`), though the parser keeps its words
   (`OtherElement::nodes`).

6. **A port written twice drops a connection, with no diagnostic.** The
   last one wins (`join_port`, `src/elab/elaborator.cc`).

   ```
   * t
   .subckt dup p p q
   R1 p q 1
   .ends
   Xd a b c dup
   ```

   `Xd.R1` is on `b` and `c`; `a` has no pin. HSPICE rejects a definition
   with a duplicate node (deck `connect_two_ports` of
   `scripts/hspice_kit/connect`, for two ports that a `.connect` joins);
   this form was not run.

7. **`.connect 0 p`, with `p` a port, takes the node of the X line off the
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

   `.connect vdd p`, with `vdd` a `.global` net, is like it: the lines of the
   instance on `vdd` go to the node of the X line, off the supply. The
   queries say the same, but `golden/NOTES.md` ("Choices not probed") says
   that the net is the `.global` one. HSPICE not asked for either form.

8. **The elaboration takes decks that the query layer rejects**: `m=0`, a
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

9. **The rules of nets are written twice**: `Elaborator::node_of`
   (`src/elab/elaborator.cc`) for the flat circuit, and `InstanceNets`
   (`src/elab/instance_nets.cc`) for the queries. They give different pins
   for a net in three cases: a port written twice, two `.global` names that
   a top-level `.connect` joins, and a line of another letter.

10. **The `scale=` of an R, C or L line is not applied to its value**:
    `R1 a 0 1k scale=2` has the value 1e3 with `scale` as a parameter beside
    it, and `resolve_element` answers 2e3 (golden `src_delay_scale` for R,
    `elem_scale_cl` for C and L).

11. **Only devices are counted against `ElabOptions::max_devices`.** A
    deck of 1.3 kB, with 2^35 instances and no device, ends with
    `std::bad_alloc`.

12. **No index and no lookup.** `Circuit` has the nodes and eleven lists of
    devices. A checker has to make its own table from a node to its pins,
    and its own maps from names to nodes and devices. A full name is not a
    key: a top-level node written `X1.n` and the node `n` of `X1` have the
    same `node_name`.

13. **The circuit is flat only**, so its memory follows the devices. For a
    MOSFET line with 2 parameters it peaks at 170 bytes a device, and with 9
    to 15 parameters, as extracted netlists have them, at 480 to 510 bytes. So 16 GB hold
    about 30 million transistors. The default limit is 20 million.

14. **Python has no flat circuit**: the module gives the JSON queries only.

## Open: structure and tooling

- **The layers are not those of `ARCHITECTURE.md`.** It says that a folder
  uses only the folders above it in its table; 22 includes do not. `hier`,
  `models`, `elab` and `dspf` include each other in a circle:
  `models/rows.cc` → `hier/walk.h` → `models/selector.h`; `hier/facts.h` →
  `elab/value_checks.h`; `hier/path.cc` → `dspf/files.h`. `query` uses
  `dspf`, which is below it in the table (17 includes). The parser folders
  have one: `text/decode.cc` → `command_names.h`. Nothing checks the rule:
  the whole of `src/` is one library.
- **Half of the code is not the parser or the circuit**: the query layer,
  the language server, DSPF and the editor tables are 23,500 of 47,300
  lines.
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
5. One rule: the highest voltage across the gate of a MOSFET, from the
   ranges of its nodes, against a rating of its model. No model card gives
   the rating: the prototype takes 0.9 V for the core models and 1.8 V for
   the others.

It ran on a generated chip of 14.4 million transistors
(`scripts/gen_big_netlist.py bigs --small --mos 0`), with a supplies deck
that ties `VSS` to 0. The parse and the elaboration took 11 to 14 s, the
graph and the propagation 0.8 s. The rule gave 72 reports, checked by hand:
64 are real (each `IO_PAD` puts the 1.8 V nets `d18` and `oe18` on the gates
of a core NAND and a core NOR cell), and 8 are the `nch_na` transistors of
the ESD clamps, whose rating the deck does not say.

What it showed:

- **A rule needs the ratings of the models.** The first rule compared a gate
  with the highest of its own drain, source and bulk. Of its 15,349 reports,
  15,277 were false: a gate at the supply, with the other pins at the
  ground, is a normal state.
- **"A supply net that no source drives" is the first rule to write.** The
  generated chip never ties its `.global` net `VSS`. Without the supplies
  deck, 1.8 V went through a level shifter onto the whole ground net.
- **A channel must limit what it passes.** The prototype takes each channel
  as conducting, at the full voltage, so the range behind a pass gate or
  behind a transistor that is always off is too wide, and gives false
  reports.
- **"A gate that nothing drives" is a rule of its own.** 848,211 gates have
  no voltage: the nets they are on have gates only, and the generated chip
  leaves them open.

## Recommended order

1. Make the voltages safe to set: a net inside an instance (item 1 of "the
   flat circuit"), the lowest and the highest value of a source (item 2),
   and an error or a warning when an `.alter` line of one top file takes in
   the next one ("Setting the voltages today").
2. Stop the connections and values that are lost with no message: items 6,
   7, 8 and 10. Items 6 and 7 need an HSPICE run first.
3. Give a rule the devices that it cannot read yet: items 3, 4 and 5.
4. Add a small public layer for connectivity: a table from a node to its
   pins, one way to visit every device and its terminals, lookup of a node
   and a device by name, and one object that owns the deck, the netlist and
   the circuit (item 12). The propagation and the rules go on top of it.
5. Make the elaboration and the queries share one implementation of the
   rules of nets (item 9).
6. Add `.clang-format` and a sanitizer job to CI; split the library into a
   core, the query layer and the language server, so that the layers are
   checked by the build.
7. The open items of the parser, each after an HSPICE run where it says
   "HSPICE not asked".
