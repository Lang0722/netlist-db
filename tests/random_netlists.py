#!/usr/bin/env python3
"""Asks the tools about small random netlists, and compares each answer with one that
this script finds by itself.

A test with an expected text only has the netlists that somebody thought of. Here the
netlists come from a generator, and the right answer from the plain way: every instance is
written out (`Flat`), and the pins and the devices are counted.

  nets       what is on a net: `circuit_net`, and `net_summary` and `devices` of `spice_query`
  filters    how many devices fit: `circuit_devices` with nets, pins, paths and kinds
  widths     the value of a parameter that several levels have: `circuit_devices` with
             `w<2u`, `circuit_values`, and the parameters in `circuit_level`
  gates      what decides a net: `circuit_trace` through gates whose inputs are known
  versions   `circuit_compare`: lines in another order are no difference, a pin on another net
             is one; `circuit_save_cell`: the saved cell has the same devices in a testbench
  sharing    `circuit_checks` of a cell that is used n times: n times what it has when each
             instance has a cell of its own
  again      the files change while `netlist-mcp` is open: it answers as one that was started
             just now. So does `circuit-engine` that reads each state of them, and about the
             netlist with older texts in place of files: as one that was started with them

    python3 tests/random_netlists.py                    # as ctest runs it
    python3 tests/random_netlists.py --seeds 0 2000     # many more, by hand
    python3 tests/random_netlists.py nets --seeds 17 18 # one netlist again

A wrong answer is printed with its seed, and the netlist of the first one is kept in the
folder given by --keep.
"""
import argparse
import collections
import fnmatch
import json
import os
import random
import re
import subprocess
import sys
import tempfile

from repo import tool

SHARED = ["0", "vdd!"]  # the nets of all levels
PINS = {"n": "dgsb", "p": "dgsb", "r": "12", "c": "12", "v": "12", "z": "12"}


# ------------------------------------------------------------------ the tools

class Server:
    """A tool that answers each line with a line."""

    def __init__(self, name, *arguments):
        self.process = subprocess.Popen([tool(name), *arguments], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                        text=True, encoding="utf-8")

    def line(self, text):
        self.process.stdin.write(text + "\n")
        self.process.stdin.flush()
        answer = self.process.stdout.readline()
        if not answer:
            raise SystemExit(f"the tool ended (exit status {self.process.wait()}) at: {text}")
        return json.loads(answer)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.process.stdin.close()
        self.process.wait()


class Agent(Server):
    """The tools of an agent."""

    def __init__(self, netlist):
        super().__init__("netlist-mcp", netlist)

    def ask(self, name, **arguments):
        """The text of `circuit_NAME`, and whether it is an error."""
        call = {"name": "circuit_" + name, "arguments": arguments}
        answer = self.line(json.dumps(
            {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": call}))["result"]
        return answer["content"][0]["text"], answer.get("isError", False)


class Query(Server):
    def __init__(self, netlist):
        super().__init__("spice_query", netlist)

    def ask(self, *words):
        return self.line("\t".join(words))


# --------------------------------------------------------------- the netlists

# `devices`: (name, kind, nets, value); `calls`: (name, cell, nets, the `wn` on the line or None)
Cell = collections.namedtuple("Cell", "ports devices calls")


def random_cells(rng, zero_volt=False):
    """{name: Cell}, "" for the top level. A cell only uses those before it."""
    cells = {}

    def devices(local, count):
        found = []
        for k in range(count):
            what = rng.random()
            if what < 0.35:  # an inverter, or nearly one
                out, gate = rng.choice(local), rng.choice(local)
                found.append((f"mp{k}", "p", [out, gate, "vdd!", "vdd!"],
                              rng.choice(["1u", "2u", "'2*wn'"])))
                found.append((f"mn{k}", "n", [out, gate, "0", "0"],
                              rng.choice(["1u", "wn", "'wn*3'"])))
            elif what < 0.65:
                nets = [rng.choice(local) for _ in range(3)]
                body = rng.choice(["0", "0", rng.choice(local)])
                found.append((f"m{k}", "n", nets + [body], rng.choice(["1u", "2u", "wn"])))
            elif what < 0.85:
                found.append((f"r{k}", "r", [rng.choice(local) for _ in range(2)], "1k"))
            else:
                found.append((f"c{k}", "c", [rng.choice(local) for _ in range(2)], "1p"))
        return found

    def calls(local, count):
        names = [name for name in cells if name]
        found = []
        for k in range(count if names else 0):
            cell = rng.choice(names)
            found.append((f"x{k}", cell, [rng.choice(local) for _ in cells[cell].ports],
                          rng.choice([None, None, "1u", "3u", "'wn*2'"])))
        return found

    for k in range(rng.randint(2, 5)):
        ports = [f"p{n}" for n in range(rng.randint(1, 4))]
        local = ports + [f"n{n}" for n in range(rng.randint(0, 3))] + SHARED
        cells[f"blk{k}"] = Cell(ports, devices(local, rng.randint(1, 4)),
                                calls(local, rng.randint(0, 3)))
    local = [f"n{k}" for k in range(4)] + SHARED
    top = devices(local, rng.randint(0, 3)) + [("v0", "v", ["vdd!", "0"], "1")]
    if zero_volt:
        top.append(("v1", "z", ["n0", rng.choice(local)], "0"))
    cells[""] = Cell([], top, calls(local, rng.randint(1, 4)))

    used = set()

    def use(name):
        used.add(name)
        for call in cells[name].calls:
            use(call[1])

    use("")
    return {name: cell for name, cell in cells.items() if name in used}


def with_own_cells(cells):
    """The same circuit with a cell for each instance, `blk1_u7`."""
    found = {}

    def copy(name):
        ports, devices, calls = cells[name]
        calls = [(call, copy(cell), nets, width) for call, cell, nets, width in calls]
        own = f"{name}_u{len(found)}" if name else ""
        found[own] = Cell(ports, devices, calls)
        return own

    copy("")
    return found


def text_of(cells, top_name="wt", order=None):
    """The netlist. Each cell has a parameter `wn`; `top_name`: how the formulas of the top level
    call theirs. `order`: puts the lines of each level in another one"""
    out = ["* random", ".global vdd!"]
    shape = {"n": "nch w={} l=100n", "p": "pch w={} l=100n"}

    def lines(name):
        _, devices, calls = cells[name]
        found = [" ".join([device, *nets, shape.get(kind, "{}").format(value)])
                 for device, kind, nets, value in devices]
        found += [" ".join([call, *nets, cell, *([f"wn={width}"] if width else [])])
                  for call, cell, nets, width in calls]
        if name == "" and top_name != "wn":
            found = [re.sub(r"\bwn\b(?!=)", top_name, line) for line in found]
        if order:
            order.shuffle(found)
        out.extend(found)

    for name, cell in cells.items():
        if name:
            out.append(" ".join([".subckt", name, *cell.ports, "wn=1u"]))
            lines(name)
            out.append(".ends")
    out.append(f".param {top_name}=1u")
    lines("")
    out += [".model nch nmos level=1 vto=0.4", ".model pch pmos level=1 vto=-0.4", ".end"]
    return "\n".join(out) + "\n"


def inside(path, name):
    return f"{path}.{name}" if path else name


class Flat:
    """Every instance written out."""

    def __init__(self, cells):
        self.devices = []  # (path of the level, name, kind, full names of the nets, value)
        self.names = {}  # {path of a level: {name of a net in it: its full name}}
        self.cell = {}  # {path of a level: its cell}
        self.cells = cells
        self._enter("", "", {})

    def _enter(self, name, path, nets_of_ports):
        own = dict(nets_of_ports)

        def full(net):
            return net if net in SHARED else own.setdefault(net, inside(path, net))

        ports, devices, calls = self.cells[name]
        self.cell[path] = name
        for device, kind, nets, value in devices:
            self.devices.append((path, device, kind, [full(net) for net in nets], value))
        given = [[full(net) for net in nets] for _, _, nets, _ in calls]
        self.names[path] = own
        for (call, cell, _, _), nets in zip(calls, given):
            self._enter(cell, inside(path, call), dict(zip(self.cells[cell].ports, nets)))

    def below(self, level):
        return [one for one in self.devices
                if level == "" or one[0] == level or one[0].startswith(level + ".")]

    def full(self, level, net):
        return self.names[level].get(net, net)


# ----------------------------------------------------------------- the checks

class Run:
    """The netlists of one check, and what was wrong."""

    def __init__(self, folder, keep):
        self.folder, self.keep = folder, keep
        self.asked = self.wrong = 0
        self.seed = 0

    def write(self, text, name="deck.sp"):
        path = os.path.join(self.folder, name)
        with open(path, "w", encoding="utf-8") as out:
            out.write(text)
        return path

    def check(self, right, question, *shown):
        self.asked += 1
        if right:
            return
        self.wrong += 1
        if self.wrong <= 5:
            print(f"--- seed {self.seed}: {question}")
            for one in shown:
                print("   ", str(one)[:600].replace("\n", "\n    "))
        if self.wrong == 1 and self.keep:
            os.makedirs(self.keep, exist_ok=True)
            with open(os.path.join(self.folder, "deck.sp"), encoding="utf-8") as deck, \
                    open(os.path.join(self.keep, f"random_{self.seed}.sp"), "w",
                         encoding="utf-8") as out:
                out.write(deck.read())


def whole(text):
    return int(text.replace(",", ""))


def fitting(text):
    """How many devices of the circuit an answer of `circuit_devices` has."""
    said = re.search(r"\. ([\d,]+)(?: \(([\d,]+) in the circuit\))? fits? ", text)
    return whole(said.group(2) or said.group(1)) if said else None


def nets(run, rng):
    has_zero = rng.random() < 0.3
    cells = random_cells(rng, has_zero)
    # (a cell around one device counts as the device, with the pins of the cell: docs/QUERIES.md.
    # With this transistor between nets of its own no cell is one)
    for name, cell in cells.items():
        if name:
            cell.devices.append(("mz", "n", ["nz0", cell.ports[0], "nz1", "0"], "1u"))
    flat = Flat(cells)
    netlist = run.write(text_of(cells))
    # A source of 0 V is a wire for the library, which reads through it. (circuit_net stops there.
    # Where it ties a signal to a supply the two stay apart: src/signal/wires.cc)
    other = {}

    def joined(net):
        while net in other:
            net = other[net]
        return net

    is_tied = False
    for _, _, kind, ends, _ in flat.devices:
        if kind == "z":
            is_tied = bool(set(SHARED) & set(ends))
            if joined(ends[0]) != joined(ends[1]):
                other[joined(ends[0])] = joined(ends[1])

    with Agent(netlist) as agent, Query(netlist) as query:
        for _ in range(12):
            level = rng.choice(list(flat.names))
            net = rng.choice([*flat.names[level], *SHARED])
            full = flat.full(level, net)
            right = sorted(f"{inside(path, name)} {PINS[kind][k]}"
                           for path, name, kind, ends, _ in flat.devices
                           for k, end in enumerate(ends) if end == full)
            text, is_error = agent.ask("net", net=net, path=level)
            many = re.match(r".*?, ([\d,]+) pins? in all levels", text)
            if many:
                run.check(whole(many.group(1)) == len(right), f"circuit_net {net} in {level!r}",
                          text, right)
            else:
                said = re.findall(r"^  (\S+ \w+): ", text, re.M)
                for bulks in re.findall(r"^Bulks \(\d+\): (.*)$", text, re.M):
                    said += re.findall(r"(\S+ \w+) \(", bulks)
                run.check(sorted(said) == right and (not is_error or not right),
                          f"circuit_net {net} in {level!r}", text, right)
            if is_tied:
                continue
            pins = [one for one in flat.devices for end in one[3] if joined(end) == joined(full)]
            here = sum(one in flat.below(level) for one in pins)
            answer = query.ask("net_summary", level, net, "1000", "")
            said = (answer.get("pins", 0), answer.get("outside") or 0)
            run.check(said == (here, len(pins) - here), f"net_summary {net} in {level!r}",
                      str(answer), (here, len(pins) - here))
            wanted = [net, *rng.sample([*flat.names[level], *SHARED], rng.choice([0, 0, 1]))]
            right = sorted(inside(one[0], one[1]) for one in flat.below(level)
                           if all(any(joined(end) == joined(flat.full(level, name))
                                      for end in one[3]) for name in wanted))
            answer = query.ask("devices", level, "", "1000", "", ",".join(wanted))
            rows = answer.get("items") or answer.get("devices", {}).get("items") or []
            run.check(sorted(row.get("path") or row["name"] for row in rows) == right,
                      f"devices on {wanted} in {level!r}", str(answer), right)


def filters(run, rng):
    cells = random_cells(rng, rng.random() < 0.3)
    flat = Flat(cells)
    with Agent(run.write(text_of(cells))) as agent:
        for _ in range(15):
            level = rng.choice(list(flat.names))
            words, tests = [], []
            for _ in range(rng.randint(1, 3)):
                what, is_wanted = rng.random(), rng.random() < 0.6
                sign = "=" if is_wanted else "!="
                if what < 0.6:
                    net = rng.choice([*flat.names[level], *SHARED])
                    pin = rng.choice(["net", "net", "g", "d", "s", "b"])
                    if pin != "net" and not any(pin in PINS[one[2]] for one in flat.devices):
                        continue
                    words.append(f"{pin}{sign}{net}")

                    def fits(one, pin=pin, full=flat.full(level, net), is_wanted=is_wanted):
                        if pin != "net" and pin not in PINS[one[2]]:
                            return False
                        ends = one[3] if pin == "net" else [one[3][PINS[one[2]].index(pin)]]
                        return (full in ends) == is_wanted
                elif what < 0.85:
                    path = rng.choice(list(flat.names))
                    pattern = rng.choice([path, path + "*", "*" + path[-2:], "x?", "x?.x*",
                                          "*x1*"]) or "x0"
                    words.append(f"path{sign}{pattern}")

                    def fits(one, pattern=pattern, is_wanted=is_wanted):
                        return fnmatch.fnmatchcase(one[0], pattern) == is_wanted
                else:
                    kind, name = rng.choice([("n", "nmos"), ("p", "pmos"), ("r", "resistor")])
                    words.append(f"type={name}")

                    def fits(one, kind=kind):
                        return one[2] == kind
                tests.append(fits)
            if not words:
                continue
            where = " ".join(words)
            right = sum(all(test(one) for test in tests) for one in flat.below(level))
            text, is_error = agent.ask("devices", where=where, path=level)
            # (an error, such as a kind that the netlist does not have, is right when none fits)
            run.check(right == 0 if is_error else fitting(text) == right,
                      f"circuit_devices {where!r} in {level!r}", text, f"right: {right}")


def micro(text):
    """`2u`, `800n`: in units of 1u."""
    number, unit = re.fullmatch(r"([\d.]+)([a-z]?)", text).groups()
    return float(number) * {"u": 1, "n": 1e-3, "m": 1e3, "": 1e6}[unit]


def widths(run, rng):
    """`parhier=global`, as HSPICE has it unless it is told something else: of a name that several
    levels have, the one closest to the top wins, also over the value on the line of an
    instance."""
    cells = random_cells(rng)
    flat = Flat(cells)
    top_name = rng.choice(["wn", "wt"])  # (`wn` of the top level wins over that of each cell)

    def value(text, wn):
        factor = {"wn": 1, "'2*wn'": 2, "'wn*2'": 2, "'wn*3'": 3}.get(text)
        return micro(text) if factor is None else factor * wn

    given = {call: value(width, 1) for call, _, _, width in cells[""].calls if width}

    def wn(level):
        return 1 if top_name == "wn" or not level else given.get(level.split(".")[0], 1)

    sizes = [(inside(one[0], one[1]), value(one[4], wn(one[0])))
             for one in flat.devices if one[2] in "np"]
    signs = {"=": lambda a, b: a == b, "!=": lambda a, b: a != b, "<": lambda a, b: a < b,
             "<=": lambda a, b: a <= b, ">": lambda a, b: a > b, ">=": lambda a, b: a >= b}
    with Agent(run.write(text_of(cells, top_name))) as agent:
        for sign in signs if sizes else ():
            size = rng.choice([1, 2, 3, 4, 6, 9])
            right = sum(signs[sign](one, size) for _, one in sizes)
            text, is_error = agent.ask("devices", where=f"w{sign}{size}u type=?mos", path="")
            run.check(right == 0 if is_error else fitting(text) == right,
                      f"circuit_devices w{sign}{size}u", text, f"right: {right}")
        for path, size in rng.sample(sizes, min(5, len(sizes))):
            text, _ = agent.ask("values", path=path, names=["w"])
            said = re.search(r"^w = ([\d.]+[a-z]?)", text, re.M)
            run.check(said and abs(micro(said.group(1)) - size) < 1e-6,
                      f"circuit_values w of {path}", text, f"right: {size}u")
        levels = [level for level in flat.names if level]
        for level in rng.sample(levels, min(5, len(levels))):
            text, _ = agent.ask("level", path=level)
            said = re.search(r"^Parameters: wn=(?:'[^']*'=)?([\d.]+[a-z]?)", text, re.M)
            run.check(said and abs(micro(said.group(1)) - wn(level)) < 1e-6,
                      f"the parameters of {level}", text, f"right: {wn(level)}u")


# The output first
GATES = {
    "inv": ("y a", ["mp y a vdd! vdd! pch", "mn y a 0 0 nch"]),
    "nand2": ("y a b", ["mp1 y a vdd! vdd! pch", "mp2 y b vdd! vdd! pch", "mn1 y a m 0 nch",
                        "mn2 m b 0 0 nch"]),
    "nor2": ("y a b", ["mp1 m a vdd! vdd! pch", "mp2 y b m vdd! pch", "mn1 y a 0 0 nch",
                       "mn2 y b 0 0 nch"]),
    "aoi21": ("y a b c", ["mp1 m a vdd! vdd! pch", "mp2 m b vdd! vdd! pch", "mp3 y c m vdd! pch",
                          "mn1 y a k 0 nch", "mn2 k b 0 0 nch", "mn3 y c 0 0 nch"]),
}


def gates(run, rng):
    """Blocks of gates without loops: what decides an output is known from how they were made."""
    blocks = {name: (ports.split(), None) for name, (ports, _) in GATES.items()}
    inputs = ["in0", "in1", "in2"]

    def body(have, out, count):
        found, have = [], list(have)
        for k in range(count):
            name = rng.choice(list(blocks))
            nets = [out if k == count - 1 and out else f"w{k}"]
            nets += [rng.choice(have) for _ in blocks[name][0][1:]]
            found.append((f"x{k}", name, nets))
            have.append(nets[0])
        return found

    for k in range(rng.randint(1, 4)):
        ports = [f"i{n}" for n in range(rng.randint(1, 3))]
        blocks[f"mid{k}"] = (["o", *ports], body(ports, "o", rng.randint(1, 4)))
    top = body(inputs, "", rng.randint(3, 8))

    lines = ["* gates", ".global vdd!"]
    for name, (ports, calls) in blocks.items():
        lines.append(" ".join([".subckt", name, *ports]))
        lines += ([" ".join([call, *nets, cell]) for call, cell, nets in calls] if calls
                  else [f"{line} w=1u l=100n" for line in GATES[name][1]])
        lines.append(".ends")
    lines += [" ".join([call, *nets, cell]) for call, cell, nets in top]
    lines += ["v0 vdd! 0 1", ".model nch nmos level=1", ".model pch pmos level=1", ".end"]

    def decided_by(calls, net):
        """The inputs of a block of gates that decide a net in it."""
        for _, cell, nets in calls:
            if nets[0] != net:
                continue
            ports, inner = blocks[cell]
            read = set(ports[1:]) if inner is None else decided_by(inner, ports[0])
            return set().union(*(decided_by(calls, nets[ports.index(port)]) for port in read))
        return {net}

    with Agent(run.write("\n".join(lines) + "\n")) as agent:
        for _, _, (net, *_) in top:
            text, _ = agent.ask("trace", net=net, path="", depth=100)
            # (`in{0,2}` and `in{0..2}` are several)
            said = set(re.findall(r"\bin\d\b", text))
            for some in re.findall(r"\bin\{([^}]*)\}", text):
                for part in some.split(","):
                    first, _, last = part.partition("..")
                    said |= {f"in{k}" for k in range(int(first), int(last or first) + 1)}
            right = decided_by(top, net)
            run.check(said == right, f"circuit_trace back from {net}", text, sorted(right))


def versions(run, rng):
    cells = random_cells(rng)
    flat = Flat(cells)
    same = run.write(text_of(cells, order=random.Random(run.seed)), "same.sp")
    # one pin of one device goes to another net
    name = rng.choice([name for name in cells if cells[name].devices])
    place = rng.randrange(len(cells[name].devices))
    device, kind, ends, value = cells[name].devices[place]
    pin = rng.randrange(len(ends))
    local = [*(cells[name].ports or ["n0", "n1"]), *SHARED]
    moved = list(ends)
    moved[pin] = rng.choice([net for net in local if net != ends[pin]])
    devices = list(cells[name].devices)
    devices[place] = (device, kind, moved, value)
    other = run.write(text_of({**cells, name: cells[name]._replace(devices=devices)}), "other.sp")
    with Agent(run.write(text_of(cells))) as agent:
        text, _ = agent.ask("compare", file=same)
        run.check("The circuit is the same" in text, "circuit_compare, lines in another order",
                  text)
        if sorted(moved) != sorted(ends):  # (else a resistor is only the other way round)
            text, _ = agent.ask("compare", file=other)
            run.check("The circuit is the same" not in text and device in text,
                      f"circuit_compare, {device} in {name!r} with {moved}", text)
        levels = [level for level in flat.names if level]
        if not levels:
            return
        level = rng.choice(levels)
        saved = os.path.join(run.folder, f"saved_{run.seed}.sp")
        text, is_error = agent.ask("save_cell", cells=[level], file=saved)
        run.check(not is_error, f"circuit_save_cell {level}", text)
        if is_error:
            return

        def devices_in(answer):
            return sorted(re.findall(r"^  \d+ (\S+ .*)$", answer[0], re.M))

        # (the lines for a testbench, with the parameters that the instance has in the circuit)
        bench = "* testbench\n" + "\n".join(text.split("\n")[1:3]) + "\n.end\n"
        with Agent(run.write(bench, "bench.sp")) as alone:
            was = devices_in(agent.ask("devices", path=level))
            now = devices_in(alone.ask("devices", path="xdut"))
            run.check(was == now, f"the devices of {level} in its saved cell", was, now, bench)


def sharing(run, rng):
    cells = random_cells(rng)

    def found(name, text):
        """{a check: how often the circuit has it}"""
        counts = collections.Counter()
        with Agent(run.write(text, name)) as agent:
            answer, _ = agent.ask("checks", path="")
        for line in answer.split("\n"):
            one = re.match(r"(?:error|warning|note): (.*?) ?\[(.*)\]$", line)
            if one:
                copies = re.search(r"([\d,]+) copies", one.group(2))
                counts[re.sub(r"_u\d+", "", one.group(1))] += whole(copies.group(1)) if copies else 1
        # (8 or more that are alike are told in one row)
        return None if "Those that are alike are in one row" in answer else counts

    own, shared = found("own.sp", text_of(with_own_cells(cells))), found("deck.sp", text_of(cells))
    if own is not None and shared is not None:
        run.check(own == shared, "circuit_checks with a cell for each instance", own - shared,
                  shared - own)


def again(run, rng):
    def files_of(cells, threshold, corner):
        """{name: text}: the cells and the models are in files of their own."""
        lines = text_of(cells).splitlines()
        first = next((k for k, line in enumerate(lines) if line.startswith(".subckt")), 2)
        end = max((k + 1 for k, line in enumerate(lines) if line == ".ends"), default=2)
        models = [line for line in lines if line.startswith(".model")]
        top = [line for line in lines[end:] if line not in models]
        section = "\n".join([".lib {}", *models, ".endl", ""])
        return {"deck.sp": "\n".join([*lines[:first], ".include 'cells.inc'",
                                      f".lib 'models.lib' {corner}", *top, ""]),
                "cells.inc": "\n".join([*lines[first:end], ""]),
                "models.lib": section.format("tt").replace("0.4", threshold) + section.format("ff")}

    def write(files):
        for name in ("deck.sp", "cells.inc", "models.lib"):
            if name in files:
                run.write(files[name], name)
            elif os.path.exists(path := os.path.join(run.folder, name)):
                os.remove(path)

    cells, threshold, corner = random_cells(rng), "0.4", "tt"
    files = files_of(cells, threshold, corner)
    write(files)
    netlist = os.path.join(run.folder, "deck.sp")
    with Agent(netlist) as agent, Server("circuit-engine") as engine:
        for _ in range(4):
            was = files
            change = rng.choice(["value", "value", "cells", "models", "corner", "gone", "nothing"])
            if change == "value":
                name = rng.choice([name for name in cells if cells[name].devices])
                device, kind, ends, _ = cells[name].devices[-1]
                value = f"{rng.randint(1, 9)}u"
                cells = {**cells, name: cells[name]._replace(
                    devices=[*cells[name].devices[:-1], (device, kind, ends, value)])}
            elif change == "cells":
                cells = random_cells(rng)
            elif change == "models":
                threshold = f"0.{rng.randint(1, 9)}"
            elif change == "corner":
                corner = rng.choice(["tt", "ff", "ss"])  # (there is no ss)
            files = files_of(cells, threshold, corner)
            if change == "gone":
                del files[rng.choice(["cells.inc", "models.lib"])]
            write(files)

            flat = Flat(cells)
            level = rng.choice(list(flat.names))
            net = rng.choice([*flat.names[level], *SHARED])
            with Agent(netlist) as fresh:
                for question, given in [("overview", {}), ("level", {"path": level}),
                                        ("net", {"net": net, "path": level}), ("checks", {}),
                                        ("devices", {"where": "w>=2u"})]:
                    text, is_error = agent.ask(question, **given)
                    text = re.sub(r"^\(The files of .* have changed since .*\)\n", "", text)
                    right = fresh.ask(question, **given)
                    run.check((text, is_error) == right, f"{question} after {change}", text,
                              right[0])

            older = [field for k, name in enumerate(name for name in was
                                                    if was[name] != files.get(name))
                     for field in (os.path.join(run.folder, name),
                                   run.write(was[name], f"older{k}.txt"))]
            texts = [word for k in range(0, len(older), 2) for word in ("--text", *older[k:k + 2])]
            questions = ("cells", "files", f"children\t{level}", "checks", "devices\t\t1000\t0")
            with Server("circuit-engine", netlist) as now, \
                    Server("circuit-engine", *texts, netlist) as then:
                right = {fresh: [fresh.line(question) for question in questions]
                         for fresh in (now, then)}
                for fresh, given in rng.sample([(now, []), (then, older)], 2):
                    engine.line("\t".join(["read", netlist, "", *given]))
                    said = [engine.line(question) for question in questions]
                    run.check(said == right[fresh], f"read after {change} with {given}", said,
                              right[fresh])
                if not older:
                    continue
                changes = now.line("\t".join(["before", *older]))
                run.check(changes == now.line("\t".join(["since", *older])),
                          f"before and since with {older}", changes)
                now.line("\t".join(["propose", *older]))
                for version in ("was", "would"):
                    said = [now.line(f"{version}\t{question}") for question in questions]
                    run.check(said == right[then], f"{version} with {older}", said, right[then])


CHECKS = [nets, filters, widths, gates, versions, sharing, again]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", maxsplit=1)[0])
    parser.add_argument("checks", nargs="*", metavar="CHECK",
                        help=" ".join(check.__name__ for check in CHECKS))
    parser.add_argument("--seeds", nargs=2, type=int, default=(0, 60), metavar=("FIRST", "END"))
    parser.add_argument("--keep", help="the folder for the netlist of a wrong answer")
    options = parser.parse_args()
    known = {check.__name__: check for check in CHECKS}
    for name in options.checks:
        if name not in known:
            parser.error(f"there is no check {name}")
    wrong = 0
    for name in options.checks or known:
        with tempfile.TemporaryDirectory() as folder:
            run = Run(folder, options.keep)
            for run.seed in range(*options.seeds):
                known[name](run, random.Random(run.seed))
        print(f"{name}: {run.asked} answers, {run.wrong} wrong")
        wrong += run.wrong + (run.asked == 0)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
