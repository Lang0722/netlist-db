// What the engine takes for a device of a PDK, and how it calls its pins (../engine/kinds.cc, ../engine/navigator.cc). It needs the
// engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("../client");
const { tool } = require("./desk");

const it = (name, run) => test(name, { skip: !tool }, run);
// Asks about a netlist, and about what is different from the ones before it
async function asker(t, text, ...before) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "devices-")), [now, ...old] = [text, ...before].map((one, k) => { const file = path.join(folder, `version${k}.sp`); fs.writeFileSync(file, `* a netlist\n${one}.model nch nmos\n.end\n`); return file; }), engine = new Engine(tool, now, () => {});
  t.after(() => { engine.dispose(); fs.rmSync(folder, { recursive: true }); });
  await engine.ask("cells");
  return { ask: (...question) => engine.ask(...question), since: (k = 0) => engine.ask("since", now, old[k]) };
}
const names = ({ pins }) => pins.map(([name]) => name).join(" ");

it("an X line whose cell is not in the netlist: the pins of a transistor have their names, those of a block have numbers", async (t) => {
  const { ask, since } = await asker(t, "x1 a b c 0 nch_mac l=30n w=1u\nx2 a b c npn_5\nx3 a b ndio_mac\nx4 a b c 0 amp\n", "x1 a b 0 0 nch_mac l=30n w=1u\nx2 a b 0 npn_5\nx3 a 0 ndio_mac\nx4 a b 0 0 amp\n");
  const { elements } = await ask("children", ""), { ends } = await ask("net", "", "c", 9), { cells: [{ rows }] } = await since();
  assert.deepEqual(elements.map((one) => [one.name, one.device, names(one)]), [["x1", "nmos", "d g s b"], ["x2", "npn", "c b e"], ["x3", "diode", "p n"], ["x4", undefined, "n1 n2 n3 n4"]]);
  // the same names everywhere: on a net, and in what is different
  assert.deepEqual(Object.values(ends).flat().map(({ name, pin }) => `${name} ${pin}`).sort(), ["x1 s", "x2 e", "x4 n3"]);
  assert.deepEqual(rows.flatMap(({ element, pins }) => pins.map(([pin]) => `${element} ${pin}`)).sort(), ["x1 s", "x2 e", "x3 n", "x4 n3"]);
});

it("a transistor whose cell joins its source and its bulk is one all the same", async (t) => {
  const { ask } = await asker(t, ".subckt nch_unit d g s b\nm0 d g s b nch w=1u l=1u\n.connect s b\n.ends\nx1 a b c c nch_unit\n"), { elements: [x1] } = await ask("children", "");
  assert.deepEqual([x1.device, names(x1)], ["nmos", "d g s b"]);
});

// The cells of a kit and those that a designer has made around one transistor. (Virtuoso can write the pins in the order of the alphabet)
it("a cell with one transistor is a device when its pins are in the order of an M line, and a block when they are not", async (t) => {
  const text = (ports, nets) => `.subckt nch_unit ${ports} w=1u l=1u\nm0 ${/drain/.test(ports) ? ports : "d g s b"} nch w=w l=l\n.ends\n.subckt amp in out\nx1 ${nets} nch_unit\nr1 vdd out 1k\n.ends\nx0 a z amp\nv1 vdd 0 1\nv2 a 0 1\n`;
  for (const [ports, nets, other, device] of [["d g s b", "out in 0 0", "0 in out 0", "nmos"], ["drain gate source bulk", "out in 0 0", "0 in out 0", "nmos"], ["b d g s", "0 out in 0", "0 0 in out"], ["g d s b", "in out 0 0", "in 0 out 0"], ["s g d b", "0 in out 0", "out in 0 0"]]) {
    const { ask, since } = await asker(t, text(ports, nets), text(ports, other), text(ports, nets.replace("in", "~").replace("out", "in").replace("~", "out"))), { elements: [x1] } = await ask("children", "x0");
    assert.deepEqual([x1.device, names(x1)], [device, ports]);
    // whatever it is: the gate only listens, and the drain drives
    const pins = async (net) => { const { counts } = await ask("net", "x0", net, 9); return [counts.drives, counts.gates]; }, { ports: ways } = await ask("children", "x0");
    assert.deepEqual([await pins("in"), await pins("out"), ways.map(([name, , way]) => `${name} ${way}`)], [[1, 1], [1, 0], ["in in", "out inout"]], ports);
    // a transistor with drain and source the other way round is the same one, a block is not; and a gate is no drain
    const [turned, wrong] = [await since(0), await since(1)].map(({ cells }) => cells.flatMap(({ rows }) => rows).flatMap(({ element, pins }) => pins.map(([pin]) => `${element} ${pin[0]}`)).sort());
    assert.deepEqual([turned, wrong], [device ? [] : ["x1 d", "x1 s"], ["x1 d", "x1 g"]], ports);
  }
});
