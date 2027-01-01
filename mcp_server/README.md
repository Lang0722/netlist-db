# netlist-mcp

An MCP server that answers small questions about HSPICE netlists and DSPF
parasitic files. A real netlist is too large for the context of an LLM. The
server parses the deck once and gives short, paged answers in JSON.

The server has no query logic. Each tool calls one method of the Python
library `netlist_db` (`pybind/`, over the C++ query engine).

## Install

From the repository root:

```sh
python3 -m venv .venv
.venv/bin/pip install pytest "mcp>=2,<3"
.venv/bin/pip install ./pybind
.venv/bin/pip install -e mcp_server
```

The package does not depend on `netlist_db`: the PyPI package of that name
is the upstream parser, which has no `load`. Install the module of this
repository from `pybind/` (above). The server stops at start with a
message when it finds the PyPI package.

## Run

The server uses stdio:

```sh
.venv/bin/python -m netlist_mcp
```

To add it to Claude Code:

```sh
claude mcp add netlist-db -- /path/to/netlist-db/.venv/bin/python -m netlist_mcp
```

## Tools

| Tool | Answer |
|---|---|
| `load_netlist(path, top, lib_override, title_line, reload)` | A handle (`n1`, `n2`, …) and the summary |
| `unload_netlist(handle)` | Frees the netlist |
| `summary(handle)` | Files, definitions, root, expanded totals, `parhier`, diagnostic counts, the numbers of missing files, subckts and models, DSPF files, the top level's `.connect` statements |
| `diagnostics(handle, level, limit, cursor)` | Load and hierarchy diagnostics |
| `analyses(handle, limit, cursor)` | What the `.op`, `.dc`, `.ac`, `.tran` and `.temp` lines run: loops, points, times. What the `.print`, `.probe` and `.meas` lines read |
| `list_subckts(handle, filter, sort, limit, cursor)` | Definitions with ports, devices, `X` lines and copies |
| `subckt_info(handle, name, limit, cursor)` | One definition, a page of its elements, and its `.connect` statements |
| `subckt_text(handle, name, limit, cursor)` | The original text of one definition, `.subckt` to `.ends`, as a page of lines |
| `instances_of(handle, name, limit, cursor)` | The `X` lines that call a definition, or a subckt that the deck does not define |
| `devices(handle, path, kind, limit, cursor, nets)` | The devices of the expanded circuit, with their nodes, model and values; with `nets` only those on these nets (`["clk"]`, `["g=clk"]`), through all levels |
| `element_info(handle, path)` | One element by its instance path |
| `resolve_param(handle, scope_path, name)` | A parameter value in a scope, with its chain |
| `resolve_element(handle, path)` | The numeric parameters of one element |
| `resolve_model(handle, path, names, limit, cursor)` | The `.model` card of one element (a MOSFET's bin) and the card's parameters, evaluated where the card is defined |
| `net_info(handle, scope_path, net, view, limit, cursor)` | The pins on a net, and its DSPF parasitics |
| `trace_net(handle, scope_path, net, direction, depth, limit, cursor)` | Where a net goes through ports |
| `trace_signal(handle, scope_path, net, direction, to, depth, registers, limit, cursor)` | What drives a net (`back`), what follows it (`forward`), or the way to the net `to`: step by step through transistors, gates and registers |
| `net_summary(handle, scope_path, net, limit, cursor)` | What is on a net of any size: its pins by device, by cell and by block |
| `level_info(handle, path, limit, cursor)` | What is in an instance: its ports with what they do, and its lines, each bus or array as one row |
| `more(handle, cursor, limit)` | The next items of a list that an answer shows in part |

Rules for all tools:

- Give absolute file paths. A relative path is read from the directory
  where the server runs. The server does not resolve symlinks: HSPICE and
  the library read `.include` files from the directory of the path as
  given.
- An instance path is the lowercase instance names, joined by `.`
  (`x1.xinv.m3`). `""` is the top level.
- `net_info` and `trace_net` also take an HSPICE full node name as `net`
  (`x1.xm1.n1`, with `scope_path` `""`). The answer names the instance in
  `scope`, and a caveat says how the name was read.
- The nodes that a `.connect` statement joins are one net in `net_info`
  and `trace_net`, named by the node that HSPICE keeps (in a definition
  with an included DSPF, by the `*|NET` block that holds it);
  `element_info` gives that node as `joined_net` for a pin on a replaced
  node. The rules were measured in HSPICE; a caveat says how a joined net
  was read. The `.connect` fields (`connects`, `top_level_connects`,
  `joined_net`) are absent when there is nothing to report.
- DSPF names can be paths (`XB0/mid`). With `.option sim_dspf`, a net
  below the scope, or a net that ports join to a net that the file names
  above it, has the parasitics of that `*|NET` block; `parasitics` then
  gives `dspf_net` and `dspf_scope` (absent otherwise). HSPICE does not
  expand a block with a `*|I` record whose path names no element: its net
  has no R and one capacitor of `total_cap`, a caveat says so, and
  `summary` counts the block in `nets_not_expanded`. In a subckt whose
  netlist is a DSPF, a path of the hierarchy it was extracted from
  (`xtop.xb0.xi0.mn1`, or the scope `xtop.xb0`) answers for the flattened
  device or net (`mxb0/xi0/mn1`, `XB0/mid` of `xtop`), with a caveat.
- To read a netlist that you do not know, start with `level_info` of `""` and
  go down with the names of its instances. `trace_signal`, `net_summary` and
  `devices` with `nets` answer by what is connected, so a search of the text
  for a net name is not needed: the name changes at each port.
- In the answers of these tools a row with `for` stands for `count` steps or
  lines: `x{i}` with `i=0..31`. `docs/QUERIES.md`, "Rows that stand for many",
  has the notation.
- A list comes in pages. Give `next_cursor` back as `cursor`. `limit` is at
  most 500.
- A list inside an answer shows its first 500 items (50 for `caveats`, for
  the model names of a device type, and for the lists of names and kinds of
  the three tools about signals). A block of `level_info` with more than 12
  pins of one direction shows 6 of them, and the instance itself 50 of its
  ports when it has more than 100. The answer then has `more`: one
  entry for each list that it shows in part, with `list` (where the list
  is in the answer, as a JSON pointer such as `/params/0/chain`), `shown`,
  `total` and `cursor`. The tool `more` gives the next items for that
  `cursor`, and a `next_cursor` for the items after them, until
  `next_cursor` is `null`. An item of such a page can hold a long list of
  its own; the page then has its own `more`.
- These limits are the server's, for the room of an LLM. The Python module
  `netlist_db` gives whole lists, and pages as long as they are asked for. A cursor of `more` holds the query
  and the place in its answer, so the server keeps nothing between two
  calls; each call runs the query again.
- An error is a JSON object with one key, `error`, that holds `kind`,
  `message` and `suggestions`. No tool raises. The kind `internal` is a
  bug in the server or the library.
- An empty string for an optional argument (`top`, `level`, `filter`,
  `cursor`) means "not given".
- Read `caveats` in each answer. They tell what makes the answer less
  certain.
- The same file with the same options (`top` and section names in any
  letter case) gives the same handle. Use `reload: true` to read changed
  files again.

## Tests

```sh
.venv/bin/pytest mcp_server/tests -q
```
