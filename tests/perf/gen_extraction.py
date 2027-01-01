#!/usr/bin/env python3
"""Writes a flat netlist as Calibre extracts it from a layout, for the speed of
the questions about signals (`tests/perf/perf_gate.cc`, docs/SPEED.md).

    gen_extraction.py REGISTERS OUT.sp

The subckt `big` has REGISTERS registers of 20 transistors in one level, in rows
of 100, all on one clock. Each pin of a transistor is on a node of its own, a
piece of its net (`N_Q7_XF7/XS1/MN_d`). A subckt for each net (`PM_big%Q7`) has
the resistors between its pieces, and their capacitors to the ground. With
10,000 registers: 200,000 transistors, 1.1 million resistors, 400,000
capacitors, 86 MB.
"""
import random
import sys

ROW = 100


class Layout:
    """The transistors, and the pieces that they make of each net"""

    def __init__(self):
        self.lines = []
        self.pieces = {}  # by net

    def transistor(self, name, model, nets, size):
        nodes = [f"N_{net}_{name}_{pin}" for net, pin in zip(nets, "dgsb")]
        for net, node in zip(nets, nodes):
            self.pieces.setdefault(net, []).append(node)
        self.lines.append(f"m{name} {' '.join(nodes)} {model} {size}")

    def inverter(self, name, a, y):
        self.transistor(name + "/MN", "nch", (y, a, "VSS", "VSS"), "w=1u l=0.1u")
        self.transistor(name + "/MP", "pch", (y, a, "VDD", "VDD"), "w=2u l=0.1u")

    def switch(self, name, a, y, on, off):
        """A transmission gate: `a` and `y` meet while `on` is high"""
        self.transistor(name + "/MN", "nch", (y, on, a, "VSS"), "w=1u l=0.1u")
        self.transistor(name + "/MP", "pch", (y, off, a, "VDD"), "w=2u l=0.1u")

    def register(self, x, d, q):
        clock, inverse = x + "/CP", x + "/CN"
        self.inverter(x + "/XC", "CLK", inverse)
        self.inverter(x + "/XP", inverse, clock)
        self.switch(x + "/XT1", d, x + "/M", inverse, clock)
        self.inverter(x + "/XM1", x + "/M", x + "/MB")
        self.inverter(x + "/XM2", x + "/MB", x + "/MF")
        self.switch(x + "/XT2", x + "/MF", x + "/M", clock, inverse)
        self.switch(x + "/XT3", x + "/MB", x + "/S", clock, inverse)
        self.inverter(x + "/XS1", x + "/S", q)
        self.inverter(x + "/XS2", q, x + "/SF")
        self.switch(x + "/XT4", x + "/SF", x + "/S", inverse, clock)


def wrapped(words):
    return "\n+ ".join(" ".join(words[k : k + 12]) for k in range(0, len(words), 12))


def write_wires(out, net, ports):
    """The subckt of the wires of a net: a line of nodes with two of its `ports` at each"""
    out.write(wrapped([".subckt", "PM_big%" + net, *map(str, range(1, ports + 1))]) + "\n")
    for port in range(1, ports + 1):
        node = ports + (port + 1) // 2
        out.write(f"r{port} {port} {node} {random.uniform(0.1, 99):.6g}\n")
        if port % 2 == 1:
            out.write(f"c{port} {node} 0 {random.uniform(0.01, 2):.5g}f\n")
            if port > 1:
                out.write(f"rw{port} {node - 1} {node} {random.uniform(0.1, 99):.6g}\n")
    out.write(".ends\n")


def main():
    count, path = int(sys.argv[1]), sys.argv[2]
    random.seed(4)
    layout = Layout()
    for k in range(count):
        layout.register(f"XF{k}", "IN" if k % ROW == 0 else f"Q{k - 1}", f"Q{k}")
    outputs = [f"Q{k}" for k in range(ROW - 1, count, ROW)]
    ports = ["IN", "CLK", "VDD", "VSS", *outputs]
    with open(path, "w") as out:
        out.write("* extraction\n.model nch nmos level=1\n.model pch pmos level=1\n")
        calls = []
        for net, pieces in layout.pieces.items():
            nodes = pieces + ([net] if net in ports else [])
            write_wires(out, net, len(nodes))
            calls.append(wrapped([f"x_PM_big%{net}", *nodes, f"PM_big%{net}"]))
        out.write(wrapped([".subckt", "big", *ports]) + "\n")
        out.write("\n".join(layout.lines + calls) + "\n.ends\n")
        out.write(wrapped(["x1", "in", "clk", "vdd", "0", *map(str.lower, outputs), "big"]))
        out.write("\nvdd vdd 0 1\nvin in 0 1\nvclk clk 0 pulse(0 1 0 1n 1n 5n 10n)\n.end\n")


if __name__ == "__main__":
    main()
