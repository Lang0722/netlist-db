# netlist-db

[![build](https://github.com/zao111222333/netlist-db/actions/workflows/build.yml/badge.svg)](https://github.com/zao111222333/netlist-db/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/License-MIT-blue.svg)](https://opensource.org/licenses/MIT)
[![codecov](https://codecov.io/github/zao111222333/netlist-db/graph/badge.svg)](https://codecov.io/github/zao111222333/netlist-db)

A SPICE (HSPICE) front end: a parallel parser, HSPICE's rules for
parameters and model selection, the flat circuit of a netlist, and a query
engine for decks too large to read. The engine is C++17 and uses no
third-party library (its tests use GoogleTest, vendored). A Rust crate, a Python module, an MCP server and a
language server are built on it.

| Folder | What it holds |
|---|---|
| `include/spice/`, `src/` | the engine: the library `spice` |
| `tools/` | its command-line tools |
| `tests/` | its tests, with the decks (`tests/decks/`) and the kept outputs (`tests/expected/`) |
| `query/` | `netlist-query`, the Rust crate over the query engine |
| `pybind/`, `mcp_server/` | the Python module `netlist_db` and the MCP server |
| `src/lsp/`, `editors/vscode/` | the language server and the VS Code extension |
| `golden/`, `scripts/` | what was measured on HSPICE, and the kits that measured it |
| `docs/` | the architecture, the notes on speed, the known issues |

## Features
+ Parses the files of a deck in parallel, with their `.inc` and `.lib` lines
+ Keeps spans of the file text: no small allocation for each word
+ Units and scale factors
+ Circular includes are found and reported
+ HSPICE expressions and parameters, evaluated through the subckt hierarchy
+ Conditional values without quotes after `key=`: `.param x=a>b?1:2`, `.param y = a>b?10:20` (as HSPICE, no space inside the value: `.param y = a > b ? 10 : 20` is an error)
+ HSPICE's model selector: the model bin (`nch.1`, `nch.2`, ...) that each MOSFET uses
+ The flat circuit of a netlist (nodes, devices, model cards), as the input of a simulator
+ Small questions about a large deck, answered in JSON (`netlist-query`)

## Build

The engine needs a C++17 compiler and CMake 3.16 or later. Some of its
tests are Python 3 scripts.

``` bash
cmake -S . -B build
```

``` bash
cmake --build build -j
```

``` bash
ctest --test-dir build --output-on-failure
```

This builds the static library `build/libspice.a`, the tools, the
language server `build/netlist-lsp` and the tests. The Rust crate
compiles the engine itself (`query/build.rs`): `cargo build --release -p
netlist-query` needs no CMake.

## Use from C++

``` cpp
#include <cstdio>
#include <string>

#include "spice/models.h"
#include "spice/netlist.h"
#include "spice/parser.h"

int main(int argc, char** argv) {
    // the files, read in parallel with their includes; then one netlist
    spice::Deck deck = spice::parse_deck({argv[1]});
    spice::Netlist netlist = spice::build_netlist(deck);

    // every MOSFET of the hierarchy, with the model that HSPICE would choose
    spice::for_each_mosfet_model(netlist, "", [](const spice::MosfetRow& row) {
        if (row.ok) {
            std::string model(row.selection.model_name());
            std::printf("%s L=%g W=%g -> %s\n", row.path.c_str(), row.selection.l,
                        row.selection.w, model.c_str());
        } else {
            std::printf("%s: %s\n", row.path.c_str(), row.error.message().c_str());
        }
    });
    return argc > 1 && !netlist.has_errors ? 0 : 1;
}
```

``` bash
g++ -std=c++17 -O2 -Iinclude example.cc build/libspice.a -lpthread -o example
```

The public headers are in `include/spice/`: `parser.h` (a deck),
`netlist.h` (one netlist of it), `eval.h` (parameters), `models.h` (model
selection), `circuit.h` (the flat circuit), and `query.h`, the C header of
the query engine.

## The tools

| Tool | What it prints |
|---|---|
| `spice_dump deck.sp` | what the parser read, statement by statement |
| `spice_eval deck.sp` | the value of every parameter, level by level |
| `spice_models deck.sp` | each MOSFET with its L, W and the model chosen; `--summary` for the counts by model, `--subckt NAME` for one subckt |
| `spice_elab deck.sp` | the size of the flat circuit; `--list`, `--nodes` or `--mosfets` for its contents |
| `spice_query deck.sp` | the answers to the questions it reads on standard input, in JSON (the queries of `netlist-query`) |
| `spice_bench deck.sp` | the time of the parse |

The decks of `tests/decks/` are small examples: `build/spice_dump
tests/decks/top.sp`. That deck has errors on purpose (a file that does not
exist, a circular include, a `.lib` section that does not exist), so the
exit status is 1. The release workflow attaches `tools.zip` to a release:
the tools, linked statically for Linux x86-64.

## Model selection
For a binned model library, HSPICE chooses for each MOSFET the first bin
`name.suffix`, in netlist order, whose ranges hold its length and width
(`LMIN <= L < LMAX`, `WMIN <= W/NF < WMAX`). `for_each_mosfet_model`
(`include/spice/models.h`, used in the example above) gives every MOSFET of
the circuit with its instance path, its L and W (with `.param`, subckt and
instance parameters resolved) and the model chosen for it, or why none
could be. Its second argument names one subckt (e.g. a library cell) to
read on its own.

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
`parhier=local` testbench includes has no such line: give `spice_models` one
more file that holds it (`spice_models netlist.sp local.sp`). It notes on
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
30 MB netlist can flatten to hundreds of millions). `for_each_mosfet_model`
gives them one by one without keeping them, and `model_usage` counts how
many use each model (and how many have no model, with an example path)
without visiting each one: a subckt instance is read once for the
parameters its contents read, and its counts are used again for every
instance that sees the same values (`src/models/usage.cc`). A generated
deck of 300 million MOSFETs (`scripts/gen_big_netlist.py`) is counted in
0.1 s after a parse of 0.3 s.

``` cpp
spice::ModelUsage usage;
spice::model_usage(netlist, "", usage);
for (const spice::ModelUsage::Use& use : usage.models) {
    std::string name(use.model->text((*use.model)->name));
    std::printf("%s %llu\n", name.c_str(), static_cast<unsigned long long>(use.mosfets));
}
for (const spice::ModelUsage::Failure& failure : usage.errors) {
    std::printf("%s: %llu, e.g. %s\n", failure.error.message().c_str(),
                static_cast<unsigned long long>(failure.count), failure.path.c_str());
}
```

From the command line (`--summary` for the counts, `--subckt NAME` for one
subckt):

``` bash
build/spice_models deck.sp
```

``` bash
build/spice_models --summary deck.sp
```

Rows go to stdout. Errors and warnings go to stderr, with their file and line.
The exit status is 1 when the netlist has an error or a MOSFET has no model. The
rows are then those that could be read, so a count can be too low.

## Language server (VS Code)

`netlist-lsp` (`src/lsp/`, `tools/netlist_lsp.cc`) is a language server
of the C++ engine, and `editors/vscode/` the
VS Code extension that starts it. It makes a raw netlist readable in the
editor: an outline of the subckts and what they hold, folding of
`.subckt`, `.if`, `.lib`, `.data` and `.alter` blocks and of statements
with `+` lines, go to definition (the subckt of an `X` line, the port that
a node of an `X` line connects, a `.model`, a `.param`, the file of an
`.include` or `.lib` line), find references (for a node, the places of
its net through the cells below), the tree of a net through the cells,
the call tree of the cells
(what a subckt instantiates, and what instantiates it; by subckt, or
line by line with the instance names), the name of the
port before each node of an `X` line, marks on every place that names
what the cursor is on, hover, and the parser's
errors as diagnostics with the wrong word underlined. Definitions are
found through includes, in files that are not open. Over a parameter or
an element the hover gives its values in each instance, as `netlist-query`
computes them for the text in the editor, and a value written as an
expression shows what it evaluates to after it.

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j --target netlist-lsp     # build/netlist-lsp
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

The same queries are available in Rust (`netlist_query::Netlist`), in Python
(`pybind/`, module `netlist_db`) and as an MCP server (`mcp_server/`). The
C++ engine (`src/query/`) answers them: a build of `netlist-query`, and so of
the language server, needs a C++17 compiler (`g++` or `clang++`), which
`cargo` runs. The Python module is C++ too: pip builds it with CMake (3.26 or
later) through scikit-build-core. The
expected behavior comes from HSPICE P-2019.06 runs: `golden/cases` holds the
decks and listings, and `golden/NOTES.md` records each finding.

### Install

```sh
python3 -m venv .venv
.venv/bin/pip install pytest "mcp>=2,<3"
.venv/bin/pip install ./pybind      # compiles the engine and the module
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

The gate `tests/perf/perf_gate.cc` (a release build makes `build/spice_perf`;
run it with `timeout 300 build/spice_perf`; `ctest` does not run it) loads
a deck of 1,000 subckts with 102 devices each, called 10 times each (10,000
instances, 1.02M expanded devices, 114,000 lines). The decks come from
`tests/perf/gen_big.py` and are written once under `build/perf`. Each peak
memory is that of a child process that loads one deck. On an Apple M1 Pro
(release build):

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

The same gate has a DSPF part: two files of `tests/perf/gen_dspf.py`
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
`PerfGate.PhysicalView` asks it of a net of 200,000 parasitic elements
(a 32 MB file of `gen_dspf.py`, 300,003 pins) and allows 3 s. On this VM
it takes 0.6 s with a peak of 170 MB (it took 20 s when the lookup of each
statement searched the block from its start).

## Where the code is

`docs/ARCHITECTURE.md` explains how the parts fit together: the flow from a
file to an answer, the folders of the engine, the rules a change must keep,
and how to add a statement, an element or a query. `docs/NOTES.md` holds
the measured speed and memory. Each file starts with a comment that states
its one job; this table says where to start looking.

| To find | Look in |
|---|---|
| **The engine (`src/`, with its public headers in `include/spice/`)** | |
| The text of a file: bytes, lines, `+` lines, comments | `src/text/` |
| Words of a line: separators, names, numbers, values | `src/scan/` |
| The parse of one file: the statement loop, `.model`, `.data`, `.subckt`, blocks | `src/parse/`, `src/command_names.cc` |
| Element lines, one file per family (R/C/L, M, Q/D, V/I, E/F/G/H, X, K) | `src/element/` |
| The files of a deck: includes, `.lib` sections, the parallel load, their order | `src/deck/` |
| One netlist of a deck: levels, `.if` blocks, `.alter` runs | `src/netlist/` |
| Parameters and expressions: the rules as measured, scopes, the evaluation | `src/eval/` |
| The walk of the instance hierarchy, which the selector and the elaboration share | `src/hier/` |
| The model selector: one MOSFET, bins, options, the list, the counts (`--summary`) | `src/models/`, `src/models/usage.cc` |
| The flat circuit | `src/elab/` |
| What the language server reads: outline, folding, names, diagnostics | `src/editor/` |
| The query engine: the load, the model, instance paths, parameters, nets, DSPF files, each query | `src/query/` |
| The text of every message | `src/messages.cc` |
| The command-line tools | `tools/` |
| **The query crate (`netlist-query`: `query/src/`, a binding over `src/query/`)** | |
| `Netlist`, `LoadOptions`, each query and its rules | `query/src/lib.rs`, `query/src/load.rs` |
| The answer types and paging | `query/src/api.rs` |
| The engine through its C header, and from its JSON to the answer types | `query/src/engine.rs`, `query/src/reply.rs` |
| The build of the engine into the crate | `query/build.rs` |
| The C header of the engine | `include/spice/query.h`, `src/query/c_api.cc` |
| **Around the code** | |
| The Python module and the MCP server | `pybind/`, `mcp_server/` |
| The language server and the VS Code extension | `src/lsp/`, `tools/netlist_lsp.cc`, `editors/vscode/` |
| HSPICE findings and the golden cases | `golden/NOTES.md`, `golden/cases/` |
| HSPICE kits, comparison rounds, generators | `scripts/` (`scripts/README.md`) |
| How to run a deck in HSPICE | `golden/NOTES.md`, "The golden cases and how to regenerate them" |
| The HSPICE runs that are owed | `scripts/hspice_kit/HANDOVER.md` |
| Defects that were seen and left alone | `docs/KNOWN_ISSUES.md` |
| How the Rust engine was replaced, step by step | `docs/RETIRING_THE_RUST_ENGINE.md` |

Tests: `tests/*_test.cc` are the unit tests of the engine (GoogleTest,
vendored in `third_party/`), one file for each part, run by `ctest`. `tests/expected.py` compares what the tools
print for every deck of the repository with the kept outputs of
`tests/expected/`, `tests/golden.py` compares the answers with the HSPICE
runs of `golden/cases/`, and `tests/models_cli.py` checks the command line
of `spice_models`; `ctest` runs these too. The tests of the queries on
decks are `tests/query_*_test.cc` (`query_hier_*` and `query_golden_*` are
split by topic; `tests/query_kit.h` holds the helpers). `tests/answers.py`
compares every answer of the query engine, on the questions that
`spice_query --explore` finds for each deck, with the kept digests, and
`tests/fuzz.py` tries random decks; these two run by hand (CI runs the
first). `tests/perf/` holds the speed and memory gate (see "Speed and
memory"). The sessions of the language server are tests of
`tests/lsp_*_test.cc`: each one runs the server in the test, on the
messages of an editor.

## Dependencies

Nothing is fetched during a build.

The engine uses the C++17 standard library and the threads of the system,
and nothing else. Its tests use GoogleTest, which is vendored in
`third_party/googletest` (`third_party/README.md` gives the version and how
to update it); `CMakeLists.txt` downloads nothing.

The crates that the Rust workspace builds with are in `vendor/`, at the
versions of `Cargo.lock`, and `.cargo/config.toml` tells cargo to read them
from there: `cargo build --offline` works on a fresh clone. The crate `cc`,
which compiles the engine into `netlist-query`, is one of them. After a
change of a dependency in a `Cargo.toml`, write the folder again, and
commit it with `Cargo.lock`:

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

The Python packages are not vendored: `scikit-build-core` builds the
module (pip fetches it), and `mcp` is the one dependency of `mcp_server`.
With CMake alone, `cmake -B build -DSPICE_PYTHON=ON` and
`cmake --build build --target netlist_db` build `build/netlist_db.abi3.so`
(it needs the headers of Python, 3.10 or later).

## TODO
+ Support commands
  + tran
  + meas
  + ...