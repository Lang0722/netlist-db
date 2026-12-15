# netlist-db

[![build](https://github.com/zao111222333/netlist-db/actions/workflows/build.yml/badge.svg)](https://github.com/zao111222333/netlist-db/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/License-MIT-blue.svg)](https://opensource.org/licenses/MIT)
[![netlist-db](https://shields.io/crates/v/netlist-db.svg?style=flat-square&label=crates.io)](https://crates.io/crates/netlist-db)
[![Docs](https://docs.rs/netlist-db/badge.svg)](https://docs.rs/netlist-db)
[![codecov](https://codecov.io/github/zao111222333/netlist-db/graph/badge.svg)](https://codecov.io/github/zao111222333/netlist-db)

Concurrent/Parallel SPICE (HSPICE) parser.

## Features
+ Concurrent/Parallel parse multi SPICE files (`.inc` and `.lib`) command
+ Use span to store string, avoid small allocations
+ Units system
+ Circular definition detection
+ HSPICE expressions and parameters, evaluated through the subckt hierarchy (`eval`)
+ Conditional values without quotes after `key=`: `.param x=a>b?1:2`, `.param y = a>b?10:20` (as HSPICE, no space inside the value: `.param y = a > b ? 10 : 20` is an error)
+ HSPICE's model selector: the model bin (`nch.1`, `nch.2`, ...) each MOSFET uses (`models`)
+ Static circuit checks on the topology and the supply voltages (`netlist-check`, see "Circuit checks")

## Model selection
For a binned model library, HSPICE chooses for each MOSFET the first bin
`name.suffix`, in netlist order, whose ranges hold its length and width
(`LMIN <= L < LMAX`, `WMIN <= W/NF < WMAX`). `AST::mosfet_models` gives every MOSFET of the circuit
with its instance path, its L and W (with `.param`, subckt and instance
parameters resolved) and the model chosen for it, or why none could be:

``` rust
let (ast, _) = files.build(parsed);
for m in ast.mosfet_models() {
    match &m.selection {
        Ok(s) => println!("{} {} L={:e} W={:e} -> {}", m.path, m.mname, s.l, s.w, s.model.name),
        Err(e) => println!("{} {}: {e}", m.path, m.mname),
    }
}
```

`AST::mosfet_models_of` does the same for one subckt (e.g. a library cell),
and `AST::select_model` for a given model name, L and W.

These rules were measured on HSPICE P-2019.06 (`scripts/hspice_kit`).

Parameters: a subckt instance has its `.subckt` defaults, its `.param`
statements (which replace a default of the same name) and the values passed
on its line (used over both, and computed in the new instance). A name is
resolved from the closest level that has it with `.option parhier=local`, or
from the level closest to the top with the default `parhier=global`, also
over a value passed below it. A text that reads its own name reads that name
at the level above; a value passed whose text leads back to it through other
names is computed, as a whole, at the level above.

The last `.option parhier` of the deck decides, wherever it is, also in an
included file or a `.lib` section, but not inside a subckt. A netlist that a
`parhier=local` testbench includes has no such line: give `model_select` one
more file that holds it (`model_select netlist.sp local.sp`). It notes on
stderr when it finds none.

Models: at each level of the MOSFET's instance path, from its own up to the
top, the model of that name, else the first bin that holds L and W; a bin that
does not hold them hides nothing. A model or subckt defined in the subckt of
an instance above is seen, so one line can use different models on different
paths. A bin must set its four limits. The ranges of a bin are evaluated where
the model is defined. `W/NF` is compared unless `WNFLAG=0` on the instance or,
without one, `.option wnflag=0`; a `WNFLAG` in a model is ignored. A value at
most 2e-15 (relative) below a limit counts as on it. L and W may also be the
first two values after the model name.

Known gaps (`scripts/hspice_kit/README.md`): HSPICE evaluates the ranges of a
bin in the instance of the first MOSFET that looks at it, which matters only
if a level below the model binds, differently, a name those ranges read (so
for at most one MOSFET per bin, and for none if the ranges are numbers); and
the creation-order rules of `.param` functions.

A hierarchical netlist can hold far more transistors than fit in a list (a
30 MB netlist can flatten to hundreds of millions). `AST::for_each_mosfet_model`
gives them one by one without keeping them, and `AST::model_usage` counts
how many use each model (and how many have no model, with an example path)
without visiting each one: a subckt instance is evaluated once for the
parameters its contents read, and its counts are reused for every instance
that sees the same values.

``` rust
let usage = ast.model_usage();
for (model, n) in &usage.models {
    println!("{} {n}", model.name);
}
for (e, n, example) in &usage.errors {
    println!("{e}: {n} MOSFETs, e.g. {example}");
}
```

From the command line (`--summary` for the counts, `--subckt NAME` for one
subckt):

``` shell
cargo run --release --example model_select -- deck.sp
cargo run --release --example model_select -- --summary deck.sp
```

Rows go to stdout. Errors and warnings go to stderr, with their file and line.
The exit status is 1 when the netlist has an error or a MOSFET has no model. The
rows are then those that could be read, so a count can be too low.

## Example
Download the [releases/latest/examples.zip](https://github.com/zao111222333/netlist-db/releases/latest/download/examples.zip), then
``` shell
cd examples_x86_64-unknown-linux-musl
./parser_multi tests/top.sp
```

Or you can compile & run this example by

``` shell
cargo run --example parser_multi --release -- tests/top.sp
```
<details>
<summary>The output should be</summary>

`tests/top.sp` has errors on purpose: an include file that does not exist,
a circular include and a `.lib` section that does not exist. So the exit
status is 1. Here the `INFO` line for each file that is loaded is left out.
The times change from run to run.

``` text
ERROR [netlist_db::err] 
File "tests/top.sp", line 5
.inc 'inc/inc0.sp'
                  <-
Error: No such file or directory (os error 2)

ERROR [netlist_db::err] 
File "tests/inc/../cycle_ref1.sp", line 2
.inc 'cycle_ref0.sp'
                    <-
CircularDefinition: Detect circular definition in File "tests/inc/../cycle_ref0.sp", line 2
   File "tests/top.sp", line 6
     ↓
   File "tests/inc/inc2.sp", line 2
     ↓
   File "tests/inc/../lib.sp", line 3, section pre_layout
     ↓
 * File "tests/inc/../cycle_ref0.sp", line 2
     ↓
   File "tests/inc/../cycle_ref1.sp", line 2
     ↓
 * File "tests/inc/../cycle_ref0.sp", line 2

WARN  [netlist_db::err] 
File "tests/inc/../lib.sp", line 7
.params flag=1
       <-
Warning: Unknown command `params`, kept as-is

ERROR [netlist_db::err] 
File "tests/top.sp", line 8
.lib 'lib.sp' tt
                <-
Error: Can NOT find section `tt` in file "tests/lib.sp"

======= AST ===========

.SUBCKT DEMO A1 A2 var1=1.0000000e0 var2=2.0000000e0
.OPTION 
+ gmindc=1.0000000e-14 scale=9.0000000e-1
.PARAM 
+ prelayout=1.0000000e0 flag_cc=1.0000000e0
X0.CCC net8 net23 VSS VPW NHVT11LL_CKT W=1.3500000e-7 L=4.0000000e-8
.params flag=1
.ENDS DEMO
.SUBCKT UNITS A
.PARAM 
+ tera=1.0000000e12 giga=1.0000000e9 mega=1.0000000e6 kilo=1.0000000e3
+ mil=2.5400000e-5 micro=1.0000000e-6 nano=1.0000000e-9 pico=1.0000000e-12
+ femto=1.0000000e-15 atto=1.0000000e-18 db0=1.0000000e0 db20=1.0000000e1
+ db40=1.0000000e2 min=6.0000000e1 hr=3.6000000e3 day=8.6400000e4
+ yr=3.1536000e7
.ENDS UNITS
X0.BBB net8 net23 VSS VPW NHVT11LL_CKT W=1.3500000e-7 L=4.0000000e-8
X0.AAA net8 net23 VSS VPW NHVT11LL_CKT W=1.3500000e-7 L=4.0000000e-8
======= stats =========
parse: 3.149916ms
build: 132.542µs
print: 106.25µs
=======================
```
</details>

## Language server (VS Code)

`lsp/` is a language server on the same parser, and `editors/vscode/` the
VS Code extension that starts it. It makes a raw netlist readable in the
editor: an outline of the subckts and what they hold, folding of
`.subckt`, `.if`, `.lib`, `.data` and `.alter` blocks and of statements
with `+` lines, go to definition (the subckt of an `X` line, the port that
a node of an `X` line connects, a `.model`, a `.param`, the file of an
`.include` or `.lib` line), find references (for a node, the places of
its net through the cells below), the tree of a net through the cells,
the call tree of the cells
(what a subckt instantiates, and what instantiates it), the name of the
port before each node of an `X` line, marks on every place that names
what the cursor is on, hover, and the parser's
errors as diagnostics with the wrong word underlined. Definitions are
found through includes, in files that are not open. Over a parameter or
an element the hover gives its values in each instance, as `netlist-query`
computes them for the text in the editor, and a value written as an
expression shows what it evaluates to after it.

```
cargo build --release -p netlist-lsp     # target/release/netlist-lsp
```

`editors/vscode/README.md` says how to build and install the extension,
and what the server does not do yet. Any editor that speaks the language
server protocol can start `netlist-lsp` (standard input and output).

VS Code gives its extensions no file of more than 50 MB. For such a
netlist the extension offers a copy in parts that the editor takes, which
`netlist-lsp split big.sp` writes beside the file: `big.split.001.sp`,
`big.split.002.sp`, ... and `big.split.sp`, which includes them in their
order and is the same deck. The file itself is only read.

## LLM query tool

A real netlist is too large for the context of an LLM. The crate
`netlist-query` (`query/`) parses an HSPICE deck once and answers small
questions about it, in JSON:

- Which subcircuits the deck defines, and how many instances each one has
  in the expanded hierarchy (`list_subckts`, `subckt_info`, `instances_of`).
- What is inside a subcircuit: ports, defaults, `.param` lines, devices by
  type, the subcircuits it calls (`subckt_info`), and its original text,
  from `.subckt` to `.ends` (`subckt_text`).
- The value of a parameter or of an element parameter, through the
  hierarchy, with the chain of definitions that gave it (`resolve_param`,
  `resolve_element`).
- The `.model` card that an element uses and the values of the card's
  parameters (`resolve_model`). For a MOSFET the card is the bin that HSPICE
  chooses from its L, W and NF, as `model_select` chooses it. The parameters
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

The same queries are available in Rust (`netlist_query::Netlist`), in Python
(`pybind/`, module `netlist_db`) and as an MCP server (`mcp_server/`). The
expected behavior comes from HSPICE P-2019.06 runs: `golden/cases` holds the
decks and listings, and `golden/NOTES.md` records each finding.

### Install

```sh
python3 -m venv .venv
.venv/bin/pip install maturin pytest "mcp>=2,<3"
(cd pybind && ../.venv/bin/maturin develop --release)
.venv/bin/pip install -e mcp_server
```

### Python

```python
import netlist_db

# a golden deck: `x1` calls `parvspar`; `whowins` is 4 at the top level,
# 3 on the X line, 1 and 5 in the subckt
net = netlist_db.load("golden/cases/parhier_global/deck.sp")  # OSError if unreadable
print(net.summary()["expanded_devices"])        # {'resistor': 1, 'vsource': 1}
for row in net.list_subckts(sort="copies", limit=5)["items"]:
    print(row["name"], row["copies"])           # parvspar 1
print(net.resolve_param("x1", "whowins")["value"])  # 4.0 (parhier=global)
pins = net.net_info("x1", "a")       # {"total": ..., "connections": {"items": [...], "next_cursor": ...}}
err = net.subckt_info("nosuch")      # {"error": {"kind": "not_found", "message": ..., "suggestions": [...]}}

# a MOSFET in a PDK wrapper subckt: its bin, and the values of the card
card = netlist_db.load("top.sp").resolve_model("xamp.x1.m0", names=["vth0", "tox"])
card["card"]["name"], card["card"]["scope"]    # ('nch.1', 'xamp.x1')
card["params"]["items"][0]["value"]            # vth0, with this instance's L and the corner's shift
```

A query that fails gives a `dict` with the key `error`, so use
`answer.get("value")` when a name can be missing.

The crate and the Python module give whole answers. The lists that can
have very many items (the subcircuits, the element lines of a subcircuit,
the instances, the pins on a net, the diagnostics) come in pages, and a
page holds as many items as its `limit` asks for. Every other list of an
answer (ports, pins, `.param` lines, overrides, the steps of a chain,
caveats) holds all its items.

### MCP

```sh
claude mcp add netlist-db -- /path/to/netlist-db/.venv/bin/python -m netlist_mcp
```

Other clients start the same command on stdio. `load_netlist` returns a
handle, and the other tools take it first.

An LLM has little room, so the MCP server, and only it, shortens a long
list of an answer; its tool `more` then gives the rest, to the last item
(see `mcp_server/README.md`).

### How to read the answers

- An instance path is the lowercase instance names, joined by `.`
  (`x1.xinv.m3`). `""` is the top level. HSPICE finds an `X` line's subckt
  along the instance path, so one `X` line can call different nested
  definitions in different instances.
- `net_info` and `trace_net` also take an HSPICE full node name, such as
  `x1.xm1.n1` from a listing or a waveform, as the net, with the scope
  path `""`. When the scope has no net with that name, the name is read as
  an instance path, a `.`, and a net of that instance. A net name can hold
  a `.`, so each `.` is tried, the last one first: HSPICE finds `x1.n.1`
  as the net `n.1` of `x1` (golden `node_dotted_in_subckt`).
- Parameters follow `.option parhier`. The default is `global`: a top-level
  `.param` wins over an `X`-line override or a subckt default. With
  `parhier=local`, the definition nearest the element wins.
- `caveats` says what makes an answer less certain: an `X` line with no
  visible definition, a deck that HSPICE rejects, a value from an `.alter`
  block (answers describe the first run), a total that is a lower bound.
  Read them.
- `diagnostics` lists the problems of the load. An `error` diagnostic is
  usually a form that HSPICE rejects.

### Limits

- `resolve_model` gives the values written on a model card. It does not
  compute the values that the simulator derives from them: the `l…`, `w…`
  and `p…` terms of a binned model with Leff and Weff, the temperature, and
  the defaults of the parameters that the card does not set. A card's
  parameters are evaluated where the card is defined. HSPICE was measured
  to do so for the limits of a bin (with one known gap,
  `scripts/hspice_kit/README.md`) and for the other card parameters (the
  kit `scripts/hspice_kit/cards`).
- An element letter that the parser does not read (for example `E`, `G`,
  `B`) is counted by its letter, and its nets are marked
  `connectivity_incomplete`. So are the nets of a definition with an
  element line that a load error skipped (for example `G1 … POLY(2) …`).
- Verilog-A modules (`.hdl`) and encrypted regions (`.prot`) are not read.
  In a deck with a `.prot` region, the load checks of undefined names are
  off, and a name that only the region defines has no value. An `X` line
  that calls a subckt with no visible definition gets a Warning, not an
  Error, because the region can define it (golden `prot_subckt`).
- HSPICE joins the nets that have one full name into one node: a
  top-level net written `x1.n` is the net `n` of instance `x1` (golden
  `node_dotted_collision`, `node_dotted_two_splits_a`). The tool keeps
  them apart. `net_info` and `trace_net` give a caveat that names the
  other net when the full name of their net has another reading.
- The DSPF scanner reads lines: a `*|` record or a parasitic value on a `+`
  line is not read, nor a value that is an expression (the sum of the
  values is then `null`, with a caveat). A line, or a run of lines that
  `\` joins, longer than 64 MiB is a read error of the file.
  An R or C line after a `*|NET` block that touches no node of the block is
  a device (Warning `dspf_device_in_block`).
- A DSPF costs memory for its blocks, its `*|I` records and its devices,
  not for its parasitic lines: the load reads the file twice as a stream
  and keeps one entry per `*|NET` block. A block larger than 256 MiB is
  not held: its R and C lines are counted as parasitics without the check
  that they connect to the net, and its `*|P`, `*|I` and `*|S` records
  past that size are counted and not read (Warning
  `dspf_block_too_large`, and a caveat on its parasitics). What needs the parasitic lines reads the file
  again, a read of the blocks of the definition: the physical view of a
  net (every block, since a coupling capacitor of another block can be on
  its nodes), a node or a parasitic element that only the parasitic lines
  name, the close names of a "not found" answer, and the text of a
  definition (`subckt_text`, from the nearest block). On a file of 305 MB
  these take 1-3 s; a parasitic element found once is found again at
  once, and a name that named none is not looked for again. When the
  file changed since the load (its size or modification time) these
  answers fail with `SourceChanged` (`source_changed` in Python) instead
  of answering from another file, when it cannot be read with
  `SourceUnreadable` (`source_unreadable`); the lines of a block too large
  to hold give `OverLimit` (`over_limit`), as do more than 2^20 parasitic
  elements read again. The answers from what the load kept (totals,
  logical nets, diagnostics) still come. A file that changes while the
  load reads it is a read error (an included file is not read; a
  `.option sim_dspf` file gives Warning `dspf_read_failed`). A DSPF in a `.lib` section, and a compressed file, are read
  as plain netlist text.
- DSPF names that are paths: HSPICE P-2019.06 ran the decks of
  `scripts/hspice_kit/dspf_hier/` (`golden/NOTES.md`, Findings, DSPF), and
  the tool follows them. A `.option sim_dspf` scope is an instance first
  (`top` also names `xtop`), else a subckt, whose every instance gets the
  blocks. What no deck asks stays a choice: a `*|NET` path that is also a
  net of the scope as written, the climb to a block above through ground
  or a `.global` name, and an instance of a subckt below the scope that is
  also used elsewhere (it has parasitics only under the scope). StarRC's
  own naming rules were not read.
- `.connect` follows HSPICE runs (the decks of
  `scripts/hspice_kit/connect`): a joined net keeps the first node of its
  first statement, also when that node is ground or a `.global` name; a
  statement that replaces ground, or that joins two ports of one subckt,
  is an Error; a name that no element line or port of its level uses
  joins nothing (a Warning); a statement of an `.if` branch that HSPICE
  does not take joins nothing; `.co` to `.connect` are its short forms.
  The tool evaluates the condition of such a branch only at the top
  level, or when it names no parameter: else it joins the nodes with a
  caveat. A `.connect` of an `.alter` block is not applied (answers
  describe the first run). `golden/NOTES.md` has the findings ("Nodes and
  nets") and the choices that remain ("Choices not probed").
- A conditional value without quotes follows HSPICE P-2019.06 on `.param`,
  `.subckt`, `X`, R and `M` lines (the decks of
  `scripts/hspice_kit/unquoted_ternary/`): `.param y=a>b?10:20` is the
  whole expression, and a space before an operator
  (`.param y = a > b ? 10 : 20`) is the Error `trailing_text`. `.option`,
  `.model` and the other element lines follow the same rules by choice:
  `golden/NOTES.md`, "Choices not probed".
- A `.param` item with a name and no value (`.param a`, `.param a=`, `a`
  of `.param b=2k a= c=3k`) is skipped with the Warning `param_no_value`,
  and the other items of its statement are read. HSPICE rejects such a
  deck with a syntax error, and the warning says so. Reading on is the
  owner's choice: `golden/NOTES.md`, "Differences that stay: HSPICE stops
  and netlist-db reads a value", records it, and
  `scripts/hspice_kit/param_no_value/` holds the decks and HSPICE's
  listings.
- Some decks that HSPICE rejects load with no Error. `golden/NOTES.md`,
  "Known differences", lists them with the reason for each. A query that
  reaches such a line usually gives the reason.

### Speed and memory

`query/tests/perf.rs` (run it with `timeout 180 cargo test --release -p
netlist-query --test perf -- --ignored --test-threads=1 --nocapture`) loads
a deck of 1,000 subckts with 102 devices each, called 10 times each (10,000
instances, 1.02M expanded devices, 114,000 lines). The decks come from
`query/benches/gen_big.py`. On an Apple M1 Pro (release build):

| Measure | Result | Gate |
|---|---|---|
| Load | 0.08 s | < 1 s |
| `list_subckts` (by copies) | 0.2 ms | < 10 ms |
| `resolve_element("x5_3.m7")` | 0.5–0.6 ms | < 10 ms |
| `net_info("x5_3", "n4")` | 0.25 ms | < 10 ms |
| Peak memory, base deck | 84 MB | |
| Peak memory, one more level (10x the instances, about 10% more lines) | 97–99 MB (1.16–1.18x) | < 1.3x |
| Peak memory, two more levels (1.11M instances) vs the same lines with the groups unused (10,000 instances) | 110 MB vs 112 MB (0.99x) | < 1.1x |

The memory follows the input lines, not the expanded hierarchy: with the
same lines, 1.11M expanded instances need the same memory as 10,000. A
flat deck of 1M resistors loads in 0.5 s with 405 MB. A generated 33 MB
DSPF (100,000 nets, 400,000 parasitic R, 400,000 parasitic C, 100,000
MOSFETs) loads in 0.84 s. The same text with no `*|DSPF` line loads in
0.53 s.

The same test file has a DSPF gate: two files of `query/benches/gen_dspf.py`
with the same 50,000 nets and devices, with 8 and with 80 parasitic
elements per net (25 and 170 MB), included and back-annotated, each in a
child process. On this VM (a Linux container with 4 cores, not the M1
above) the peak memory is 96 to 105 MB and 110 MB included, 73 to 78 MB
and 84 to 86 MB back-annotated: 5 to 14 MB more for 145 MB more text (the
gate allows a quarter of the extra text; the loader that held the whole
file took 5 to 10 times it). StarRC-style files with
200,000 or 600,000 nets, a MOSFET per net, on this VM (release build; the
numbers before are those of the loader that held the whole file):

| File | Included: peak / after load / time | Back-annotated: peak / after load / time |
|---|---|---|
| 99 MB, 8 parasitics per net, before | 1,018 / 577 MB / 3.8-4.5 s | 516 / 233 MB / 1.3-1.6 s |
| 99 MB, 8 parasitics per net | 294 / 231 MB / 1.7-1.9 s | 210 / 170 MB / 1.2-1.5 s |
| 305 MB, 8 parasitics per net, before | 3,083 / 1,719 MB / 13-15 s | 1,555 / 712 MB / 4.3-6.0 s |
| 305 MB, 8 parasitics per net | 835 / 638 MB / 6.2 s | 591 / 465 MB / 4.1-4.7 s |
| 677 MB, 80 parasitics per net (200,000 nets) | 286 / 224 MB / 8.3 s | 211 / 165 MB / 6.4-6.8 s |

The memory follows the nets and devices: the 677 MB file with ten times
the parasitic lines of the 99 MB one takes the same memory.

The physical view of a large net reads its block again: the gate
`perf_physical_view_gate` asks it of a net of 200,000 parasitic elements
(a 32 MB file of `gen_dspf.py`, 300,003 pins) and allows 3 s. On this VM
it takes 0.6 s with a peak of 170 MB (it took 20 s when the lookup of each
statement searched the block from its start).

## Circuit checks

`netlist-check` (`check/`) checks a circuit from its topology and its supply
voltages, with no simulation: the static part of what a circuit checker
such as CCK does.

```sh
cargo run --release -p netlist-check -- deck.sp [--top SUBCKT] [--rules rules.json] [--json]
```

```json
{ "supplies": {"vdd": 1.8},
  "signals":  {"in": [0, 1.8]},
  "vth": 0.3,
  "limits":   [{"model": "nch*", "vgs": 1.98, "vgd": 1.98, "vds": 1.98,
                "w": [0.2e-6, 20e-6], "l": [0.08e-6, 1e-6]}] }
```

A source with a DC value needs no entry: the tool reads it. `supplies`
names the other supply nets (a `.global` net, or a net of the top), and
`signals` the nets that something outside of the netlist drives, with their
lowest and highest voltage.

| Check | What it finds |
|---|---|
| `floating_gate` | A MOSFET gate with no path of devices to a supply or a driven net |
| `bulk_forward` | A bulk that can be above the channel of an N device, or below that of a P device |
| `over_voltage` | Two pins of a MOSFET that can be farther apart than its model allows (`vgs`, `vgd`, `vds`) |
| `size` | `w` or `l` of a MOSFET outside of the limits of its model |
| `dc_path` | A resistor, or a MOSFET that its gate holds on, that carries current between two supplies whatever the signals do |
| `floating_node` | A net with gates on it that nothing pulls for some values of the inputs of its group (a dynamic node, a bus with no keeper) |
| `contention` | A net with gates on it that both supplies pull for some values of the inputs (ratioed logic, a write into a memory cell) |
| `weak_high`, `weak_low` | A net with gates on it that only N devices pull up, or only P devices pull down: a threshold is lost |

The first five read the voltages of the nets; the last four read the
topology, and name the values of the inputs that make them true (`when
clk=0, d=1`). `"skip": ["contention"]` in the rules leaves a check out.

The report also counts the *structures* of the design:

```
structure inverter: 9
structure inverter, in a loop: 2
structure nand2: 1
structure static gate: 2
structure tri-state: 2
structure ratioed, in a loop: 2
```

A structure is a *group*: the devices that channels connect (drain to
source, resistors), up to the supplies and up to the gates. It is what
switches as one: a logic gate with its stacks, a pass gate with what
drives it, a bit line with its cells. A group is found through the
hierarchy (a device in a PDK wrapper subckt joins the gate it is part of,
levels above), and is read from its topology alone: every path of channels
from a net to a supply gives the values of the inputs that turn it on.
A gate whose output is pulled up exactly when it is not pulled down is
*static* (and an inverter, a NAND or a NOR by its function), one that
nothing pulls for some inputs is a *tri-state*, one that both supplies
pull is *ratioed*. Two inputs that an inverter makes one from the other
(a clock and its inverse) are read as opposite, so a latch with a way back
is static and one without it floats. `in a loop` marks a group whose
output comes back to its inputs: a latch, a keeper, a memory cell.

A finding names one instance and says how many instances it stands for.
The work does not grow with the number of instances: instances with the
same lines, the same parameter values and the same voltages on their ports
are checked once, and the output stage of a cell is kept once however many
nets its instances drive. A deck of `query/benches/gen_big.py --levels 2`
(100 million devices in 1.1 million instances of 1,000 cells) is checked in
0.5 s on the VM of the numbers above, and a flat one of 300,000 gates (a
million devices, each gate on its own net of the top level) in 1.7 s.

How it works, in layers (the module docs tell each in full): the *design*
(`check/src/design.rs`) is the expanded hierarchy, folded into cells; the
*flow* (`check/src/flow.rs`) is one algorithm that finds a value for every
net without expanding the design, by solving a cell once for each set of
values that come in on its ports, and the voltages are a flow
(`check/src/volts.rs`); the *groups* (`check/src/groups.rs`) are the
topology, read by `check/src/conduct.rs` and named by
`check/src/structures.rs`; the *checks* (`check/src/checks.rs`) read the
voltages and the structures. A new check is a function on these.

Limits:
- The voltage that a net can reach is the widest range of the supplies it
  connects to through channels (no threshold drop, no state of the
  signals). Diodes, BJTs and controlled sources pass nothing; a source with
  a transient function and no DC value sets nothing (name its net in
  `signals`). An input of the top with no entry in `signals` makes the
  gates on it float.
- A supply with no voltage (no source, no entry in `supplies`) is a net
  like any other: all that it feeds is one group. A group of more than
  100,000 devices, of more than 12 inputs, or with too many paths is
  counted (`not read: ...`) and not read. A virtual supply behind a power
  switch needs an entry in `supplies` for the same reason.
- The inputs of a group are free of each other, but for those that
  inverters tie: a floating node or a contention can need values that the
  logic before the group never gives.
- The checks of the nets are meant for digital and memory circuits: an
  analog stage is ratioed by design.
- Checks that need waveforms are not there.

## Where the code is

`docs/ARCHITECTURE.md` explains how the crates fit together: the flow from a
file to an answer, the layers, the rules a change must keep, and the known
design debts. Each crate root and each module starts with a `//!` line that
states its one job; this table says where to start looking.

`cpp/` holds a C++17 port of the parser, of the parameter evaluation and of
the model selection (not of the query engine, the LSP or the Python
binding), and an elaboration that Rust does not have: the flat circuit of
a netlist, as the input of a simulator. It has its own `cpp/README.md`,
and the examples `dump_parse`, `bench_parse` and `dump_eval` print what
the Rust code gives, for the comparison with it.

| To find | Look in |
|---|---|
| **The parser (`netlist-db`, `src/`)** | |
| Spans, file ids, positions | `src/span.rs` |
| Parse errors, their severity and how they are printed; the colors of the printed lines | `src/err.rs`, `src/err/styles.rs` |
| The types of parsed statements: values, `key=value`, `.model`, `.connect`, `.data` | `src/ast.rs` |
| Element lines as parsed: R, C, L, sources, M, Q, D, X, E/F/G/H, K | `src/instance.rs` |
| The parse of one file: segments, `.subckt` bodies, title and `.end` | `src/parse_tree.rs` |
| The entry of a parse and its options (`parse_top_multi_with`) | `src/parser/mod.rs` |
| The parallel parse of the included files (`ParseManager`) | `src/parser/manager.rs` |
| Include lines: finding the file, reading it, `.lib` sections, limits | `src/parser/include/` |
| The text of a file before the parse: bytes, comments, joined lines | `src/parser/file_text.rs`, `src/parser/lines.rs` |
| Words of a line: separators, names, numbers, values, `key=value` | `src/parser/tokens/` |
| The statement loop and what each dot command does | `src/parser/statement.rs` |
| Dot-command names and short forms (`canonical_cmd`) | `src/parser/command_names.rs` |
| `.model`, `.data`, `.ic`, `.nodeset`, `.connect` | `src/parser/record_commands.rs` |
| `.subckt` headers, the title line, `.lib` lines, `.prot` regions | `src/parser/subckt.rs`, `title.rs`, `lib_line.rs`, `prot.rs` |
| The structure of a file (segments, nested levels); blocks that a failed statement skips | `src/parser/levels.rs`, `src/parser/blocks.rs` |
| Element lines, one module per family (R/C/L, M, Q/D, V/I, E/F/G/H, X, K) | `src/parser/instance/` |
| The walk from a parse to a netlist (`Files::build`) | `src/netlist_build.rs` |
| The netlist order of a level with `.if` blocks | `src/level_order.rs` |
| Printing a netlist back as text | `src/display.rs` |
| The `Builder` trait and its derive (the `XBuilder` and `X` forms of a type) | `src/builder.rs`, `macros/` |
| Readers of HSPICE output files (`.mc0`, `.mt0`, `.sw0`) | `src/sim_output/` |
| **The model selector (`netlist-db`)** | |
| The rules of parameters and expressions, as measured | the module doc of `src/eval.rs` |
| Parameters of a level, lookup under `parhier`, the value of a name | `src/eval/scope.rs`, `lookup.rs`, `resolve.rs` |
| Expressions: syntax, arithmetic and built-in functions, the interpreter | `src/eval/parse.rs`, `math.rs`, `interp.rs` |
| `.if` blocks; the top level, options and `temper` | `src/eval/activate.rs`, `src/eval/top.rs` |
| The rules of model selection, as measured | the module doc of `src/models.rs` |
| The choice of a model for one MOSFET | `src/models/select.rs` |
| Bin rules on numbers; a bin's card; `.option` values; L and W of a line | `src/models/bin_rules.rs`, `bins.rs`, `options.rs`, `line.rs` |
| Every MOSFET with its model (the list) | `src/models/walk.rs`, `src/models/path.rs` |
| Model counts through the hierarchy (`--summary`): the result, the memo, the counting walk | `src/models/summary.rs`, `src/models/summary/` |
| The walk of internal nodes (`Subckt::append`) | `src/hierarchy.rs` |
| The command-line tools | `examples/model_select.rs`, `examples/parser_multi.rs` |
| **The query tool (`netlist-query`, `query/src/`)** | |
| The module map, `Netlist`, `LoadOptions` | `query/src/lib.rs` |
| The answer types and paging | `query/src/api.rs` |
| The owned model that the queries read; names in any letter case (`Sym`) | `query/src/model.rs`, `query/src/intern.rs` |
| The load pipeline | `query/src/load.rs` |
| From a parse to the model: statements, element lines, includes, sweeps, diagnostics | `query/src/lower.rs`, `query/src/lower/` |
| The run of the parser for the load and for a line read again | `query/src/lower/parse.rs` |
| `.connect` statements and the diagnostics of their forms | `query/src/lower/connect.rs` |
| The hierarchy analysis: bindings, copies, expanded totals, its diagnostics | `query/src/hier.rs`, `query/src/hier/` |
| Load checks for forms that HSPICE rejects | `query/src/rejects.rs` |
| Instance paths (`x1.x2.m3`): the walk and its lookup contexts | `query/src/paths.rs`, `query/src/paths/` |
| `summary`, `diagnostics` | `query/src/overview.rs` |
| `list_subckts`, `subckt_info`, `subckt_text`, `instances_of` | `query/src/subckts.rs` |
| `element_info` | `query/src/element_info.rs` |
| `net_info`, `trace_net` | `query/src/nets.rs`, `query/src/nets/trace.rs` |
| Net keys and the nets of a definition (`DefNets`: ground, ports, `.global` names, the net index) | `query/src/netkey.rs` |
| The nets that `.connect` joins: the rule; where they meet DSPF blocks; the sentences of the answers | `query/src/netkey/connect.rs`, `query/src/dspf/logical.rs`, `query/src/connect_notes.rs` |
| DSPF parasitic files: the life of a file (the doc of `dspf.rs`), the reader of the format (`format/`: `lines`, `syntax`, `edges`, `facts`, `block`, `classify`, `scanner`), the load of an included file (`included`, `included/read`) and of a `.option sim_dspf` one (`back_annotated`, its names below a scope `back_annotated/names`, `terminal`, `fit`), the diagnostics (`diags`), the reads again (`reread`, `element`), the lookup above a level (`lookup`) | `query/src/dspf.rs`, `query/src/dspf/`, `query/src/paths/below.rs` |
| The elements read again after the load, and the lines of a text that left lines out | `query/src/model/on_demand.rs`, `query/src/model/line_map.rs`, `query/src/append_only.rs` |
| Flattened paths (the levels that an included DSPF flattens), and `walk()` | `query/src/paths/flat.rs`, `query/src/paths.rs` |
| Parameter resolution: the engine | `query/src/params/resolver.rs`, `funcs.rs`, `creation_order.rs`, `index.rs`, `budget.rs`, `graph.rs`, `fail.rs` |
| `resolve_param`, `resolve_element`, `resolve_model` | `query/src/params/param.rs`, `element.rs`, `cards.rs` |
| How an R, C or L line reads | `query/src/rcl.rs` |
| Caveats of `.alter` runs and sweeps | `query/src/other_runs.rs` |
| How answers write places, texts and names; name matching; statement text | `query/src/show.rs`, `names.rs`, `text.rs`, `defs.rs` |
| Expressions and number literals of the query tool | `expr/src/` |
| **The circuit checks (`netlist-check`, `check/src/`)** | |
| The walk of the expanded hierarchy that other tools use | `src/expand.rs` |
| The folded design: cells, nets, devices; which instances are one cell | `check/src/design.rs`, `check/src/design/build.rs`, `reads.rs` |
| The algorithm under the voltages: a value for every net | `check/src/flow.rs` |
| The voltages of the nets, in three stages | `check/src/volts.rs` |
| The topology: the groups of devices that channels connect, through the hierarchy | `check/src/groups.rs` |
| When a net of a group is pulled to a supply (paths, truth tables) | `check/src/conduct.rs` |
| What a group is (static gate, tri-state, ratioed, in a loop); inputs that inverters tie | `check/src/structures.rs` |
| The rules, the checks and the report | `check/src/checks.rs` |
| The command-line tool | `check/src/main.rs` |
| **Around the code** | |
| The Python module and the MCP server | `pybind/`, `mcp_server/` |
| HSPICE findings and the golden cases | `golden/NOTES.md`, `golden/cases/` |
| HSPICE kits, comparison rounds, generators | `scripts/` (`scripts/README.md`) |
| How to run a deck in HSPICE | `golden/NOTES.md`, "The golden cases and how to regenerate them" |
| The HSPICE runs that are owed | `scripts/hspice_kit/HANDOVER.md` |
| Defects that were seen and left alone | `docs/KNOWN_ISSUES.md` |

Tests: the unit tests of a module are next to it, in a `tests.rs` in the
folder named after the file (`src/models/tests.rs`) or in a `mod tests` at
the end of the file. Whole-deck tests of the parser are in
`src/parser/tests/` and of the whole crate in `src/tests/`, a file for each
topic, with their shared helpers in `src/tests/support.rs`. `query/tests/`
holds the tests of the query tool that load decks through its public API
(`hier/` and `golden/` are split by topic; `common/` holds the helpers).

## Dependencies

The crates that the workspace builds with are in `vendor/`, at the versions
of `Cargo.lock`, and `.cargo/config.toml` tells cargo to read them from
there: a build needs no network. After a change of a dependency in a
`Cargo.toml`, write the folder again, and commit it with `Cargo.lock`:

``` bash
cargo vendor
```

`cargo update` finds a newer version only when it reads crates.io and not
`vendor/`:

``` bash
mv .cargo/config.toml .cargo/config.off
cargo update
mv .cargo/config.off .cargo/config.toml
cargo vendor
```

The Python packages are not vendored: `maturin` builds the binding, and
`mcp` is the one dependency of `mcp_server`.

## Regression
``` bash
cargo install cargo-regression # install for first time
cargo build --examples --release
cargo regression ./tests/
```

## TODO
+ Support commands
  + tran
  + meas
  + ...