#!/usr/bin/env python3
"""Looks for decks that the C++ and the Rust evaluator or model selector read differently.

This script makes small random decks and compares what the two sides
print for each one. The decks of `values` are `.param` statements with
random expressions (numbers with units, operators, functions, names that
lead to other names, loops, `.if` blocks, long chains); the others are
netlists of MOSFETs:

  values  the top-level parameters: `spice_eval` (C++), `dump_eval` (Rust)
  models  the model of each MOSFET, in decks with binned models, subckts
          with parameters and `.if` blocks: `spice_models` (C++),
          `model_select` (Rust)
  usage   the same decks, with `--summary`
  subckt  the same decks, with `--subckt inv`: one subckt as the top level
  circuit the same decks, C++ only: the MOSFETs of the circuit that
          `spice_elab` makes are the rows of `spice_models`, and no crash

    python3 cpp/tests/fuzz_values.py values --count 20000 --seed 1

A deck that differs is kept in the folder given by --keep (default
`fuzz_failures`).

`asinh`, `acosh` and `atanh` are left out: Rust computes them with its own
formulas, and the C++ library with others, so their last bit can differ.
"""
import argparse
import multiprocessing
import os
import random
import subprocess
import tempfile

from parity import ROOT

TOOLS = {
    "values": (
        [os.path.join(ROOT, "target/release/examples/dump_eval")],
        [os.environ.get("SPICE_EVAL", os.path.join(ROOT, "cpp/build/spice_eval"))],
    ),
    "models": (
        [os.path.join(ROOT, "target/release/examples/model_select")],
        [os.environ.get("SPICE_MODELS", os.path.join(ROOT, "cpp/build/spice_models"))],
    ),
}
TOOLS["usage"] = tuple(tool + ["--summary"] for tool in TOOLS["models"])
TOOLS["subckt"] = tuple(tool + ["--subckt", "inv"] for tool in TOOLS["models"])

NAMES = ["a", "b", "c", "d", "w", "l", "k", "vdd", "p1", "p2", "x_y", "a.b", "n$1", "W", "Vdd"]
SPECIAL = ["pi", "temper", "time", "hertz", "nope", "x", "y"]
NUMBERS = [
    "0", "1", "2", "3", "4", "10", "0.5", "1.5", "2.5u", "1meg", "1k", "100n", "1e-3", "1e3",
    "3.3", "1e-28", "1e-29", "1e28", "1e300", "1e-300", "1mil", "20db", "1x", "5f", "2a", "1.",
    ".5", "1e", "1..2", "1e-3k", "2umos", "81", "79.5", "0.1", "0.3", "1e-13", "1.0000000000001",
    "7g", "3t", "1p", "1min", "2hr", "1e400", "0.0", "1u", "45", "90", "0.9999999999999",
]
BINARY = ["+", "-", "*", "/", "**", "^", "<", "<=", ">", ">=", "==", "!=", "&&", "||"]
ODD_BINARY = ["===", "+++", "--", "//", "|||", "&&&", "<==", "!==", "=", "&", "|", "%", "---", "+-"]
ONE = ["sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "sqrt", "exp", "log",
       "ln", "log10", "abs", "floor", "ceil", "int", "trunc", "nint", "round", "sgn", "db"]
TWO = ["pow", "pwr", "sign", "fmod", "atan2", "hypot", "min", "max"]
OTHER = ["agauss", "gauss", "aunif", "unif", "limit", "v", "i", "lx8", "lv12", "lvx", "par",
         "nofunc", "f1", "f2", "f3", "F1"]


def space(rng):
    return rng.choice(["", "", "", " ", "  ", "\t", "\n+ ", "'", ""])


def atom(rng):
    r = rng.random()
    if r < 0.45:
        return rng.choice(NUMBERS)
    if r < 0.9:
        return rng.choice(NAMES)
    return rng.choice(SPECIAL)


def expr(rng, depth):
    """A random expression, most often a valid one."""
    if depth <= 0 or rng.random() < 0.2:
        return atom(rng)
    r = rng.random()
    sub = lambda: expr(rng, depth - 1)
    if r < 0.45:
        op = rng.choice(ODD_BINARY) if rng.random() < 0.03 else rng.choice(BINARY)
        return f"{sub()}{space(rng)}{op}{space(rng)}{sub()}"
    if r < 0.55:
        return rng.choice(["-", "-", "+", "!", "!!", "- -"]) + sub()
    if r < 0.65:
        return f"{sub()}{space(rng)}?{space(rng)}{sub()}{space(rng)}:{space(rng)}{sub()}"
    if r < 0.78:
        return f"({space(rng)}{sub()}{space(rng)})"
    if r < 0.86:
        args = [sub()] if rng.random() < 0.93 else [sub() for _ in range(rng.randint(0, 3))]
        return f"{rng.choice(ONE)}({','.join(args)})"
    if r < 0.93:
        args = [sub(), sub()] if rng.random() < 0.93 else [sub() for _ in range(rng.randint(0, 3))]
        return f"{rng.choice(TWO)}({', '.join(args)})"
    if r < 0.99:
        return f"{rng.choice(OTHER)}({','.join(sub() for _ in range(rng.randint(0, 3)))})"
    return rng.choice(["", "(", ")", "1 2", "a b", "?", ":", "1,2", "$", "#", "é", "1e+", "()"])


def param_line(rng, names):
    name = rng.choice(names)
    if rng.random() < 0.25:
        return f".param {name}={rng.choice(NUMBERS[:20])}"
    return f".param {name}='{expr(rng, rng.randint(0, 4))}'"


def function_line(rng):
    name = rng.choice(["f1", "f2", "f3", "unif", "max", "F1"])
    args = rng.choice([["x"], ["x", "y"], ["a", "b"], [], ["x", "x"], ["w"]])
    return f".param {name}({','.join(args)})='{expr(rng, rng.randint(0, 3))}'"


def chain(rng):
    """A long chain of parameters, each one the next plus one, in any order."""
    n = rng.choice([50, 99, 100, 101, 102, 150, 250, 420])
    lines = [f".param c{k}='c{k + 1}+1'" for k in range(n)]
    last = rng.choice(["1", "1", "c0", f"c{n // 2}", "nope", "a"])
    lines.append(f".param c{n}='{last}'")
    if rng.random() < 0.5:
        rng.shuffle(lines)
    return lines


def block(rng, names, depth):
    lines = [f".if ({expr(rng, 2)})"]
    for _ in range(rng.randint(0, 3)):
        lines.append(param_line(rng, names))
    if depth > 0 and rng.random() < 0.3:
        lines += block(rng, names, depth - 1)
    for _ in range(rng.randint(0, 2)):
        lines.append(f".elseif ({expr(rng, 2)})")
        for _ in range(rng.randint(0, 2)):
            lines.append(param_line(rng, names))
    if rng.random() < 0.6:
        lines.append(".else")
        for _ in range(rng.randint(0, 2)):
            lines.append(param_line(rng, names))
    if rng.random() < 0.95:
        lines.append(".endif")
    return lines


def values_deck(rng):
    names = rng.sample(NAMES, rng.randint(2, len(NAMES)))
    lines = ["* fuzz"]
    for _ in range(rng.randint(1, 12)):
        r = rng.random()
        if r < 0.6:
            lines.append(param_line(rng, names))
        elif r < 0.72:
            lines.append(function_line(rng))
        elif r < 0.84:
            lines += block(rng, names, 2)
        elif r < 0.88:
            lines.append(rng.choice([".temp 30", ".temp 'a+1'", ".temp=50,75", ".temp a", ".temp 50$x",
                                     ".option tnom=40", ".option tnom='a'", ".temperature 10 20"]))
        elif r < 0.93:
            lines.append(rng.choice([".option parhier=local", ".option parhier", ".option parhier=global",
                                     ".option PARHIER = LOCAL", ".option parhier='local'"]))
        elif r < 0.96:
            lines += chain(rng)
        else:
            lines.append(rng.choice([".alter", ".end", ".endif", ".else", ".param", ".param q"]))
    return "\n".join(lines) + "\n"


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
            nodes = rng.choice(["d g s b e", "d g s b e f g2", "d g s b 5", "d g s b e f g h", "d g s b nch",
                                "d g s nch b", "d g"])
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


def models_deck(rng):
    return ModelDeck(rng).text()


def output(tool, path):
    """What `tool` prints for the deck `path`, and its exit status."""
    try:
        result = subprocess.run(tool + [path], capture_output=True, timeout=120)
    except subprocess.TimeoutExpired:
        return ["<timeout>"]
    lines = result.stdout.decode("utf-8", errors="replace").splitlines()
    lines.append(f"<exit code {result.returncode}>")
    return lines


ELAB = os.environ.get("SPICE_ELAB", os.path.join(ROOT, "cpp/build/spice_elab"))


def circuit_differs(path):
    """Whether the MOSFETs of the circuit of `path` are not the rows of `spice_models`.

    (Rust has no elaboration to compare with. The two C++ tools walk the
    hierarchy with the same code and read each MOSFET apart.)"""
    rows = output(TOOLS["models"][1], path)[1:-1]
    if any(":" in row.split("\t")[0] for row in rows):
        return False  # a library: `spice_models` lists each subckt
    chosen = []
    for row in rows:
        fields = row.split("\t")
        if len(fields) == 6 and not fields[5].startswith("error:"):
            chosen.append("\t".join([fields[0]] + fields[2:]))
    circuit = output([ELAB, "--mosfets"], path)
    if circuit[-1] not in ("<exit code 0>", "<exit code 1>"):
        return True  # a crash, or a timeout
    return chosen != circuit[1:-1]


def differs(job):
    kind, path = job
    if kind == "circuit":
        return path, circuit_differs(path)
    rust, cpp = TOOLS[kind]
    return path, output(rust, path) != output(cpp, path)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("kind", choices=sorted(TOOLS) + ["circuit"])
    parser.add_argument("--count", type=int, default=5000)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--keep", default="fuzz_failures")
    args = parser.parse_args()

    rng = random.Random(args.seed)
    make = values_deck if args.kind == "values" else models_deck
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        jobs = []
        for k in range(args.count):
            path = os.path.join(folder, f"deck{k}.sp")
            with open(path, "w", encoding="utf-8", newline="") as out:
                out.write(make(rng))
            jobs.append((args.kind, path))
        with multiprocessing.Pool() as pool:
            for path, different in pool.imap_unordered(differs, jobs, chunksize=16):
                if not different:
                    continue
                failures += 1
                os.makedirs(args.keep, exist_ok=True)
                kept = os.path.join(args.keep, f"{args.kind}_{args.seed}_{os.path.basename(path)}")
                os.replace(path, kept)
                if failures <= 20:
                    print(f"differs: {kept}")
    print(f"{args.count - failures} of {args.count} decks give the same {args.kind}")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
