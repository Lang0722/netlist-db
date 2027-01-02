// What the page says of an element that a change brings or takes away: as a designer reads it, not
// as the netlist writes it
const test = require("node:test");
const assert = require("node:assert");
const Words = require("../media/words");

test("an element that is new, in one line", () => {
  const lines = {
    "resistor r=2k": "2 kΩ",
    "capacitor c=5p m=2": "5 pF × 2",
    "resistor rpoly w=1u l=10u": "rpoly 1 µm / 10 µm",
    "nmos nch w=10u l=0.2u m=2": "nch 10 µm / 200 nm × 2",
    "pmos pch w=wn*2 + 1u l=0.2u nf=4": "pch wn*2 + 1u / 200 nm, fingers 4",
    "vsource dc=0.9 ac=1": "900 mV, AC 1 V",
    "vsource waveform=pulse 0 1.8 0 10p 10p 1n 2n": "pulse 0 1.8 0 10p 10p 1n 2n",
    "f gain=2 controls=V1": "current gain 2, controlled by V1",
    "k inductors=L1 L2 coupling=0.9": "L1 L2, coupling 0.9",
    "block inv wn=4u wp=8u": "inv wn=4u wp=8u",
    "block inv": "inv",
    "resistor r=a==b ? 1 : 2": "a==b ? 1 : 2",
  };
  for (const [one, words] of Object.entries(lines)) {
    const [kind, ...about] = one.split(" ");
    assert.equal(Words.about({ kind, about: about.join(" ") }), words);
  }
});

test("a value whose meaning nobody knows keeps its name", () => {
  assert.equal(Words.brief("block", { given: { wn: "4u", wp: "8u" } }), "wn=4u wp=8u");
  assert.equal(
    Words.brief("nmos", { params: { w: 1e-5, l: 2e-7, m: 2, nf: 4 } }),
    "10 µm / 200 nm × 2",
  ); // (a list has no room for the rest)
});

test("what is different, as short as a designer writes it", () => {
  const of = (row) =>
    Words.steps({ is: "changed", element: "M1", kind: "nmos", ...row }).map(Words.stepWords);
  assert.deepEqual(
    of({
      values: [
        ["w", "50u", "60u"],
        ["m", "16", "20"],
        ["nf", "2", "4"],
        ["l", "400n", "1u"],
      ],
    }),
    ["W 50 → 60 µm", "M 16 → 20", "NF 2 → 4", "L 400 nm → 1 µm"],
  );
  assert.deepEqual(
    of({
      pins: [
        ["g", "pd_n", "pdb"],
        ["s", "net1", "net1", "tail"],
      ],
      of: ["nch", "nch_lvt"],
    }),
    ["Model nch → nch_lvt", "Gate pd_n → pdb", "Source net1 (now tail) → net1"],
  );
  assert.deepEqual(
    of({
      kind: "capacitor",
      values: [
        ["c", "2p", "3p"],
        ["ic", "", "0.5"],
      ],
    }),
    ["C 2 → 3 pF", "ic 0.5 is new"],
  );
  assert.deepEqual(of({ kind: "block", values: [["wn", "4u", "5u"]] }), ["wn 4u → 5u"]);
  assert.deepEqual(of({ values: [["w", "2*wn", "3*wn"]] }), ["W 2*wn → 3*wn"]);
  assert.deepEqual(of({ is: "renamed", was: "M9" }), []);
});

test("what is different in a netlist, a line for each place", () => {
  const row = (is, element, more) => ({
    is,
    element,
    kind: "nmos",
    about: "nch w=1u l=100n",
    ...more,
  });
  const changes = {
    cells: [
      {
        cell: "ldo",
        count: 12,
        rows: [
          row("changed", "MPASS", {
            values: [
              ["w", "50u", "60u"],
              ["m", "16", "20"],
            ],
          }),
          row("changed", "M7", { layout: true }),
          row("new", "RZ", { kind: "resistor", about: "r=1k" }),
          row("gone", "MX"),
          row("gone", "MY"),
          row("renamed", "M2", { was: "M1" }),
        ],
        ports: { new: ["en"], gone: ["a", "b"], renamed: [["", "c", "d"]], order: true },
        defaults: [["wn", "1u", ""]],
      },
      {
        cell: "",
        count: 1,
        rows: [row("changed", "V1", { kind: "vsource", values: [["dc", "1.2", "1.8"]] })],
      },
    ],
    new: [{ cell: "buf" }],
    gone: [{ cell: "a" }, { cell: "b" }],
    params: [["vdd", "1.2", "1.8"]],
    lines: [
      [".temp 25", ".temp 125"],
      ["", ".op"],
      [".ac dec 10 1 1g", ""],
    ],
  };
  const all = [
    "ldo: new pin en",
    "ldo: pins a and b are gone",
    "ldo: pin c is d now",
    "ldo: its pins are in another order",
    "ldo: wn 1u is gone",
    "ldo: MPASS W 50 → 60 µm, M 16 → 20",
    "ldo: new RZ (1 kΩ)",
    "ldo: MX (nch 1 µm / 100 nm) and MY (nch 1 µm / 100 nm) are gone",
    "ldo: other values of the layout in 1 device",
    "ldo: M1 is M2 now",
    "ldo: 6 more",
    "the top level: V1 DC 1.2 → 1.8 V",
    "new cell buf",
    "cells a and b are gone",
    "parameter vdd 1.2 → 1.8",
    ".temp 25 → .temp 125",
    "new: .op",
    "gone: .ac dec 10 1 1g",
  ];
  assert.deepEqual(Words.summary(changes), all);
  assert.deepEqual(Words.summary(changes, 3), [...all.slice(0, 2), "… and 16 more"]);
  assert.deepEqual(Words.summary({ cells: [], new: [], gone: [], params: [], lines: [] }), [
    "The circuit is the same",
  ]);
  assert.deepEqual(
    Words.summary({
      params: [
        ["wn", "", "2u"],
        ["model nch vth0", "0.5", "0.45"],
      ],
    }),
    ["parameter wn 2u is new", "model nch vth0 0.5 → 0.45"],
  );
});

test("when something has happened, as one says it on that day", () => {
  const now = new Date(2027, 0, 5, 15, 0);
  const at = (...when) => new Date(...when).getTime();
  assert.equal(Words.clock(at(2027, 0, 5, 9, 5)), "09:05");
  assert.deepEqual(
    [at(2027, 0, 5, 0, 1), at(2027, 0, 4, 23, 59), at(2027, 0, 2, 12), at(2026, 11, 24, 12)].map(
      (time) => Words.day(time, now),
    ),
    ["today", "yesterday", "2 Jan", "24 Dec 2026"],
  );
  assert.deepEqual(
    [at(2027, 0, 5, 9, 5), at(2027, 0, 4, 23, 59)].map((time) => Words.moment(time, now)),
    ["09:05", "yesterday at 23:59"],
  );
});
