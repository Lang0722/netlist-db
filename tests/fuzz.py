#!/usr/bin/env python3
"""Looks for decks that break the tools, among many small random decks.

  mutations  lines of the decks of the repository and of the texts of
             tests/snippets.json, put together at random, with words and
             characters dropped, doubled, swapped or replaced:
             `spice_dump` must end, with no crash and in time
  circuit    netlists of MOSFETs with binned models, subckts with
             parameters and `.if` blocks: the MOSFETs of the circuit that
             `spice_elab` makes are the rows of `spice_models` (which reads
             every instance), and neither crashes
  usage      the same netlists under a hierarchy where the same instances
             come many times, some of it deeper than HSPICE reads and some
             of it calling itself: the counts of `spice_models --summary`,
             which reads each different instance once, are the tally of the
             rows of `spice_models`, with its messages
  cells      small subckts under each other with lines of every kind, whose
             instances differ in little: the circuit of `spice_elab`, which
             keeps each different cell once, is the one that it makes with
             a cell for each instance (`--no-share`)

    python3 tests/fuzz.py mutations --count 20000 --seed 1
    python3 tests/fuzz.py circuit --count 5000 --seed 1
    python3 tests/fuzz.py usage --count 5000 --seed 1
    python3 tests/fuzz.py cells --count 5000 --seed 1

A deck that fails is kept in the folder given by --keep (default
`fuzz_failures`).
"""
import argparse
import json
import multiprocessing
import os
import random
import re
import subprocess
import tempfile

from repo import ROOT, default_decks, run_stage, tool


def corpus_lines():
    """The lines that the mutations are made of."""
    with open(os.path.join(ROOT, "tests", "snippets.json"), encoding="ascii") as kept:
        texts = json.load(kept)
    for deck in default_decks():
        with open(os.path.join(ROOT, deck), encoding="utf-8", errors="replace") as source:
            texts.append(source.read())
    lines = set()
    for text in texts:
        lines.update(text.split("\n"))
    return sorted(line for line in lines if line.strip())


ODD = list("()'\"=,$*+{}<>?:!|&.\\/ \t") + ["\n", "\n+ ", " = ", "\r\n", "µ", "'", "("]


def mutate(rng, lines):
    """A small deck: a few lines of `lines`, changed here and there."""
    deck = [rng.choice(lines) for _ in range(rng.randint(1, 6))]
    for _ in range(rng.randint(0, 3)):
        k = rng.randrange(len(deck))
        line = deck[k]
        words = re.split(r"(\s+)", line)
        choice = rng.randrange(7)
        if choice == 0 and len(words) > 1:  # drop a word
            del words[rng.randrange(len(words))]
            line = "".join(words)
        elif choice == 1 and len(words) > 1:  # double a word
            at = rng.randrange(len(words))
            words.insert(at, words[at])
            line = "".join(words)
        elif choice == 2 and len(words) > 2:  # swap two words
            a, b = rng.randrange(len(words)), rng.randrange(len(words))
            words[a], words[b] = words[b], words[a]
            line = "".join(words)
        elif choice == 3 and line:  # drop a character
            at = rng.randrange(len(line))
            line = line[:at] + line[at + 1:]
        elif choice == 4:  # add an odd character
            at = rng.randint(0, len(line))
            line = line[:at] + rng.choice(ODD) + line[at:]
        elif choice == 5 and len(words) > 1:  # a word of another line
            other = re.split(r"\s+", rng.choice(lines))
            words[rng.randrange(len(words))] = rng.choice(other)
            line = "".join(words)
        else:  # break the line
            at = rng.randint(0, len(line))
            line = line[:at] + "\n+" + line[at:]
        deck[k] = line
    return "\n".join(deck) + rng.choice(["\n", "", "\n.end\n"])


def parse_breaks(path):
    """Whether `spice_dump` does not end as it should on the deck `path`."""
    try:
        result = subprocess.run([tool("spice_dump"), path], capture_output=True, timeout=120)
    except subprocess.TimeoutExpired:
        return "timeout"
    return None if result.returncode == 0 else f"exit code {result.returncode}"


SIZES = ["1e-7", "0.1u", "99.99999999999999n", "5e-7", "0.5u", "1u", "2u", "10u", "100n",
         "0.9999999999999u", "1.000000000000001u", "5e-8", "1e-5", "9.99u", "3u", "0.25u"]
ODD_SIZES = ["0", "-1u", "3", "OFF", "+", "(2u)", "2u*1", "2n7002", "1u.5", "''", "'", "1e", "x'y'",
             "nowhere"]
EDGES = ["5e-8", "1e-7", "5e-7", "1e-6", "1e-5", "1e-4", "1"]
MODEL_NAMES = ["nch", "pch", "nx", "nlv", "n1.x"]
SUBCKTS = ["inv", "nand", "cell", "buf", "mac"]
PARAMS = ["w", "l", "k", "wn", "lg"]
OPTIONS = [".option parhier=local", ".option parhier=global", ".option scale=1e-6",
           ".option scale=0.9", ".option scalm=0.5", ".option defl=2u defw=3u", ".option wl",
           ".option wnflag=0", ".option wnflag", ".option scale='2'", ".option wl=0", ".temp 50",
           ".option defl=0 scale=-1"]


class ModelDeck:
    """One random deck for the model selector.

    `noise` is the share of odd choices: a deck with little noise is one
    HSPICE would run, and most of its MOSFETs get a model; a noisy deck is
    mostly errors.
    """

    def __init__(self, rng):
        self.rng = rng
        self.noise = rng.choice([0.0, 0.02, 0.05, 0.1, 0.4])
        self.subckts = rng.sample(SUBCKTS, rng.randint(1, len(SUBCKTS)))
        self.ports = {name: rng.choice([1, 2, 2, 3]) for name in self.subckts}
        self.models = rng.sample(MODEL_NAMES[:4], rng.randint(1, 3))
        if self.odd():
            self.models.append(MODEL_NAMES[4])

    def odd(self):
        return self.rng.random() < self.noise

    def expr(self, depth):
        rng = self.rng
        if depth <= 0 or rng.random() < 0.3:
            return rng.choice(PARAMS) if rng.random() < 0.6 else rng.choice(SIZES)
        r = rng.random()
        if r < 0.6:
            return f"{self.expr(depth - 1)}{rng.choice('+-**/')}{self.expr(depth - 1)}"
        if r < 0.7:
            return f"({self.expr(depth - 1)})"
        if r < 0.8:
            return f"{self.expr(depth - 1)}>{self.expr(depth - 1)}?{self.expr(depth - 1)}:lg"
        if r < 0.95:
            name = rng.choice(["max", "min", "f1", "agauss"])
            return f"{name}({self.expr(depth - 1)},{self.expr(depth - 1)})"
        return f"abs(-{self.expr(depth - 1)})"

    def size(self):
        """A value of a size: a number, a parameter or an expression."""
        if self.odd():
            return self.rng.choice(ODD_SIZES)
        r = self.rng.random()
        if r < 0.6:
            return self.rng.choice(SIZES)
        if r < 0.8:
            return self.rng.choice(PARAMS)
        return f"'{self.expr(2)}'"

    def model(self, name):
        """The `.model` lines of one name: one model, or the bins of it."""
        rng = self.rng
        kind = rng.choice(["nmos", "pmos", "NMOS"])
        if self.odd():
            kind = rng.choice(["d", "npn", "r"])
        if rng.random() < 0.3:
            return [f".model {name} {kind} level={rng.choice(['54', '1', '72'])}"]
        finfet = rng.random() < 0.15
        edges = sorted(rng.sample(EDGES, rng.randint(2, 5)), key=float)
        lines = []
        for k in range(len(edges) - 1):
            limits = {"lmin": edges[k], "lmax": edges[k + 1], "wmin": rng.choice(EDGES[:2]),
                      "wmax": rng.choice(EDGES[4:])}
            if finfet:
                del limits["wmin"], limits["wmax"]
                limits["level"] = "72"
                limits[rng.choice(["nfinmin", "wsheetmin"])] = "1"
                limits[rng.choice(["nfinmax", "wsheetmax"])] = rng.choice(["3", "9", "1e-5"])
            if rng.random() < 0.15:
                limits[rng.choice(sorted(limits))] = f"'{self.expr(1)}'"
            if self.odd():
                del limits[rng.choice(sorted(limits))]
            if self.odd():
                limits["LMIN"] = "5"
            suffix = str(k + 1)
            if self.odd():
                suffix = rng.choice(["a", "1.2", ""])
            text = " ".join(f"{key}={value}" for key, value in limits.items())
            lines.append(f".model {name}.{suffix} {kind} {text}")
        return lines

    def mosfet(self, k):
        rng = self.rng
        nodes = rng.choice(["d g s b", "d g s b", "d g s b", "d g s"])
        if self.odd():
            nodes = rng.choice(["d g s b e", "d g s b e f g2", "d g s b 5", "d g s b e f g h",
                                "d g s b nch", "d g s nch b", "d g"])
        model = rng.choice(self.models)
        if self.odd():
            model = rng.choice(["nomodel", model.upper(), model + ".1"])
        r = rng.random()
        if r < 0.5:
            tail = f"l={self.size()} w={self.size()}"
        elif r < 0.8:
            tail = f"{self.size()} {self.size()}"
        elif r < 0.85:
            tail = f"{self.size()} w={self.size()}"
        elif r < 0.9:
            tail = f"W={self.size()} L={self.size()} {self.size()}"
        elif r < 0.95:
            tail = f"{self.size()}"
        else:
            tail = ""
        for key in ["nf", "m", "wnflag", "nfin", "wsheet"]:
            if rng.random() < 0.1:
                value = rng.choice(["1", "2", "4", "k", "1u"])
                if self.odd():
                    value = rng.choice(["0", "-1", "2.5", self.size()])
                tail += f" {key}={value}"
        return f"M{k} {nodes} {model} {tail}"

    def instance(self, k, inside):
        """An X line; `inside` is the subckts that can call themselves here."""
        rng = self.rng
        callable_ = [name for name in self.subckts if name not in inside]
        if not callable_:
            return self.mosfet(k)
        name = rng.choice(callable_)
        if self.odd():
            name = rng.choice(self.subckts + ["nosub"])
        count = self.ports.get(name, 2)
        if self.odd():
            count = rng.choice([1, 2, 3])
        nodes = " ".join("abc"[:count])
        keys = PARAMS + (["m", "nf"] if self.odd() else [])
        passed = " ".join(f"{rng.choice(keys)}={self.size()}" for _ in range(rng.randint(0, 3)))
        return f"X{k} {nodes} {name} {passed}"

    def level(self, depth, inside):
        """The lines of one level: parameters, models, MOSFETs, X lines, `.if` blocks."""
        rng = self.rng
        lines = []
        for k in range(rng.randint(1, 7)):
            r = rng.random()
            if r < 0.15:
                lines.append(f".param {rng.choice(PARAMS)}={self.size()}")
            elif r < 0.2:
                lines += self.model(rng.choice(MODEL_NAMES))
            elif r < 0.6:
                lines.append(self.mosfet(f"{depth}{k}"))
            elif r < 0.8:
                lines.append(self.instance(f"{depth}{k}", inside))
            elif r < 0.9 and depth < 3:
                lines.append(f".if ({self.expr(2)})")
                lines += self.level(depth + 1, inside)
                if rng.random() < 0.5:
                    lines.append(rng.choice([".else", f".elseif ({self.expr(1)})"]))
                    lines += self.level(depth + 1, inside)
                if not self.odd():
                    lines.append(".endif")
            elif r < 0.93:
                lines.append(f".param f1(x,y)='x+y*{self.expr(1)}'")
            elif self.odd() or r > 0.98:
                lines.append(rng.choice(OPTIONS))
        return lines

    def text(self):
        rng = self.rng
        lines = ["* fuzz"]
        if rng.random() < 0.3:
            lines.append(rng.choice([".option parhier=local", ".option parhier"]))
        if not self.odd():
            lines += [f".param {name}={rng.choice(SIZES)}" for name in PARAMS]
            lines.append(".param f1(x,y)='x+y'")
        for name in self.models:
            lines += self.model(name)
        # A subckt calls only the ones before it, so that most decks have no loop.
        for k, name in enumerate(self.subckts):
            ports = " ".join("abc"[:self.ports[name]])
            defaults = " ".join(
                f"{rng.choice(PARAMS)}={self.size()}" for _ in range(rng.randint(0, 3)))
            lines.append(f".subckt {name} {ports} {defaults}")
            lines += self.level(1, self.subckts[k:])
            if rng.random() < 0.1:
                lines += [".subckt inner a b", f"M1 a b a b {self.models[0]} l={self.size()}",
                          ".ends", "Xi a b inner"]
            lines.append(".ends")
        if rng.random() < 0.9:
            lines += self.level(0, [])
        return "\n".join(lines) + "\n"


class CellDeck:
    """A random deck of small subckts under each other, whose instances differ
    in little: few names and few values, and definitions of one name at many
    levels and in `.if` branches."""

    def __init__(self, rng):
        self.rng = rng
        self.lines = 0  # (each line has its own name)

    def atom(self):
        # (the two numbers near 1 are equal in a value, not in a condition)
        return self.rng.choice(["p", "p", "q", "q", "s", "s", "1", "2", "1.000000000000001"])

    def expr(self):
        a, b, c = self.atom(), self.atom(), self.atom()
        return self.rng.choice([a, a, f"{a}*2", f"{a}+{b}", f"f({a})", f"{a}>{b}", f"{a}=={b}",
                                f"{a}>{b}?{c}:2"])

    def value(self):
        return self.atom() if self.rng.random() < 0.5 else f"'{self.expr()}'"

    def simulated(self, node):
        """A value that only a simulation knows."""
        rng = self.rng
        variable = rng.choice([f"v({node})", f"v({node},a)", "time", f"f(v({node}))"])
        return rng.choice([f"'({self.expr()})*{variable}'", f"'{self.atom()}>1?{variable}:q'",
                           f"'{variable}>{self.atom()}?{self.expr()}:1'"])

    def keys(self, names):
        rng = self.rng
        return "".join(f" {rng.choice(names)}={self.value()}" for _ in range(rng.randint(0, 2)))

    def element(self):
        rng = self.rng
        self.lines += 1
        k = self.lines
        n1, n2, n3, n4 = (rng.choice(["a", "b", "c", "n", "0", "vdd"]) for _ in range(4))
        near = rng.randint(1, 2)  # (an L or V line of this level, or none)
        return rng.choice([
            f"R{k} {n1} {n2} {self.value()}{self.keys(['tc1', 'm'])}",
            f"R{k} {n1} {n2} {rng.choice(['card', 'p'])} {self.value()}",
            f"R{k} {n1} {n2} {self.simulated(n3)}{self.keys(['tc1', 'm'])}",
            f"C{k} {n1} {n2} {self.value()}",
            f"L{near} {n1} {n2} {self.value()}",
            f"V{near} {n1} {n2} {self.value()} ac {self.value()} {self.value()}",
            f"V{near} {n1} {n2} pwl(0 {self.value()} 1 {self.value()}) td={self.value()}",
            f"I{k} {n1} {n2} pulse(0 {self.value()} 1n)",
            f"M{k} {n1} {n2} {n3} {n4} mos l={self.value()} w={self.value()}{self.keys(['ad'])}",
            f"M{k} {n1} {n2} {n3} mos {self.value()} 1",
            f"D{k} {n1} {n2} dio {self.value()}",
            f"Q{k} {n1} {n2} {n3} bip",
            f"E{k} {n1} {n2} {n3} {n4} {self.value()}",
            f"E{k} {n1} {n2} vol={self.simulated(n3)}{self.keys(['max'])}",
            f"J{k} {n1} {n2} {n3} jmod area={rng.choice([self.value(), self.simulated(n3)])}",
            f"F{k} {n1} {n2} V{near} {self.value()}",
            f"G{k} {n1} {n2} poly(1) {n3} {n4} {self.value()} {self.value()}",
            f"K{k} L1 L2 {self.value()}",
        ])

    def card(self):
        """The cards of one name, whose values read parameters."""
        rng = self.rng
        limit = rng.choice(["1.5", "'p+0.5'"])
        return rng.choice([
            [f".model card r rsh={self.value()}"], [f".model p r rsh={self.value()}"],
            [f".model dio d is={self.value()}"],
            [f".model bip {rng.choice(['npn', 'pnp'])} bf={self.value()}"],
            [f".model mos {rng.choice(['nmos', 'pmos'])} vth0={self.value()}"],
            [f".model mos.1 nmos lmin=0 lmax={limit} wmin=0 wmax=9",
             f".model mos.2 nmos lmin={limit} lmax=9 wmin=0 wmax=9"],
        ])

    def call(self, below):
        rng = self.rng
        self.lines += 1
        passed = self.keys(["p", "q", "s"])
        if rng.random() < 0.15:
            passed += f" m={self.value()}"
        nodes = " ".join(rng.choice(["a", "b", "c", "n", "0", "vdd"]) for _ in range(2))
        return f"X{self.lines} {nodes} {rng.choice(below)}{passed}"

    def subckt(self, name, below, depth):
        rng = self.rng
        lines = [f".subckt {name} a b{self.keys(['p', 'q', 's'])}", *self.level(below, depth)]
        if below:
            lines += [self.call(below) for _ in range(rng.randint(1, 2))]
        return [*lines, ".ends"]

    def level(self, below, depth):
        """The lines of a level that can call the subckts `below`."""
        rng = self.rng
        lines = []
        for _ in range(rng.randint(1, 4)):
            kind = rng.choice(["element"] * 6 + ["param", "param", "card", "function", "connect"] +
                              ["call"] * bool(below) + ["if", "if", "subckt"] * (depth < 3))
            if kind == "element":
                lines.append(self.element())
            elif kind == "call":
                lines.append(self.call(below))
            elif kind == "param":
                lines.append(f".param {rng.choice(['p', 'q', 's'])}={self.value()}")
            elif kind == "function":
                lines.append(f".param f(x)='x*{rng.choice(['p', 'q', '2', '3'])}'")
            elif kind == "card":
                lines += self.card()
            elif kind == "connect":
                lines.append(f".connect {rng.choice('ncb')} {rng.choice('nc')}")
            elif kind == "if":
                lines += [f".if ({self.expr()})", *self.level(below, depth + 1)]
                if rng.random() < 0.5:
                    lines += [".else", *self.level(below, depth + 1)]
                lines.append(".endif")
            else:
                lines += self.subckt("in", [name for name in below if name != "in"], depth + 1)
        return lines

    def text(self):
        rng = self.rng
        lines = ["* fuzz"]
        if rng.random() < 0.7:
            lines.append(".option parhier=local")
        if rng.random() < 0.3:
            lines.append(".global vdd")
        lines += [".param p=1 q=2 s=1", ".param f(x)='x*2'", ".model card r rsh=1",
                  ".model dio d is=1", ".model bip npn bf=1", ".model mos nmos vth0=1"]
        names = ["in"]
        lines += self.subckt("in", [], 1)
        for k in range(rng.randint(2, 6)):
            # (rarely a loop of calls)
            below = names[-3:] + ["in"] + (["s0"] if rng.random() < 0.05 else [])
            lines += self.subckt(f"s{k}", below, 1)
            names.append(f"s{k}")
        lines += [self.call(names[-2:]) for _ in range(rng.randint(1, 4))]
        lines += self.level(names, 0)
        return "\n".join(lines) + "\n"


def circuit_differs(path):
    """Whether the MOSFETs of the circuit of `path` are not the rows of `spice_models`."""
    rows = run_stage("spice_models", [], path)[1:-1]
    if any(":" in row.split("\t")[0] for row in rows):
        return None  # a library: `spice_models` lists each subckt
    chosen = []
    for row in rows:
        fields = row.split("\t")
        if len(fields) == 6 and not fields[5].startswith("error:"):
            chosen.append("\t".join([fields[0]] + fields[2:]))
    circuit = run_stage("spice_elab", ["--mosfets"], path)
    if circuit[-1] not in ("<exit code 0>", "<exit code 1>"):
        return circuit[-1]  # a crash, or a timeout
    # (`spice_elab` lists the devices of an instance, then the instances in it)
    return None if sorted(chosen) == sorted(circuit[1:-1]) else "other MOSFETs"


def repeated(rng, deck):
    """The text of `deck` under more levels of subckts, in which the same
    instance comes many times."""
    lines = deck.text().splitlines()
    # (few sets of values, so that instances repeat)
    passed = [" ".join(f"{rng.choice(PARAMS)}={deck.size()}" for _ in range(rng.randint(0, 2)))
              for _ in range(3)]
    below = list(deck.subckts)
    # (40 levels: past the 31 that HSPICE reads above a line)
    depth = rng.choice([1, 2, 3, 4, 40])
    rows = 1
    for level in range(depth):
        fanout = rng.randint(1, 4) if rows < 500 else 1
        rows *= fanout
        defaults = " ".join(f"{rng.choice(PARAMS)}={deck.size()}" for _ in range(rng.randint(0, 2)))
        lines.append(f".subckt rep{level} a b {defaults}")
        if rng.random() < 0.2:
            lines.append(f".param {rng.choice(PARAMS)}={deck.size()}")
        for k in range(fanout):
            callee = below[-1] if k == 0 else rng.choice(below[-3:])
            nodes = " ".join("abc"[:deck.ports.get(callee, 2)])
            lines.append(f"X{k} {nodes} {callee} {rng.choice(passed)}")
        if rng.random() < 0.3:
            lines.append(deck.mosfet("r"))
        if rng.random() < 0.03:
            lines.append(f"Xself a b rep{rng.randint(level, depth - 1)}")
        lines.append(".ends")
        below.append(f"rep{level}")
    for k in range(rng.randint(1, 3)):
        lines.append(f"Xtop{k} a b {below[-1]} {rng.choice(passed)}")
    return "\n".join(lines) + "\n"


def models_run(options, path):
    """What `spice_models` prints for `path`: the rows of its table, and
    its messages without the times of the last one. None when it does not
    end as it should."""
    try:
        result = subprocess.run(
            [tool("spice_models")] + options + [path], capture_output=True, timeout=300)
    except subprocess.TimeoutExpired:
        return None
    if result.returncode not in (0, 1):
        return None
    rows = result.stdout.decode("utf-8", errors="replace").splitlines()[1:]
    messages = result.stderr.decode("utf-8", errors="replace").splitlines()
    messages[-1] = messages[-1].split(";")[0]
    return [row.split("\t") for row in rows], messages


def usage_differs(path):
    """Whether the counts of `spice_models --summary` for `path` are not
    the tally of the rows of `spice_models`."""
    listed = models_run([], path)
    counted = models_run(["--summary"], path)
    if listed is None or counted is None:
        return "a crash, or a timeout"
    if any(fields[0].endswith(":total") for fields in counted[0]):
        return None  # a library: `spice_models` lists each subckt
    # A read from far above: the count names each parameter that the list
    # names. It can name one more (the keys of its memo evaluate what an
    # instance could read), and give a smaller number of levels.
    far = re.compile(r"warning: `(\w+)` is defined \d+ levels above")
    names = [{m.group(1) for m in map(far.match, run[1]) if m} for run in (listed, counted)]
    others = [[message for message in run[1] if not far.match(message)]
              for run in (listed, counted)]
    if others[0] != others[1] or not names[0] <= names[1]:
        return "other messages"
    tally, first = {}, {}
    for fields in listed[0]:
        tally[fields[-1]] = tally.get(fields[-1], 0) + 1
        first.setdefault(fields[-1], fields[0])
    counts, examples = {}, {}
    for fields in counted[0]:
        if fields[0] == "total":
            continue
        # (two models of one name, in two subckts, are two rows)
        counts[fields[0]] = counts.get(fields[0], 0) + int(fields[1])
        if len(fields) == 4:
            examples[fields[0]] = fields[3][len("e.g. "):]
    if counts != tally:
        return "other counts"
    if any(first[error] != path for error, path in examples.items()):
        return "an error shown at another line"
    return None


def cells_differ(path):
    """Whether the circuit of `path` is another one with a cell for each instance."""
    rows, problems = [], []
    for options in (["--list"], ["--list", "--no-share"]):
        lines = run_stage("spice_elab", options, path)
        if lines[-1] not in ("<exit code 0>", "<exit code 1>"):
            return lines[-1]  # a crash, or a timeout
        tally = {}
        for line in lines:
            problem = re.match(
                r"(?:error|warning): (?:\S+: )?(.*?)(?: \(in (\d+) instances\))?$", line)
            if problem:
                text, count = problem.groups()
                tally[text] = tally.get(text, 0) + int(count or 1)
        rows.append([line for line in lines
                     if not line.startswith(("error: ", "warning: ")) and "not shown" not in line])
        problems.append(tally)
    if rows[0] != rows[1]:
        return "other rows"
    if sum(problems[1].values()) < 1000 and problems[0] != problems[1]:
        return "other problems"
    return None


def _check(job):
    fails, path = job
    return path, fails(path)


def run_decks(decks, fails, keep, label):
    """Writes each text of `decks` to a file and calls `fails(path)` on
    it, on every processor. `fails` returns None for a deck that passes,
    else a note to print. A deck that fails is kept in the folder `keep`,
    with `label` in its name. Returns how many fail."""
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        jobs = []
        for k, text in enumerate(decks):
            path = os.path.join(folder, f"deck{k}.sp")
            with open(path, "w", encoding="utf-8", errors="surrogatepass", newline="") as out:
                out.write(text)
            jobs.append((fails, path))
        with multiprocessing.Pool() as pool:
            for path, note in pool.imap_unordered(_check, jobs, chunksize=16):
                if note is None:
                    continue
                failures += 1
                os.makedirs(keep, exist_ok=True)
                kept = os.path.join(keep, f"{label}_{os.path.basename(path)}")
                os.replace(path, kept)
                if failures <= 20:
                    print(f"fails: {kept} {note}")
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("kind", choices=["mutations", "circuit", "usage", "cells"])
    parser.add_argument("--count", type=int, default=5000)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--keep", default="fuzz_failures")
    args = parser.parse_args()

    rng = random.Random(args.seed)
    if args.kind == "mutations":
        lines = corpus_lines()
        decks = [mutate(rng, lines) for _ in range(args.count)]
        fails = parse_breaks
    elif args.kind == "circuit":
        decks = [ModelDeck(rng).text() for _ in range(args.count)]
        fails = circuit_differs
    elif args.kind == "usage":
        decks = [repeated(rng, ModelDeck(rng)) for _ in range(args.count)]
        fails = usage_differs
    else:
        decks = [CellDeck(rng).text() for _ in range(args.count)]
        fails = cells_differ
    failures = run_decks(decks, fails, args.keep, f"{args.kind}_{args.seed}")
    print(f"{args.count - failures} of {args.count} decks pass")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
