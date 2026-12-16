#!/usr/bin/env python3
"""Checks the answers of the query engine on every deck of the repository.

The Rust tool `ask` (query/examples/ask.rs) lists the questions to ask
about a deck (`--explore`): every subckt, the elements and nets of the
scopes from the top down, the parameters, some pages, some names that do
not exist. A deck that has definitions and no top level is asked again
with one of its subckts as the top (`--top NAME`), so that its instance
paths are checked too. Two things are checked:

- The binding: `ask` reads each answer of the engine into the types of the
  crate `netlist-query` and writes it again. Its answers are compared, as
  JSON values, with those of `spice_query`, the C++ tool, which prints
  what the engine writes. A field that the Rust types lose shows here.
- The engine: the answers of `spice_query` are compared with the kept
  ones. The answers of all decks are 30 MB of text, so
  `tests/expected/answers.txt` keeps one line for each deck: the number of
  its answers and a digest of its questions and answers.

    cargo build --release -p netlist-query --example ask
    cmake -S cpp -B cpp/build && cmake --build cpp/build -j
    python3 cpp/tests/answers.py                 # every deck of the repository
    python3 cpp/tests/answers.py path/to/deck.sp # some decks: the binding only
    python3 cpp/tests/answers.py --update        # after a wanted change: keep the new digests
    python3 cpp/tests/answers.py --write DIR     # also write the answers of each deck to DIR

To see what a change of the engine did to the answers, write them with
`--write` before and after it, and compare the two directories.
"""
import hashlib
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

from parity import ROOT, cpp_tool, default_decks

ASK = os.path.join(ROOT, "target/release/examples/ask")
SPICE_QUERY = cpp_tool("spice_query")
KEPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "expected", "answers.txt")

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


# The most definitions of a deck of definitions alone that are tried as
# the top.
MAX_TOPS = 2


def ask_deck(deck):
    """Asks both tools the questions of `deck`: every question with the
    answer of `ask` and that of `spice_query`. A deck of definitions alone
    is asked again with some of them as the top."""
    answers, tops = ask_load(deck, [])
    for top in tops:
        more, _ = ask_load(deck, ["--top", top])
        answers += [(f"{question}  (--top {top})", r, c) for question, r, c in more]
    return answers


def ask_load(deck, options):
    """`ask_deck` for one load of `deck`, with `options`; and the
    definitions to try as the top, when the load has no root."""
    questions = run(ASK, deck, [*options, "--explore"])
    rust = run(ASK, deck, options, questions)
    cpp = run(SPICE_QUERY, deck, options, questions)
    cpp += ["<no answer>"] * (len(questions) - len(cpp))
    answers = list(zip(questions, rust, cpp))
    return answers, tops_to_try(answers)


def tops_to_try(answers):
    """The first definitions of a deck with no root, from its `answers`
    (question, Rust answer, C++ answer)."""
    by_query = {question.split("\t")[0]: value(cpp) for question, _, cpp in reversed(answers)}
    summary, subckts = by_query.get("summary"), by_query.get("list_subckts")
    if not isinstance(summary, dict) or summary.get("root") != "none":
        return []
    if not isinstance(subckts, dict):
        return []
    return [row["name"] for row in subckts.get("items", [])[:MAX_TOPS]]


def digest(answers):
    """The line of a deck in the kept file, without its name: the number
    of its answers, and a digest of its questions and C++ answers."""
    text = "".join(f"{question}\n{cpp}\n" for question, _, cpp in answers)
    return f"{len(answers)}\t{hashlib.sha256(text.encode()).hexdigest()}"


def read_kept():
    """The kept line of each deck, by its name."""
    if not os.path.exists(KEPT):
        return {}
    with open(KEPT, encoding="utf-8") as kept:
        return dict(line.rstrip("\n").split("\t", 1) for line in kept)


def write_answers(directory, deck, answers):
    """Writes the questions and the C++ answers of `deck` to a file of
    `directory` named after it."""
    os.makedirs(directory, exist_ok=True)
    with open(os.path.join(directory, deck.replace("/", "__") + ".txt"), "w") as out:
        for question, _, cpp in answers:
            out.write(f"{question}\n    {cpp}\n")


def main():
    args = sys.argv[1:]
    update = "--update" in args
    write_to = args[args.index("--write") + 1] if "--write" in args else None
    decks = [a for a in args if not a.startswith("--") and a != write_to]
    every_deck = not decks
    decks = decks or default_decks()
    with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
        results = list(pool.map(ask_deck, decks))

    asked = different = 0
    for deck, answers in zip(decks, results):
        differences = [(q, r, c) for q, r, c in answers if value(r) != value(c)]
        asked += len(answers)
        different += len(differences)
        for question, rust, cpp in differences[:3]:
            print(f"--- {deck}: {question!r}")
            print("    rust: " + rust[:600])
            print("    c++:  " + cpp[:600])
        if len(differences) > 3:
            print(f"    ... and {len(differences) - 3} more of this deck")
        if write_to:
            write_answers(write_to, deck, answers)
    print(f"binding: {asked - different} of {asked} answers are the same ({len(decks)} decks)")
    if not every_deck:
        return 1 if different else 0

    now = {deck: digest(answers) for deck, answers in zip(decks, results)}
    if update:
        with open(KEPT, "w", encoding="utf-8") as kept:
            kept.writelines(f"{deck}\t{line}\n" for deck, line in now.items())
        print(f"kept the answers of {len(decks)} decks in {os.path.relpath(KEPT, ROOT)}")
        return 1 if different else 0
    kept = read_kept()
    changed = sorted(set(now) ^ set(kept)) + [d for d in decks if d in kept and now[d] != kept[d]]
    for deck in changed[:20]:
        print(f"--- {deck}: its answers are not the kept ones")
    print(f"engine: the answers of {len(decks) - len(changed)} of {len(decks)} decks are the "
          "kept ones")
    return 1 if different or changed else 0


if __name__ == "__main__":
    sys.exit(main())
