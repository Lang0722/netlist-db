#!/usr/bin/env python3
"""Checks the outputs of the tools against the outputs kept in tests/expected/.

Each stage has a tool that prints its result as text: `spice_dump` the
parse of a deck (one record a line, in each title mode), `spice_eval` its
top-level parameters, `spice_models` the model of each MOSFET (as a list
and as counts), `spice_elab` its circuit. This script runs them on every
deck of the repository and compares the output with the kept one: one
file for each stage and set of options, with the outputs of all decks.

`snippets.txt` is the parse of each text of `tests/snippets.json`: the
texts in quotes of the unit tests of the Rust parser that this one
replaced, which have a line that can be a statement. Many are wrong on
purpose. Each is parsed as a file of its own, with no title line.

    python3 tests/expected.py            # compare
    python3 tests/expected.py --update   # after a wanted change: keep the new outputs

After `--update`, read the diff of tests/expected/ before you commit it:
it shows every change of the results.

The kept outputs were the same as those of the Rust parser, evaluator and
model selector when these were removed, but for the differences that
docs/NOTES.md lists.
"""
import difflib
import json
import os
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

from repo import ROOT, default_decks, run_dump, run_stage

HERE = os.path.dirname(os.path.abspath(__file__))
EXPECTED = os.path.join(HERE, "expected")
SNIPPETS = os.path.join(HERE, "snippets.json")

# The title modes of the parse
MODES = [["--title", "notdot"], ["--title", "auto"], ["--title", "no", "--skip-prot"]]

# The stages after the parse: (name, tool, options of each run).
STAGES = [
    ("values", "spice_eval", [[]]),
    ("models", "spice_models", [[], ["--summary"]]),
    ("circuit", "spice_elab", [[], ["--list"]]),
]


def file_name(stage, options):
    """`parse`, `--title no --skip-prot` -> `title_no_skip_prot`; `models`, `--summary` -> `models_summary`"""
    words = [] if stage == "parse" else [stage]
    words += [option.lstrip("-").replace("-", "_") for option in options]
    return "_".join(words)


def deck_outputs(decks):
    """The outputs of every run on `decks`: (name of the kept file, lines).
    The output of a deck comes after a line with its name."""
    runs = [("parse", options, lambda deck, options=options: run_dump(options, deck))
            for options in MODES]
    for stage, name, option_sets in STAGES:
        for options in option_sets:
            runs.append((stage, options, lambda deck, name=name, options=options: run_stage(
                name, options, deck)))
    for stage, options, run in runs:
        lines = []
        for deck in decks:
            lines.append(f"=== {deck}")
            lines.extend(run(deck))
        yield file_name(stage, options), lines


def snippet_outputs():
    """The parse of each text of snippets.json, after a line with its number."""
    with open(SNIPPETS, encoding="ascii") as kept:
        texts = json.load(kept)
    with tempfile.TemporaryDirectory() as folder:
        names = [f"{number}.sp" for number in range(len(texts))]
        for name, text in zip(names, texts):
            with open(os.path.join(folder, name), "w", encoding="utf-8", newline="") as out:
                out.write(text)
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            dumps = pool.map(lambda name: run_dump(["--title", "no"], name, folder), names)
            lines = []
            for name, dump in zip(names, dumps):
                lines.append(f"=== {name}")
                lines.extend(dump)
    return lines


def main():
    update = "--update" in sys.argv[1:]
    decks = default_decks()
    different = 0
    total = 0
    outputs = list(deck_outputs(decks)) + [("snippets", snippet_outputs())]
    for name, now in outputs:
        total += 1
        path = os.path.join(EXPECTED, name + ".txt")
        if update:
            os.makedirs(EXPECTED, exist_ok=True)
            with open(path, "w", encoding="utf-8") as out:
                out.write("\n".join(now) + "\n")
            continue
        with open(path, encoding="utf-8") as kept:
            expected = kept.read().splitlines()
        if now == expected:
            continue
        different += 1
        print(f"--- {name}: not as in {os.path.relpath(path, ROOT)}")
        diff = difflib.unified_diff(expected, now, "expected", "now", lineterm="", n=2)
        for line in list(diff)[2:60]:
            print("    " + line[:300])
    if update:
        print(f"wrote the outputs of {len(decks)} decks to {os.path.relpath(EXPECTED, ROOT)}")
        return 0
    print(f"{total - different} of {total} outputs are as expected ({len(decks)} decks)")
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
