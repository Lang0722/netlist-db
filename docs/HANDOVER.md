# Voltages and rule checks on the circuit

The question behind this note: is this repository a good base to parse a large
netlist, set a few voltage sources, propagate the voltages through the
topology, and run electrical rule checks (ERC)?

The short answer is yes. The circuit holds the data that this flow needs, also
for 300 million transistors (0.2 s and 125 MB, `docs/NOTES.md`). Nothing in the
repository propagates a voltage or checks a rule yet. What is missing in the
circuit is in `docs/KNOWN_ISSUES.md`, "The circuit". This note says how to set
the voltages, what a first prototype showed, and in which order to go on.

(The first version, of 2026-12-21, was a review of the engine with 14 gaps of
the circuit. Nine of them are fixed. It is in the git history of this file.)

## Setting the voltages today

The library has no call that sets a voltage. A deck of V lines does it, as a
top file of its own, with no change to the design netlist:

```cpp
Deck deck = parse_deck({"design.sp", "supplies.sp"});
```

The text can also come from memory, with no file on disk:

```cpp
ParseOptions options;
options.supply = [&](const std::string& path, SuppliedText& supplied) {
    if (path != "supplies") return false; // the parser reads the file
    supplied.text = decode_text("* supplies\nvvdd vdd 0 1.2\nvvss vss 0 0\nvreg Xb.vreg 0 0.9\n");
    return true;
};
Deck deck = parse_deck({"design.sp", "supplies"}, options);
```

A source can drive a net of the top level, a `.global` net, and a net inside an
instance (`Xb.vreg` above), which HSPICE joins by its full name. The order of
the files does not matter: an `.alter` line or an open `.if` block of one top
file ends with that file.

Know these four:

- **Line 1 is the title.** A V line on line 1 is not read, as in HSPICE. The
  only sign is `SourceFile::title_info`, which holds the line (the query tools
  show it as `title_line`).
- **A design of definitions only** (a CDL or LVS netlist) needs an X line of its
  top cell in the supplies. Without it the circuit has no device, with no
  message.
- **A ground net needs a source** when its name is not `0`, `gnd`, `gnd!` or
  `ground`. Without one, the voltages of other nets reach it.
- **A port of an instance is not named from outside**: write the net that the X
  line connects to it, not `Xb.a`.

A source has its value at time 0 as `dc`, and the arguments of its function of
time as numbers (`SourceDevice::function_values`), so a check can take the
lowest and the highest value of a clock.

## The prototype

About 100 lines on `spice/parser.h`, `spice/netlist.h` and `spice/circuit.h`,
written on 2026-12-21. It is not in the repository. Its steps:

1. `parse_deck`, `build_netlist`, `elaborate`.
2. A table from each node to the nodes it conducts to: both ends of each
   resistor, and the drain and source of each MOSFET.
3. Seeds: the ground at 0 V, and each V source with one end on the ground at its
   `dc`. A seed is fixed.
4. A work list that widens the range `[low, high]` of each node from its
   neighbors.
5. One rule: the highest voltage across the gate of a MOSFET, from the ranges of
   its nodes, against a rating of its model. No model card gives the rating: the
   prototype takes 0.9 V for the core models and 1.8 V for the others.

It ran on a generated chip of 14.4 million transistors
(`scripts/gen_big_netlist.py bigs --small --mos 0`), with a supplies deck that
ties `VSS` to 0. The graph and the propagation took 0.8 s. The rule gave 72
reports, checked by hand: 64 are real (each `IO_PAD` puts the 1.8 V nets `d18`
and `oe18` on the gates of a core NAND and a core NOR cell), and 8 are the
`nch_na` transistors of the ESD clamps, whose rating the deck does not say.

What it showed:

- **A rule needs the ratings of the models.** The first rule compared a gate
  with the highest of its own drain, source and bulk. Of its 15,349 reports,
  15,277 were false: a gate at the supply, with the other pins at the ground, is
  a normal state.
- **"A supply net that no source drives" is the first rule to write.** The
  generated chip never ties its `.global` net `VSS`. Without the supplies deck,
  1.8 V went through a level shifter onto the whole ground net.
- **A channel must limit what it passes.** The prototype takes each channel as
  conducting, at the full voltage, so the range behind a pass gate or behind a
  transistor that is always off is too wide, and gives false reports.
- **"A gate that nothing drives" is a rule of its own.** 848,211 gates have no
  voltage: the nets they are on have gates only, and the generated chip leaves
  them open.

## Recommended order

1. A small public layer for connectivity: a table from a node to its pins, the
   look-up of a node by its name, and one object that owns the deck, the netlist
   and the circuit. The propagation and the rules go on top of it. A rule that
   depends only on the contents of a cell runs once for each cell, and the
   voltages of a net need the instances.
2. The devices that a rule cannot read yet: an X line with no definition, and
   the nodes of a line of another letter (`docs/KNOWN_ISSUES.md`, "The
   circuit").
3. The rules, with the ratings of the models as their input.
