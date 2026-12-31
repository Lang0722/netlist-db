// A schematic copied from Virtuoso: what is in the copy and how it is kept (copies.js), and what in it is what in the netlist (drawn.js).
// How it is made is in virtuoso.test.js, and how it is drawn in copied.test.js.
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("../client");
const { Copies, contentOf, lookOf, placed } = require("../copies");
const { drawnFrom, textIn, Values } = require("../drawn");
const { Direct, tool } = require("./desk");
const { Cadence } = require("./cadence");
const { samples, calls } = require("./library");
const { netlist } = require("./netlister");

// The stand-in for Virtuoso with the comparator (library.js), and its netlist after somebody has `changed` it: [[a text of it, what takes its
// place]]. `drawn(at, cell)`: the level `at` as the schematic of that cell has it
async function desk(t, { changed = [] } = {}) {
  const v = calls(new Cadence(samples())), folder = fs.mkdtempSync(path.join(os.tmpdir(), "drawn-")), file = path.join(folder, "netlist"), client = new Direct(v), copies = new Copies(path.join(folder, "copies"), client.version);
  fs.writeFileSync(file, changed.reduce((text, [from, to]) => { assert.ok(text.includes(from), `not in the netlist: ${from}`); return text.replace(from, to); }, netlist(v, "comp_lib", "tb_comp")));
  const engine = new Engine(tool, file, () => {}, []);
  t.after(async () => { engine.dispose(); await copies.last; fs.rmSync(folder, { recursive: true, force: true }); });
  const copy = async (cell) => { const from = { lib: "comp_lib", cell, view: "schematic" }; return copies.keep(cell, from, await client.copy(from, undefined, "hspiceD")); };
  return { v, client, copies, folder, copy, drawn: async (at, cell) => drawnFrom(await copy(cell), await engine.ask("children", at)) };
}
const byLabel = ({ parts }) => new Map(parts.map((one) => [one.label, one])), pinsOf = ({ symbols }, { symbol, nets }) => Object.fromEntries(symbols[symbol].pins.map(([pin], k) => [pin, nets[k]]));

test("how a symbol is turned before it goes to its place", () => {
  const all = Object.fromEntries(["R0", "R90", "R180", "R270", "MX", "MY", "MXR90", "MYR90"].map((orient) => [orient, placed([100, 200], orient).point([30, 10])]));
  assert.deepEqual(all, { R0: [130, 210], R90: [90, 230], R180: [70, 190], R270: [110, 170], MX: [130, 190], MY: [70, 210], MXR90: [110, 230], MYR90: [90, 170] });
  assert.deepEqual(placed([0, 0], "R90").box([[0, -40], [40, 40]]), [[-40, 0], [40, 40]]);
});

test("a schematic is what the netlist says of it: devices, blocks in arrays, buses and supplies", { skip: !tool && "CIRCUIT_ENGINE is not set" }, async (t) => {
  const { drawn } = await desk(t), top = await drawn("", "tb_comp"), all = byLabel(top), several = all.get("I1<0:1>");
  assert.deepEqual([top.lib, top.cell, top.unit, top.isEdited, top.differences], ["comp_lib", "tb_comp", 160, false, { missing: [], extra: [], values: [], wrong: [] }]);
  assert.deepEqual([several.is, several.name, several.elements, several.count, pinsOf(top, several)], ["part", "xi1<0>", ["xi1<0>", "xi1<1>"], 2, { A: "net10,net11", Y: "q<0:1>" }]);
  assert.deepEqual([top.buses, top.labels.filter(([text]) => /^q/.test(text)).map(([text, , , , , net]) => [text, net])], [{ "net10,net11": ["net10", "net11"], "q<0:1>": ["q<0>", "q<1>"] }, [["q<0:1>", "q<0:1>"], ["q<0>", "q<0>"], ["q<1>", "q<1>"]]]);
  assert.ok(top.wires.some(([, net]) => net === "q<0:1>") && top.wires.every(([, net]) => typeof net === "string"));
  // a symbol that names a net is not a device: its wire has the name that the netlist has for it
  assert.deepEqual([...new Set(top.parts.filter(({ is }) => is === "supply").map((one) => [top.symbols[one.symbol].cell, ...one.nets].join(": ")))], ["vdd: vdd!", "gnd: 0"]);
  // the texts of a device: its name, its values, and the names of its nets, at the places that the symbol has for them
  const inner = await drawn("xi0", "strongarm"), tail = byLabel(inner).get("M7"), { texts } = inner.symbols[tail.symbol];
  assert.deepEqual([texts.map(({ is, pin }) => (is === "term" ? inner.symbols[tail.symbol].pins[pin][0] : is)), tail.values, tail.at, tail.orient], [["name", "value", "value", "value", "D", "G", "S", "B"], ["nch", "w=4u", "l=30n"], [380, 0], "R0"]);
  assert.deepEqual(pinsOf(inner, tail), { D: "net1", G: "clk", S: "0", B: "0" });
  // the pins of the cell, with the symbols that stand for them, and their names, which are texts beside them
  assert.deepEqual(inner.ports.map(({ name, net, figures }) => [name, net, inner.symbols[figures[0][0]].cell]), [["CLK", "clk", "ipin"], ["INP", "inp", "ipin"], ["INN", "inn", "ipin"], ["OUTN", "outn", "opin"], ["OUTP", "outp", "opin"]]);
  // what the designer has written beside it
  const { notes } = await drawn("xi1<0>", "inv");
  assert.deepEqual(notes.filter(([[, , type]]) => /label|textDisplay/.test(type)).map(([[layer, , , text], net]) => [layer, text, net]), [["pin", "A", "a"], ["pin", "Y", "y"], ["text", "The output stage.\nBoth are of minimum length", null]]);
});

test("what the netlist has in another way than the schematic", { skip: !tool && "CIRCUIT_ENGINE is not set" }, async (t) => {
  const { drawn, v } = await desk(t, { changed: [["w=600e-9", "w=800e-9"], ["mm8 outp clk", "mm8 outn clk"], ["\nmm9 ", "\nmm19 "]] });
  const inner = await drawn("xi0", "strongarm"), wrong = inner.parts.findIndex(({ label }) => label === "M8"), gone = byLabel(inner).get("M9");
  assert.deepEqual(inner.differences, { missing: ["mm19"], extra: ["M9"], values: [], wrong: [{ part: wrong, at: 2, name: "mm8", pin: "d", net: "outn", here: "outp" }] });
  assert.deepEqual([gone.is, gone.elements, gone.values[1], pinsOf(inner, gone).G], ["apart", undefined, "w=1u", "clk"]); // (its values are those of the schematic)
  // the value of the netlist is shown, as that is simulated
  const pair = await drawn("xi1<0>", "inv");
  assert.deepEqual([pair.differences.values, byLabel(pair).get("M1").values], [[{ name: "mm1", field: "w", here: "600n", now: "800n" }], ["pch", "w=800n", "l=30n"]]);
  assert.equal(v.windows.length, 0);
});

test("the texts of a symbol, as Virtuoso would work them out for a device", () => {
  const symbol = { lib: "tech", cell: "nch", view: "symbol", words: [["model", true, "nch"], ["w", false, "200n"], ["l", false]] }, pins = new Map([["D", 0], ["G", 1]]);
  const device = { name: "M7", value: (field, usual) => ({ w: "4u", fingers: "2" })[field] ?? usual ?? "" };
  const says = (text, how) => { const one = textIn(["annotate", "drawing", how ? "label" : "textDisplay", text, [0, 0], "lowerLeft", "R0", 0.0625, how], symbol, pins); return one && (one.of ? one.of(device) : one.is === "text" ? `"${one.text}"` : one.is === "pin" || one.is === "term" ? [one.is, one.pin] : one.is); };
  assert.deepEqual(["cdsName()", "cdsParam(1)", "cdsParam(2)", "cdsParam(3)", "cdsParam(4)", 'cdsTerm("G")', 'cdsTerm("X")', "strcat(1)"].map((text) => says(text, "ILLabel")), ["name", "nch", "w=4u", "", undefined, ["term", 1], undefined, undefined]);
  assert.deepEqual(["[@instanceName]", "[@partName]", "[@w:w=%:w=200n]", "[@m:m=%:m=1]", "[@fingers] of [@w]", "[@nothing]", "[@cellName] [@instanceName]"].map((text) => says(text, "NLPLabel")), ["name", '"nch"', "w=4u", "m=1", "2 of 4u", "", "nch M7"]);
  assert.deepEqual([says("D", "normalLabel"), says("a note", "normalLabel"), says("G"), says(" ", "normalLabel")], [["pin", 0], '"a note"', ["pin", 1], undefined]);
});

test("a value of the netlist takes the place of one of the schematic only where it is another one", () => {
  const values = (given, pairs = [], more = {}) => new Values({ model: "nch", params: {}, given, ...more }, pairs, []);
  const plain = values({ w: "4e-06", l: "3e-08", nf: "2" }, [["nf", "fingers"]]);
  assert.deepEqual([["w", "4u"], ["w", "5u"], ["w", "2u"], ["l", "30n"], ["l", "lmin"], ["fingers", "2"], ["fingers", "4"], ["model", "nch"], ["model", "nch_lvt"], ["bias", "1"]].map(([field, held]) => plain.other(field, held)),
    [undefined, "4u", undefined, undefined, undefined, undefined, "2", undefined, "nch", undefined]); // (2u is the width of one finger; of the formula lmin the netlist has only what comes of it)
  assert.equal(values({ w: "wn*2" }).other("w", "wn"), "wn*2");
});

test("copies are kept for the next time, by the version that has made them", { skip: !tool && "CIRCUIT_ENGINE is not set" }, async (t) => {
  const { client, copies, copy, folder } = await desk(t), first = await copy("inv"), at = path.join(folder, "copies"), from = (version) => new Copies(at, version).of("inv");
  assert.equal((await copy("inv")).number, first.number); // (nothing in it is different)
  await copies.last;
  const [file, ...others] = fs.readdirSync(at), next = await from(client.version);
  assert.deepEqual([others, fs.statSync(path.join(at, file)).mode & 0o777, next.content, next.saved, next.files], [[], 0o600, first.content, first.saved, first.files]);
  assert.deepEqual([await from("another"), await new Copies(at, client.version).of("strongarm")], [undefined, undefined]);
  fs.writeFileSync(path.join(at, file), "broken");
  assert.equal(await from(client.version), undefined);
});

// A schematic that nobody draws by hand: `rows` × 40 transistors and a block with 2000 pins
function large(rows) {
  const box = [[0, -40], [40, 40]], pins = [["D", box], ["G", box], ["S", box], ["B", box]], width = 2000, records = [["symbol", "tech", "nch", "symbol", box, box, [["w"]], [["w", "w"]]], ...pins.map((one) => ["pin", ...one]), ["shape", "device", "drawing", "line", [[0, 0], [14, 0]]], ["shape", "annotate", "drawing", "label", "cdsParam(1)", [46, 0], "lowerLeft", "R0", 0.0625, "ILLabel"]];
  records.push(["symbol", "lib", "digital", "symbol", [[0, 0], [400, width * 10]], undefined, [], []], ...Array.from({ length: width }, (_, k) => ["pin", `D<${k}>`, [[-2, k * 10 - 2], [2, k * 10 + 2]]]));
  const elements = [], add = (k, x, y, nets) => { records.push(["device", `M${k}`, 0, [x, y], "R0", 1, null, nets, [["w", "1u"]]]); elements.push({ name: `mm${k}`, kind: "mosfet", model: "nch", pins: ["d", "g", "s", "b"].map((pin, n) => [pin, nets[n]]), params: { w: "1e-06" }, given: { w: "1e-06" } }); };
  for (let k = 0; k < rows * 40; k++) add(k, (k % 40) * 160, Math.floor(k / 40) * 160, [`n${k}`, `n${k + 1}`, `n${k + 2}`, "vss"]);
  const nets = Array.from({ length: width }, (_, k) => `n${k}`);
  records.push(["device", "I0", 1, [8000, 0], "R0", 1, null, nets, []]);
  elements.push({ name: "xi0", kind: "instance", cell: "digital", model: "digital", pins: nets.map((net, k) => [`d<${k}>`, net]), params: {}, given: {} });
  nets.forEach((net, k) => records.push(["wire", [[7900, k * 10], [8000, k * 10]], net, false], ["label", net, [7904, k * 10 + 7], "lowerLeft", "R0", 0.0625, k]));
  return { copy: { lib: "l", cell: "c", view: "schematic", content: contentOf({ unit: 160, records }) }, level: { path: "", ports: [], elements, count: elements.length } };
}
test("a schematic with thousands of devices and a block with thousands of pins", () => {
  const { copy, level } = large(100), start = performance.now(), drawn = drawnFrom(copy, level), took = performance.now() - start;
  assert.deepEqual([drawn.parts.length, drawn.parts.filter(({ is }) => is === "part").length, drawn.differences], [4001, 4001, { missing: [], extra: [], values: [], wrong: [] }]);
  assert.deepEqual([drawn.parts[4000].nets.length, drawn.wires[7][1], drawn.labels[7][5]], [2000, "n7", "n7"]);
  assert.ok(took < 1500, `it took ${took.toFixed()} ms`);
  assert.equal(lookOf(copy.content).parts.length, 4001);
});
