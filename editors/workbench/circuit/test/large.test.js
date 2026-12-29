// Very large netlists: a level whose elements do not fit into an answer of the engine (../engine/navigator.h), and a text that VS Code
// hands to no plugin, so that the engine says what is on a line (../engine/lines.cc). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("../client");
const { cellAt, elementAt } = require("../text");
const { tool } = require("./desk");

const it = (name, run) => test(name, { skip: !tool }, run);
// An engine for the first one of these files `{ name: text }`. `ask.file(name)`: its path
async function asker(t, files) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "large-")), at = (name) => path.join(folder, name), names = Object.keys(files);
  for (const name of names) fs.writeFileSync(at(name), files[name]);
  const engine = new Engine(tool, at(names[0]), (why) => { throw new Error(why); });
  t.after(() => { engine.dispose(); fs.rmSync(folder, { recursive: true }); });
  await engine.ask("cells");
  return Object.assign((...question) => engine.ask(...question), { file: at });
}
const MANY = 100001, chain = Array.from({ length: MANY }, (_, k) => `r${k} n${k} n${k + 1} 10\n`).join("");
const FLAT = `* many resistors\n.subckt inv a y vdd vss\nm1 y a vss vss nch w=1u l=30n\n.ends\n.subckt ladder n0 out vdd\nx1 n0 b vdd 0 inv\n${chain}m2 out b 0 0 nch w=2u l=30n\nX2 b out vdd 0 INV\n.ends\nxl in out vdd ladder\nv1 vdd 0 1\n.model nch nmos\n.end\n`;

it("a level with very many elements comes with its blocks alone", async (t) => {
  const ask = await asker(t, { "flat.sp": FLAT }), level = await ask("children", "xl"), top = await ask("children", "");
  assert.deepEqual([level.count, level.blocks, level.elements.map(({ name }) => name), level.matches, level.ports.length], [MANY + 3, 2, ["x1", "X2"], undefined, 3]);
  assert.deepEqual([top.count, top.blocks, top.elements.length], [2, 1, 2]); // (this one is whole)
  // each one of the others is there when it is asked for, whatever its case
  const line = 7 + 70000, { element } = await ask("element", "xl", "R70000"), one = await ask("element", "xl", "x2");
  assert.deepEqual([element.name, element.kind, element.line, element.pins, one.element.name, one.element.cell], ["r70000", "resistor", line, [["1", "n70000"], ["2", "n70001"]], "X2", "inv"]);
  assert.deepEqual([await ask("element", "xl", "r"), await ask("element", "xl.x9", "r1")], [{ error: "this level has no such element" }, { error: "no instance has this path" }]);
  assert.deepEqual([await ask("net", "xl", "N70000", 5)].map(({ whole, home, ends }) => [whole, home, ends.passives.map(({ name }) => name)]), [["xl.n70000", "xl", ["r69999", "r70000"]]]);
});

it("the devices of a level come in portions, those of each cell once", async (t) => {
  const ask = await asker(t, { "flat.sp": FLAT }), all = [], total = MANY + 3; // (with m2, the one of inv, and v1)
  const place = ({ path: at, devices }) => [at, devices.length, devices[0].name, devices.at(-1).name];
  assert.deepEqual((await ask("devices", "", 3)).cells.map(place), [["", 1, "v1", "v1"], ["xl", 2, "r0", "r1"]]);
  for (let from = 0; from < total; from += 40000) {
    const { cells, total: said } = await ask("devices", "", 40000, from);
    assert.equal(said, total);
    all.push(...cells.flatMap((cell) => cell.devices.map(({ name }) => `${cell.path}.${name}`)));
  }
  assert.deepEqual([all.length, new Set(all).size, all[0], all[MANY + 1], all.at(-1)], [total, total, ".v1", "xl.m2", "xl.x1.m1"]);
  assert.deepEqual(await ask("devices", "", 10, total), { cells: [], total });
});

// The cells and the elements of a text that is written as people and tools do it
const TEXT = `* the title
* a comment of the library
* Library name: lib
* Cell name: inv

.subckt inv in out vdd vss
+ w=1u
m1 out in vss vss nch
+ w='w'
* in between
+ l=30n

$ another
+ m=2
\tM2 out in vdd vdd nch w=2u l=30n $ behind
.ends inv
* between

  .SUBCKT buf a y vdd vss
  xi1 a n vdd vss inv w=2u
.subckt inner p q
r1 p q 1k
r2 p \\
  q \\
  2k
c1 p q
+ 1p \\
 m=2
.ends
xi2 n y vdd vss inv
  + w=3u
.ENDS buf
.macro mac a b
r1 a b 1
.eom
.param x=1
+ y=2
v1 vdd 0 1.8
xb a y vdd 0 buf
+
.model nch nmos level=1
.if (x==1)
r9 a 0 1k // a comment of another tool
.endif
.subckt
+ later a b
r7 a b 7
.ends
xl a 0 later
.include 'more.sp'
.end
`;
const own = (document, k) => { const cell = cellAt(document, k), element = elementAt(document, k); return { ...(cell && { cell }), ...(element && { element }) }; };

for (const [how, end] of [["", "\n"], [", with the line ends of Windows", "\r\n"]]) it(`the engine says what is on a line as the text does${how}`, async (t) => {
  const files = { "text.sp": TEXT.replace(/\n/g, end), "more.sp": `r10 b 0 1k${end}.subckt other a${end}c1 a 0 1p${end}.ends` }, ask = await asker(t, files);
  for (const [name, text] of Object.entries(files)) {
    const lines = text.split(/\r?\n/), document = { lineCount: lines.length, lineAt: (k) => ({ text: lines[k] }) };
    for (let k = 0; k < lines.length - (name === "text.sp"); k++) assert.deepEqual(await ask("line", ask.file(name), k + 1), own(document, k), `line ${k + 1} of ${name}: ${lines[k]}`);
  }
  assert.deepEqual(await ask("line", ask.file("text.sp"), 1000), { error: "the netlist does not have this line" });
});

it("a line of a text with edits that are not saved is found by its words", async (t) => {
  const ask = await asker(t, { "flat.sp": FLAT }), file = ask.file("flat.sp"), at = async (line, words) => { const { element, error } = await ask("line", file, line, words); return error || [element.name, element.line]; };
  assert.deepEqual(await at(5007, "r5000 n5000 n5001 10"), ["r5000", 5007]);
  assert.deepEqual([await at(5207, "r5000 n5000 n5001 10"), await at(4500, "  r5000 n5000 n5001 10 ")], [["r5000", 5007], ["r5000", 5007]]);
  assert.deepEqual([await at(5007, "r5000 n5000 n5001 20"), await at(9007, "r5000 n5000 n5001 10")], ["the text was changed here", "the text was changed here"]);
});

it("of an extracted netlist the engine has no parasitics: there a line is in the cell around it", async (t) => {
  const DSPF = "*|DSPF 1.3\n*|DESIGN top\n.subckt top in out vdd vss\n*|NET in 1e-15\n*|P (in B 0 0 0)\n*|I (m1:g m1 g I 1e-16 0 0)\nr1 in m1:g 10\nc1 in vss 1e-16\n*|NET out 1e-15\n*|P (out B 0 0 0)\n*|I (m1:d m1 d O 1e-16 0 0)\nr2 out m1:d 10\nm1 m1:d m1:g vss vss nch w=1u l=30n\n.ends\n";
  const ask = await asker(t, { "bench.sp": "* a test bench\nx1 a b vdd 0 top\n.include 'top.dspf'\n.model nch nmos\n.end\n", "top.dspf": DSPF }), line = (k) => ask("line", ask.file("top.dspf"), k), cell = { name: "top", line: 3 };
  assert.deepEqual([await line(3), await line(7), await line(12), await line(13)], [{ cell }, { cell }, { cell }, { cell, element: { name: "m1", line: 13 } }]);
});
