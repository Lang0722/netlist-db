# The queries

The query engine (`src/query/`) parses a deck once and answers small questions
about it, in JSON. This file says what the questions are, how to read an answer,
and what the limits are. The README says how to install the Python module, and
`docs/TOOLS.md` has the tools of an agent, which are made from these questions.

## What it answers

- Which subcircuits the deck defines, and how many instances each one has
  in the expanded hierarchy (`list_subckts`, `subckt_info`, `instances_of`).
- What is inside a subcircuit: ports, defaults, `.param` lines, devices by
  type, the subcircuits it calls (`subckt_info`), and its original text,
  from `.subckt` to `.ends` (`subckt_text`).
- The value of a parameter or of an element parameter, through the
  hierarchy, with the chain of definitions that gave it (`resolve_param`,
  `resolve_element`).
- The devices of the expanded circuit, one by one, with their full net names,
  their model and their values as numbers (`devices`): the input of a graph or
  of a check. A transistor of a PDK that is not on disk is a device too.
- What the deck simulates: its `.op`, `.dc`, `.ac` and `.tran` lines with
  their numbers computed, the points of each sweep, and the temperatures.
  What it prints and measures: its `.print`, `.probe` and `.meas` lines
  (`analyses`).
- The `.model` card that an element uses and the values of the card's
  parameters (`resolve_model`). For a MOSFET the card is the bin that HSPICE
  chooses from its L, W and NF, as `spice_models` chooses it. The parameters
  are evaluated where the card is defined: a card inside a PDK wrapper
  subckt (`nch_mac`) gets the parameters of that instance, and of the corner
  that the `.lib` line (or `lib_override`) picks.
- Which pins are on a net, and where the net goes through ports
  (`net_info`, `trace_net`). The nodes that a `.connect` statement joins
  are one net, named by the node that HSPICE keeps; `subckt_info` and
  `summary` list the `.connect` statements, and `element_info` gives the
  net that HSPICE uses for a pin on a node that `.connect` replaces.
- Where a signal comes from, what follows it, and the way between two nets,
  through transistors, gates and registers (`trace_signal`; "Following a
  signal" below).
- What is on a net, also on a supply with millions of pins: how many by the
  kind of device, by cell and by block (`net_summary`; "What is on a net").
- What is in an instance: its ports with what they do, and its lines with
  their nets, where a bus or an array is one row (`level_info`; "What is in a
  block").
- Which devices are on a net, or between two nets, through all levels of the
  hierarchy (`devices` with `nets`; "The devices on a net").
- DSPF parasitic files: included as netlist text, or given with
  `.option sim_dspf`. Parasitic R and C are not devices. A DSPF net is one
  logical net, with its parasitic sums. DSPF names can be paths, with the
  file's `*|DIVIDER` between the levels and its `*|DELIMITER` before a pin
  (`*|NET XB0/mid`, `*|I (XB0/XI0/MN1:G XB0/XI0/MN1 G …)`). With
  `.option sim_dspf`, a `*|NET` path below the scope gives parasitics to
  that net of that instance (`net_info("xtop.xb0", "mid")`), a net asked
  below the level where the file names it gets the block of the net that
  the ports join it to (`net_info("xtop.xb0.xi0", "a")` for `*|NET IN`),
  and the answer names the block (`dspf_net`, `dspf_scope`). The `*|I`
  records are matched to devices and terminals; the names that do not fit
  are reported by reason (`dspf_path_instance_missing`,
  `dspf_path_net_missing`, `dspf_device_missing`, `dspf_pin_unknown`). A
  `*|I` record whose path names no element stops the expansion of its
  block, as in HSPICE: the net gets only the total capacitance of the
  `*|NET` line (`nets_not_expanded` in `summary`). In
  a DSPF included as the netlist of a subckt, the paths of the hierarchy
  it was extracted from answer too: `element_info("xtop.xb0.xi0.mn1")`
  is the device `MXB0/XI0/MN1` of `xtop`, and `net_info("xtop.xb0", "mid")`
  its net `XB0/mid`, each with a caveat; a path that resolves as written
  is read as written. A DSPF is read as a stream, a `*|NET` block at a
  time: the load keeps the totals of each block, not its parasitic lines,
  and an answer that needs them (the physical view of a net, a parasitic
  element by name, the text of the definition) reads them again from the
  file.

The expected behavior comes from runs of HSPICE P-2019.06: `docs/HSPICE.md`
has each finding with its deck.

## How to read the answers

- An instance path is the lowercase instance names, joined by `.`
  (`x1.xinv.m3`). `""` is the top level. HSPICE finds an `X` line's subckt
  along the instance path, so one `X` line can call different nested
  definitions in different instances.
- `net_info` and `trace_net` also take an HSPICE full node name, such as
  `x1.xm1.n1` from a listing or a waveform, as the net, with the scope
  path `""`. When the scope has no net with that name, the name is read as
  an instance path, a `.`, and a net of that instance. A net name can hold
  a `.`, so each `.` is tried, the last one first: HSPICE finds `x1.n.1`
  as the net `n.1` of `x1` (deck `node_dotted_in_subckt`).
- Parameters follow `.option parhier`. The default is `global`: a top-level
  `.param` wins over an `X`-line override or a subckt default. With
  `parhier=local`, the definition nearest the element wins.
- `caveats` says what makes an answer less certain: an `X` line with no
  visible definition, a deck that HSPICE rejects, a value from an `.alter`
  block (answers describe the first run), a total that is a lower bound.
  Read them.
- `diagnostics` lists the problems of the load. An `error` diagnostic is
  usually a form that HSPICE rejects.
- `analyses` gives the loops of a line from the inner one to the outer one.
  The `changes` of a loop name what it changes. `first` and `last` have one
  value for each of them, and `rows` has every point of a `.data` block or
  of a `poi` list. The values that the other answers give are those of the
  deck, which are the `.op` values: a value that a sweep changes has a
  caveat.
- `outputs` and `measures` of `analyses` have what HSPICE reads: the analysis
  of a line, its variables with each parameter as a number, and the numbers of
  a measure. The result of another measure stays a text, `m1*2`, and
  `rise=last` is -1. A node or an element that the deck does not have is not
  there. It is a caveat, and a warning `output_values` of `diagnostics`.

## Rows that stand for many

`trace_signal`, `net_summary` and `level_info` stay short on a large netlist,
because three or more things that differ only in the numbers of their names
are one row. A number that changes is a letter in the row, and `for` gives its
values. The 16 cells of a small memory in `level_info`:

```json
{"name": "xc{i}_{j}", "cell": "bit", "in": {"wl": "wl[{i}]"},
 "inout": {"bl": "bl[{j}]", "blb": "blb[{j}]"},
 "for": "i=0..3, j=0..3", "count": 16}
```

One of them is `xc2_1`, with `wl[2]`, `bl[1]` and `blb[1]`.

- A number can be computed from the letters: `n{i+1}`, `w{8*i+j}`. `{i:02}`
  has two digits or more: `03`.
- The values are a range or a list: `i=0..3,7,9`. `i=0..30..2` has every
  second number.
- A name alone has the values in it: `x{0..31}.q` stands for 32 pins.
- In two names that belong together, as a pin and its net, the numbers go
  together one by one: `"d[{0..3}]": "in[{7..4}]"` has `in[7]` at `d[0]` and
  `in[4]` at `d[3]`.

Nothing is lost by it: the rows written out are the steps or the lines again.
`count` says how many are in a row, `all_steps` and `all_lines` how many there
are.

## Following a signal

A netlist says which pins are on a net. It does not say which of them drives
the net, so a search by names ends at the next gate. `trace_signal` reads it
from the transistors, as an engineer reads a schematic, and goes on from
there:

- `back`, the default: what decides the voltage of the net, then what decides
  that, and so on.
- `forward`: what follows the net.
- `to` another net: the shortest way between the two. The answer tells it from
  its start to its end, whichever of the two nets that is. A way without a
  register comes before one through registers. `inverts` says whether the last
  net goes down when the first one goes up.

Back from `wl[2]` of `tests/decks/signals.sp`:

| `step` | `net` | `by` | `from` | |
|---|---|---|---|---|
| 1 | `wl[2]` | `xl1.xf2`, pin `q` of `ff` | `d=xl1.n[2]`, `ck=xl1.cki` | register |
| 2 | `xl1.n[2]` | `xl1.xn2`, pin `y` of `nd2` | `a=w[2]`, `b=en` | inverts |
| 2 | `xl1.cki` | `xl1.xb2`, pin `y` of `inv` | `a=xl1.ckb` | inverts |
| 3 | `w[2]` | `xl0.xf2`, pin `q` of `ff` | `d=xl0.n[2]`, `ck=xl0.cki` | register |
| 3 | `xl1.ckb` | `xl1.xb1`, pin `y` of `inv` | `a=ck` | inverts |

`ends` has the register `xl0.xf2.q` and the sources `ven` and `vck`.

**A step** is a net with what drives it.

- A cell of at most 200 transistors is one step: a gate, a flip-flop, an
  op-amp. `by` is the instance, `cell` its subckt, `pin` the port on the net,
  and `from` has the ports that this one follows. The engine finds these from
  the transistors of the cell, once for all its instances.
- The trace goes into a larger cell, and into the instances that the question
  is about: that of `scope_path`, and those that the nets are in. So
  `trace_signal("xl1.xf2", "q")` shows what is in that flip-flop. It also goes
  into a cell that makes a supply, such as a regulator.
- There, `through` says what the step is made of: `transistors` (a gate or an
  amplifier), `pass transistor` (a switch to another net), `resistor`,
  `resistors` (a divider), `capacitor`, `diode`, `voltage source` or
  `controlled source`. `by` is the instance that they are in, and `from` names
  their pins: `m3.g`.
- `register`: the net follows `from` only through a state, as the output of a
  latch, a flip-flop or a memory cell does. `holds` has the other nets with
  this state, where it is not inside of one cell.
- `inverts`: the net goes down when those of `from` go up.

Resistors and voltage sources between two nets do not count in `step`. The
trace stops after 20 steps, or after `depth`; between two nets it goes as far as
it takes. It goes through the register where it starts and ends at the next
ones; with `registers="through"` it goes through them all.

**An end** (`ends`) says why the trace does not go on there:

| `end` | |
|---|---|
| `register` | its output, or forward its input |
| `source` | a V, I or P line |
| `port` | a port of the subckt that the deck was loaded with as its `top` |
| `supply` | the signal switches or controls this supply; what the supply feeds is not followed |
| `undriven` | nothing in the netlist gives the net a voltage: an input, or a wrong name |
| `constant` | its gates are on supplies, as in a tie cell |
| `inside` | the signal goes into a cell, and no pin of the cell follows it |
| `unread` | nothing reads the net |
| `unknown` | an X line whose subckt the deck does not have, or a T, W, S line |
| `depth` | the trace was not to go further |

### What drives a net

The engine looks at connections, and never at sizes or voltages:

- **Supplies.** A supply has a name with `vdd`, `vcc`, `vpwr`, `vpp`, `vbat` or
  `pwr`, or `gnd`, `vss` or `vee` (not `vdd_ok` or `en_vddio`: these are
  signals), or it is the net of a source with the sources of transistors on
  it, or the net where the sources of many gates meet. The cells below get it
  through their ports. A trace back from a supply finds what makes it: a
  source, a regulator, a power switch, a charge pump. Forward from a supply is
  no question for `trace_signal`, since that is each gate of the chip:
  `net_summary` says what is on it.
- **Gates and amplifiers.** A net from which transistors lead to a power supply
  and to a ground follows the gates of these transistors.
- **Switches.** Through a transistor whose other side is no supply, a net
  follows the net there when something else drives that one. So a transmission
  gate has a direction although its two sides are alike. Two switches that a
  decoder, or a clock with its inverse, never turns on together make no way
  through both.
- **States.** Two gates in a loop, also with a transmission gate between them,
  hold a state: it is a register. A latch does not drive its own input, and the
  second latch of a flip-flop does not drive the first. Where the connections
  do not tell the way, as at the bit lines of a memory cell, the answer has
  both.
- **Loads.** A resistor to a supply, or a transistor with its gate on the net
  itself, decides a net only when nothing else does. So an input with a
  pull-down is still an input.
- **Dividers.** The taps of a string of resistors follow its two ends, and not
  the switches that take a voltage from them.
- **Capacitors.** A net that can float (only switches, loads and capacitors are
  on it) follows the other side of its capacitors, as in a sampling stage or a
  charge pump. Coupling capacitors of wires do not count.
- **Inputs.** A net that gates read and nothing drives is an input, and an end
  of the kind `undriven`. This is also what a slip in a net name looks like.

### The devices of a PDK

In a PDK a transistor is often a cell, `X1 d g s b nch_mac w=1u l=28n`. The
designer has placed a transistor, so these queries have one there, and not a
block with something in it. The same holds for its resistors, capacitors,
inductors, diodes and bipolar transistors. One rule (`src/signal/kinds.h`)
decides it for these queries, for the tools of an agent and for the drawing of
the Circuit Workbench:

- **The deck does not have the cell**, or its text is encrypted: the name tells
  it. `nmos`, `pfet`, `nch_mac`, `pmos_lvt` and `npn` are transistors, `cap`,
  `mom`, `mim` and `nvar` capacitors, `res`, `rppoly` and `rm1` resistors, `dio`
  and `dnw` diodes, `ind` and `spiral` inductors. A word that only starts like
  one of them (`capture_ff`, `reset`) is none. A name that other cells can have
  too (`n18`, `io_p`) needs the size of a transistor on the line, and four pins.
  `caveats` lists the names that were read so.
- **The cell has one MOSFET in it**: it is this transistor if the cell has a
  sign that those of a designer do not have. That is the size of a transistor
  (`w` and `l`, `nf` or `nfin`) on one of its X lines or as its defaults, the
  ports `d g s b`, a model or encrypted text in it, a place in a section of a
  `.lib` file, or the name of a transistor. With anything beside the MOSFET, such
  as its parasitics, it needs two of them. Several MOSFETs are one transistor
  only in a cell of a PDK.
- **The cell has the name of another device**: it is this device, unless its
  inside shows that a designer has drawn it. That is another block in it, a
  MOSFET or two bipolar transistors, and for a resistor, an inductor or a diode
  a part that leads to a third port. So `.subckt res_divider top mid bot` is a
  block.
- **Any other cell is a block**, also one that has a single transistor in it
  (`.subckt switch a b en vss`) or a single resistor.

The card of its model tells whether a transistor is N or P. Without the card its
name does, else the supplies that the bulks with this model are on.

### Netlists after the layout

The resistors of an extraction cut a net into many pieces. The queries about
signals join them again, so that a trace is the one of the schematic:

- A 0 V source is a wire, but not one that a `.dc` or another loop sweeps. So
  are the resistors below 1 kOhm of a cell that has at least 8 of them without
  a model, most with a value of their own. The capacitors without a model in
  that cell are then those of the wires, and no signal passes them. An engineer
  draws round values, or equal ones, so a resistor ladder or a capacitor array
  of a schematic is no wire. An extraction of capacitors alone is found by
  their number and values too. `caveats` says how many were read so.
- Calibre can write a subckt for the wires of each net (`PM_top%out`). Such a
  cell with nothing but resistors and capacitors is the wires of a net.
- A net has the name of a port, or of a node with a plain name, among its
  pieces. Else it has the name inside of those of its pieces: `out` of
  `N_out_M1_d`, as Calibre writes them. These queries take the name of the net
  and the name of a piece. `net_summary` lists the pieces.
- A `*|NET` block of an included DSPF is a net, as in `net_info`.

### What a trace does not see

- It has no sizes: of two drivers on one net it does not say which one is
  stronger.
- No signal goes through the coupled inductors of a K line. An F or H line
  follows the nets of the source whose current controls it; a current into the
  ground is not followed.
- The control voltage of a varactor ends as `unread`, since the capacitor
  passes no constant voltage.
- The two sides of a switch stay `inout` where nothing in the cell tells the
  way, as in a switched capacitor. A comparator with a positive feedback loop
  at its outputs is a `register`.
- Capacitors drawn with values of four digits or more can be taken for those of
  wires, where a cell has at least 8 of them and half as many as transistors.
- One question looks at most at 50 million pins, and a trace has at most
  200,000 steps. `truncated` is then `true`.

## What is on a net

`net_summary(scope_path, net)` counts the pins of devices on a net, in the
instance `scope_path` and below it, through all ports:

- `pins`: how many. `outside`: how many more the net has above the instance,
  where a subckt of a PDK around one device counts as the device.
- `devices`: the same by kind, model and pin, with the first of each:
  `{"kind": "mosfet", "model": "pch", "pin": "s", "count": 115, "first":
  "xl0.xb1.mp"}`.
- `cells`: the small cells on the net, those that are one step of a trace.
  `drives` marks the pins that are outputs, so here are the gates that drive a
  signal and the number of its loads.
- `parts`: how the pins are spread over the lines of the instance, or of the
  deepest block that has all of them (`level` says which one), the most pins
  first. To look into a part, ask again with it as `scope_path`.
- `supply`: `power` or `ground` for a supply. `names`: the other names of the
  net. `wires`: the resistors of an extraction that are its wires, which are in
  no other number. (Another resistor with both ends on the net is a device with
  two pins there, as a dummy is.)

The net is that of a trace: what is behind a 0 V source is on it, too. The tool
`circuit_net` ends at such a source (`TOOLS.md`).

The pins are those of lines: one with `m=4` counts once, as in `net_info`.
`net_info` is still the query for one level of the hierarchy as written, and
for the parasitics of a DSPF.

## What is in a block

`level_info(path)` shows one level: the instance `path`, or the top with `""`.

- `ports`: the ports with the nets outside, by what they do: `in`, `out`,
  `inout`, `supply` or `unused`. The netlist does not say it; it is read from
  the transistors in the cell, by the rules above.
- `kinds`: what the level is made of, the cells with the most transistors
  first.
- `lines`: each instance with its nets, its ports grouped in the same way, and
  each device with its nets and sizes. Buses and arrays are one row, and the
  blocks with the most transistors come first.
- `nets`, `transistors`: how many nets the level has of its own, and how many
  transistors are in it and below. `wire_resistors` and `wire_capacitors` were
  left out of `lines`: they are wires of an extraction.

A chip is understood from the top down with it: ask for `""`, then for the path
of a row.

## The devices on a net

`devices(path, kind, nets=[...])` gives only the devices that are on all of the
nets. A net is the real one: through the ports of the hierarchy, whatever its
name is in a cell, and joined where a wire joins it.

- `nets=["bias"]`: each device with a pin on `bias`. `pins` of a row says
  which.
- `nets=["g=bias"]`: those with their gate there. The pins are `d g s b` of a
  MOSFET, `c b e s` of a bipolar transistor, `p n` of a diode, `1 2` of a
  resistor, a capacitor or a source, and `n1 n2 ...` of an X line whose subckt
  the deck does not have.
- `nets=["out", "vdd"]`: those between two nets.

The nets are those of the instance `path`, and the devices those in it and
below it. A subckt of a PDK around one device counts as the device.

## Limits

- `resolve_model` gives the values written on a model card. It does not
  compute the values that the simulator derives from them: the `l…`, `w…`
  and `p…` terms of a binned model with Leff and Weff, the temperature, and
  the defaults of the parameters that the card does not set. A card's
  parameters are evaluated where the card is defined. HSPICE was measured
  to do so for the limits of a bin (with one known gap,
  the header of `src/models/selector.h`) and for the other card parameters.
- The nets of a definition with an element line whose nodes a load error
  hides (for example `X1 a {b} inv`) are marked `connectivity_incomplete`.
- A value that is a word (`nodemap=i1o1` of a W line, `modeltype=rlgc` of a
  card) has no number: `unresolved` says so, and the chain has the text.
- An element line with an error in its values (for example `R1 a b 1k foo`)
  is in the answers with its nodes. HSPICE rejects the deck, and each answer
  about the line says so. A value after the error can be missing.
- Verilog-A modules (`.hdl`) and encrypted text are not read. Encrypted are the
  lines below a `.prot freelib` line (or `custom`, `ddl1`, `ddl2`), up to
  `.unprot` or, where that line is encrypted too, up to the next command; and
  whole files that are no text. In a deck with a module or with encrypted text,
  an `X` line that calls a name with no visible subckt gets a Warning, not an
  Error, since the subckt can be there. Encrypted text can also define a
  parameter, a function or a model: with it, a missing name of these is a
  Warning too. What is in a plain `.prot` region is read: HSPICE only leaves it
  out of its listing.
- HSPICE joins the nets that have one full name into one node: a
  top-level net written `x1.n` is the net `n` of instance `x1` (decks
  `node_dotted_collision`, `node_dotted_two_splits_a`). The circuit joins
  them, and the queries keep them apart. `net_info` and `trace_net` give a
  caveat that names the other net when the full name of their net has another
  reading.
- The DSPF scanner reads lines: a `*|` record or a parasitic value on a `+`
  line is not read, nor a value that is an expression (the sum of the
  values is then `null`, with a caveat). A line, or a run of lines that
  `\` joins, longer than 64 MiB is a read error of the file.
  An R or C line after a `*|NET` block that touches no node of the block is
  a device (Warning `dspf_device_in_block`).
- A DSPF costs memory for its blocks, its `*|I` records and its devices, not
  for its parasitic lines: the load reads the file twice as a stream and
  keeps one entry per `*|NET` block. A block larger than 256 MiB is not
  held: its R and C lines are counted as parasitics without the check that
  they connect to the net, and its `*|P`, `*|I` and `*|S` records past that
  size are counted and not read (Warning `dspf_block_too_large`, and a
  caveat on its parasitics).
- What needs the parasitic lines reads the blocks of the definition again
  from the file: the physical view of a net (every block, since a coupling
  capacitor of another block can be on its nodes), a node or a parasitic
  element that only the parasitic lines name, the close names of a "not
  found" answer, and the text of a definition (`subckt_text`, from the
  nearest block). On a file of 305 MB these take 1-3 s. A parasitic element
  found once is found again at once, and a name that named none is not
  looked for again.
- When the file changed since the load (its size or modification time),
  these answers fail with the error `source_changed` instead of answering
  from another file, and with `source_unreadable` when it cannot be read.
  The lines of a block too large to hold give `over_limit`, as do more than
  2^20 parasitic elements read again. The answers from what the load kept
  (totals, logical nets, diagnostics) still come. A file that changes while
  the load reads it is a read error: an included file is not read, and a
  `.option sim_dspf` file gives the Warning `dspf_read_failed`.
- A DSPF in a `.lib` section, and a compressed file, are read as plain
  netlist text.
- DSPF names that are paths: the tool does as HSPICE P-2019.06
  (`docs/HSPICE.md`, "DSPF"). A `.option sim_dspf` scope is an instance first
  (`top` also names `xtop`), else a subckt, whose every instance gets the
  blocks. What no deck asks stays a choice: a `*|NET` path that is also a
  net of the scope as written, the climb to a block above through ground
  or a `.global` name, and an instance of a subckt below the scope that is
  also used elsewhere (it has parasitics only under the scope). StarRC's
  own naming rules were not read.
- `.connect` follows HSPICE runs (the decks `connect*`): a joined net keeps the
  first node of its first statement, also when that node is ground or a
  `.global` name; a
  statement that replaces ground, or that joins two ports of one subckt,
  is an Error; a name that no element line or port of its level uses
  joins nothing (a Warning); a statement of an `.if` branch that HSPICE
  does not take joins nothing; `.co` to `.connect` are its short forms.
  The tool evaluates the condition of such a branch only at the top
  level, or when it names no parameter: else it joins the nodes with a
  caveat. A `.connect` of an `.alter` block is not applied (answers
  describe the first run). `docs/HSPICE.md` has the findings ("Nodes and
  nets") and the choices that remain ("Choices not probed").
- A conditional value without quotes follows HSPICE P-2019.06 on `.param`,
  `.subckt`, `X`, R and `M` lines (the decks `ut*`): `.param y=a>b?10:20` is
  the whole expression, and a space before an operator
  (`.param y = a > b ? 10 : 20`) is the Error `trailing_text`. `.option`,
  `.model` and the other element lines follow the same rules by choice:
  `docs/HSPICE.md`, "Choices not probed".
- A `.param` item with a name and no value (`.param a`, `.param a=`, `a`
  of `.param b=2k a= c=3k`) is skipped with the Warning `param_no_value`,
  and the other items of its statement are read. HSPICE rejects such a
  deck with a syntax error, and the warning says so. Reading on is the
  owner's choice (`docs/HSPICE.md`, "Differences that stay"; the decks
  `pn_*`).
- The queries and the circuit have one set of checks: `diagnostics` shows
  what the elaborator found in the hierarchy. Each deck of `tests/hspice/` that
  HSPICE rejects has an Error, but for the known differences. HSPICE does not
  check a definition that no instance path reaches, so what is wrong there is a
  Warning.
