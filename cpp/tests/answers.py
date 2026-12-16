#!/usr/bin/env python3
"""Compares the answers of the C++ query engine with those of the Rust one.

The Rust tool `ask` (query/examples/ask.rs) lists the questions to ask
about a deck (`--explore`): every subckt, the elements and nets of the
scopes from the top down, the parameters, some pages, some names that do
not exist. This script gives those questions to `ask` and to `spice_query`,
the C++ tool, and compares the answers as JSON values.

    cargo build --release -p netlist-query --example ask
    cmake -S cpp -B cpp/build && cmake --build cpp/build -j
    python3 cpp/tests/answers.py                 # every deck of the repository
    python3 cpp/tests/answers.py path/to/deck.sp # some decks

The C++ engine is being moved from Rust query by query (see
docs/RETIRING_THE_RUST_ENGINE.md). Until it is whole, three lists here
say what is not compared yet: the queries that it does not have (`PORTED`
has the others), the decks that it does not load like Rust (`NOT_YET`),
and the queries whose answers hold what a DSPF file gives (`DSPF_ANSWERS`,
for the decks that have one). The script prints how many questions and
decks they leave out; `NOT_YET` and `DSPF_ANSWERS` must be empty at the
end of the move, and `PORTED` must have every query.
"""
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

from parity import ROOT, cpp_tool, default_decks

ASK = os.path.join(ROOT, "target/release/examples/ask")
SPICE_QUERY = cpp_tool("spice_query")

# The queries that the C++ engine has.
PORTED = {
    "load", "summary", "diagnostics", "list_subckts", "subckt_info", "subckt_text", "instances_of"}

# The decks that include a DSPF file: its lines are read by part 2.6 of
# the move.
NOT_YET = {
    "golden/cases/dspf_included/deck.sp",
    "query/tests/dspf_hier/post.sp",
    "scripts/hspice_kit/connect/connect_dspf/deck.sp",
}

# The queries whose answers hold what the DSPF files of a deck give (the
# files of `.option sim_dspf` too): not compared for a deck that has one,
# until part 2.6.
DSPF_ANSWERS = {"summary", "diagnostics", "subckt_info"}


def run(tool, deck, options=(), questions=None):
    """The lines that `tool` prints for `deck`, given `questions` on stdin."""
    text = None if questions is None else "".join(q + "\n" for q in questions).encode()
    result = subprocess.run(
        [tool, deck, *options], cwd=ROOT, input=text, capture_output=True, timeout=600)
    lines = result.stdout.decode("utf-8", errors="replace").splitlines()
    if result.returncode != 0:
        lines.append(f"<exit code {result.returncode}> " + result.stderr.decode("utf-8", "replace"))
    return lines


def value(answer):
    """The JSON value of the line `answer`, or the line when it is not JSON."""
    try:
        return json.loads(answer)
    except ValueError:
        return answer


def compare_deck(deck):
    """Asks both tools the questions of `deck`: the number of answers
    that were compared, the questions whose answers differ (with the two
    answers), and the number of questions that were left out."""
    questions = run(ASK, deck, ["--explore"])
    asked = [q for q in questions if q.split("\t")[0] in PORTED]
    rust = run(ASK, deck, questions=asked)
    cpp = run(SPICE_QUERY, deck, questions=asked)
    cpp += ["<no answer>"] * (len(asked) - len(cpp))
    answers = list(zip(asked, rust, cpp))
    if has_dspf(answers):
        answers = [a for a in answers if a[0].split("\t")[0] not in DSPF_ANSWERS]
    different = [(question, r, c) for question, r, c in answers if value(r) != value(c)]
    return len(answers), different, len(questions) - len(answers)


def has_dspf(answers):
    """Whether the deck of `answers` (question, Rust answer, C++ answer)
    has a DSPF file: its `summary` lists one."""
    for question, rust, _ in answers:
        if question == "summary":
            summary = value(rust)
            return isinstance(summary, dict) and bool(summary.get("dspf"))
    return False


def main():
    decks = sys.argv[1:] or default_decks()
    compared = [deck for deck in decks if deck not in NOT_YET]
    with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
        results = list(pool.map(compare_deck, compared))

    asked = different = left_out = 0
    for deck, (count, differences, skipped) in zip(compared, results):
        asked += count
        different += len(differences)
        left_out += skipped
        for question, rust, cpp in differences[:3]:
            print(f"--- {deck}: {question!r}")
            print("    rust: " + rust[:600])
            print("    c++:  " + cpp[:600])
        if len(differences) > 3:
            print(f"    ... and {len(differences) - 3} more of this deck")
    print(f"answers: {asked - different} of {asked} are the same ({len(compared)} decks)")
    if left_out:
        print(f"not compared yet: {left_out} questions that the C++ engine cannot answer yet")
    if len(compared) < len(decks):
        print(f"not compared yet: {len(decks) - len(compared)} decks with a DSPF file")
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
