# netlist-db

[![build](https://github.com/zao111222333/netlist-db/actions/workflows/build.yml/badge.svg)](https://github.com/zao111222333/netlist-db/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/License-MIT-blue.svg)](https://opensource.org/licenses/MIT)
[![codecov](https://codecov.io/github/zao111222333/netlist-db/graph/badge.svg)](https://codecov.io/github/zao111222333/netlist-db)

A front end for SPICE netlists in the language of HSPICE. It reads a deck as
designers have it, also without its PDK, and gives every tool one model of it:
the parse tree, the parameters, the model of each device, and the circuit. A
simulator or a rule checker starts from the circuit. A query engine answers
questions about decks that are too large to read. HSPICE is the reference:
what it computes is the value here, and what it rejects is an error here.

The engine is C++17 and uses no third-party library (its tests use GoogleTest,
vendored). A Python module, an MCP server and a language server are built on
it.

| Folder | What it holds |
|---|---|
| `include/spice/`, `src/` | the engine: the library `spice` |
| `tools/` | its command-line tools |
| `tests/` | its tests, with the decks that HSPICE ran (`tests/hspice/`), other decks (`tests/decks/`) and the kept outputs (`tests/expected/`) |
| `pybind/` | the Python module `netlist_db` |
| `src/agent/`, `src/mcp/` | the tools with which an agent reads a netlist, and the MCP server that offers them |
| `src/lsp/`, `editors/vscode/` | the language server and the VS Code extension |
| `editors/workbench/` | the Circuit Workbench, a program for circuit designers |
| `docs/` | the architecture, what HSPICE does, the queries, the tools of an agent, the speed, the known issues |

## What it does

- **Reads a deck as designers have it**: its files with all that they include,
  in parallel. A line that does not read is an error with its file and line, and
  the rest of the deck stays.
- **Computes the parameters** through the hierarchy: `.param` values and
  functions, the values passed on an `X` line, `.option parhier`, `.if` blocks.
- **Chooses the model** of each device, with the bins of a PDK (`nch.1`,
  `nch.2`, ...).
- **Makes the circuit**: the devices with their nodes, values and model cards,
  and what the deck simulates, prints and measures. Each different cell is kept
  once: a chip of 300 million MOSFETs takes a quarter of a second and 120 MB.
- **Reads the parasitics** of a DSPF, included or back-annotated.
- **Answers small questions** about a large deck, in JSON: on the command line
  and in Python.
- **Gives an agent its tools** (MCP): a language model follows signals and goes
  through the hierarchy, in place of a search in the text.
- **Serves an editor**: a language server, and an extension for VS Code.

## Build

The engine needs a C++17 compiler and CMake 3.16 or later. The tests need
Python 3.8 or later: without it, only the library and the tools are built.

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
language server `build/netlist-lsp` and the tests.

## Use from C++

``` cpp
#include <cstdio>
#include <string>

#include "spice/design.h"

int main(int argc, char** argv) {
    // the files, read in parallel with their includes, and their circuit: each
    // different cell once, with its nodes, values and model cards
    const spice::Design design({argv[1]});
    const spice::Circuit& circuit = design.circuit;

    // every MOSFET of the flat circuit, with the model that HSPICE would choose
    circuit.for_each_instance([&](const spice::Instance& x) {
        for (const spice::MosfetDevice& m : x.cell->mosfets) {
            const std::string model(circuit.models[m.model].name);
            std::printf("%s L=%g W=%g -> %s\n", x.full_name(m.name()).c_str(), m.l, m.w,
                        model.c_str());
        }
    });
    for (const spice::ElabProblem& problem : circuit.problems) {
        std::fprintf(stderr, "%s: %s\n", problem.path.c_str(), problem.message.c_str());
    }
    return circuit.errors == 0 ? 0 : 1;
}
```

``` bash
g++ -std=c++17 -O2 -Iinclude example.cc build/libspice.a -lpthread -o example
```

Another CMake project takes the library from an installation (`cmake --install
build --prefix DIR`), or with `add_subdirectory`, which builds neither the
tools nor the tests:

``` cmake
find_package(spice_frontend REQUIRED)
target_link_libraries(my_tool PRIVATE spice::spice)
```

The public headers are in `include/spice/`: `design.h` (all the stages
together), `parser.h` (a deck), `netlist.h` (one netlist of it), `eval.h`
(parameters), `circuit.h` (the circuit) and `circuit_index.h` (a node or a device
by its name, and what is on a node).

## The tools

| Tool | What it prints |
|---|---|
| `spice_dump deck.sp` | what the parser read, statement by statement |
| `spice_eval deck.sp` | the value of each top-level parameter |
| `spice_models deck.sp` | each MOSFET with its L, W and the model chosen; `--summary` for the counts by model, `--subckt NAME` for one subckt |
| `spice_elab deck.sp` | the size of the circuit: its cells, and its instances, nodes and devices when flat; `--list` or `--nodes` for the flat contents, `--node x1.n` for the pins on a node, `--at 0:2` for the circuit at a point of a sweep |
| `spice_query deck.sp` | the answers to the questions it reads on standard input, in JSON (the queries of the query engine; `--explore` lists questions that cover a deck) |
| `spice_bench deck.sp` | the time and the memory of the parse |

The decks of `tests/decks/` are small examples: `build/spice_dump
tests/decks/top.sp`. That deck has errors on purpose (a file that does not
exist, a circular include, a `.lib` section that does not exist): each is a
`diag` line. `spice_eval`, `spice_models` and `spice_elab` exit with 1 when the
deck has an error: the errors are on standard error, and `spice_elab` lists the
problems of the circuit after its counts. The release workflow attaches
`tools.zip` to a release: the tools, linked statically for Linux x86-64.

## Parameters and models

The value of a parameter and the model of a MOSFET follow HSPICE P-2019.06: the
levels that `.option parhier` reads, the order of the definitions, and the bin
(`nch.1`, `nch.2`, ...) that holds L and W/NF. `docs/HSPICE.md` has these rules
in short, then each finding with the deck that shows it.

## Language server (VS Code)

`netlist-lsp` makes a raw netlist readable in an editor: the outline of the
subckts, folds, the definition and the references of a name through the
includes, the tree of a net and of the calls, the port at each node of an `X`
line, the errors of the parser, and on hover the values that the query engine
computes in each instance.

``` bash
cmake --build build -j --target netlist-lsp
```

`editors/vscode/` is the VS Code extension that starts it. Its README says how to
install it, and what the server does not do yet. Any editor that speaks the
language server protocol can start `netlist-lsp` (standard input and output).

VS Code gives its extensions no file of more than 50 MB. `netlist-lsp split
big.sp` writes a copy in parts that the editor takes (`big.split.sp` includes
them): it is the same deck.

## Questions about a deck

A real netlist is too large to read, for a person and for the context of an
LLM. The query engine parses a deck once and answers small questions about it,
in JSON:

- what the deck defines, what a subckt holds and how many instances it has:
  `summary`, `list_subckts`, `subckt_info`, `subckt_text`, `instances_of`;
- the devices of the expanded circuit, with their nets, models and values:
  `devices`, `element_info`;
- the value of a parameter, of an element or of a model card, with the chain of
  definitions that gave it: `resolve_param`, `resolve_element`, `resolve_model`;
- the pins on a net, where it goes through the ports, and its DSPF parasitics:
  `net_info`, `trace_net`;
- where a signal comes from, what follows it, and the way between two nets,
  through transistors, gates and registers: `trace_signal`;
- what is on a net of any size, by device, by cell and by block:
  `net_summary`; and which devices are on it: `devices` with `nets`;
- what is in a block, with its inputs and outputs, and each bus or array as one
  row: `level_info`;
- what the deck simulates, prints and measures: `analyses`;
- what is wrong in it: `diagnostics`.

The queries are the same on the command line (`spice_query`) and in Python
(`pybind/`, module `netlist_db`). The tools of an agent are made from them
("MCP" below). `docs/QUERIES.md` says how to read an answer, and what the limits
are.

### Python

```sh
python3 -m venv .venv
.venv/bin/pip install ./pybind      # compiles the engine and the module
```

```python
import netlist_db

# a deck of tests/hspice/, which the build of the tests unpacks: `x1` calls `parvspar`;
# `whowins` is 4 at the top level, 3 on the X line, 1 and 5 in the subckt
net = netlist_db.load("build/decks/parhier_global/deck.sp")  # OSError if unreadable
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

A netlist that you do not know is read from the top down, by its connections:

```python
chip = netlist_db.load("tests/decks/signals.sp")
for row in chip.level_info("")["lines"]["items"]:    # the blocks of the top level
    print(row["name"], row.get("cell"), row.get("in"), row.get("out"))
chip.net_summary("", "vdd")["parts"]["items"][0]     # {'name': 'xram', 'cell': 'ram', 'pin': 'vdd', 'pins': 88}

trace = chip.trace_signal("", "wl[2]")               # what drives it, back to registers and sources
step = trace["steps"]["items"][0]
step["by"], step["cell"], step["from"]               # ('xl1.xf2', 'ff', {'d': 'xl1.n[2]', 'ck': 'xl1.cki'})
trace["ends"][0]                                     # {'end': 'register', 'count': 1, 'at': ['xl0.xf2.q']}
chip.trace_signal("", "ck", direction="forward")     # what the clock reaches
chip.trace_signal("", "in[1]", to="out[0]")          # the way from one to the other
chip.devices(nets=["g=wl[2]"])["devices"]["total"]   # 10: the transistors with their gate on it
```

The direction of a signal is not in a netlist: it is found from the transistors
(`docs/QUERIES.md`, "Following a signal").

A query that fails gives a `dict` with the key `error`, so use
`answer.get("value")` when a name can be missing.

The engine and the Python module give whole answers. The lists that can
have very many items (the subcircuits, the element lines of a subcircuit,
the instances, the pins on a net, the diagnostics) come in pages, and a
page holds as many items as its `limit` asks for. Every other list of an
answer (ports, pins, `.param` lines, overrides, the steps of a chain,
caveats) holds all its items.

### MCP

The build makes the MCP server `netlist-mcp`. It needs no Python. An agent
starts it, for example Claude Code:

```sh
claude mcp add netlist-db -- /path/to/netlist-db/build/netlist-mcp
```

Other programs start the same command and speak with it on stdio. It offers
twelve tools. `circuit_open` opens a netlist, and the others answer questions
about it, or about another file that they name:

| To ask | Tool |
|---|---|
| what this netlist is | `circuit_overview` |
| what is in a block | `circuit_level`, `circuit_text` |
| what drives a signal, and what follows it | `circuit_trace` |
| what is on a net, a clock or a supply | `circuit_net` |
| where a name or a kind of device is | `circuit_find`, `circuit_devices` |
| where a value comes from | `circuit_values` |
| what looks wrong, and what is different from before | `circuit_checks`, `circuit_compare` |
| a block alone, for a testbench | `circuit_save_cell` |

The answers are short texts for a language model, and a long one comes in
parts. The agent of the Circuit Workbench has the same tools. `docs/TOOLS.md`
has more about them.

### Speed and memory

The memory of a loaded deck follows its lines, not its expanded hierarchy. On an
Apple M1 Pro, with a release build:

| Deck | Load | Memory |
|---|---|---|
| 114,000 lines, 1.02 million devices when expanded | 0.04 s | 87 MB |
| one million resistors, flat | 0.19 s | 317 MB |
| a DSPF of 307 MB (600,000 nets), included | 3.1 s | 683 MB |

A question takes less than 1 ms on the first deck, and the first one that needs
the circuit 3 ms. `docs/SPEED.md` has all the measurements, and the
gate `build/spice_perf` checks them.

## Where the code is

`docs/ARCHITECTURE.md` is the map: the way from a file to an answer, what each
folder of `src/` holds, the rules that a change must keep, how to add a
statement, an element or a query, and what each test checks. Each source file
starts with a comment that states its one job.

| To find | Look in |
|---|---|
| What HSPICE does, the decks that show it, and how to run a deck in HSPICE | `docs/HSPICE.md`, `tests/hspice/` |
| How to read an answer of the query engine, and its limits | `docs/QUERIES.md` |
| The tools of an agent, and how to change them | `docs/TOOLS.md` |
| The measured speed and memory | `docs/SPEED.md` |
| What is wrong or missing, and known | `docs/KNOWN_ISSUES.md` |
| Voltages and rule checks on the circuit | `docs/HANDOVER.md` |

`ctest --test-dir build` runs the tests. One check runs by hand:
`tests/fuzz.py` tries random decks.

## Dependencies

Nothing is fetched during a build.

The engine uses the C++17 standard library and the threads of the system,
and nothing else. Its tests use GoogleTest, which is vendored in
`third_party/googletest` (`third_party/README.md` gives the version and how
to update it); `CMakeLists.txt` downloads nothing.

`editors/workbench`, a program for circuit designers on a cut down VS Code, is
built from `third_party/workbench`: the source of VS Code, Electron, Node, a C++
compiler, Go and the npm modules. The Go modules of its agent are in
`editors/workbench/agent/harness/vendor`. Its `build.sh` downloads nothing either.

The Python packages are not vendored: `scikit-build-core` builds the
module (pip fetches it). With CMake alone, `cmake -B build -DSPICE_PYTHON=ON` and
`cmake --build build --target netlist_db` build `build/netlist_db.abi3.so`
(it needs the headers of Python, 3.10 or later).
