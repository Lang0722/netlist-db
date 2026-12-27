const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { citesOf } = require("../cite");
const { toolsOf } = require("../tools");
const Told = require("../media/told");
const { circuitOf, tool } = require("./circuit");

const skip = !tool && "CIRCUIT_ENGINE is not set", LDO = path.join(__dirname, "../../circuit/example/ldo.sp");
async function open(t, deck = LDO) {
  const circuit = await circuitOf(deck);
  t.after(() => circuit.dispose());
  return { circuit, cites: citesOf(circuit, toolsOf(circuit, () => path.dirname(deck))) };
}
const brief = (one) => one && `${one.kind} ${one.name} = ${one.full}: ${one.words}`;

test("what is in front of the person", { skip }, async (t) => {
  const { circuit, cites } = await open(t), here = async () => (await cites.here()).map(brief);
  assert.deepEqual(await here(), ["netlist ldo.sp = ldo.sp: the whole netlist"]);
  await circuit.show("XLDO.XAMP", { part: "MPD2" });
  assert.deepEqual(await here(), ["device MPD2 = XLDO.XAMP.MPD2: a PMOS transistor (pch)", "block XAMP = XLDO.XAMP: a block of the cell error_amp"]);
  await circuit.show("XLDO.XAMP", { net: "inp", full: "XLDO.vfb" });
  assert.deepEqual(await here(), ["net inp = XLDO.vfb: a net (inp in XLDO.XAMP)", "block XAMP = XLDO.XAMP: a block of the cell error_amp"]);
  await circuit.show("", { part: "XLDO" });
  assert.deepEqual(await here(), ["block XLDO = XLDO: a block of the cell ldo", "netlist ldo.sp = ldo.sp: the whole netlist"]);
});

test("names, and where they are", { skip }, async (t) => {
  const { cites } = await open(t), named = async (name) => brief(await cites.named(name));
  assert.equal(await named("error_amp"), "cell error_amp = error_amp: a cell");
  assert.equal(await named("XLDO.XAMP"), "block XAMP = XLDO.XAMP: a block of the cell error_amp");
  assert.equal(await named("XLDO.XAMP.MN0"), "device MN0 = XLDO.XAMP.MN0: an NMOS transistor (nch)");
  assert.equal(await named("VSUP"), "device VSUP = VSUP: a voltage source");
  assert.equal(await named("a/ldo.sp:67"), "text ldo.sp:67 = a/ldo.sp:67: a place in the text");
  assert.equal(await named(""), "netlist ldo.sp = ldo.sp: the whole netlist");
  assert.equal(await named("nothing_like_it"), undefined);
  assert.deepEqual(await cites.placeOf("ldo.sp"), { at: "" });
  const { at, what } = await cites.placeOf("XLDO.XAMP.MN0");
  assert.deepEqual([at, what], ["XLDO.XAMP", { part: "MN0" }]);
});

test("a list to choose from", { skip }, async (t) => {
  const { circuit, cites } = await open(t), found = async (text) => (await cites.find(text)).map(({ name, where }) => `${name}, ${where}`);
  assert.deepEqual(await found("xamp"), ["XAMP, error_amp in XLDO"]);
  assert.deepEqual(await found("inv"), ["inv, Cell, used 13 times"]);
  assert.deepEqual(await found("mpd2"), ["MPD2, PMOS in XLDO.XAMP"]);
  assert.deepEqual((await found("ldo")).slice(0, 2), ["ldo.sp, The top circuit", "ldo, Cell, used once"]);
  assert.deepEqual(await found(""), ["ldo.sp, The top circuit", "XLDO, ldo in the top level", "XOSC, ring_osc in the top level", "XDIV, div2 in the top level"]);
  await circuit.show("XLDO", { net: "gate" });
  assert.deepEqual(await found(""), ["gate, Net in XLDO", "XLDO, ldo in the top level", "ldo.sp, The top circuit", "XBIAS, bias_gen in XLDO", "XAMP, error_amp in XLDO", "XOSC, ring_osc in the top level", "XDIV, div2 in the top level"]);
});

test("a message with signs, there and back", { skip }, async (t) => {
  const { cites } = await open(t), amp = await cites.named("XLDO.XAMP"), net = await cites.named("XLDO.XAMP.pd_n");
  const text = cites.textOf(["What drives ", net, " in ", amp, ", and why does ", amp, " need it?"]);
  assert.equal(text, "What drives XLDO.XAMP.pd_n in XLDO.XAMP, and why does XLDO.XAMP need it?\n\n(From the netlist ldo.sp: XLDO.XAMP.pd_n is a net; XLDO.XAMP is a block of the cell error_amp)");
  assert.equal(Told.wordsOf(text), "What drives pd_n in XAMP, and why does XAMP need it?");
  assert.equal(cites.textOf([amp, " "]), "Explain XLDO.XAMP\n\n(From the netlist ldo.sp: XLDO.XAMP is a block of the cell error_amp)");
  assert.equal(cites.textOf(["Hello"]), "Hello");
});

test("a file that only defines cells", { skip }, async (t) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-")), deck = path.join(folder, "lib.sp");
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(deck, "* cells\n.subckt inv a y vdd vss\nMN y a vss vss nch w=1u l=0.1u\nMP y a vdd vdd pch w=2u l=0.1u\n.ends\n.subckt buf a y vdd vss\nX1 a n vdd vss inv\nX2 n y vdd vss inv\n.ends\n");
  const { circuit, cites } = await open(t, deck);
  assert.deepEqual((await cites.find("")).map(({ name, where }) => `${name}, ${where}`), ["lib.sp, The top circuit", "buf, Cell"]);
  await circuit.show("buf", { part: "X1" });
  assert.deepEqual((await cites.here()).map(brief), ["block X1 = buf.X1: a block of the cell inv", "cell buf = buf: a cell"]);
});
