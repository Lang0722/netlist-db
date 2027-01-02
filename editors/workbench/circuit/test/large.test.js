// Very large netlists: a level whose elements do not fit into an answer of the engine
// (src/view/navigator.h). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const assert = require("node:assert/strict");
const { it, asker } = require("./asker");

const MANY = 100001;
const chain = Array.from({ length: MANY }, (_, k) => `r${k} n${k} n${k + 1} 10\n`).join("");
const FLAT = `* many resistors\n.subckt inv a y vdd vss\nm1 y a vss vss nch w=1u l=30n\n.ends\n.subckt ladder n0 out vdd\nx1 n0 b vdd 0 inv\n${chain}m2 out b 0 0 nch w=2u l=30n\nX2 b out vdd 0 INV\n.ends\nxl in out vdd ladder\nv1 vdd 0 1\n.model nch nmos\n.end\n`;

it("a level with very many elements comes with its blocks alone", async (t) => {
  const ask = await asker(t, { "flat.sp": FLAT });
  const level = await ask("children", "xl");
  const top = await ask("children", "");
  assert.deepEqual(
    [
      level.count,
      level.blocks,
      level.elements.map(({ name }) => name),
      level.matches,
      level.ports.length,
    ],
    [MANY + 3, 2, ["x1", "X2"], undefined, 3],
  );
  assert.deepEqual([top.count, top.blocks, top.elements.length], [2, 1, 2]); // (this one is whole)
  // each one of the others is there when it is asked for, whatever its case
  const line = 7 + 70000;
  const { element } = await ask("element", "xl", "R70000");
  const one = await ask("element", "xl", "x2");
  assert.deepEqual(
    [element.name, element.kind, element.line, element.pins, one.element.name, one.element.cell],
    [
      "r70000",
      "resistor",
      line,
      [
        ["1", "n70000"],
        ["2", "n70001"],
      ],
      "X2",
      "inv",
    ],
  );
  assert.deepEqual(
    [await ask("element", "xl", "r"), await ask("element", "xl.x9", "r1")],
    [{ error: "this level has no such element" }, { error: "no instance has this path" }],
  );
  assert.deepEqual(
    [await ask("net", "xl", "N70000", 5)].map(({ whole, home, ends }) => [
      whole,
      home,
      ends.passives.map(({ name }) => name),
    ]),
    [["xl.n70000", "xl", ["r69999", "r70000"]]],
  );
});

it("the devices of a level come in portions, those of each cell once", async (t) => {
  const ask = await asker(t, { "flat.sp": FLAT });
  const all = [];
  const total = MANY + 3; // (with m2, the one of inv, and v1)
  const place = ({ path: at, devices }) => [
    at,
    devices.length,
    devices[0].name,
    devices.at(-1).name,
  ];
  assert.deepEqual((await ask("devices", "", 3)).cells.map(place), [
    ["", 1, "v1", "v1"],
    ["xl", 2, "r0", "r1"],
  ]);
  for (let from = 0; from < total; from += 40000) {
    const { cells, total: said } = await ask("devices", "", 40000, from);
    assert.equal(said, total);
    all.push(...cells.flatMap((cell) => cell.devices.map(({ name }) => `${cell.path}.${name}`)));
  }
  assert.deepEqual(
    [all.length, new Set(all).size, all[0], all[MANY + 1], all.at(-1)],
    [total, total, ".v1", "xl.m2", "xl.x1.m1"],
  );
  assert.deepEqual(await ask("devices", "", 10, total), { cells: [], total });
});
