#!/usr/bin/env python3
"""Writes a StarRC-style DSPF and two decks that read it, for the DSPF
memory gate of `tests/perf/perf_gate.cc` and for comparing answers.

    gen_dspf.py NETS PARASITICS OUTDIR [options]

`OUTDIR/big.dspf`: one `.SUBCKT big` whose netlist is the DSPF: NETS `*|NET`
blocks, each with 2 `*|I` records, 2 `*|S` records and PARASITICS parasitic
elements (half R, a chain from the net through its sub-nodes to two
MOSFET pins, and half C, one of them coupling to another net), then an
instance section with one MOSFET per net. The nets, records and devices do
not depend on PARASITICS, so two files that differ only in it differ only
in their parasitic lines.

`OUTDIR/post.sp` includes the DSPF as the netlist of `big`;
`OUTDIR/pre.sp` is a pre-layout netlist of `big` that back-annotates it
with `.option sim_dspf`.

Options (for the answer comparisons):
  --hier            names below two levels of instances (`XB3/XI1/n7`)
  --crlf            CR LF line ends
  --nonutf8         a byte that is not UTF-8 in a comment line
  --plus            the value of some R lines on a `+` line
  --device-in-block an R device (to another net) inside some blocks
  --blocks-last     the instance section before the `*|NET` blocks
"""
import os
import sys


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    flags = {a for a in sys.argv[1:] if a.startswith("--")}
    nets, par, out = int(args[0]), int(args[1]), args[2]
    if par < 4 or par % 2:
        sys.exit("PARASITICS: an even number, at least 4")
    os.makedirs(out, exist_ok=True)
    hier = "--hier" in flags
    eol = "\r\n" if "--crlf" in flags else "\n"

    def node(i):
        return f"XB{i % 7}/XI{i % 3}/n{i}" if hier else f"n{i}"

    def dev(i):
        return f"XB{i % 7}/XI{i % 3}/M{i}" if hier else f"M{i}"

    rs = par // 2
    cs = par // 2
    blocks = []
    for i in range(nets):
        n, g, d = node(i), dev(i), dev((i + 1) % nets)
        b = [f"*|NET {n} 1.2e-15",
             f"*|I ({g}:G {g} G I 1e-16 {i}.0 {i}.5)",
             f"*|I ({d}:D {d} D B 0 {i}.1 {i}.6)",
             f"*|S ({n}:1 {i}.2 0)",
             f"*|S ({n}:2 {i}.3 0)"]
        # a chain n - n:1 - … - n:(rs-2), then to the two pins
        subs = [n] + [f"{n}:{k}" for k in range(1, rs - 1)]
        for k in range(rs - 2):
            v = f"{10.5 + k:.2f}"
            if "--plus" in flags and i % 5 == 0 and k == 0:
                b.append(f"R{i}_{k} {subs[k]} {subs[k + 1]}")
                b.append(f"+ {v}")
            else:
                b.append(f"R{i}_{k} {subs[k]} {subs[k + 1]} {v} $layer=M1")
        b.append(f"R{i}_g {subs[-1]} {g}:G 3.1")
        b.append(f"R{i}_d {subs[min(1, len(subs) - 1)]} {d}:D 7.7")
        for k in range(cs - 1):
            b.append(f"C{i}_{k} {subs[k % len(subs)]} VSS {1.1 + k / 10:.2f}e-16")
        b.append(f"C{i}_x {n} {node((i + 7) % nets)}:1 4.4e-17")
        if "--device-in-block" in flags and i % 11 == 3:
            b.append(f"RDEV{i} {subs[-1]} VDD 1k")
        if "--nonutf8" in flags and i % 13 == 1:
            b.append("* comment \xb5")
        blocks.append(b)
    inst = ["*", "* Instance Section", "*"] + [
        f"{'M' + dev(i) if hier else dev(i)} {dev(i)}:D {dev(i)}:G VSS VSS nch W=1u L=0.1u"
        for i in range(nets)
    ]
    head = ["*|DSPF 1.5", '*|DESIGN "big"', "*|DIVIDER /", "*|DELIMITER :",
            "*|BUSBIT []", "*|GROUND_NET VSS", ".SUBCKT big IN OUT VDD VSS"]
    lines = head[:]
    if "--blocks-last" in flags:
        lines += inst[3:]
        for b in blocks:
            lines += b
    else:
        for b in blocks:
            lines += b
        lines += inst
    lines.append(".ENDS")
    text = eol.join(lines) + eol
    with open(os.path.join(out, "big.dspf"), "wb") as f:
        f.write(text.encode("latin-1"))
    with open(os.path.join(out, "post.sp"), "w") as f:
        f.write("* the DSPF is the netlist of big\n.model nch nmos level=1\n"
                ".include 'big.dspf'\nxtop in out vdd 0 big\nvdd vdd 0 1\n.op\n.end\n")
    with open(os.path.join(out, "pre.sp"), "w") as f:
        f.write('* back-annotation\n.option sim_dspf="big big.dspf"\n'
                ".option sim_dspf_rail=on\n.model nch nmos level=1\n"
                ".subckt big IN OUT VDD VSS\n")
        for i in range(nets):
            m = dev(i)
            f.write(f"{'M' + m if hier else m} {node((i - 1) % nets)} {node(i)} VSS VSS nch W=1u L=0.1u\n")
        f.write(".ends\nxtop in out vdd 0 big\nvdd vdd 0 1\n.op\n.end\n")


main()
