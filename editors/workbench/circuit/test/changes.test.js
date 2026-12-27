// What the engine finds to be different in two versions of a netlist (../engine/changes.cc). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("../client");
const Words = require("../media/words");
const { tool } = require("./desk");

const it = (name, run) => test(name, { skip: !tool }, run), PORTS = ["inp", "inn", "outp", "outn", "clk"];
// A netlist with cells, { name: [its lines] }
const textOf = (cells) => `* a version\n.global vdd! gnd!\n${Object.entries(cells).map(([name, lines]) => `.subckt ${name} ${PORTS.join(" ")}\n${lines.join("\n")}\n.ends\n`).join("")}.model nch nmos\n.model pch pmos\n${Object.keys(cells).map((name, k) => `x${k} a b c d e ${name}`).join("\n")}\n.end\n`;
async function changesOf(t, was, now) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "changes-")), [a, b] = [was, now].map((cells, k) => { const file = path.join(folder, `version${k}`); fs.writeFileSync(file, textOf(cells)); return file; }), engine = new Engine(tool, b, () => {});
  t.after(() => { engine.dispose(); fs.rmSync(folder, { recursive: true }); });
  await engine.ask("cells");
  return engine.ask("since", b, a);
}

// Circuits that are the same but for the names of their nets
it("another name of a net is no change of the circuit", async (t) => {
  let seed = 7;
  const chance = (n) => { seed = (seed * 1103515245 + 12345) % 2147483648; return Math.floor((seed / 2147483648) * n); }, one = (all) => all[chance(all.length)], mixed = (all) => all.map((what) => [chance(1e6), what]).sort((a, b) => a[0] - b[0]).map(([, what]) => what);
  const circuit = (n) => {
    const inner = Array.from({ length: 2 + chance(n >> 1) }, (_, k) => `net${k + 1}`), all = [...inner, ...inner, ...PORTS, "vdd!", "gnd!"];
    const device = (k) => { const isP = chance(2) > 0, rail = isP ? "vdd!" : "gnd!"; return [`mm${k}`, one([...inner, "outp", "outn"]), one(all), chance(3) ? one([...inner, rail]) : rail, rail, `${isP ? "pch" : "nch"} l=30e-9 w=${1 + chance(3)}e-6 m=1`]; };
    return { inner, rows: Array.from({ length: n }, (_, k) => (chance(10) < 7 ? device(k) : [`c${k}`, one(all), one(inner), `${1 + chance(2)}e-15`])) };
  };
  const pinsOf = ([name]) => (/^m/.test(name) ? 4 : 2), HOW = {
    "names of their own": (nets) => nets.map((_, k) => `fresh${k}`), "a net has the name that another one had": (nets) => nets.map((_, k) => nets[k + 1] || "fresh"), "names go round": (nets) => nets.map((_, k) => nets[k + 1] || nets[0]),
  };
  const renamed = ({ inner, rows }, how) => { const nets = mixed(inner).slice(0, chance(2) ? inner.length : 1 + chance(3)), names = new Map(HOW[how](nets).map((to, k) => [nets[k], to])); return rows.map((row) => row.map((word, k) => (k && k <= pinsOf(row) && names.get(word)) || word)); };
  const turned = (row) => { const other = pinsOf(row) - 1 || 1, end = pinsOf(row) === 4 ? other : 2; return chance(3) ? row : row.map((word, k) => (k === 1 ? row[end] : k === end ? row[1] : word)); };
  const [was, now] = [{}, {}];
  for (let k = 0; k < 240; k++) {
    const how = Object.keys(HOW)[k % 3], isTurned = k % 4 === 3, own = circuit(isTurned ? 60 + chance(60) : 4 + chance(40)), rows = renamed(own, how), name = `cell${k}`; // (in a cell of a few devices with drain and source exchanged as well there can be more than one answer)
    was[name] = own.rows.map((row) => row.join(" "));
    now[name] = (isTurned ? rows.map(turned) : k % 4 === 1 ? mixed(rows) : rows).map((row) => row.join(" "));
  }
  const { cells, same, error } = await changesOf(t, was, now);
  assert.equal(error, undefined);
  assert.deepEqual(cells.map(({ cell, rows }) => `${cell}, ${Object.keys(HOW)[Number(cell.slice(4)) % 3]}: ${rows.map(({ is, element }) => `${is} ${element}`)}`), []);
  assert.ok(same >= 240, `${same}`);
});

it("a pin on another net, when nets have other names as well", async (t) => {
  const now = ["mm0 tail inp gnd! gnd! nch l=30e-9 w=1e-6 m=1", "mm1 outn inn tail gnd! nch l=30e-9 w=1e-6 m=1", "mm2 outp clk net1 gnd! nch l=30e-9 w=2e-6 m=1", "mm3 net1 inp gnd! gnd! nch l=30e-9 w=5e-6 m=1", "c0 tail gnd! 1e-15"];
  const was = ["mm0 net1 inp gnd! gnd! nch l=30e-9 w=1e-6 m=1", "mm1 outn inn net1 gnd! nch l=30e-9 w=1e-6 m=1", "mm2 outp clk net1 gnd! nch l=30e-9 w=2e-6 m=1", "c0 net1 gnd! 1e-15", "c1 net4 gnd! 1e-15"];
  const { cells: [{ rows, nets }] } = await changesOf(t, { amp: was }, { amp: now }), mm2 = rows.find(({ element }) => element === "mm2");
  assert.deepEqual(rows.map(({ is, element }) => `${is} ${element}`).sort(), ["changed mm2", "gone c1", "new mm3"]);
  assert.deepEqual([mm2.pins, nets], [[["s", "net1", "net1", "tail"]], [["", "", "net1"], ["", "net1", "tail"], ["", "net4", ""]]]); // (both are net1, and it is not the same net)
  assert.deepEqual(Words.changes(mm2), [["Source", "net1 (now tail)", "net1"]]);
});
