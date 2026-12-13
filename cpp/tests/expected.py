#!/usr/bin/env python3
"""Checks the C++ parser against the dumps kept in tests/expected/.

`spice_dump` prints the parse of a deck, one record a line. This script
runs it on every deck of the repository, in each mode, and compares the
output with the kept one: one file for each mode, with the dumps of all
decks. No Rust is needed.

    python3 cpp/tests/expected.py            # compare
    python3 cpp/tests/expected.py --update   # after a wanted change: keep the new dumps

After `--update`, read the diff of tests/expected/ before you commit it:
it shows every change of the parse.
"""
import difflib
import os
import sys

from parity import CPP, MODES, ROOT, default_decks, run_dump

EXPECTED = os.path.join(os.path.dirname(os.path.abspath(__file__)), "expected")


def mode_name(options):
    """`--title no --skip-prot` -> `title_no_skip_prot`"""
    return "_".join(option.lstrip("-").replace("-", "_") for option in options)


def all_dumps(options, decks):
    """The dumps of all decks, each one after a line with its name."""
    lines = []
    for deck in decks:
        lines.append(f"=== {deck}")
        lines.extend(run_dump(CPP, options, deck))
    return lines


def main():
    update = "--update" in sys.argv[1:]
    decks = default_decks()
    different = 0
    for options in MODES:
        path = os.path.join(EXPECTED, mode_name(options) + ".txt")
        now = all_dumps(options, decks)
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
        print(f"--- {' '.join(options)}: not as in {os.path.relpath(path, ROOT)}")
        diff = difflib.unified_diff(expected, now, "expected", "now", lineterm="", n=2)
        for line in list(diff)[2:60]:
            print("    " + line[:300])
    if update:
        print(f"wrote the dumps of {len(decks)} decks to {os.path.relpath(EXPECTED, ROOT)}")
        return 0
    print(f"{len(MODES) - different} of {len(MODES)} modes are as expected ({len(decks)} decks)")
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
