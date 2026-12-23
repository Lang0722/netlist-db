#!/usr/bin/env python3
"""Checks that the tools print for each deck of the repository what they printed before.

A stage is a tool: `spice_dump` prints the parse of a deck, `spice_eval` its top-level
parameters, `spice_models` the model of each MOSFET, `spice_elab` its circuit, and `spice_query`
the answers to the questions that it finds for the deck (`--explore`).

    python3 tests/expected.py               # compare
    python3 tests/expected.py --update      # after a wanted change: keep the new outputs
    python3 tests/expected.py --write DIR   # write each output to DIR/STAGE/DECK.txt

In tests/expected/, digests.txt has a line for each deck, with a digest of its output at each
stage. The other files hold the outputs themselves for the decks of tests/decks/ (not the
answers, which are long): read their diff before you commit it. To see what a change did to
another deck, write the outputs before and after it, and compare the two folders (`diff -r`).
"""
import argparse
import difflib
import hashlib
import json
import os
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from itertools import zip_longest

from hspice import all_decks, unpack
from repo import ROOT, default_decks, run

EXPECTED = os.path.join(ROOT, "tests", "expected")

# {stage: its tool, and the options of each run}
STAGES = {
    "parse": ("spice_dump", []),
    "values": ("spice_eval", []),
    "models": ("spice_models", [], ["--summary"]),
    "circuit": ("spice_elab", [], ["--list"]),
}


def answers(folder, deck, options=()):
    """The questions for `deck`, each with its answer. A deck of definitions alone is asked again
    with each of the first two as the top."""
    questions = run("spice_query", [*options, "--explore"], deck, folder)[:-1]
    replies = run("spice_query", options, deck, folder, questions)
    lines = [line for pair in zip_longest(questions, replies, fillvalue="") for line in pair]
    reply_to = dict(zip(questions, replies))
    if not options and json.loads(reply_to["summary"]).get("root") == "none":
        for subckt in json.loads(reply_to["list_subckts\t\tname\t2\t"])["items"]:
            lines += answers(folder, deck, ["--top", subckt["name"]])
    return lines


def outputs(folder, deck):
    """{stage: its output} for `deck`, a path in `folder`"""
    found = {stage: [line for options in runs for line in run(tool, options, deck, folder)]
             for stage, (tool, *runs) in STAGES.items()}
    found["answers"] = answers(folder, deck)
    return {stage: "\n".join(lines) + "\n" for stage, lines in found.items()}


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as out:
        out.write(text)


def kept_files(found):
    """{name: text} of the files of tests/expected/ for the outputs `found`: {deck: {stage: ...}}"""
    files = {f"{stage}.txt": "".join(f"=== {deck}\n{result[stage]}"
                                     for deck, result in found.items()
                                     if deck.startswith("tests/decks/")) for stage in STAGES}
    rows = [["deck", *STAGES, "answers"]]
    for deck, result in found.items():
        rows.append([deck, *(hashlib.sha256(text.encode()).hexdigest()[:8]
                             for text in result.values())])
    files["digests.txt"] = "".join(" ".join(row) + "\n" for row in rows)
    return files


def changed_digests(kept, now):
    """The decks whose digests are not the same in two texts of digests.txt, with the stages"""
    before, after = ({deck: digests for deck, *digests in map(str.split, text.splitlines())}
                     for text in (kept, now))
    lines = [f"{deck}: it is not there now" for deck in before if deck not in after]
    for deck, digests in after.items():
        changed = [stage for stage, a, b in zip(after["deck"], digests, before.get(deck, digests))
                   if a != b]
        if changed or deck not in before:
            lines.append(f"{deck}: {', '.join(changed) or 'it is new'}")
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--update", action="store_true", help="keep the new outputs")
    parser.add_argument("--write", metavar="DIR", help="write each output to DIR/STAGE/DECK.txt")
    args = parser.parse_args()
    decks = {deck: ROOT for deck in default_decks()}
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor(os.cpu_count()) as pool:
        unpack(folder)
        decks.update((f"{name}/deck.sp", folder) for name in all_decks())
        names = sorted(decks)
        found = dict(zip(names, pool.map(lambda deck: outputs(decks[deck], deck), names)))
    if args.write:
        for deck, result in found.items():
            for stage, text in result.items():
                write(os.path.join(args.write, stage, deck.replace("/", "__") + ".txt"), text)
        return 0

    status = 0
    for name, now in kept_files(found).items():
        path = os.path.join(EXPECTED, name)
        if args.update:
            write(path, now)
            continue
        with open(path, encoding="utf-8") as file:
            kept = file.read()
        if now != kept:
            status = 1
            lines = changed_digests(kept, now) if name == "digests.txt" else list(
                difflib.unified_diff(kept.splitlines(), now.splitlines(), lineterm="", n=2))[2:]
            print("\n    ".join([f"--- {name}", *(line[:300] for line in lines[:60])]))
    state = "kept now" if args.update else "not the kept ones" if status else "the kept ones"
    print(f"the outputs of {len(decks)} decks are {state}")
    return status


if __name__ == "__main__":
    sys.exit(main())
