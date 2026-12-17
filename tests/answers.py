#!/usr/bin/env python3
"""Checks the answers of the query engine on every deck of the repository.

`spice_query --explore` lists the questions to ask about a deck: every
subckt, the elements and nets of the scopes from the top down, the
parameters, some pages, some names that do not exist. A deck that has
definitions and no top level is asked again with one of its subckts as the
top (`--top NAME`), so that its instance paths are checked too. The
answers of `spice_query` are compared with the kept ones. The answers of
all decks are 30 MB of text, so `tests/expected/answers.txt` keeps one
line for each deck: the number of its answers and a digest of its
questions and answers.

    cmake -B build && cmake --build build -j
    python3 tests/answers.py                 # every deck of the repository
    python3 tests/answers.py path/to/deck.sp # some decks: against their kept digests
    python3 tests/answers.py --update        # after a wanted change: keep the new digests
    python3 tests/answers.py --write DIR     # also write the answers of each deck to DIR

To see what a change of the engine did to the answers, write them with
`--write` before and after it, and compare the two directories.
"""
import hashlib
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

from repo import ROOT, default_decks, tool

SPICE_QUERY = tool("spice_query")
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
    """The questions of `deck`, each with its answer. A deck of definitions
    alone is asked again with some of them as the top."""
    answers, tops = ask_load(deck, [])
    for top in tops:
        more, _ = ask_load(deck, ["--top", top])
        answers += [(f"{question}  (--top {top})", answer) for question, answer in more]
    return answers


def ask_load(deck, options):
    """`ask_deck` for one load of `deck`, with `options`; and the
    definitions to try as the top, when the load has no root."""
    questions = run(SPICE_QUERY, deck, [*options, "--explore"])
    answers = run(SPICE_QUERY, deck, options, questions)
    answers += ["<no answer>"] * (len(questions) - len(answers))
    answers = list(zip(questions, answers))
    return answers, tops_to_try(answers)


def tops_to_try(answers):
    """The first definitions of a deck with no root, from its `answers`
    (question, answer)."""
    by_query = {question.split("\t")[0]: value(answer) for question, answer in reversed(answers)}
    summary, subckts = by_query.get("summary"), by_query.get("list_subckts")
    if not isinstance(summary, dict) or summary.get("root") != "none":
        return []
    if not isinstance(subckts, dict):
        return []
    return [row["name"] for row in subckts.get("items", [])[:MAX_TOPS]]


def digest(answers):
    """The line of a deck in the kept file, without its name: the number
    of its answers, and a digest of its questions and answers."""
    text = "".join(f"{question}\n{answer}\n" for question, answer in answers)
    return f"{len(answers)}\t{hashlib.sha256(text.encode()).hexdigest()}"


def read_kept():
    """The kept line of each deck, by its name."""
    if not os.path.exists(KEPT):
        return {}
    with open(KEPT, encoding="utf-8") as kept:
        return dict(line.rstrip("\n").split("\t", 1) for line in kept)


def write_answers(directory, deck, answers):
    """Writes the questions and the answers of `deck` to a file of
    `directory` named after it."""
    os.makedirs(directory, exist_ok=True)
    with open(os.path.join(directory, deck.replace("/", "__") + ".txt"), "w") as out:
        for question, answer in answers:
            out.write(f"{question}\n    {answer}\n")


def main():
    args = sys.argv[1:]
    update = "--update" in args
    write_to = args[args.index("--write") + 1] if "--write" in args else None
    decks = [a for a in args if not a.startswith("--") and a != write_to]
    every_deck = not decks
    decks = decks or default_decks()
    with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
        results = list(pool.map(ask_deck, decks))

    if write_to:
        for deck, answers in zip(decks, results):
            write_answers(write_to, deck, answers)
    now = {deck: digest(answers) for deck, answers in zip(decks, results)}
    if update and every_deck:
        with open(KEPT, "w", encoding="utf-8") as kept:
            kept.writelines(f"{deck}\t{line}\n" for deck, line in now.items())
        print(f"kept the answers of {len(decks)} decks in {os.path.relpath(KEPT, ROOT)}")
        return 0
    kept = read_kept()
    changed = [d for d in decks if kept.get(d) != now[d]]
    if every_deck:
        changed = sorted(set(kept) - set(now)) + changed
    for deck in changed[:20]:
        print(f"--- {deck}: its answers are not the kept ones")
    print(f"engine: the answers of {len(decks) - len(changed)} of {len(decks)} decks are the "
          "kept ones")
    return 1 if changed else 0


if __name__ == "__main__":
    sys.exit(main())
