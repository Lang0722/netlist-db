#!/usr/bin/env python3
"""Compares the C++ parser with the Rust parser of this repository.

Both have a tool that prints the parse of a deck, one record a line:
`spice_dump` (C++) and `dump_parse` (Rust). This script runs the two on
every deck, in each title mode, and shows the lines that differ.

    cargo build --release --example dump_parse
    cmake -S cpp -B cpp/build && cmake --build cpp/build -j
    python3 cpp/tests/parity.py                 # every deck of the repository
    python3 cpp/tests/parity.py path/to/deck.sp # some decks

One field is not compared: the `at` of a `Syntax` diagnostic. It is the
place where the reading stopped, which depends on the order in which a
parser tries the forms of a statement.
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

SYNTAX_AT = re.compile(r"(diag Syntax \w+ pos=\S+ at=)\S+")


EXTENSIONS = (".sp", ".spi", ".cir", ".cdl", ".lib", ".inc", ".l", ".net", ".ckt")


def default_decks():
    """Every netlist file that git knows in the repository, outside cpp/."""
    listed = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, check=True)
    files = listed.stdout.decode().splitlines()
    # (cpp/ holds no deck, and a `.inc` file of C++ code)
    return sorted(
        f for f in files if f.lower().endswith(EXTENSIONS) and not f.startswith("cpp/")
    )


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


def main():
    decks = sys.argv[1:] or default_decks()
    different = 0
    for deck in decks:
        for options in MODES:
            rust = dump(RUST, options, deck)
            cpp = dump(CPP, options, deck)
            if rust == cpp:
                continue
            different += 1
            print(f"--- {deck} {' '.join(options)}")
            diff = difflib.unified_diff(rust, cpp, "rust", "c++", lineterm="", n=0)
            for line in list(diff)[2:12]:
                print("    " + line[:400])
    total = len(decks) * len(MODES)
    print(f"{total - different} of {total} dumps are the same ({len(decks)} decks)")
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
