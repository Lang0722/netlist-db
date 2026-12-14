#!/usr/bin/env python3
"""Checks the elaboration against HSPICE: the decks of golden/cases.

Each case of golden/cases has a deck and `expected.json`, which holds what
HSPICE P-2019.06 printed for it: the value of each resistor by its path,
and how many resistors, capacitors, MOSFETs and subckt instances the
circuit has. This script runs `spice_elab --list` on each deck that HSPICE
accepted and compares these with the circuit.

    python3 cpp/tests/golden.py            # every case
    python3 cpp/tests/golden.py NAME...    # these cases, with their differences in full

HSPICE prints the resistance of an element as it simulates it: the value
of the line, times its `scale`, divided by its multiplier. The circuit
keeps the three apart, so they are put together here.

Not compared: a resistor that `extra.skip_value_check` names (HSPICE
printed its value at the temperature of the run), and the cases of KNOWN
below, each with its reason.
"""
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CASES = os.path.join(ROOT, "golden", "cases")
TOOL = os.environ.get("SPICE_ELAB", os.path.join(ROOT, "cpp/build/spice_elab"))

# The cases where the circuit is known to differ from HSPICE, and why.
STICKY = ("HSPICE keeps, for a text that calls a function, the function that an instance created "
          "earlier found (golden/NOTES.md, `func_sticky_local`); the evaluator takes the nearest "
          "one for each instance, as the Rust `eval` does")
SAME_NAME = ("two instances have the same full name (an X line named `xa.xb`); HSPICE gives the "
             "name to the one it creates first, and the circuit holds both")
KNOWN = {
    "builtin_local": STICKY,
    "func_scope_local": STICKY,
    "func_shadow_scope": STICKY,
    "func_sticky_local": STICKY,
    "func_sticky_more_local": STICKY,
    "func_sticky_ovr_local": STICKY,
    "rcl_quoted_sticky_local": STICKY,
    "sticky_lazy_local": STICKY,
    "hier_dotted_collision_order": SAME_NAME,
    "hier_dotted_collision_order_rev": SAME_NAME,
    "hier_dotted_collision_shift": SAME_NAME,
    "hier_dotted_collision_xline_order": SAME_NAME,
    "cap_value_model": "`C1 1 2 1p cmod`: the parser rejects the line; HSPICE keeps the "
                       "capacitor, with a capacitance of 0",
    "prot_subckt": "the subckt is defined in a `.prot` region, which the parser reads by "
                   "default; the listing of HSPICE does not count what is in it",
    "title_dot": "the first line is a dot command: the parser reads it by default (`auto`), "
                 "and HSPICE takes it as the title",
}


def circuit(deck):
    """What `spice_elab --list` gives for `deck`: {resistor path: value / m}, and the totals."""
    result = subprocess.run([TOOL, "--list", deck], capture_output=True, timeout=120)
    resistors = {}
    totals = {"resistors": 0, "capacitors": 0, "mosfets": 0, "subckt_instances": 0}
    kinds = {"R": "resistors", "C": "capacitors", "M": "mosfets"}
    for line in result.stdout.decode("utf-8", errors="replace").splitlines():
        fields = line.split("\t")
        if len(fields) < 6 or fields[0] not in kinds:
            continue
        totals[kinds[fields[0]]] += 1
        if fields[0] == "R" and fields[4] != "-":
            # (HSPICE prints the resistance of the `m` resistors in parallel,
            # times the `scale` of the line)
            scale = [float(p[6:]) for p in fields[6].lower().split() if p.startswith("scale=")]
            value = float(fields[4]) * (scale[-1] if scale else 1.0)
            resistors[fields[1].lower()] = value / float(fields[5][2:])
    summary = subprocess.run([TOOL, deck], capture_output=True, timeout=120)
    for line in summary.stdout.decode("utf-8", errors="replace").splitlines():
        if line.startswith("instances\t"):
            totals["subckt_instances"] = int(line.split("\t")[1]) - 1  # (without the top level)
    return resistors, totals


def differences(case):
    """The differences between HSPICE and the circuit for `case`; None when HSPICE rejected it."""
    with open(os.path.join(CASES, case, "expected.json"), encoding="utf-8") as file:
        expected = json.load(file)
    if "rejected" in expected["extra"]:
        return None
    resistors, totals = circuit(os.path.join(CASES, case, "deck.sp"))
    skipped = {name.lower() for name in expected["extra"].get("skip_value_check", [])}
    found = []
    for resistor in expected["resistors"]:
        path, value = resistor["path"].lower(), resistor["value"]
        if path in skipped or value is None:
            continue
        ours = resistors.get(path)
        if ours is None:
            found.append(f"{path}: HSPICE {value}, no value here")
        elif abs(ours - value) > 2e-4 * abs(value):  # (HSPICE prints five digits)
            found.append(f"{path}: HSPICE {value}, here {ours}")
    for what, count in expected["totals"].items():
        if count is not None and totals.get(what) != count:
            found.append(f"{what}: HSPICE {count}, here {totals.get(what)}")
    return found


def main():
    names = sys.argv[1:]
    cases = names or sorted(os.listdir(CASES))
    same = rejected = known = 0
    different = []
    for case in cases:
        found = differences(case)
        if found is None:
            rejected += 1
        elif case in KNOWN and not names:
            known += 1
        elif found:
            different.append((case, found))
        else:
            same += 1
    for case, found in different:
        print(f"--- {case}")
        for line in found if names else found[:4]:
            print("    " + line)
    print(f"golden: {same} cases as HSPICE, {len(different)} different, {known} known "
          f"differences, {rejected} that HSPICE rejected (not compared)")
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
