# The tools of an agent

An agent is a program in which a language model works: Claude Code, Codex, or
the agent of the Circuit Workbench. A netlist is not code. Its lines say
little by themselves, a net has another name on each level, and a real one is
too large for a model to read. So netlist-db gives an agent twelve tools. They
read the netlist once, with all its files, and answer one question at a time
in a few lines of text.

They are defined once, in `src/agent/`: their names, what a model is told about
them, their arguments and their answers. Each program that offers them takes
them from there.

| Tool | What it tells |
|---|---|
| `circuit_open` | opens a netlist: its file, another corner (`tt=ss`), files that it does not include, the listing of a simulation |
| `circuit_overview` | what the netlist is: its files, the top level, the cells by size, what is simulated, measured and written |
| `circuit_level` | one level: its ports, its elements with their nets and values, mirrors and pairs; a bus or an array is one row |
| `circuit_net` | what is on a net in all levels, also on a supply or a clock with millions of pins |
| `circuit_trace` | what decides a signal, what follows it, or the way from one net to another, through gates, registers and blocks |
| `circuit_find` | where a name is: an instance, a device, a net, a cell |
| `circuit_devices` | the devices that fit a filter: `nch l<40n net=vout`, `g=clk` |
| `circuit_values` | where a value comes from, and the model card of a device |
| `circuit_checks` | what looks like a mistake |
| `circuit_compare` | what is different from another version of the netlist |
| `circuit_text` | the lines of a cell as they are written |
| `circuit_save_cell` | a cell with all that it needs, in a file of its own, for a testbench |

## The MCP server

`netlist-mcp` offers them to every program that speaks the Model Context
Protocol (MCP), on its standard input and output. It is one program, and needs
no Python. The README says how to build it. For Claude Code:

```sh
claude mcp add netlist-db -- /path/to/netlist-db/build/netlist-mcp
```

Another program gets the same command. With a file behind it, this netlist is
open from the start:

```json
{"mcpServers": {"netlist-db": {"command": "/path/to/netlist-db/build/netlist-mcp", "args": ["top.sp"]}}}
```

A file without a whole path counts from the folder in which the server was
started. A tool that reads files can read each one that the user who started
it can read. Only `circuit_save_cell` writes, and it never writes over a file
that somebody else has made or changed.

## The netlist of a question

- A question is about the netlist that was opened last, or about the file that
  it names in the argument `netlist`. So an agent compares a testbench with the
  circuit, or two versions, without opening one after the other. The server
  keeps the four that were used last.
- A netlist is read again when one of its files has changed. An answer is never
  about an older state of the files.
- The operating point comes from the listing (`.lis`) that stands beside the
  netlist, or from the one that `circuit_open` names.
- A file that only defines cells (a CDL export, a library) has no top level.
  There a path starts with one of its top cells: `TOPCELL.X1`. Each of them is a
  circuit of its own, but the nets of all levels keep their names: `vdd!`.
- A DSPF, or a netlist with the resistors and capacitors of an extraction in
  it, is read as the circuit of the schematic: the pieces of a net count as one
  net.
- A source of 0 V, as an ammeter in a supply or between `vss` and the ground, is
  a wire for a signal, so `circuit_trace` goes on behind it. What is on a net
  ends at it: `circuit_net` and `circuit_devices` keep its two nets apart, as
  they are written.

## Names

An answer has the names as they are written in the netlist. A question can have
them as another program writes them: `X1.X2.M3`, `x1.x2.m3`, `/I1/I2/M3` of a
Virtuoso schematic, `v(x1.out)` of a waveform. The name of a net can be its full
name (`XLDO.gate`), or its name in the level that `path` names.

A name that does not exist is an error, and the error names the closest ones.

## How an answer is written

- The elements are close to the lines of a netlist, because a model knows
  these: `12 MP1 d=out g=in s=vdd b=vdd pch w=2u l=180n`. The number in front is
  the line in the file.
- `w='2*wn'=800n` is a formula and its value in this instance.
- What is alike is one row: `x<{i}>` with `a=n<{i+1}>` for `i=0..31` stands for
  32 elements. But a level with up to 40 elements has a line for each of them,
  and so has a larger one when little of it is alike, or when it has up to 200
  and an operating point is shown.
- Eight or more checks or differences that are the same but for their numbers
  are one row, too. Of a block with more than 16 pins, each bus is one word:
  `a<{7..0}>=n<{0..7}>` connects `a<7>` to `n<0>`.
- A long answer comes in parts, and says at its end how to get the next one
  (`first`). Of more than 10,000 checks of one kind only the first ones are
  kept, and the answer says so; all are counted.
- What stands in parentheses at the end says what makes the answer less certain.

`docs/QUERIES.md` says how the answers are found, and what the limits are:
"Following a signal", "What a trace does not see", "What is on a net".

## The workbench

The agent of the Circuit Workbench (`editors/workbench`) has the same tools for
the netlist that is open there. The workbench adds what only a window can do:
`circuit_show` shows something in the schematic, `circuit_history` has what
happened to the netlist, `circuit_level` can tell what the designer has
selected, and `circuit_compare` takes an earlier version by its name.

An agent outside of it can have both with one entry in its settings:
`circuit-agent mcp`, which comes with the workbench, gives it the tools of the
window, and while no window is open those of `netlist-mcp`.

## To change a tool

A tool is one file in `src/agent/` and one entry in `src/agent/tools.cc`. The
MCP server and the workbench need no change. The text of a description and of
an answer is behavior: a model decides by it what it does next. So try a change
with a real question, and keep the answers of `tests/agent_*_test.cc`.
