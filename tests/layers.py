#!/usr/bin/env python3
"""Checks the layers of src/: a file includes files of its own folder and of
the folders above it in the table "Where things are" of docs/ARCHITECTURE.md,
which is the one list of the layers.

    python3 tests/layers.py
"""
import os
import re
import sys

from repo import ROOT

SRC = os.path.join(ROOT, "src")


def layers():
    """The place of each folder of src/ in the table; "" for `src/*.h`."""
    with open(os.path.join(ROOT, "docs", "ARCHITECTURE.md"), encoding="utf-8") as text:
        rows = re.findall(r"^\| `src/([\w/*.]+)`", text.read(), re.MULTILINE)
    folders = ["" if row == "*.h" else row.rstrip("/") for row in rows]
    return {folder: place for place, folder in enumerate(folders)}


def includes(path):
    """The files of src/ that a file of src/ includes."""
    with open(os.path.join(SRC, path), encoding="utf-8") as text:
        names = re.findall(r'^#include "([^"]+)"', text.read(), re.MULTILINE)
    # (a public header, `spice/...`, is in include/)
    return [name for name in names if os.path.exists(os.path.join(SRC, name))]


def main():
    order = layers()
    wrong = []
    files = 0
    for folder, _, names in os.walk(SRC):
        for name in sorted(names):
            path = os.path.relpath(os.path.join(folder, name), SRC)
            if not path.endswith((".cc", ".h")):
                continue
            files += 1
            layer = os.path.dirname(path)
            if layer not in order:
                wrong.append(f"src/{path}: its folder is not in the table")
                continue
            for included in includes(path):
                if order.get(os.path.dirname(included), -1) > order[layer]:
                    wrong.append(f"src/{path} includes {included}, which is below it in the table")
    for line in wrong:
        print(line)
    print(f"{files} files in {len(order)} layers: {len(wrong)} includes or folders are wrong")
    return 1 if wrong or files == 0 else 0


if __name__ == "__main__":
    sys.exit(main())
