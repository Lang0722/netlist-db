#!/usr/bin/env python3
"""Compare the model counts of `spice_models --summary` with those that
gen_big_netlist.py computed for the deck it wrote.

usage: check_model_usage.py EXPECTED.tsv SUMMARY.txt

EXPECTED.tsv: `total N`, then `model N` or `error family L=..n W=..n N` lines.
SUMMARY.txt: the output of `spice_models --summary` (`model N share`,
`error: no model N share`, `total N`). Exits with 1 if they differ.
"""
import sys


def main():
    expected, got = {}, {}
    total_expected = total_got = None
    for line in open(sys.argv[1]):
        f = line.rstrip("\n").split("\t")
        if f[0] == "total":
            total_expected = int(f[1])
        elif f[0] == "error":
            # error, family, L=..n, W=..n, count
            expected["error: no model"] = expected.get("error: no model", 0) + int(f[4])
        else:
            expected[f[0]] = int(f[1])
    for line in open(sys.argv[2]):
        f = line.rstrip("\n").split("\t")
        if f[0] == "model":
            continue
        # (with `--subckt NAME`, each row starts with `NAME:`)
        if ":" in f[0] and not f[0].startswith("error: "):
            f[0] = f[0].split(":", 1)[1]
        if f[0] == "total":
            total_got = int(f[1])
        else:
            got[f[0]] = got.get(f[0], 0) + int(f[1])
    differ = 0
    for key in sorted(set(expected) | set(got), key=str):
        if expected.get(key) != got.get(key):
            differ += 1
            print(f"differs: {key}: expected {expected.get(key)}, got {got.get(key)}")
    print(f"MOSFETs: expected {total_expected}, got {total_got}")
    ok = differ == 0 and total_expected == total_got
    print(f"{len(expected)} models (and errors) expected, {differ} differ" + (": all agree" if ok else ""))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
