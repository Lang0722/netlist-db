// Several elements and nets at once: how they are written (../media/picked.js), and what the engine says of a part of a level
// (../engine/nets.cc). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("../client");
const Picked = require("../media/picked");
const Schematic = require("../media/schematic");
const { tool } = require("./desk");

const it = (name, run) => test(name, { skip: !tool }, run), EXAMPLE = path.join(__dirname, "../example");

test("one thing is always written as one", () => {
  assert.deepEqual([Picked.of([]), Picked.of(["m1"]), Picked.of([], ["out"]), Picked.of(["m1", "m1"])], [undefined, { part: "m1" }, { net: "out" }, { part: "m1" }]);
  assert.deepEqual([Picked.of(["m1", "m2", "m1"]), Picked.of(["m1"], ["out"])], [{ parts: ["m1", "m2"], nets: [] }, { parts: ["m1"], nets: ["out"] }]);
  const both = Picked.of(["m1"], ["out"]);
  assert.deepEqual([Picked.partsOf(both), Picked.netsOf(both), Picked.partsOf({ net: "a" }), Picked.netsOf({ net: "a" }), Picked.partsOf(undefined)], [["m1"], ["out"], [], ["a"], []]);
  assert.deepEqual([undefined, { part: "m1" }, both].map(Picked.isGroup), [false, false, true]);
});

test("a click adds a thing to the selection, or takes it out", () => {
  const steps = [{ part: "m1" }, { net: "out" }, { part: "m2" }, { part: "m1" }, { net: "out" }, { part: "m2" }];
  const seen = steps.reduce((all, one) => [...all, Picked.toggled(all.at(-1), one)], [undefined]).slice(1);
  assert.deepEqual(seen, [{ part: "m1" }, { parts: ["m1"], nets: ["out"] }, { parts: ["m1", "m2"], nets: ["out"] }, { parts: ["m2"], nets: ["out"] }, { part: "m2" }, undefined]);
  // several at once, as with a box: those that are not there come, and only when all are there they go
  const some = { parts: ["m2", "m3"], nets: [] };
  assert.deepEqual([Picked.toggled({ part: "m2" }, some), Picked.toggled({ parts: ["m1", "m2", "m3"], nets: [] }, some)], [some, { part: "m1" }]);
});

// ------------------------------------------------------------------- a part of a level

async function asker(t, file) {
  const engine = new Engine(tool, file, (why) => { throw new Error(why); });
  t.after(() => engine.dispose());
  await engine.ask("cells");
  return (...question) => engine.ask(...question);
}
const netsOf = ({ nets }) => Object.fromEntries(nets.map(({ net, way, mine, others, names }) => [net, [way, mine, others, ...names]]));

it("what some elements share, and what leads out of them", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp")), pair = await ask("around", "XLDO.XAMP", 2, "MN1", "MN2", "MN0");
  assert.deepEqual([pair.path, pair.elements.map(({ name }) => name), pair.missing], ["XLDO.XAMP", ["MN0", "MN1", "MN2"], []]);
  // [its way out of them, how many of them are on it, how many others are, the first of those]
  assert.deepEqual(netsOf(pair), { tail: ["inout", 3, 0], vbn: ["in", 1, 0], vss: ["supply", 3, 1, "XPDB"], mirror: ["inout", 1, 3, "MP3", "MP4"], inp: ["in", 1, 0], out: ["inout", 1, 2, "MP4", "MPD"], inn: ["in", 1, 0] });
  // an element is as in the whole level, and a net that it has at two pins has it once
  const { elements } = await ask("children", "XLDO.XAMP"), diode = await ask("around", "XLDO.XAMP", 9, "MP3");
  assert.deepEqual([pair.elements, diode.elements], [elements.filter(({ name }) => /^MN[012]$/.test(name)), elements.filter(({ name }) => name === "MP3")]);
  assert.deepEqual(netsOf(diode), { mirror: ["in", 1, 3, "MN1", "MP4", "MPD2"], vdd: ["supply", 1, 4, "MP4", "MPD", "MPD2", "XPDB"] });
});

it("a name in other letters, one that is not there, and no name at all", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp")), { elements, missing } = await ask("around", "xldo", 0, "mpass", "m1", "R1", "xamp.mn1", "r1");
  assert.deepEqual([elements.map(({ name }) => name).sort(), missing], [["MPASS", "R1"], ["m1", "xamp.mn1"]]);
  assert.deepEqual([await ask("around", "XLDO", 5), await ask("around", "XLDO.X9", 5, "m1")], [{ path: "XLDO", elements: [], missing: [], nets: [] }, { error: "no instance has this path" }]);
  // a block as well: the way of a net is what its pins do inside
  const block = netsOf(await ask("around", "", 1, "XOSC"));
  assert.deepEqual([block.en, block.clk], [["in", 1, 1, "VEN"], ["out", 1, 1, "XDIV"]]);
});

it("the nets that are asked for come first, also those that none of the elements has", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp")), { nets, missing } = await ask("around", "xldo", 2, "R1", "r9", "", "GATE", "vout", "nowhere", "gnd");
  assert.deepEqual([nets.map(({ net }) => net), missing], [["gate", "vout", "vfb"], ["r9", "nowhere", "gnd"]]); // (the ground of this cell is its pin vss)
  assert.deepEqual(netsOf({ nets }), { gate: ["", 0, 2, "MPASS", "XAMP"], vout: ["", 1, 2, "CFF", "MPASS"], vfb: ["", 1, 3, "R2", "CFF"] });
  // a net alone, one of all levels under another name, and a pin of a cell that nothing uses
  assert.deepEqual(netsOf(await ask("around", "", 1, "", "Gnd")), { 0: ["", 0, 9, "COUT"] });
  assert.deepEqual((await ask("around", "", 1, "", "")).nets, []);
});

// Draws some elements of a level alone: the names of the parts, `[pin, its way, is it open?]`, and the supplies
async function drawn(level, names, nets) {
  const { parts, ports, supplies, wrong } = await Schematic.layout(Schematic.onlyOf(level, names, nets), undefined, false);
  assert.deepEqual(wrong, []);
  return [parts.map(({ name }) => name).sort(), ports.map(({ net, way, isOpen }) => [net, way, isOpen]).sort(), [...new Set(supplies.map(({ net }) => net))].sort()];
}
it("a drawing of some elements alone: the nets to the others are open pins", async (t) => {
  const ask = await asker(t, path.join(EXAMPLE, "ldo.sp")), level = await ask("children", "XLDO.XAMP"), names = ["MN0", "MN1", "MN2"], { nets } = await ask("around", level.path, 0, ...names);
  // `out` is a pin of the cell and `mirror` is none; `vss` is a supply in the whole level, so it is one here too
  assert.deepEqual(await drawn(level, names, nets), [names, [["inn", "in", false], ["inp", "in", false], ["mirror", "inout", true], ["out", "out", false], ["vbn", "in", false]], ["vss"]]);
  // the mirror alone: what drives it is an input of it, and the output of the cell stays one
  const mirror = ["MP3", "MP4"], { nets: others } = await ask("around", level.path, 0, ...mirror);
  assert.deepEqual(await drawn(level, mirror, others), [mirror, [["mirror", "in", true], ["out", "out", false]], ["vdd"]]);
  // the level itself is as it was, and the same elements with other nets around them are another drawing
  assert.deepEqual([level.elements.length, level.count, level.open], [8, 8, undefined]);
  const keys = [level, Schematic.onlyOf(level, mirror, others), Schematic.onlyOf(level, mirror, others.map((net) => ({ ...net, others: 0 })))].map((one) => Schematic.keyOf(one, false));
  assert.equal(new Set(keys).size, 3);
});

// How an element stands: the nets at its upper and at its lower end. One that lies between its nets has no such order
function endsIn({ parts, drawnAs }, name) {
  const { dir, pins } = parts.find((one) => one.name === (drawnAs.get(name) || name)), ends = pins.filter(([pin]) => pin !== "g").sort((p, q) => p[2] - q[2]).map(([, , , net]) => net);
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
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "group-")), file = path.join(folder, "some.sp");
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(file, STANDING);
  const ask = await asker(t, file), level = await ask("children", "XS"), all = await Schematic.layout(level, undefined, false), names = level.elements.map(({ name }) => name);
  const part = async (some, whole = level) => Schematic.layout(Schematic.onlyOf(whole, some, (await ask("around", "XS", 0, ...some)).nets), undefined, false);
  const told = Object.fromEntries(names.map((name) => [name, endsIn(all, name)]));
  assert.deepEqual([told.MA, told.MC, told.MN, told.RA, told.ME], ["y over mid", "vdd over y", "lies between in and out", "follow over part", "deep over tail"]);
  for (const name of names) assert.equal(endsIn(await part([name]), name), told[name], name);
  for (const some of [["MA", "MD"], ["ME", "MF"], ["ME", "MH"], ["MN", "MP"], ["MN", "CA"], ["MS", "RA"]]) { const drawing = await part(some); for (const name of some) assert.equal(endsIn(drawing, name), told[name], `${name} of ${some}`); }
  // Of a level that is too large nobody knows how all of it stands. Then the source of an NMOS is below and that of a PMOS above,
  // but an NMOS and a PMOS between the same two nets are a switch
  const large = { ...level, count: 200000 };
  assert.equal(Schematic.onlyOf(large, ["MA"], []).stands, undefined);
  for (const [some, ...expected] of [[["ME", "MA"], "deep over tail", "y over mid"], [["MN", "MP"], told.MN, told.MP], [["MN", "MA"], "in over out", "y over mid"], [["MP", "MA"], "out over in", "y over mid"]]) {
    const drawing = await part(some, large);
    assert.deepEqual(some.map((name) => endsIn(drawing, name)), expected, String(some));
  }
});

it("the names of what one symbol stands for: an iterated device of a PDK, equal ones in parallel, and both at once", async (t) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "group-")), file = path.join(folder, "some.sp");
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(file, `* iterated devices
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
`);
  const ask = await asker(t, file), level = await ask("children", "XS"), { parts, drawnAs } = await Schematic.layout(level, undefined, false);
  assert.deepEqual(parts.map((p) => [p.name, p.lines[0]]).sort(), [["MD", "MD +1"], ["XA<0>", "XA<0:1> +1"], ["XC<0>", "XC<0:1>"]]);
  assert.deepEqual(level.elements.map(({ name }) => drawnAs.get(name) || name), ["XA<0>", "XA<0>", "XA<0>", "XA<0>", "XC<0>", "XC<0>", "MD", "MD"]);
});

it("the voltages of the nets, when there is an operating point", async (t) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "group-")), file = path.join(folder, "ldo.sp"), listing = path.join(folder, "ldo.lis");
  t.after(() => fs.rmSync(folder, { recursive: true }));
  for (const name of ["ldo.sp", "ldo.lis"]) fs.copyFileSync(path.join(EXAMPLE, name), path.join(folder, name));
  const ask = await asker(t, file);
  assert.equal((await ask("around", "XLDO", 0, "R1")).volts, undefined);
  await ask("results", listing);
  const { volts, elements: [one] } = await ask("around", "XLDO", 0, "R1"), { volts: all, elements } = await ask("children", "XLDO");
  assert.deepEqual([volts, one], [{ vout: all.vout, vfb: all.vfb }, elements.find(({ name }) => name === "R1")]);
});
