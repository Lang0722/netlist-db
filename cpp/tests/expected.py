#!/usr/bin/env python3
"""Checks the C++ backend against the outputs kept in tests/expected/.

Each stage has a tool that prints its result as text (see parity.py):
`spice_dump` the parse of a deck, `spice_eval` its top-level parameters,
`spice_models` the model of each MOSFET, `spice_elab` its circuit. This script runs them on every
deck of the repository and compares the output with the kept one: one
file for each stage and set of options, with the outputs of all decks.
No Rust is needed.

    python3 cpp/tests/expected.py            # compare
    python3 cpp/tests/expected.py --update   # after a wanted change: keep the new outputs

After `--update`, read the diff of tests/expected/ before you commit it:
it shows every change of the results.
"""
import difflib
import os
import sys

from parity import CPP, CPP_STAGES, MODES, ROOT, STAGES, default_decks, run_dump, run_stage

EXPECTED = os.path.join(os.path.dirname(os.path.abspath(__file__)), "expected")


def file_name(stage, options):
    """`parse`, `--title no --skip-prot` -> `title_no_skip_prot`; `models`, `--summary` -> `models_summary`"""
    words = [] if stage == "parse" else [stage]
    words += [option.lstrip("-").replace("-", "_") for option in options]
    return "_".join(words)


def runs():
    """Every run to check: (stage, options, the function that runs the tool on a deck)."""
    for options in MODES:
        yield "parse", options, lambda deck, options=options: run_dump(CPP, options, deck)
    stages = [(stage, tool, sets) for stage, _rust, tool, sets in STAGES] + CPP_STAGES
    for stage, tool, option_sets in stages:
        for options in option_sets:
            yield stage, options, lambda deck, tool=tool, options=options: run_stage(
                tool, options, deck)


def main():
    update = "--update" in sys.argv[1:]
    decks = default_decks()
    different = 0
    total = 0
    for stage, options, run in runs():
        total += 1
        path = os.path.join(EXPECTED, file_name(stage, options) + ".txt")
        # the outputs of all decks, each one after a line with its name
        now = []
        for deck in decks:
            now.append(f"=== {deck}")
            now.extend(run(deck))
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
        print(f"--- {stage} {' '.join(options)}: not as in {os.path.relpath(path, ROOT)}")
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
