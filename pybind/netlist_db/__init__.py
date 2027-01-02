"""Query HSPICE netlists (and DSPF files) without reading them into an LLM.

`load(path)` parses the deck once. Each method of `Netlist` answers one small
question as a `dict`. A query error is a `dict` with one key, `error`
(`kind`, `message`, `suggestions`); the kind `internal` is a bug in the
library. Only `load` raises: `OSError` when the top file cannot be read,
`ValueError` for a bad option, `RuntimeError` for a bug.

The lists that can have very many items (subckt rows, element lines,
instances, devices, the pins on a net, the steps of a signal, diagnostics) come
in pages: `limit` (any number; a page holds as many items as asked) and `cursor`
(the `next_cursor` of the page before). Every other list of an answer is whole.

`level_info`, `net_summary`, `trace_signal` and `devices` with `nets` go through
the connections of the circuit, whatever the names are. They are the ones for a
netlist that is too large to read. What differs only in the numbers of its names
is one row: `x{i}.y` for `i=0..31`.
"""

from __future__ import annotations

import json
import os
from typing import Any, Iterable, Optional, Tuple

from . import netlist_db as _native  # type: ignore[attr-defined]  # compiled, no stub

__all__ = ["Netlist", "load"]

_I64_MAX = (1 << 63) - 1


def _i64(x: Any) -> Any:
    """An `int` limited to the range of the native module (i64): a larger
    `limit` or `depth` has no bound. Other types go on as they are (the
    native module rejects them)."""
    if isinstance(x, int) and not isinstance(x, bool):
        return max(-_I64_MAX - 1, min(x, _I64_MAX))
    return x


class Netlist:
    """A loaded netlist. Load one with `load`."""

    __slots__ = ("_n",)

    def __init__(self, native: Any) -> None:
        self._n = native

    def summary(self) -> dict:
        """An overview: the files, the definitions, the root, the expanded
        totals, `parhier`, the counts of the diagnostics, the DSPF files."""
        return json.loads(self._n.summary())

    def diagnostics(
        self, level: Optional[str] = None, limit: int = 50, cursor: Optional[str] = None
    ) -> dict:
        return json.loads(self._n.diagnostics(level, _i64(limit), cursor))

    def analyses(self, limit: int = 50, cursor: Optional[str] = None) -> dict:
        """What the `.op`, `.dc`, `.ac` and `.tran` lines run, with their
        numbers computed: the temperatures, the loops (what each one changes,
        its points), the times of a `.tran`. And what the deck prints and
        measures: the `outputs` of `.print` and `.probe`, and the `measures`.
        A page is one of each of the three lists."""
        return json.loads(self._n.analyses(_i64(limit), cursor))

    def list_subckts(
        self,
        filter: Optional[str] = None,
        sort: str = "name",
        limit: int = 50,
        cursor: Optional[str] = None,
    ) -> dict:
        return json.loads(self._n.list_subckts(filter, sort, _i64(limit), cursor))

    def subckt_info(self, name: str, limit: int = 50, cursor: Optional[str] = None) -> dict:
        return json.loads(self._n.subckt_info(name, _i64(limit), cursor))

    def subckt_text(self, name: str, limit: int = 200, cursor: Optional[str] = None) -> dict:
        return json.loads(self._n.subckt_text(name, _i64(limit), cursor))

    def instances_of(self, name: str, limit: int = 50, cursor: Optional[str] = None) -> dict:
        return json.loads(self._n.instances_of(name, _i64(limit), cursor))

    def devices(
        self,
        path: str = "",
        kind: Optional[str] = None,
        limit: int = 50,
        cursor: Optional[str] = None,
        nets: Optional[Iterable[str]] = None,
    ) -> dict:
        """The devices of the flat circuit, one by one: those in the instance
        `path` and below it (`""`: all), of one `kind` (`mosfet`, `resistor`,
        ...; all when omitted). Each has its `path`, the full names of its
        `nodes` (two pins with one name are joined), its `model` with the
        `model_type` (`None`: the deck has no card of it), the `m` of its line
        times those of the instances above, and its `params` as numbers, sizes in
        meters. A value that only a simulator can compute is a `str`. An `X`
        line whose subckt the deck does not define is a device of the kind
        `instance`, with the subckt as `model`: a transistor of a PDK, for
        example.

            all = netlist.devices(limit=10**9)["devices"]["items"]

        `nets`: only the devices with a pin on each of these nets, wherever a
        net goes through the ports. `clk` and `xa.n1` are names in the instance
        `path`, or from the root; `g=clk` is for the pin too. Each device then
        has its `pins` on them.

            netlist.devices(nets=["d=out", "s=vdd"])
        """
        if isinstance(nets, str):
            nets = [nets]
        listed = [str(net) for net in nets or ()]
        return json.loads(self._n.devices(path, kind, _i64(limit), cursor, listed))

    def element_info(self, path: str) -> dict:
        return json.loads(self._n.element_info(path))

    def resolve_param(self, scope_path: str, name: str) -> dict:
        return json.loads(self._n.resolve_param(scope_path, name))

    def resolve_element(self, path: str) -> dict:
        return json.loads(self._n.resolve_element(path))

    def resolve_model(
        self,
        path: str,
        names: Optional[Iterable[str]] = None,
        limit: int = 50,
        cursor: Optional[str] = None,
    ) -> dict:
        """The `.model` card that the element at `path` uses (for a MOSFET,
        the bin it gets), and the card's parameters evaluated where the card
        is defined. `names`: only these parameters (all when omitted)."""
        if isinstance(names, str):
            names = [names]
        listed = [str(name) for name in names or ()]
        return json.loads(self._n.resolve_model(path, listed, _i64(limit), cursor))

    def net_info(
        self,
        scope_path: str,
        net: str,
        view: str = "logical",
        limit: int = 50,
        cursor: Optional[str] = None,
    ) -> dict:
        return json.loads(self._n.net_info(scope_path, net, view, _i64(limit), cursor))

    def trace_net(
        self,
        scope_path: str,
        net: str,
        direction: str = "down",
        depth: int = 3,
        limit: int = 50,
        cursor: Optional[str] = None,
    ) -> dict:
        """Where the net itself goes through the ports of the hierarchy. Through
        gates and transistors: `trace_signal`."""
        return json.loads(
            self._n.trace_net(
                scope_path, net, direction, _i64(depth), _i64(limit), cursor
            )
        )

    def trace_signal(
        self,
        scope_path: str,
        net: str,
        direction: str = "back",
        to: Optional[str] = None,
        depth: Optional[int] = None,
        registers: str = "stop",
        limit: int = 50,
        cursor: Optional[str] = None,
    ) -> dict:
        """The way of a signal through gates, transistors and blocks. `back`: what
        decides the net `net` of the instance `scope_path`. `forward`: what
        follows it. `to`: the shortest way between the two nets instead,
        whichever way the signal goes. `steps` are nearest first, and `ends` say
        where the trace stops: at registers, sources, ports. `depth`: how many
        steps far (20, and with `to` as far as it takes). `registers`:
        `through` goes on behind them."""
        return json.loads(
            self._n.trace_signal(
                scope_path, net, direction, to, _i64(depth), registers, _i64(limit), cursor
            )
        )

    def net_summary(
        self, scope_path: str, net: str, limit: int = 50, cursor: Optional[str] = None
    ) -> dict:
        """What is on a net in an instance and in all those below it: how many
        pins of devices by kind and model, which small cells, and how many pins
        each part of the level has. For a supply or a clock with millions of
        pins too; `net_info` lists the pins of one level."""
        return json.loads(self._n.net_summary(scope_path, net, _i64(limit), cursor))

    def level_info(
        self, path: str = "", limit: int = 50, cursor: Optional[str] = None
    ) -> dict:
        """What is in the instance `path`, one level deep: its ports with the nets
        outside, and its `lines` with their nets, where buses and arrays are one
        row each. The pins are sorted by what they do, which is read from the
        transistors: `in`, `out`, `inout`, `supply`, `unused`."""
        return json.loads(self._n.level_info(path, _i64(limit), cursor))


def load(
    path: str | os.PathLike,
    top: Optional[str] = None,
    lib_override: Optional[Iterable[Tuple[str | os.PathLike, str, str]]] = None,
    title_line: str = "auto",
) -> Netlist:
    """Load the deck `path`.

    `top`: the definition to use as the root of a bare netlist (`a>b` names a
    nested one). `lib_override`: `(file, from_section, to_section)` triples
    that switch `.lib` sections (another corner). `title_line`: `auto`, `yes`
    or `no` (how line 1 of the top file is read).
    """
    overrides = [(os.fsencode(f), a, b) for f, a, b in lib_override or ()]
    word = title_line.strip().lower()
    return Netlist(_native.load(os.fsencode(path), top, overrides, word))
