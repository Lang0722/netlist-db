// Several elements and nets at once: how they are written (../media/picked.js), and what the engine
// says of a part of a level (src/view/nets.cc). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const path = require("path");
const Picked = require("../media/picked");
const Schematic = require("../media/schematic");
const Words = require("../media/words");
const { load } = require("../picture");
const { it, asker } = require("./asker");

const EXAMPLE = path.join(__dirname, "../example");
const Only = load("only.js", "Only", { Schematic, Words, Picked });

test("one thing is always written as one", () => {
  assert.deepEqual(
    [Picked.of([]), Picked.of(["m1"]), Picked.of([], ["out"]), Picked.of(["m1", "m1"])],
    [undefined, { part: "m1" }, { net: "out" }, { part: "m1" }],
  );
  assert.deepEqual(
    [Picked.of(["m1", "m2", "m1"]), Picked.of(["m1"], ["out"])],
    [
      { parts: ["m1", "m2"], nets: [] },
      { parts: ["m1"], nets: ["out"] },
    ],
  );
  const both = Picked.of(["m1"], ["out"]);
  assert.deepEqual(
    [
      Picked.partsOf(both),
      Picked.netsOf(both),
      Picked.partsOf({ net: "a" }),
      Picked.netsOf({ net: "a" }),
      Picked.partsOf(undefined),
    ],
    [["m1"], ["out"], [], ["a"], []],
  );
  assert.deepEqual([undefined, { part: "m1" }, both].map(Picked.isGroup), [false, false, true]);
  // the same in another version of the netlist: one has another name there, and one is gone
  const nameIn = (name) => ({ m1: "m9", m2: "" })[name] ?? name;
  assert.deepEqual(
    [
      Picked.again({ parts: ["m1", "m2", "m3"], nets: ["m1"] }, nameIn),
      Picked.again({ part: "m1" }, nameIn),
      Picked.again({ part: "m2" }, nameIn),
      Picked.again(undefined, nameIn),
    ],
    [{ parts: ["m9", "m3"], nets: ["m1"] }, { part: "m9" }, undefined, undefined],
  );
});

test("a click adds a thing to the selection, or takes it out", () => {
  const steps = [
    { part: "m1" },
    { net: "out" },
    { part: "m2" },
    { part: "m1" },
    { net: "out" },
    { part: "m2" },
  ];
  const seen = steps
    .reduce((all, one) => [...all, Picked.toggled(all.at(-1), one)], [undefined])
    .slice(1);
  assert.deepEqual(seen, [
    { part: "m1" },
    { parts: ["m1"], nets: ["out"] },
    { parts: ["m1", "m2"], nets: ["out"] },
    { parts: ["m2"], nets: ["out"] },
    { part: "m2" },
    undefined,
  ]);
  // several at once, as with a box: those that are not there come, and only when all are there they
  // go
  const some = { parts: ["m2", "m3"], nets: [] };
  assert.deepEqual(
    [
      Picked.toggled({ part: "m2" }, some),
      Picked.toggled({ parts: ["m1", "m2", "m3"], nets: [] }, some),
    ],
    [some, { part: "m1" }],
  );
});

test("very many things at once take no longer than reading their names", () => {
  const MANY = 50000;
  const names = (letter) => Array.from({ length: MANY }, (_, k) => `${letter}${k}`);
  const [parts, nets] = [names("m"), names("n")];
  const began = performance.now();
  assert.equal(
    Picked.toggled(Picked.of(parts, nets), Picked.of([...parts].reverse(), [...nets].reverse())),
    undefined,
  );
  // a chain of transistors, and each net leads to more
  const elements = parts.map((name, k) => ({
    name,
    kind: "mosfet",
    polarity: "n",
    pins: [
      ["d", nets[k]],
      ["g", nets[Math.max(0, k - 1)]],
      ["s", "0"],
      ["b", "0"],
    ],
    params: {},
  }));
  const level = { path: "", ports: [], elements, count: MANY + 1 };
  const { open, ports } = Schematic.onlyOf(
    level,
    parts,
    nets.map((net) => ({ net, way: "", mine: 2, others: 1, names: ["x"] })),
  );
  assert.deepEqual([open.length, ports.length, ports[1]], [MANY, MANY, ["n1", "", ""]]);
  // (it was 12 s when each name was looked for in a list)
  assert.ok(performance.now() - began < 1000, `${Math.round(performance.now() - began)} ms`);
});

// ------------------------------------------------------------------- a part of a level

const netsOf = ({ nets }) =>
  Object.fromEntries(
    nets.map(({ net, way, mine, others, names }) => [net, [way, mine, others, ...names]]),
  );

it("what some elements share, and what leads out of them", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp"));
  const pair = await ask("around", "XLDO.XAMP", 2, "MN1", "MN2", "MN0");
  assert.deepEqual(
    [pair.path, pair.elements.map(({ name }) => name), pair.missing],
    ["XLDO.XAMP", ["MN0", "MN1", "MN2"], []],
  );
  // [its way out of them, how many of them are on it, how many others are, the first of those]
  assert.deepEqual(netsOf(pair), {
    tail: ["inout", 3, 0],
    vbn: ["in", 1, 0],
    vss: ["supply", 3, 1, "XPDB"],
    mirror: ["inout", 1, 3, "MP3", "MP4"],
    inp: ["in", 1, 0],
    out: ["inout", 1, 2, "MP4", "MPD"],
    inn: ["in", 1, 0],
  });
  // an element is as in the whole level, and a net that it has at two pins has it once
  const { elements } = await ask("children", "XLDO.XAMP");
  const diode = await ask("around", "XLDO.XAMP", 9, "MP3");
  assert.deepEqual(
    [pair.elements, diode.elements],
    [
      elements.filter(({ name }) => /^MN[012]$/.test(name)),
      elements.filter(({ name }) => name === "MP3"),
    ],
  );
  assert.deepEqual(netsOf(diode), {
    mirror: ["in", 1, 3, "MN1", "MP4", "MPD2"],
    vdd: ["supply", 1, 4, "MP4", "MPD", "MPD2", "XPDB"],
  });
});

it("a name in other letters, one that is not there, and no name at all", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp"));
  const { elements, missing } = await ask(
    "around",
    "xldo",
    0,
    "mpass",
    "m1",
    "R1",
    "xamp.mn1",
    "r1",
  );
  assert.deepEqual(
    [elements.map(({ name }) => name).sort(), missing],
    [
      ["MPASS", "R1"],
      ["m1", "xamp.mn1"],
    ],
  );
  assert.deepEqual(
    [await ask("around", "XLDO", 5), await ask("around", "XLDO.X9", 5, "m1")],
    [{ path: "XLDO", elements: [], missing: [], nets: [] }, { error: "no instance has this path" }],
  );
  // a block as well: the way of a net is what its pins do inside
  const block = netsOf(await ask("around", "", 1, "XOSC"));
  assert.deepEqual(
    [block.en, block.clk],
    [
      ["in", 1, 1, "VEN"],
      ["out", 1, 1, "XDIV"],
    ],
  );
});

it("the nets that are asked for come first, also those that none of the elements has", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp"));
  const { nets, missing } = await ask(
    "around",
    "xldo",
    2,
    "R1",
    "r9",
    "",
    "GATE",
    "vout",
    "nowhere",
    "gnd",
  );
  assert.deepEqual(
    [nets.map(({ net }) => net), missing],
    [
      ["gate", "vout", "vfb"],
      ["r9", "nowhere", "gnd"],
    ],
  ); // (the ground of this cell is its pin vss)
  assert.deepEqual(netsOf({ nets }), {
    gate: ["", 0, 2, "MPASS", "XAMP"],
    vout: ["", 1, 2, "CFF", "MPASS"],
    vfb: ["", 1, 3, "R2", "CFF"],
  });
  // a net alone, one of all levels under another name, and a pin of a cell that nothing uses
  assert.deepEqual(netsOf(await ask("around", "", 1, "", "Gnd")), { 0: ["", 0, 9, "COUT"] });
  assert.deepEqual((await ask("around", "", 1, "", "")).nets, []);
});

// Draws some elements of a level alone: the names of the parts, `[pin, its way, is it open?]`, and
// the supplies
async function drawn(level, names, nets) {
  const { parts, ports, supplies, wrong } = await Schematic.layout(
    Schematic.onlyOf(level, names, nets),
    undefined,
    false,
  );
  assert.deepEqual(wrong, []);
  return [
    parts.map(({ name }) => name).sort(),
    ports.map(({ net, way, isOpen }) => [net, way, isOpen]).sort(),
    [...new Set(supplies.map(({ net }) => net))].sort(),
  ];
}
it("a drawing of some elements alone: the nets to the others are open pins", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp"));
  const level = await ask("children", "XLDO.XAMP");
  const names = ["MN0", "MN1", "MN2"];
  const { nets } = await ask("around", level.path, 0, ...names);
  // `out` is a pin of the cell and `mirror` is none; `vss` is a supply in the whole level, so it is
  // one here too
  assert.deepEqual(await drawn(level, names, nets), [
    names,
    [
      ["inn", "in", false],
      ["inp", "in", false],
      ["mirror", "inout", true],
      ["out", "out", false],
      ["vbn", "in", false],
    ],
    ["vss"],
  ]);
  // the mirror alone: what drives it is an input of it, and the output of the cell stays one
  const mirror = ["MP3", "MP4"];
  const { nets: others } = await ask("around", level.path, 0, ...mirror);
  assert.deepEqual(await drawn(level, mirror, others), [
    mirror,
    [
      ["mirror", "in", true],
      ["out", "out", false],
    ],
    ["vdd"],
  ]);
  // the level itself is as it was, and the same elements with other nets around them are another
  // drawing
  assert.deepEqual([level.elements.length, level.count, level.open], [8, 8, undefined]);
  const keys = [
    level,
    Schematic.onlyOf(level, mirror, others),
    Schematic.onlyOf(
      level,
      mirror,
      others.map((net) => ({ ...net, others: 0 })),
    ),
  ].map((one) => Schematic.keyOf(one, false));
  assert.equal(new Set(keys).size, 3);
});

// How an element stands: the nets at its upper and at its lower end. One that lies between its nets
// has no such order
function endsIn({ parts, drawnAs }, name) {
  const { dir, pins } = parts.find((one) => one.name === (drawnAs.get(name) || name));
  const ends = pins
    .filter(([pin]) => pin !== "g" && pin !== "b")
    .sort((p, q) => p[2] - q[2])
    .map(([, , , net]) => net);
  return dir === "v" ? ends.join(" over ") : `lies between ${ends.sort().join(" and ")}`;
}
const STANDING = `* a NAND, two in parallel of which one has its drain and source the other way round, a switch, a follower, a divider
.model nch nmos
.model pch pmos
.subckt some a b y in out en enb ref vdd vss
MA y a mid vss nch w=1u l=30n
MB mid b vss vss nch w=1u l=30n
MC y a vdd vdd pch w=1u l=30n
MD y b vdd vdd pch w=1u l=30n
ME deep ref tail vss nch w=2u l=30n
MF tail ref deep vss nch w=2u l=30n
MG tail ref vss vss nch w=2u l=60n
MH deep deep vdd vdd pch w=2u l=60n
MN in en out vss nch w=1u l=30n
MP in enb out vdd pch w=1u l=30n
MS vdd deep follow vss nch w=1u l=30n
RA follow part 10k
RB part vss 10k
CA out vss 1p
.ends
XS a b y in out en enb ref vdd 0 some
.end
`;
it("in a drawing of some elements each one stands as in the drawing of all", async (t) => {
  const ask = await asker(t, { "some.sp": STANDING });
  const level = await ask("children", "XS");
  const all = await Schematic.layout(level, undefined, false);
  const names = level.elements.map(({ name }) => name);
  const part = async (some, whole = level) =>
    Schematic.layout(
      Schematic.onlyOf(whole, some, (await ask("around", "XS", 0, ...some)).nets),
      undefined,
      false,
    );
  const told = Object.fromEntries(names.map((name) => [name, endsIn(all, name)]));
  assert.deepEqual(
    [told.MA, told.MC, told.MN, told.RA, told.ME],
    ["y over mid", "vdd over y", "lies between in and out", "follow over part", "deep over tail"],
  );
  for (const name of names) assert.equal(endsIn(await part([name]), name), told[name], name);
  for (const some of [
    ["MA", "MD"],
    ["ME", "MF"],
    ["ME", "MH"],
    ["MN", "MP"],
    ["MN", "CA"],
    ["MS", "RA"],
  ]) {
    const drawing = await part(some);
    for (const name of some) assert.equal(endsIn(drawing, name), told[name], `${name} of ${some}`);
  }
  // Of a level that is too large nobody knows how all of it stands. Then the source of an NMOS is
  // below and that of a PMOS above, but an NMOS and a PMOS between the same two nets are a switch
  const large = { ...level, count: 200000 };
  assert.equal(Schematic.onlyOf(large, ["MA"], []).stands, undefined);
  for (const [some, ...expected] of [
    [["ME", "MA"], "deep over tail", "y over mid"],
    [["MN", "MP"], told.MN, told.MP],
    [["MN", "MA"], "in over out", "y over mid"],
    [["MP", "MA"], "out over in", "y over mid"],
  ]) {
    const drawing = await part(some, large);
    assert.deepEqual(
      some.map((name) => endsIn(drawing, name)),
      expected,
      String(some),
    );
  }
});

// A chain of resistors, too long for one drawing, and a net with 50 capacitors
const LONG = `* a chain
.subckt long n0 vss
${Array.from({ length: Schematic.MOST + 100 }, (_, k) => `r${k} n${k} n${k + 1} 10`).join("\n")}
${Array.from({ length: 50 }, (_, k) => `c${k} n${k * 100} vss 1p`).join("\n")}
.ends
xl a 0 long
v1 a 0 1
.end
`;
it("which part of a very large level is drawn", async (t) => {
  const ask = await asker(t, { "long.sp": LONG });
  const level = await ask("children", "xl");
  const around = (parts, nets = [], most = 8) => ask("around", "xl", most, ...parts, "", ...nets);
  const room = (only, parts, nets = []) => Only.roomFor(level, only, parts, nets, around);
  assert.equal(await room(undefined, []), undefined);
  // one device alone, and the next one instead of it. Several stay, and what is picked then comes
  // to them
  const one = await room(undefined, ["r5"]);
  const some = await room(one, ["r7", "r8"]);
  const more = await room(some, ["r20"]);
  assert.deepEqual(
    [one, some, more],
    [
      { names: ["r5"], isOwn: false },
      { names: ["r7", "r8"], isOwn: true },
      { names: ["r7", "r8", "r20"], isOwn: true },
    ],
  );
  // what can be seen already changes nothing, and of a net all is drawn that is on it, if it is not
  // too much
  assert.deepEqual(
    [
      await room(more, ["r8"]),
      await room(more, [], ["n8"]),
      await room(more, [], ["vss"]),
      await room(more, []),
    ].map((next) => next === more),
    [true, true, true, true],
  );
  assert.deepEqual(
    [await room(one, [], ["n50"]), await room(undefined, [], ["vss"])],
    [{ names: ["r49", "r50"], isOwn: false }, undefined],
  );
  // a part that is too large for a drawing does not stay: what is picked next is drawn
  const all = await room(
    undefined,
    level.elements.map(({ name }) => name).slice(0, Schematic.MOST + 1),
  );
  assert.deepEqual(
    [all.names.length, all.isOwn, (await room(all, [])) === all, await room(all, ["r5"])],
    [Schematic.MOST + 1, true, true, one],
  );
  // more of it, or less
  const grown = (only, nets) => Only.grown(only, nets, (net) => net === "vss", around);
  assert.deepEqual(
    [await grown(some), await grown(more, ["n21"])],
    [
      { names: ["r7", "r8", "r6", "r9"], isOwn: true },
      { names: ["r7", "r8", "r20", "r21"], isOwn: true },
    ],
  );
  assert.deepEqual(
    [await grown({ names: ["c3"] }, ["vss"]), await grown({ names: ["r7"] }, ["n9"])],
    ["vss leads to 49 more elements: too many to draw them all.", "Nothing else is on it."],
  );
  assert.deepEqual(
    [Only.without(more, ["r8", "r9"]), Only.without(one, ["r5"])],
    [{ names: ["r7", "r20"], isOwn: true }, undefined],
  );
  assert.deepEqual(
    [
      (await Only.alone(more, ["r20", "r7", "r8"], [], around)) === more,
      await Only.alone(more, ["r7"], [], around),
    ],
    [true, { names: ["r7"], isOwn: true }],
  );
  // the netlist was read again, and one of them is gone or has another name
  const again = (nameIn, others) => Only.again(more, nameIn, others);
  const names = (is) => (name) => (name in is ? is[name] : name);
  assert.deepEqual(
    [again(names({ r7: "" })), again(names({ r7: undefined, r8: "r9" }), ["r20", "r21"])],
    [
      { names: ["r8", "r20"], isOwn: true },
      { names: ["r9", "r20", "r21"], isOwn: true },
    ],
  );
  assert.deepEqual(
    [again(names({})) === more, again(() => undefined), Only.again(undefined, names({}), ["r1"])],
    [true, undefined, undefined],
  );
});

it("the names of what one symbol stands for: an iterated device of a PDK, equal ones in parallel, and both at once", async (t) => {
  const text = `* iterated devices
.subckt nch_mac d g s b w=1u l=30n
m0 d g s b nch w=w l=l
.ends
.model nch nmos
.subckt some a<0> a<1> y<0> y<1> z<0> z<1> vss
XA<0> y<0> a<0> vss vss nch_mac w=1u l=30n
XA<1> y<1> a<1> vss vss nch_mac w=1u l=30n
XB<0> y<0> a<0> vss vss nch_mac w=1u l=30n
XB<1> y<1> a<1> vss vss nch_mac w=1u l=30n
XC<0> z<0> a<0> vss vss nch_mac w=2u l=30n
XC<1> z<1> a<1> vss vss nch_mac w=2u l=30n
MD z<0> a<1> vss vss nch w=2u l=30n
ME z<0> a<1> vss vss nch w=2u l=30n
.ends
XS a0 a1 y0 y1 z0 z1 0 some
.end
`;
  const ask = await asker(t, { "some.sp": text });
  const level = await ask("children", "XS");
  const { parts, drawnAs } = await Schematic.layout(level, undefined, false);
  assert.deepEqual(parts.map((p) => [p.name, p.lines[0]]).sort(), [
    ["MD", "MD +1"],
    ["XA<0>", "XA<0:1> +1"],
    ["XC<0>", "XC<0:1>"],
  ]);
  assert.deepEqual(
    level.elements.map(({ name }) => drawnAs.get(name) || name),
    ["XA<0>", "XA<0>", "XA<0>", "XA<0>", "XC<0>", "XC<0>", "MD", "MD"],
  );
});

it("the voltages of the nets, when there is an operating point", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp"));
  assert.equal((await ask("around", "XLDO", 0, "R1")).volts, undefined);
  await ask("results", path.join(EXAMPLE, "ldo.lis"));
  const {
    volts,
    elements: [one],
  } = await ask("around", "XLDO", 0, "R1");
  const { volts: all, elements } = await ask("children", "XLDO");
  assert.deepEqual(
    [volts, one],
    [{ vout: all.vout, vfb: all.vfb }, elements.find(({ name }) => name === "R1")],
  );
});
