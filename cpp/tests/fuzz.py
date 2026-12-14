#!/usr/bin/env python3
"""Looks for decks that the C++ parser and the Rust parser read differently.

parity.py compares the two on the decks of the repository. This script
makes many more small decks and compares the two on each one:

  literals   every text in quotes in the Rust sources (the unit tests of
             the Rust parser hold a few thousand netlist lines)
  mutations  lines of those texts and of the decks of the repository, put
             together at random, with words and characters dropped,
             doubled, swapped or replaced

    python3 cpp/tests/fuzz.py literals
    python3 cpp/tests/fuzz.py mutations --count 20000 --seed 1

A deck that differs is kept in the folder given by --keep (default
`fuzz_failures`), so it can be given to parity.py.
"""
import argparse
import multiprocessing
import os
import random
import re
import subprocess
import tempfile

from parity import CPP, ROOT, RUST, default_decks, dump

# (not the MODES of parity.py: `--skip-prot` goes with another title mode here)
MODES = [["--title", "notdot"], ["--title", "no"], ["--title", "auto", "--skip-prot"]]

STRING = re.compile(r'r(#+)"(.*?)"\1|"((?:[^"\\]|\\.)*)"', re.S)
ESCAPE = re.compile(r'\\(u\{([0-9a-fA-F]+)\}|x([0-9a-fA-F]{2})|\n\s*|.)', re.S)


def unescape(text):
    """The text of a Rust string literal."""
    simple = {"n": "\n", "r": "\r", "t": "\t", "0": "\0", "\\": "\\", '"': '"', "'": "'"}

    def one(match):
        if match.group(2):
            return chr(int(match.group(2), 16))
        if match.group(3):
            return chr(int(match.group(3), 16))
        first = match.group(1)[0]
        if first == "\n":
            return ""  # a line that goes on
        return simple.get(first, first)

    return ESCAPE.sub(one, text)


def rust_literals():
    listed = subprocess.run(["git", "ls-files", "*.rs"], cwd=ROOT, capture_output=True, check=True)
    texts = set()
    for path in listed.stdout.decode().splitlines():
        with open(os.path.join(ROOT, path), encoding="utf-8", errors="replace") as source:
            for match in STRING.finditer(source.read()):
                raw, cooked = match.group(2), match.group(3)
                text = raw if raw is not None else unescape(cooked)
                if len(text) >= 3 and "\0" not in text:
                    texts.add(text)
    return sorted(texts)


def corpus_lines(texts):
    lines = set()
    for text in texts:
        lines.update(text.split("\n"))
    for deck in default_decks():
        with open(os.path.join(ROOT, deck), encoding="utf-8", errors="replace") as source:
            lines.update(source.read().split("\n"))
    return sorted(line for line in lines if line.strip())


ODD = list("()'\"=,$*+{}<>?:!|&.\\/ \t") + ["\n", "\n+ ", " = ", "\r\n", "µ", "'", "("]


def mutate(rng, lines):
    """A small deck: a few lines of `lines`, changed here and there."""
    deck = [rng.choice(lines) for _ in range(rng.randint(1, 6))]
    for _ in range(rng.randint(0, 3)):
        k = rng.randrange(len(deck))
        line = deck[k]
        words = re.split(r"(\s+)", line)
        choice = rng.randrange(7)
        if choice == 0 and len(words) > 1:  # drop a word
            del words[rng.randrange(len(words))]
            line = "".join(words)
        elif choice == 1 and len(words) > 1:  # double a word
            at = rng.randrange(len(words))
            words.insert(at, words[at])
            line = "".join(words)
        elif choice == 2 and len(words) > 2:  # swap two words
            a, b = rng.randrange(len(words)), rng.randrange(len(words))
            words[a], words[b] = words[b], words[a]
            line = "".join(words)
        elif choice == 3 and line:  # drop a character
            at = rng.randrange(len(line))
            line = line[:at] + line[at + 1:]
        elif choice == 4:  # add an odd character
            at = rng.randint(0, len(line))
            line = line[:at] + rng.choice(ODD) + line[at:]
        elif choice == 5 and len(words) > 1:  # a word of another line
            other = re.split(r"\s+", rng.choice(lines))
            words[rng.randrange(len(words))] = rng.choice(other)
            line = "".join(words)
        else:  # break the line
            at = rng.randint(0, len(line))
            line = line[:at] + "\n+" + line[at:]
        deck[k] = line
    return "\n".join(deck) + rng.choice(["\n", "", "\n.end\n"])


def differs(path):
    """The first mode in which the two parsers differ on the deck `path`, or None."""
    for options in MODES:
        if dump(RUST, options, path) != dump(CPP, options, path):
            return " ".join(options)
    return None


def _check(job):
    differs, path = job
    return path, differs(path)


def run_decks(decks, differs, keep, label):
    """Writes each text of `decks` to a file and calls `differs(path)` on
    it, on every processor. `differs` returns None when the two sides
    agree, else a note to print. A deck that differs is kept in the folder
    `keep`, with `label` in its name. Returns how many differ."""
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        jobs = []
        for k, text in enumerate(decks):
            path = os.path.join(folder, f"deck{k}.sp")
            with open(path, "w", encoding="utf-8", errors="surrogatepass", newline="") as out:
                out.write(text)
            jobs.append((differs, path))
        with multiprocessing.Pool() as pool:
            for path, note in pool.imap_unordered(_check, jobs, chunksize=16):
                if note is None:
                    continue
                failures += 1
                os.makedirs(keep, exist_ok=True)
                kept = os.path.join(keep, f"{label}_{os.path.basename(path)}")
                os.replace(path, kept)
                if failures <= 20:
                    print(f"differs: {kept} {note}".rstrip())
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("kind", choices=["literals", "mutations"])
    parser.add_argument("--count", type=int, default=5000, help="how many mutations")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--keep", default="fuzz_failures")
    args = parser.parse_args()

    literals = rust_literals()
    if args.kind == "literals":
        decks = literals
    else:
        rng = random.Random(args.seed)
        lines = corpus_lines(literals)
        decks = [mutate(rng, lines) for _ in range(args.count)]

    failures = run_decks(decks, differs, args.keep, f"{args.kind}_{args.seed}")
    print(f"{len(decks) - failures} of {len(decks)} decks read the same")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
