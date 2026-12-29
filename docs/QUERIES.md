# The queries

The query engine (`src/query/`) parses a deck once and answers small questions
about it, in JSON. This file says what the questions are, how to read an answer,
and what the limits are. The README says how to install the Python module, and
`mcp_server/README.md` has the tools of the MCP server.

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
