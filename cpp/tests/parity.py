#!/usr/bin/env python3
"""Compares the C++ backend with the Rust code of this repository.

Each stage has a tool on both sides that prints its result as text:

  parse   `spice_dump` (C++), `dump_parse` (Rust): the parse of a deck, one
          record a line, in each title mode
  values  `spice_eval`, `dump_eval`: the top-level parameters
  models  `spice_models`, `model_select`: the model of each MOSFET, as a
          list and as counts (`--summary`)

This script runs the two tools of each stage on every deck and shows the
lines that differ.

    cargo build --release --examples
    cmake -S cpp -B cpp/build && cmake --build cpp/build -j
    python3 cpp/tests/parity.py                 # every deck of the repository
    python3 cpp/tests/parity.py path/to/deck.sp # some decks

Not compared: the `at` of a `Syntax` diagnostic of the parse (the place
where the reading stopped, which depends on the order in which a parser
tries the forms of a statement), and what the `values` and `models` tools
write on stderr (messages for a person, in the format of each side).
"""
import difflib
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RUST = os.path.join(ROOT, "target/release/examples/dump_parse")
# (SPICE_DUMP names another build of the C++ tool, such as one with sanitizers)
CPP = os.environ.get("SPICE_DUMP", os.path.join(ROOT, "cpp/build/spice_dump"))
MODES = [["--title", "notdot"], ["--title", "auto"], ["--title", "no", "--skip-prot"]]


def built(rust_name, variable, cpp_name):
    """The paths of the two tools of a stage. (The variable names another
    build of the C++ tool, such as one with sanitizers.)"""
    rust = os.path.join(ROOT, "target/release/examples", rust_name)
    return rust, os.environ.get(variable, os.path.join(ROOT, "cpp/build", cpp_name))


# The stages after the parse: (name, Rust tool, C++ tool, options of each run).
STAGES = [
    ("values", *built("dump_eval", "SPICE_EVAL", "spice_eval"), [[]]),
    ("models", *built("model_select", "SPICE_MODELS", "spice_models"), [[], ["--summary"]]),
]

# The stages that Rust does not have: (name, C++ tool, options of each run).
# Nothing to compare them with: `expected.py` keeps their outputs.
CPP_STAGES = [
    ("circuit", os.environ.get("SPICE_ELAB", os.path.join(ROOT, "cpp/build/spice_elab")),
     [[], ["--list"]]),
]

SYNTAX_AT = re.compile(r"(diag Syntax \w+ pos=\S+ at=)\S+")


EXTENSIONS = (".sp", ".spi", ".cir", ".cdl", ".lib", ".inc", ".l", ".net", ".ckt")


def default_decks():
    """Every netlist file that git knows in the repository, and the decks of cpp/tests/decks."""
    listed = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, check=True)
    files = listed.stdout.decode().splitlines()
    # (the rest of cpp/ holds no deck, and a `.inc` file of C++ code)
    decks = [f for f in files if f.lower().endswith(EXTENSIONS) and not f.startswith("cpp/")]
    own = os.path.join("cpp", "tests", "decks")
    decks += [os.path.join(own, name) for name in os.listdir(os.path.join(ROOT, own))]
    return sorted(decks)


def run_dump(tool, options, deck):
    """The lines that `tool` prints for `deck`."""
    result = subprocess.run([tool] + options + [deck], cwd=ROOT, capture_output=True, timeout=120)
    text = result.stdout.decode("utf-8", errors="replace")
    if result.returncode != 0:
        text += f"<exit code {result.returncode}>\n" + result.stderr.decode("utf-8", "replace")
    return text.splitlines()


def dump(tool, options, deck):
    """The lines to compare: without the `at` of `Syntax` diagnostics."""
    return [SYNTAX_AT.sub(r"\1*", line) for line in run_dump(tool, options, deck)]


def run_stage(tool, options, deck):
    """What a tool of a later stage prints on stdout for `deck`, and its exit status."""
    try:
        result = subprocess.run(
            [tool] + options + [deck], cwd=ROOT, capture_output=True, timeout=300)
    except subprocess.TimeoutExpired:
        return ["<timeout>"]
    lines = result.stdout.decode("utf-8", errors="replace").splitlines()
    lines.append(f"<exit code {result.returncode}>")
    return lines


def compare(name, decks, option_sets, rust_output, cpp_output):
    """Runs one stage on `decks`; the number of outputs that differ."""
    different = 0
    for deck in decks:
        for options in option_sets:
            rust = rust_output(options, deck)
            cpp = cpp_output(options, deck)
            if rust == cpp:
                continue
            different += 1
            print(f"--- {name}: {deck} {' '.join(options)}")
            diff = difflib.unified_diff(rust, cpp, "rust", "c++", lineterm="", n=0)
            for line in list(diff)[2:12]:
                print("    " + line[:400])
    total = len(decks) * len(option_sets)
    print(f"{name}: {total - different} of {total} outputs are the same ({len(decks)} decks)")
    return different


def main():
    decks = sys.argv[1:] or default_decks()
    different = compare(
        "parse", decks, MODES,
        lambda options, deck: dump(RUST, options, deck),
        lambda options, deck: dump(CPP, options, deck))
    for name, rust_tool, cpp_tool, option_sets in STAGES:
        different += compare(
            name, decks, option_sets,
            lambda options, deck: run_stage(rust_tool, options, deck),
            lambda options, deck: run_stage(cpp_tool, options, deck))
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
