"""The MCP server `netlist-db` (stdio).

Each tool calls one method of `netlist_db.Netlist` and returns its answer as
compact JSON text. No query logic is here. A loaded netlist has a handle
(`n1`, `n2`, ...); loading the same file with the same options again gives
the same handle. Errors are JSON objects `{"error": {"kind", "message",
"suggestions"}}`; no tool raises (a bug is the kind `internal`). An empty
string is "not given" for an optional argument.

The library gives whole answers: a page as long as it is asked for, and
every item of each list inside an answer. An LLM has little room, so this
server gives an answer in parts (see "What one answer holds" below): a page
holds at most `MAX_PAGE` items, and a long list inside an answer shows its
first items, with an entry in `more` whose cursor gives the others through
the tool `more`. Nothing is left out without a cursor to it.
"""

from __future__ import annotations

import base64
import json
import os
import threading
from typing import Any, Callable, Optional

from mcp.server.mcpserver import MCPServer

import netlist_db

if not hasattr(netlist_db, "load"):
    # the PyPI package `netlist_db` is the upstream parser, not this fork
    raise ImportError(
        "the installed `netlist_db` has no `load`: it is the upstream PyPI "
        "package. Install the module of this repository: "
        "`pip install ./pybind` (see mcp_server/README.md)"
    )

INSTRUCTIONS = """\
Answers small questions about HSPICE netlists (and DSPF parasitic files) \
that are too large to read. First call `load_netlist` with the path of the \
top deck: it returns a `handle` and a summary. Pass the handle to the other \
tools. Give absolute file paths (a relative path is read from the \
directory where the server runs). Instance paths are lowercase instance \
names joined by `.` (`x1.xinv.m3`); `""` is the top level. Lists come in \
pages: pass `next_cursor` back as `cursor` (`limit` is at most 500). A long \
list inside an answer (`.param` lines, pins, the steps of a `chain`, ...) \
shows its first items; then `more` in the answer has an entry for the list \
(`list`, `shown`, `total`, `cursor`): call the tool `more` with that \
`cursor` for the next items. An error is a JSON object with one key, \
`error` (`kind`, `message`, `suggestions`). Read `caveats` in each answer: \
they say what makes it less certain.

A netlist is a graph, not code: go through a large one by its connections, and \
do not search its text. `level_info` shows one level of the hierarchy in a few \
rows, with the pins of each block by what they do (inputs, outputs, supplies); \
go down with the instance names in it. `trace_signal` follows a signal through \
gates and registers, through all levels: back to what decides a net, forward to \
what follows it, or to another net. `net_summary` says what is on a net of any \
size, a supply or a clock too, block by block. `devices` with `nets` finds the \
devices that are connected to one net, or between two. In their answers a row \
with `for` stands for many: `x{i}.y` on `n{2*i+1}` `for` `i=0..31`. A name alone \
has the numbers in it: `x{0..31}.y`."""

mcp = MCPServer("netlist-db", instructions=INSTRUCTIONS)

_lock = threading.Lock()
_nets: dict[str, netlist_db.Netlist] = {}
_handle_of: dict[tuple, str] = {}
_count = 0


def _dump(value: Any) -> str:
    return json.dumps(value, separators=(",", ":"), ensure_ascii=False)


def _error(kind: str, message: str, suggestions: Optional[list[str]] = None) -> str:
    return _dump(
        {"error": {"kind": kind, "message": message, "suggestions": suggestions or []}}
    )


def _opt(s: Optional[str]) -> Optional[str]:
    """`None` for an empty string: clients often send `""` for an optional
    argument."""
    return s if s else None


def _names(names: Optional[list[str]]) -> Optional[list[str]]:
    """`None` for no names, and without empty ones."""
    return [name for name in names or [] if name.strip()] or None


def _get(handle: str) -> netlist_db.Netlist | str:
    """The netlist of `handle`, or the error text."""
    with _lock:
        net = _nets.get(handle)
        known = sorted(_nets)
    if net is None:
        return _error(
            "unknown_handle",
            f"no loaded netlist has the handle `{handle}`: call `load_netlist` first",
            known,
        )
    return net


@mcp.tool()
def load_netlist(
    path: str,
    top: Optional[str] = None,
    lib_override: Optional[list[list[str]]] = None,
    title_line: str = "auto",
    reload: bool = False,
) -> str:
    """Load an HSPICE deck (or a DSPF file) and return `{"handle", "summary", "reused"}`.

    `path`: the top file, an absolute path. `top`: the subckt to use as the root of a deck that
    has only definitions (`outer>inner` names a nested one). `lib_override`:
    `[file, from_section, to_section]` triples that switch `.lib` sections
    (another corner). `title_line`: `auto` (HSPICE: line 1 is a title),
    `yes` or `no`. The same file with the same options gives the same handle
    (`reused` true); `reload` true reads the files again under that handle.
    """
    try:
        return _load(path, _opt(top), lib_override, title_line, reload)
    except Exception as e:  # a bug: an error, not a broken tool call
        return _error("internal", f"{type(e).__name__}: {e}")


def _load(
    path: str,
    top: Optional[str],
    lib_override: Optional[list[list[str]]],
    title_line: str,
    reload: bool,
) -> str:
    global _count

    # The path as given, made absolute, not resolved through symlinks: the
    # library reads `.include` files from the directory of the path as
    # given, and matches a `lib_override` file by its name, as HSPICE does
    def absolute(p: str) -> str:
        return os.path.abspath(os.path.expanduser(p))

    overrides: list[tuple[str, str, str]] = []
    for o in lib_override or []:
        if len(o) != 3:
            return _error(
                "bad_argument",
                f"a lib_override item is [file, from_section, to_section], not {o!r}",
            )
        overrides.append((absolute(o[0]), o[1], o[2]))
    try:
        full = absolute(path)
    except ValueError as e:  # a NUL in the path
        return _error("bad_argument", f"bad path {path!r}: {e}")
    title_line = (title_line or "").strip().lower() or "auto"
    if title_line not in ("auto", "yes", "no"):
        return _error(
            "bad_argument", f"title_line `{title_line}` is not one of `auto`, `yes`, `no`"
        )
    # names and sections in any letter case are the same
    key = (
        full,
        top.lower() if top else None,
        tuple((f, a.lower(), b.lower()) for f, a, b in overrides),
        title_line,
    )
    with _lock:
        handle = _handle_of.get(key)
        net = _nets.get(handle) if handle else None
    if net is not None and not reload:
        return _dump({"handle": handle, "summary": _answer(net, "summary"), "reused": True})
    try:
        net = netlist_db.load(full, top, overrides or None, title_line)
    except (OSError, ValueError) as e:
        return _error("load_failed", str(e))
    with _lock:
        handle = _handle_of.get(key)
        if handle is None:
            _count += 1
            handle = f"n{_count}"
            _handle_of[key] = handle
        _nets[handle] = net
    return _dump({"handle": handle, "summary": _answer(net, "summary"), "reused": False})


@mcp.tool()
def unload_netlist(handle: str) -> str:
    """Free the memory of a loaded netlist. Its handle is no longer valid."""
    with _lock:
        net = _nets.pop(handle, None)
        for key in [key for key, its in _handle_of.items() if its == handle]:
            del _handle_of[key]
        known = sorted(_nets)
    if net is None:
        return _error("unknown_handle", f"no loaded netlist has the handle `{handle}`", known)
    return _dump({"unloaded": handle})


# ---- What one answer holds ----

#: The most items of one page.
MAX_PAGE = 500
#: The most items that an answer shows of a list inside it.
MAX_SHOWN = 500
#: The same, for the lists of these keys: their items are sentences, or
#: names of which the first ones are enough to see what the list holds.
MAX_SHOWN_OF = {
    "caveats": 50, "models": 50,
    "at": 50, "names": 50, "supplies": 50, "holds": 50,
    "devices": 50, "cells": 50, "kinds": 50,
}

#: The pins of a block by what they do (`level_info`: `"in": {"a": "n1", ...}`) are an
#: object and not a list. One with more pairs than the first number shows as many as the
#: second: of the ports of the instance that was asked, and of a block in it.
PIN_ROLES = frozenset({"in", "out", "inout", "supply", "unused"})
SHOWN_OF_PORTS = (100, 50)
SHOWN_OF_PINS = (12, 6)

#: The methods of `netlist_db.Netlist` that the tools call (a cursor of
#: `more` names one of them).
QUERIES = frozenset({
    "summary", "diagnostics", "analyses", "list_subckts", "subckt_info", "subckt_text",
    "instances_of", "devices", "element_info", "resolve_param", "resolve_element",
    "resolve_model", "net_info", "trace_net", "trace_signal", "net_summary", "level_info",
})


def _page_limit(limit: int) -> int:
    """`limit`, and at most `MAX_PAGE`."""
    return min(limit, MAX_PAGE)


def _cursor(method: str, args: tuple, pointer: str, at: int) -> str:
    """The cursor of the items from number `at` of the list at `pointer`
    in the answer of `method(*args)`: all of that, as JSON in base64, so
    the server keeps nothing between two calls."""
    place = {"query": method, "args": list(args), "list": pointer, "at": at}
    return base64.urlsafe_b64encode(_dump(place).encode()).decode()


def _shown(value: Any, pointer: str) -> int:
    """How many items an answer shows of `value`, a list or the pins of one
    role, at the JSON pointer `pointer`."""
    key = pointer.rpartition("/")[2]
    if isinstance(value, list):
        return min(len(value), MAX_SHOWN_OF.get(key, MAX_SHOWN))
    if key not in PIN_ROLES:
        return len(value)
    most, first = SHOWN_OF_PORTS if pointer.startswith("/ports/") else SHOWN_OF_PINS
    return len(value) if len(value) <= most else first


def _shorten(value: Any, pointer: str, cut: list[tuple[str, int, int]]) -> None:
    """Shortens, in place, each list inside `value` that is longer than an
    answer shows, and the pins of a block with very many. `pointer` is the JSON
    pointer of `value` in the answer. Adds to `cut`, for each one shortened: its
    pointer, the number of items left, and the number it had."""
    if not isinstance(value, (dict, list)):
        return
    total, shown = len(value), _shown(value, pointer)
    if shown < total:
        cut.append((pointer, shown, total))
    if isinstance(value, dict):
        for key in list(value)[shown:]:
            del value[key]
        for key, item in value.items():
            escaped = key.replace("~", "~0").replace("/", "~1")
            _shorten(item, f"{pointer}/{escaped}", cut)
    else:
        del value[shown:]
        for number, item in enumerate(value):
            _shorten(item, f"{pointer}/{number}", cut)


def _more_entries(cut: list[tuple[str, int, int]], method: str, args: tuple) -> list[dict]:
    """The entries of `more` for the lists in `cut`, which `_shorten`
    shortened in the answer of `method(*args)`."""
    return [
        {
            "list": pointer,
            "shown": shown,
            "total": total,
            "cursor": _cursor(method, args, pointer, shown),
        }
        for pointer, shown, total in cut
    ]


def _list_at(answer: Any, pointer: str) -> list | dict | None:
    """The list, or the pins of one role, at the JSON pointer `pointer` of
    `answer`, if there is one."""
    value = answer
    for part in pointer.split("/")[1:]:
        key = part.replace("~1", "/").replace("~0", "~")
        if isinstance(value, dict) and key in value:
            value = value[key]
        elif isinstance(value, list) and key.isdecimal() and int(key) < len(value):
            value = value[int(key)]
        else:
            return None
    is_pins = isinstance(value, dict) and pointer.rpartition("/")[2] in PIN_ROLES
    return value if is_pins or isinstance(value, list) else None


def _answer(net: netlist_db.Netlist, method: str, *args: Any) -> dict:
    """The answer of `method(*args)` as a tool gives it: with its long
    lists shortened, and then with `more`."""
    answer = getattr(net, method)(*args)
    cut: list[tuple[str, int, int]] = []
    if "error" not in answer:
        _shorten(answer, "", cut)
    if cut:
        answer["more"] = _more_entries(cut, method, args)
    return answer


def _reply(handle: str, run: Callable[[netlist_db.Netlist], str]) -> str:
    """What `run` gives for the netlist of `handle`."""
    net = _get(handle)
    if isinstance(net, str):
        return net
    try:
        return run(net)
    except Exception as e:  # a bug: an error, not a broken tool call
        return _error("internal", f"{type(e).__name__}: {e}")


def _call(handle: str, method: str, *args: Any) -> str:
    return _reply(handle, lambda net: _dump(_answer(net, method, *args)))


_BAD_CURSOR = (
    "this is not a cursor of `more`: pass the `cursor` of an entry of `more` "
    "in an answer, or the `next_cursor` of the page before"
)


def _place(cursor: str) -> Optional[tuple[str, tuple, str, int]]:
    """What `_cursor` put into `cursor`: the query, its arguments, the
    list and the place in it. `None` for a text that is no cursor."""
    try:
        place = json.loads(base64.urlsafe_b64decode(cursor.strip()))
        method, args = place["query"], tuple(place["args"])
        pointer, at = place["list"], place["at"]
        if method in QUERIES and isinstance(pointer, str) and type(at) is int and at >= 0:
            return method, args, pointer, at
    except (ValueError, KeyError, TypeError):
        pass
    return None


def _more(net: netlist_db.Netlist, cursor: str, limit: int) -> str:
    """The items from the place that `cursor` names: the query runs again,
    and the page is taken from its whole answer."""
    place = _place(cursor)
    if place is None:
        return _error("bad_argument", _BAD_CURSOR)
    if limit < 0:
        return _error("bad_argument", f"limit {limit} is negative")
    method, args, pointer, at = place
    answer = getattr(net, method)(*args)
    if "error" in answer:
        return _dump(answer)
    items = _list_at(answer, pointer)
    if items is None:
        return _error("bad_argument", _BAD_CURSOR)
    end = min(at + _page_limit(limit), len(items))
    is_pins = isinstance(items, dict)
    page = {
        "list": pointer,
        "items": dict(list(items.items())[at:end]) if is_pins else items[at:end],
        "total": len(items),
        "next_cursor": _cursor(method, args, pointer, end) if at < end < len(items) else None,
    }
    # an item can hold long lists of its own (the chain of a parameter)
    cut: list[tuple[str, int, int]] = []
    for number, item in enumerate([] if is_pins else page["items"], start=at):
        _shorten(item, f"{pointer}/{number}", cut)
    if cut:
        page["more"] = _more_entries(cut, method, args)
    return _dump(page)


@mcp.tool()
def summary(handle: str) -> str:
    """Overview: files, subckt definitions, the root, expanded device and instance totals (with a note when they are not exact), the number of `analyses` by kind, `parhier`, diagnostic counts, what the deck names and does not have (`missing`: files that cannot be read, subckts and models, each once; `diagnostics` names them), DSPF files, and the `.connect` statements of the top level (`top_level_connects`, only when there are some)."""
    return _call(handle, "summary")


@mcp.tool()
def diagnostics(
    handle: str, level: Optional[str] = None, limit: int = 50, cursor: Optional[str] = None
) -> str:
    """Load and hierarchy diagnostics (`level`: `error`, `warning` or `info`; all when omitted), paged. An `error` diagnostic is usually a deck that HSPICE rejects. A subckt that is missing is one diagnostic, with the number of its `X` lines: `instances_of` gives them."""
    return _call(handle, "diagnostics", _opt(level), _page_limit(limit), _opt(cursor))


@mcp.tool()
def analyses(handle: str, limit: int = 50, cursor: Optional[str] = None) -> str:
    """What the deck simulates, prints and measures. `analyses`: its `.op`, `.dc`, `.ac` and `.tran` lines, with their numbers computed, paged, and the temperatures of its `.temp` lines. Each of the `loops` of a line (the inner one first) has what it `changes` (a parameter, a source, the temperature, the frequency, the time, a Monte Carlo run), the number of its `points`, and the values at the `first` and the `last` one; `rows` has every point that the deck lists. A `.tran` has `intervals` (a step up to a stop), `start` and `uic`. `outputs`: what the `.print`, `.probe`, `.plot` and `.graph` lines read, of which `analysis`. `measures`: the `.meas` lines, each with its `result` (the name), its `analysis` and its `parts` (`trig` and `targ`, `find` and `when`, `max`, `param`, ...): the `variables` of a part, and its `values` (`val`, `from`, `rise`, ...). A value is a number, or a text when only the simulation has it (the result of another measure); -1 of `rise`, `fall` or `cross` is the last edge. In a text each parameter is a number. The three lists have the same page. `caveats`: the lines that HSPICE rejects, or reads in a way of its own, and what it leaves out of a line, such as a node that the deck does not have."""
    return _call(handle, "analyses", _page_limit(limit), _opt(cursor))


@mcp.tool()
def list_subckts(
    handle: str,
    filter: Optional[str] = None,
    sort: str = "name",
    limit: int = 50,
    cursor: Optional[str] = None,
) -> str:
    """The subckt definitions with ports, devices, `X` lines and `copies` (instances in the expanded hierarchy), paged. `filter`: a part of the name. `sort`: `name`, `copies` or `devices`."""
    return _call(
        handle, "list_subckts", _opt(filter), _opt(sort) or "name", _page_limit(limit), _opt(cursor)
    )


@mcp.tool()
def subckt_info(handle: str, name: str, limit: int = 50, cursor: Optional[str] = None) -> str:
    """One subckt: ports, header defaults, `.param` lines, devices by type, the subckts it calls, copies, a page of its element lines, and its `.connect` statements (`connects`, only when there are some). `outer>inner` names a nested subckt."""
    return _call(handle, "subckt_info", name, _page_limit(limit), _opt(cursor))


@mcp.tool()
def subckt_text(handle: str, name: str, limit: int = 200, cursor: Optional[str] = None) -> str:
    """The original text of one subckt, from its `.subckt` line to its `.ends` line, as a page of lines. `first_line` is the file line number of the first line of the page. The text of `.include` files is not shown. `outer>inner` names a nested subckt."""
    return _call(handle, "subckt_text", name, _page_limit(limit), _opt(cursor))


@mcp.tool()
def instances_of(handle: str, name: str, limit: int = 50, cursor: Optional[str] = None) -> str:
    """The `X` lines that call subckt `name`, with the definition that holds each and its copies, paged. Also for a name that the deck does not define (diagnostic `unresolved_subckt`)."""
    return _call(handle, "instances_of", name, _page_limit(limit), _opt(cursor))


@mcp.tool()
def devices(
    handle: str,
    path: str = "",
    kind: Optional[str] = None,
    limit: int = 50,
    cursor: Optional[str] = None,
    nets: Optional[list[str]] = None,
) -> str:
    """The devices of the expanded circuit with their values computed, paged: those in the instance `path` and below it (`""`: the whole circuit), of one `kind` (`mosfet`, `resistor`, `capacitor`, `inductor`, `vsource`, `isource`, `bjt`, `diode`, `instance`, or a letter such as `e`; all when omitted). Each has its `path`, the full names of its `nodes`, its `model` and `model_type`, its total `m`, and its `params` (sizes in meters). A param that only a simulation can compute is a text. The kind `instance` is an `X` line that makes no instance, most often because the deck does not define its subckt. `nets`: only the devices that are connected to each of these nets, wherever the nets go through the ports of the hierarchy: `["clk"]`, with a pin `["g=clk"]`, between two nets `["d=out", "s=vdd"]`. A net is a name in the instance `path`, or a full name from the top. Each device then has its `pins` on them, in the order of `nets`. For one device and where its values come from: `resolve_element`."""
    return _call(
        handle, "devices", path, _opt(kind), _page_limit(limit), _opt(cursor), _names(nets)
    )


@mcp.tool()
def element_info(handle: str, path: str) -> str:
    """One element or instance by its instance path (`x1.xinv.m3`): type, nodes, model or callee, the parameters as written, and where it is. A pin on a node that a `.connect` statement replaces also gives `joined_net`, the net that HSPICE uses. In a subckt whose netlist is a DSPF, a path of the hierarchy it was extracted from (`xtop.xb0.xi0.mn1`) answers for the flattened device (`xtop.mxb0/xi0/mn1`), with a caveat."""
    return _call(handle, "element_info", path)


@mcp.tool()
def resolve_param(handle: str, scope_path: str, name: str) -> str:
    """The value of parameter `name` as seen in the instance `scope_path` (`""`: the top level), under `.option parhier`, with the chain of definitions that gave it."""
    return _call(handle, "resolve_param", scope_path, name)


@mcp.tool()
def resolve_element(handle: str, path: str) -> str:
    """The numeric parameters of one element (R value, W, L, m, ...) by its instance path, each with its chain of definitions."""
    return _call(handle, "resolve_element", path)


@mcp.tool()
def resolve_model(
    handle: str,
    path: str,
    names: Optional[list[str]] = None,
    limit: int = 50,
    cursor: Optional[str] = None,
) -> str:
    """The `.model` card that one element uses (a MOSFET's bin, as HSPICE chooses it from L, W and NF; the card of an R, C, L, diode or BJT), and the card's parameters (`vth0`, `tox`, ...) evaluated where the card is defined (a card inside a PDK wrapper subckt with that instance's parameters, and the corner's), each with its chain, paged. `names`: only these parameters (all when omitted). The values are those written on the card, not the simulator's effective values."""
    return _call(handle, "resolve_model", path, names or None, _page_limit(limit), _opt(cursor))


@mcp.tool()
def net_info(
    handle: str,
    scope_path: str,
    net: str,
    view: str = "logical",
    limit: int = 50,
    cursor: Optional[str] = None,
) -> str:
    """The pins on net `net` in the instance `scope_path` (`""`: the top level) alone, with their roles (MOSFET `d g s b`, `X` lines by port name), paged (with all levels below, and for a net with many pins: `net_summary`); DSPF parasitics of the net (with `.option sim_dspf`, also from a `*|NET` path such as `XB0/mid` below the scope, or from the net above that ports join it to: `dspf_net` and `dspf_scope` then name the block). `view`: `logical` (a DSPF net as one net, without parasitic R/C) or `physical` (the nodes as written). `net` can be an HSPICE full node name such as `x1.xm1.n1` with `scope_path` `""`: the answer gives the instance in `scope`. The nodes that `.connect` joins are one net, named by the node that HSPICE keeps."""
    return _call(
        handle, "net_info", scope_path, net, _opt(view) or "logical", _page_limit(limit), _opt(cursor)
    )


@mcp.tool()
def trace_net(
    handle: str,
    scope_path: str,
    net: str,
    direction: str = "down",
    depth: int = 3,
    limit: int = 50,
    cursor: Optional[str] = None,
) -> str:
    """Where net `net` of the instance `scope_path` itself goes through ports (through gates and transistors: `trace_signal`): `down` into instances, `up` to the parent, or `both`, up to `depth` steps, nearest first, paged. Ground and `.global` nets are not followed (they connect by name). `net` can be an HSPICE full node name such as `x1.xm1.n1` with `scope_path` `""`."""
    return _call(
        handle,
        "trace_net",
        scope_path,
        net,
        _opt(direction) or "down",
        depth,
        _page_limit(limit),
        _opt(cursor),
    )


@mcp.tool()
def trace_signal(
    handle: str,
    scope_path: str,
    net: str,
    direction: str = "back",
    to: Optional[str] = None,
    depth: Optional[int] = None,
    registers: str = "stop",
    limit: int = 50,
    cursor: Optional[str] = None,
) -> str:
    """Follows a signal through gates, transistors, blocks and all levels of the hierarchy, in one call: `back` to what decides net `net` of the instance `scope_path` (`""`: the top level), `forward` to what follows it, or, with `to`, the shortest way between the two nets, whichever way the signal goes. What drives and what is read comes from the transistors, so the names do not matter. `steps` (paged, nearest first): `net` is set by the instance `by` (a gate or a register, with its `cell`, its output `pin`, and `from`: its input pins with their nets), or by devices of the instance `by` (then `through`: `transistors`, `pass transistor`, `resistor`, ...). `inverts`: the net goes down when its input goes up. `register`: the net follows its input only through a state (a latch, a flip-flop, a memory cell). `ends`: where the trace stops, each kind with its `count` and the places `at`: `register`, `source`, `port` (of the top level), `supply`, `undriven`, `constant` (set by supplies alone), `unread`, `inside` (read in a cell, and no pin of the cell follows it), `unknown` (the deck does not have the subckt), `depth`. A trace stops at registers; `registers` `through` goes on behind them. `depth`: how many steps far (20 when omitted; with `to` as far as it takes). A row with `for` stands for `count` steps; `all_steps` counts them."""
    return _call(
        handle,
        "trace_signal",
        scope_path,
        net,
        _opt(direction) or "back",
        _opt(to),
        depth,
        _opt(registers) or "stop",
        _page_limit(limit),
        _opt(cursor),
    )


@mcp.tool()
def net_summary(
    handle: str, scope_path: str, net: str, limit: int = 50, cursor: Optional[str] = None
) -> str:
    """What is on net `net` of the instance `scope_path` (`""`: the top level), in it and in all instances below, for a net of any size (a supply, a clock, a reset): the number of `pins` of devices; `devices`: these pins by kind, model and pin, each with its `count` and the `first` device; `cells`: the gates and registers on it, by subckt and pin (`drives`: that pin is an output); `parts` (paged, most pins first): which blocks and devices of one level have how many `pins` on it. `level` is that level: where the net has more than one block. Ask with a part as `scope_path` for what is in it. `outside`: the pins outside of `scope_path`. `supply`: `power` or `ground`. `names`: other names of the net, where a wire joins them (a source of 0 V, resistors of an extraction); `wires` counts these resistors."""
    return _call(handle, "net_summary", scope_path, net, _page_limit(limit), _opt(cursor))


@mcp.tool()
def level_info(
    handle: str, path: str = "", limit: int = 50, cursor: Optional[str] = None
) -> str:
    """One level of the hierarchy in a few rows: what is in the instance `path` (`""`: the top level). Start here with a netlist that you do not know, and go down with the names of the instances. `ports`: the ports of the instance by what they do (`in`, `out`, `inout`, `supply`, `unused`), which is read from the transistors, each with the net outside. `kinds`: how many instances of each `cell`, and devices of each `model`. `lines` (paged, the instances with the most transistors first, then the devices): `name`, `cell` with its pins by what they do, or `kind`, `model` and `pins`, each pin with its net in this level; and `params`. Buses and arrays are folded: `d[{0..7}]` is on `n{8..15}` one by one, and a row with `for` stands for `count` lines. `wire_resistors`, `wire_capacitors`: lines of an extraction that are left out."""
    return _call(handle, "level_info", path, _page_limit(limit), _opt(cursor))


@mcp.tool()
def more(handle: str, cursor: str, limit: int = MAX_PAGE) -> str:
    """The next items of a list that an answer shows only in part (the `.param` lines of a subckt, the pins or the overrides of an `X` line, the steps of a `chain`, `caveats`, model names, the inputs `in` of a block in `level_info`, ...). Such an answer has `more`: one entry for each such list, with `list` (where the list is in the answer, as a JSON pointer such as `/params/0/chain`), `shown`, `total` and `cursor`. `cursor`: that `cursor`, or the `next_cursor` of the page before. The answer: `list`, `items` (written as in the first answer), `total`, and `next_cursor` (`null` on the last page)."""
    return _reply(handle, lambda net: _more(net, cursor, limit))


def main() -> None:
    mcp.run("stdio")
