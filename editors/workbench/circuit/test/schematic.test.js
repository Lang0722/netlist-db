// The drawing of a level (../media/schematic.js), and the threads that make it
// (../media/drawings.js). Some of it needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const Schematic = require("../media/schematic");
const { load, toolsOf } = require("../picture");
const { it, asker } = require("./asker");
const { shown, elk } = require("./shown");
const { pageOf } = require("./page");

const bits = (name, count) => Array.from({ length: count }, (_, k) => `${name}_${k}`);
// A line with very many names, as a netlister writes it
function lines(...words) {
  const all = [""];
  for (const word of words.flat()) {
    if (all.at(-1).length + word.length > 78) all.push("+");
    all[all.length - 1] += (all.at(-1) ? " " : "") + word;
  }
  return all.join("\n") + "\n";
}
// (no wire leads from one part to another one: there is nothing to do for elk)
const none = { layout: () => assert.fail("elk is asked") };
const pinsOf = ({ parts }, name) =>
  parts
    .find((p) => p.name === name)
    .pins.map(([pin, , , net]) => `${pin}=${net}`)
    .sort();

// ------------------------------------------------------------------- transistors

const BODIES = `* bodies
.subckt nand2 a b y vdd vss vpb
mp1 y a vdd vpb pch w=2u l=30n
mp2 y b vdd vdd pch w=2u l=30n
mn1 y a n1 vss nch w=1u l=30n
mn2 n1 b vss vss nch w=1u l=30n
.ends
.subckt sw a y en enb vdd vss
mn a en y well nch w=1u l=30n
mp a enb y vdd pch w=2u l=30n
rw well vss 10k
rx well q 10k
ry q vss 10k
.ends
.subckt three d g s
m1 d g s nch w=1u l=30n
.ends
x1 a b y vdd 0 vdd nand2
x2 y z a b vdd 0 sw
x3 z a 0 three
v1 vdd 0 1
.end
`;
const bodyOf = ({ parts }, name) => {
  const { body, pins } = parts.find((p) => p.name === name);
  return body && [body.net, body.tie, body.isSupply, body.isBare, ...pins.at(-1)];
};

it("a MOS transistor has its body as the fourth terminal", async (t) => {
  const ask = await asker(t, { "bodies.sp": BODIES });
  const nand = await Schematic.layout(await ask("children", "x1"), elk);
  assert.deepEqual([nand.wrong, nand.notes], [[], []]);
  // on the net of the source: a line in the symbol leads there. PMOS has it above, and NMOS below
  assert.deepEqual(
    [bodyOf(nand, "mp2"), bodyOf(nand, "mn2")],
    [
      ["vdd", "a", true, false, "b", 0, 0, "vdd"],
      ["vss", "b", true, true, "b", 0, 60, "vss"],
    ],
  );
  // else it has a lead opposite to the gate, to the sign of the only ground or to a name. (A pin of
  // the cell for bodies alone is a supply)
  assert.deepEqual(bodyOf(nand, "mn1"), ["vss", "", true, true, "b", 10, 30, "vss"]);
  assert.deepEqual(bodyOf(nand, "mp1"), ["vpb", "", true, false, "b", 10, 30, "vpb"]);
  // one that lies between two signals has it below, or above
  const sw = await Schematic.layout(await ask("children", "x2"), elk);
  assert.deepEqual(
    [
      sw.wrong,
      sw.parts
        .filter((p) => p.dir === "h" && p.body)
        .map((p) => p.name)
        .sort(),
    ],
    [[], ["mn", "mp"]],
  );
  assert.deepEqual(
    ["mn", "mp"].map((name) => bodyOf(sw, name).slice(0, 2)),
    [
      ["well", ""],
      ["vdd", ""],
    ],
  );
  for (const name of ["mn", "mp"]) {
    const p = sw.parts.find((one) => one.name === name);
    assert.deepEqual(p.pins.at(-1).slice(1, 3), [30, p.flip ? -10 : 10]);
  }
  // (what is only named there has its name at the wire too)
  assert.ok(sw.labels.some(({ net, isBare }) => net === "well" && !isBare));
  // the netlist gives three pins: so there is none
  assert.equal(bodyOf(await Schematic.layout(await ask("children", "x3"), elk), "m1"), undefined);
});

it("the symbol of a transistor shows its body, and what is on that net lights up with it", async (t) => {
  const ask = await asker(t, { "bodies.sp": BODIES });
  const { Symbols } = toolsOf();
  const drawing = await Schematic.layout(await ask("children", "x1"), elk);
  const { nodes, world } = shown(Symbols, drawing);
  const text = String(world);
  assert.deepEqual([...nodes.get("vpb")].map(String), [
    '<g class="body feed"><path d="M-13 30L10 30" class="wire"></path><text x="13" y="33.5" class="net" text-anchor="start">vpb</text></g>',
  ]);
  assert.match(text, /class="wire sign"/);
  assert.match(text, /M-13 30H0V18"/); // (mp2: up to its source)
  for (const kind of ["nmos", "pmos", "tied"]) {
    assert.match(String(Symbols.sample(kind)), kind === "tied" ? /M-13 30H0V42/ : /M-13 30L10 30/);
  }
  for (const kind of [
    "nmos",
    "pmos",
    "tied",
    "npn",
    "resistor",
    "block",
    "supply",
    "ground",
    "pin",
    "bus",
  ]) {
    assert.doesNotMatch(String(Symbols.sample(kind)), /undefined|NaN/, kind);
  }
  // nothing is under the text beside it
  for (const p of drawing.parts) if (p.body && !p.body.tie) assert.ok(p.hit.width > 60, p.name);
});

// ------------------------------------------------------------------------- buses

const RAM = [bits("d", 64), bits("q", 64), bits("a", 10), "ck", "we", "vdd", "vss"].flat();
const CHIP =
  `* a memory and what drives it\n${lines(".subckt ram", RAM)}.ends\n${lines(".subckt regs", bits("i", 64), bits("o", 64), "ck", "vdd", "vss")}.ends\n` +
  `.subckt inv a y vdd vss\nm1 y a vss vss nch w=1u l=30n\nm2 y a vdd vdd pch w=2u l=30n\n.ends\n` +
  lines(".subckt chip", bits("d", 64), bits("a", 10), "ck", "we", "vdd", "vss") +
  lines("xram", bits("d", 64), bits("q", 64), bits("a", 10), "ck", "we", "vdd", "vss", "ram") +
  lines("xregs", bits("q", 64), bits("r", 64), "ck", "vdd", "vss", "regs") +
  `xinv_0 r_0 r_1 vdd vss inv\n.ends\n${lines("xchip", bits("d", 64), bits("a", 10), "ck", "we", "vdd", "0", "chip")}v1 vdd 0 1\n.end\n`;

it("the bits of a bus are one pin, also as hspiceD writes them", async (t) => {
  const ask = await asker(t, { "chip.sp": CHIP });
  const level = await ask("children", "xchip");
  const drawing = await Schematic.layout(level, elk);
  assert.deepEqual(drawing.wrong, []);
  assert.deepEqual(pinsOf(drawing, "xram"), [
    "a_<0:9>=a_<0:9>",
    "ck=ck",
    "d_<0:63>=d_<0:63>",
    "q_<0:63>=q_<0:63>",
    "we=we",
  ]);
  assert.deepEqual(pinsOf(drawing, "xregs"), ["ck=ck", "i_<0:63>=q_<0:63>", "o_<0:63>=r_<0:63>"]);
  assert.deepEqual([...drawing.buses.keys()].sort(), [
    "a_<0:9>",
    "d_<0:63>",
    "q_<0:63>",
    "r_<0:63>",
  ]);
  assert.deepEqual(
    [drawing.buses.get("d_<0:63>").length, drawing.buses.get("a_<0:9>")],
    [64, bits("a", 10)],
  );
  assert.deepEqual(drawing.ports.map(({ net }) => net).sort(), ["a_<0:9>", "ck", "d_<0:63>", "we"]);
  // (a single bit of a bus keeps its name)
  assert.deepEqual(pinsOf(drawing, "xinv_0"), ["a=r_0", "y=r_1"]);
});

it("names that only end with a number are no bus", async (t) => {
  const text =
    `* some stages\n${lines(".subckt stage", bits("in", 4), bits("out", 4), "vdd", "vss")}.ends\n` +
    lines("x1", bits("a", 4), bits("b", 4), "vdd", "0", "stage") +
    lines("x2", bits("b", 4), "c_0", "c_1", "d_0", "d_1", "vdd", "0", "stage") +
    "r1 b_2 0 1k\nr2 c_0 0 1k\nv1 vdd 0 1\n.end\n";
  const ask = await asker(t, { "stage.sp": text });
  const drawing = await Schematic.layout(await ask("children", ""), elk);
  assert.deepEqual([drawing.wrong, drawing.buses.size, pinsOf(drawing, "x1").length], [[], 0, 8]);
  // eight and more that all go to the same places are one
  const wide =
    `* two stages\n${lines(".subckt stage", bits("in", 8), bits("out", 8), "vdd", "vss")}.ends\n` +
    lines("x1", bits("a", 8), bits("b", 8), "vdd", "0", "stage") +
    lines("x2", bits("b", 8), bits("c", 8), "vdd", "0", "stage") +
    "r1 c_3 0 1k\nv1 vdd 0 1\n.end\n";
  const again = await asker(t, { "wide.sp": wide });
  const both = await Schematic.layout(await again("children", ""), elk);
  assert.deepEqual(
    [both.wrong, pinsOf(both, "x1"), pinsOf(both, "x2")],
    [
      [],
      ["in_<0:7>=a_<0:7>", "out_<0:7>=b_<0:7>"],
      ["in_<0:7>=b_<0:7>", ...bits("out", 8).map((pin, k) => `${pin}=c_${k}`)],
    ],
  );
});

it("a wire that is one bit of a bus says which, or nobody could see where it goes", async (t) => {
  const text =
    `* a register and its loads\n.subckt reg d<0> d<1> q<0> q<1> vdd vss\nm0 q<0> d<0> vss vss nch w=1u l=30n\nm1 q<1> d<1> vdd vdd pch w=1u l=30n\n.ends\n` +
    "x1 a<0> a<1> b<0> b<1> vdd 0 reg\nr1 b<0> 0 1k\nc1 b<0> 0 1p\nr2 b<1> y 1k\nc2 y 0 1p\nv1 vdd 0 1\n.end\n";
  const ask = await asker(t, { "reg.sp": text });
  const drawing = await Schematic.layout(await ask("children", ""), elk);
  const names = drawing.labels.map(({ net }) => net);
  assert.deepEqual(
    [pinsOf(drawing, "x1"), drawing.wrong],
    [["d<0:1>=a<0:1>", "q<0:1>=b<0:1>"], []],
  );
  assert.ok(
    names.includes("b<0>") && names.includes("b<1>") && !names.includes("y"),
    String(names),
  ); // (between two devices in series nobody has to know it)
});

it("blocks with very many pins take no time", async (t) => {
  const words = (letter) =>
    Array.from(
      { length: 250 },
      (_, k) =>
        `${letter}${"abcdefghij"[k % 10]}${(k * 7919) % 1000}${"klmnopqrst"[((k / 10) % 10) | 0]}`,
    );
  const pins = [...words("x"), ...words("y")]; // (nothing that could be a bus)
  const text =
    `* large blocks\n${lines(".subckt big", pins, "vdd", "vss")}.ends\n` +
    Array.from({ length: 30 }, (_, n) =>
      lines(
        `x${n}`,
        pins.map((pin, k) => (k % 25 ? `n${n}_${pin}` : pin)),
        "vdd",
        "0",
        "big",
      ),
    ).join("") +
    "v1 vdd 0 1\n.end\n";
  const ask = await asker(t, { "large.sp": text });
  const level = await ask("children", "");
  const began = performance.now();
  const drawing = await Schematic.layout(level, elk);
  const took = performance.now() - began;
  assert.deepEqual([drawing.wrong, drawing.parts.length], [[], 31]);
  // (each of the 15,000 names was looked for in the list of all: 20 s)
  assert.ok(took < 5000, `${Math.round(took)} ms`);
});

// (counted in steps of the search, so that it does not depend on the computer)
const stepsOf = async (act) => {
  const before = Schematic.desk.steps;
  const is = await act();
  return [is, Schematic.desk.steps - before];
};
const many = (count, one) => ({
  path: "x1",
  cell: "many",
  count,
  ports: [
    ["a", "a", "in"],
    ["vss", "vss", "supply"],
  ],
  elements: Array.from({ length: count }, (_, k) => one(k)),
});

test("some elements alone, as they are drawn in a schematic that was made elsewhere", () => {
  const element = (name, kind, pins, more) => ({
    name,
    kind,
    pins,
    params: {},
    given: {},
    ...more,
  });
  const block = element(
    "xi1",
    "instance",
    [
      ["a<1>", "x<1>"],
      ["a<0>", "x<0>"],
      ["en", "en"],
      ["vss", "0"],
    ],
    { cell: "dec", definition: 3 },
  );
  const level = {
    path: "",
    ports: [],
    count: 5,
    elements: [
      element(
        "c1",
        "capacitor",
        [
          ["p", "out"],
          ["n", "0"],
        ],
        { value: "5e-15" },
      ),
      element(
        "m1",
        "mosfet",
        [
          ["d", "out"],
          ["g", "in"],
          ["s", "vdd"],
          ["b", "vdd"],
        ],
        { polarity: "p", model: "pch" },
      ),
      element(
        "m2",
        "mosfet",
        [
          ["d", "out"],
          ["g", "in"],
          ["s", "0"],
          ["b", "0"],
        ],
        { polarity: "n", model: "nch" },
      ),
      element(
        "r1",
        "resistor",
        [
          ["p", "out"],
          ["n", "in"],
        ],
        { value: "1000" },
      ),
      block,
    ],
  };
  const found = Schematic.symbolsOf(level, ["xi1", "m1", "c1"]);
  const of = (name) => found.find(([one]) => one === name);
  assert.deepEqual(
    found.map(([name, { kind, name: own }]) => [name, kind, own]),
    [
      ["c1", "capacitor", "c1"],
      ["m1", "mosfet", "m1"],
      ["xi1", "block", "xi1"],
    ],
  );
  const netsOf = (name) =>
    of(name)[1]
      .pins.map(([, , , net]) => net)
      .sort();
  assert.deepEqual(
    [netsOf("m1"), netsOf("c1")],
    [
      ["in", "out", "vdd", "vdd"],
      ["0", "out"],
    ],
  );
  // the source of a PMOS is above, as the supplies of the whole level say
  const yOf = (on) => of("m1")[1].pins.find(([pin, , , net]) => pin === "channel" && net === on)[2];
  assert.ok(yOf("vdd") < yOf("out"));
  // the pins of a bus are one, and it is told which nets it has. (A supply of a block is a text in
  // it)
  const [, box, buses] = of("xi1");
  const bits = (name) => [...((buses.find(([one]) => one === name) || [])[1] || [name])].sort();
  assert.deepEqual(
    [netsOf("xi1").flatMap(bits).sort(), netsOf("xi1").length, box.rails],
    [["en", "x<0>", "x<1>"], 2, ["vss=0"]],
  );
  assert.deepEqual(Schematic.symbolsOf(level, []), []);
});

test("very many devices on one wire take no time", async () => {
  const mirror = many(300, (k) => ({
    name: `m${k}`,
    kind: "mosfet",
    polarity: "n",
    pins: [
      ["d", `i${k}`],
      ["g", "a"],
      ["s", "vss"],
      ["b", "vss"],
    ],
    params: { w: 1e-6, l: 1e-6 },
  }));
  const [drawing, steps] = await stepsOf(() => Schematic.layout(mirror, none));
  const wire = drawing.sheet.nets.find(({ net }) => net === "a");
  assert.deepEqual(
    [
      drawing.wrong,
      drawing.parts.length,
      wire.pins.length,
      wire.pins.every((k) => wire.tree.has(k)),
    ],
    [[], 300, 300, true],
  );
  // (when each pin was looked for from the whole wire anew: 27 million, and 320 million with 1,000
  // of them)
  assert.ok(steps < 1e6, `${(steps / 1e6).toFixed(1)} million steps`);
});

test("a wire with very many pins goes the cheapest way to each", () => {
  // 150 pins on boxes that lie anywhere, and in each other's way
  const { Sheet, desk } = Schematic;
  const W = 150;
  const H = 100;
  const parts = [];
  const used = new Set();
  for (let k = 1; parts.length < 150; k++) {
    const x = 3 + ((k * 7919) % (W - 10));
    const y = 3 + ((k * 104729) % (H - 8));
    const at = [Math.floor(x / 6), Math.floor(y / 4)].join();
    if (used.has(at)) continue;
    used.add(at);
    parts.push({
      p: {},
      x: 6 * Math.floor(x / 6) + 3,
      y: 4 * Math.floor(y / 4) + 1,
      shape: {
        boxes: [[0, 0, 2, 1]],
        pins: [{ net: "a", x: k % 2 ? 3 : -1, y: k % 2, isGate: true }],
      },
    });
  }
  const sheet = new Sheet(W, H, parts, { named: new Set() });
  const own = sheet.search;
  const [n] = sheet.nets;
  const found = [];
  // what a way costs: its steps, bends, and the branch at which it begins
  const costOf = ({ path, start }, tree) =>
    path.length +
    path.slice(1).filter((s, i) => (s & 3) !== (path[i] & 3)).length * 5 +
    (tree.get(start) ? 1 : 0);
  sheet.search = function (id, tree, limit, goals, place, edge, wave) {
    const kept = { ...desk };
    Object.assign(desk, {
      dist: new Int16Array(0),
      heads: new Int32Array(0),
      held: new Int32Array(1 << 14),
      next: new Int32Array(1 << 14),
    });
    const other = own.call(this, id, tree, limit, goals); // a new one from the whole wire
    Object.assign(desk, kept);
    const way = own.call(this, id, tree, limit, goals, place, edge, wave);
    found.push([Boolean(wave), way && costOf(way, tree), other && costOf(other, tree)]);
    return way;
  };
  const pieces = sheet.connect(n);
  assert.deepEqual(
    [
      parts.length,
      pieces.length,
      n.pins.every((k) => n.tree.has(k)),
      found.length,
      found.filter(([isWave]) => isWave).length,
    ],
    [150, 1, true, 149, 140],
  );
  assert.deepEqual(
    found.filter(([, cost, other]) => cost !== other),
    [],
  );
  assert.ok(new Set(found.map(([, cost]) => cost)).size > 5);
  // (and nothing of it is left for the next wire)
  assert.ok(desk.dist.every((cost) => cost === 32767));
});

it("copies of a cell have the same drawing", async (t) => {
  const ask = await asker(t, {
    "chip.sp": CHIP.replace(
      "xinv_0 r_0 r_1 vdd vss inv\n",
      "xinv_0 r_0 r_1 vdd vss inv\nxinv_1 r_2 r_3 vdd vss inv\nxbig r_4 r_5 vdd vss inv2\n",
    ).replace(
      ".subckt inv ",
      ".subckt inv2 a y vdd vss\nm1 y a vss vss nch w=9u l=30n\n.ends\n.subckt inv ",
    ),
  });
  const [one, other, big] = await Promise.all(
    ["xinv_0", "xinv_1", "xbig"].map((name) => ask("children", `xchip.${name}`)),
  );
  const key = (level, hasPoint = false) => Schematic.keyOf(level, hasPoint);
  assert.equal(key(one), key(other));
  assert.notEqual(key(one), key(big));
  assert.notEqual(key(one), key(one, true));
});

// ------------------------------------------------------------------- arrays

const mos = (name, d, g, s, more) => ({
  name,
  kind: "mosfet",
  polarity: "n",
  pins: [
    ["d", d],
    ["g", g],
    ["s", s],
    ["b", "vss"],
  ],
  params: { w: 1e-6, l: 1e-7 },
  ...more,
});
// Where the devices stand, in the order in which one reads: row by row
const rowsOf = ({ parts }, name) => {
  const rows = new Map();
  for (const p of parts.filter((p) => name.test(p.name)).sort((a, b) => a.y - b.y || a.x - b.x)) {
    rows.set(p.y, [...(rows.get(p.y) || []), p]);
  }
  return [...rows.values()];
};

test("the cells of an array look alike, stand in even columns, and in the order of their names", async () => {
  // 60 cells of a current DAC: the upper two can be drawn either way round. (In another order in
  // the netlist)
  const cell = (k) => [
    mos(`mc${k}`, `x${k}`, "vb", "vss"),
    mos(`mk${k}`, `t${k}`, "vc", `x${k}`),
    mos(`ma${k}`, "outp", `d${k}`, `t${k}`),
    mos(`mb${k}`, "outn", `db${k}`, `t${k}`),
  ];
  const elements = Array.from({ length: 60 }, (_, k) => cell((k * 7) % 60)).flat();
  const ports = [
    ["vb", "vb", "in"],
    ["vc", "vc", "in"],
    ["outp", "outp", "out"],
    ["outn", "outn", "out"],
    ["vss", "vss", "supply"],
  ];
  const drawing = await Schematic.layout(
    { path: "x", cell: "dac", count: elements.length, ports, elements },
    none,
  );
  const at = new Map(drawing.parts.map((p) => [p.name, p]));
  assert.deepEqual([drawing.wrong, drawing.parts.length], [[], 240]);
  const rows = rowsOf(drawing, /^mc/);
  const columns = new Set(rows.flat().map((p) => p.x));
  assert.deepEqual(
    rows.flat().map((p) => p.name),
    Array.from({ length: 60 }, (_, k) => `mc${k}`),
  );
  assert.ok(
    rows.length > 3 && columns.size === rows[0].length,
    `${rows.length} rows, ${columns.size} columns`,
  );
  const looks = new Set(
    Array.from({ length: 60 }, (_, k) =>
      JSON.stringify(
        ["mk", "ma", "mb"].map((name) => {
          const p = at.get(name + k);
          const o = at.get("mc" + k);
          return [p.x - o.x > 0, p.y - o.y, p.flip];
        }),
      ),
    ),
  );
  assert.equal(looks.size, 1);
  // each pin of the cell is at one of them, and the others have the name of its net
  assert.deepEqual(drawing.ports.map(({ net }) => net).sort(), ["outn", "outp", "vb", "vc"]);
});

test("the current of a mirror comes in where its gate and its drain are together", async () => {
  const elements = [
    ...Array.from({ length: 90 }, (_, k) => mos(`m${k + 1}`, `i${k + 1}`, "ib", "vss")),
    mos("mref", "ib", "ib", "vss"),
  ];
  const ports = [
    ["ib", "ib", "in"],
    ["vss", "vss", "supply"],
  ];
  const drawing = await Schematic.layout(
    { path: "x", cell: "mirror", count: elements.length, ports, elements },
    none,
  );
  const ref = drawing.parts.find((p) => p.name === "mref");
  const [pin] = drawing.ports;
  assert.deepEqual([drawing.wrong, drawing.ports.length, pin.net], [[], 1, "ib"]);
  assert.ok(
    Math.abs(pin.x - ref.x) + Math.abs(pin.y - ref.y) < 150,
    `the pin is at ${pin.x} ${pin.y}, and the device at ${ref.x} ${ref.y}`,
  );
  assert.ok(drawing.parts.every((p) => p === ref || p.y > ref.y)); // (it is above the others)
  assert.deepEqual(
    rowsOf(drawing, /^m\d/)
      .flat()
      .map((p) => p.name),
    elements.slice(0, 90).map((e) => e.name),
  );
});

test("what no wire joins fills the window: the highest first, small ones below each other beside it, and arrays at the end", () => {
  const boxes = [
    { id: "n0", x: 20, y: 20, width: 200, height: 400 },
    { id: "n1", x: 320, y: 120, width: 100, height: 60 },
  ];
  const wire = {
    startPoint: { x: 220, y: 60 },
    bendPoints: [
      { x: 270, y: 60 },
      { x: 270, y: 150 },
    ],
    endPoint: { x: 320, y: 150 },
  };
  const made = {
    width: 440,
    height: 440,
    children: structuredClone(boxes),
    edges: [{ sources: ["n0 a"], targets: ["n1 a"], sections: [wire] }],
  };
  // six small ones, no two alike, and an array of 24 cells of which one is wider, for the pins of
  // the cell: its device is not where it is in the others
  const names = new Map([
    ["n0", "x"],
    ["n1", "y"],
  ]);
  const loose = [];
  for (let k = 0; k < 6; k++) {
    names.set("n" + (k + 2), "s" + k);
    loose.push({ id: "n" + (k + 2), x: 0, y: 0, width: 100 + 10 * k, height: 60 });
  }
  for (let k = 0; k < 24; k++) {
    const name = "c" + ((k * 5) % 24);
    names.set("n" + (k + 8), name);
    loose.push({ id: "n" + (k + 8), x: 0, y: 0, width: name === "c0" ? 130 : 100, height: 80 });
  }
  Schematic.pack(made, loose, (id) => {
    const name = names.get(id);
    const isCell = name[0] === "c";
    return { array: isCell ? 9 : +id.slice(1), name, x: name === "c0" ? 50 : 20, y: 10 };
  });
  const at = new Map(made.children.map((one) => [names.get(one.id), one]));
  const all = [...at.values()];
  const cells = Array.from({ length: 24 }, (_, k) => at.get("c" + k));
  const small = [0, 1, 2, 3, 4, 5].map((k) => at.get("s" + k));
  assert.equal(all.length, 32);
  // the parts of what ELK has made stay together, with the wire between them
  const [dx, dy] = [at.get("x").x - 20, at.get("x").y - 20];
  assert.deepEqual(
    [dx, dy, at.get("y").x - 320, at.get("y").y - 120, wire],
    [
      0,
      0,
      0,
      0,
      {
        startPoint: { x: 220, y: 60 },
        bendPoints: [
          { x: 270, y: 60 },
          { x: 270, y: 150 },
        ],
        endPoint: { x: 320, y: 150 },
      },
    ],
  );
  // nothing is nearer to another one than 4 steps of the grid, or outside
  for (const [k, a] of all.entries()) {
    assert.ok(
      a.x >= 20 &&
        a.y >= 20 &&
        a.x + a.width <= made.width - 20 &&
        a.y + a.height <= made.height - 20,
    );
    for (const b of all.slice(k + 1)) {
      assert.ok(
        b.x >= a.x + a.width + 40 ||
          a.x >= b.x + b.width + 40 ||
          b.y >= a.y + a.height + 40 ||
          a.y >= b.y + b.height + 40,
        `${names.get(a.id)} and ${names.get(b.id)}`,
      );
    }
  }
  assert.ok(
    small.every((one) => one.x > 420 && one.y + one.height <= 420) &&
      new Set(small.map((one) => one.x)).size < 4,
  ); // (beside the high one)
  const devices = cells.map((one, k) => [one.x + (k ? 20 : 50), one.y + 10]);
  const rows = new Set(devices.map(([, y]) => y));
  const columns = new Set(devices.map(([x]) => x));
  assert.ok(
    cells.every((one) => one.y > 420) &&
      rows.size > 1 &&
      rows.size * columns.size < 24 + columns.size,
    `${rows.size} rows, ${columns.size} columns`,
  );
  assert.deepEqual(
    [...devices].sort((a, b) => a[1] - b[1] || a[0] - b[0]),
    devices,
  );
});

// ------------------------------------------------------------------- another version

const LDO = fs.readFileSync(require.resolve("../example/ldo.sp"), "utf8");
// The pairs of parts that stand the other way round in `other`, and the parts that are turned
function jumps(one, other) {
  const at = new Map(other.parts.map((p) => [p.name, p]));
  const both = one.parts.filter((p) => at.has(p.name)).map((p) => [p, at.get(p.name)]);
  const all = [];
  for (const [i, [p, a]] of both.entries()) {
    for (const [q, b] of both.slice(i + 1)) {
      if ((q.x - p.x) * (b.x - a.x) < 0 || (q.y - p.y) * (b.y - a.y) < 0) {
        all.push(`${p.name} ${q.name}`);
      }
    }
  }
  return [
    ...all,
    ...both.filter(([p, a]) => p.flip !== a.flip || p.turn !== a.turn).map(([p]) => p.name),
  ];
}
const standing = ({ parts, ports }) => [
  parts.map(({ name, x, y, flip, turn }) => [name, x, y, flip, turn]),
  ports.map(({ net, x, y }) => [net, x, y]),
];
// Both versions of a cell, and the one before drawn by itself and like the one of now
async function versions(t, path, [old, text]) {
  assert.ok(LDO.includes(old), old);
  const [before, now] = await Promise.all(
    [LDO, LDO.replace(old, text)].map(async (deck) =>
      (await asker(t, { "ldo.sp": deck }))("children", path),
    ),
  );
  const draw = (level, like) => Schematic.layout(level, elk, false, like);
  const last = await draw(now);
  return {
    now: last,
    alone: await draw(before),
    like: await draw(before, Schematic.placesOf(last)),
    again: await draw(now, Schematic.placesOf(last)),
  };
}

it("another version is drawn like the one that is known: what is the same in both stays where it is", async (t) => {
  // (by itself, each of them has other devices on the left)
  for (const [path, edit] of [
    ["XLDO.XAMP", ["MPD2 mirror pd_n vdd", "MPD2 mirror pdb vdd"]],
    ["XLDO", ["CFF vout vfb 2p\n", "CFF vout vfb 3p\nRZ gate nz 1k\nCC nz vout 4p\n"]],
  ]) {
    const { now, alone, like, again } = await versions(t, path, edit);
    assert.deepEqual(
      [now.isBoard, like.isBoard, like.wrong, jumps(now, like)],
      [false, false, [], []],
      path,
    );
    assert.ok(jumps(now, alone).length > 3, path);
    // (one that is like itself is the same one)
    assert.deepEqual(standing(again), standing(now), path);
  }
});

it("elk gets the places of the blocks, and what is new stands behind that which leads to it", async (t) => {
  // (each has a cell of its own: a chain of equal ones is one block)
  const cell = (k) =>
    `.subckt c${k} a y vdd vss\nmp y a vdd vdd pch w=${k + 2}u l=30n\nmn y a vss vss nch w=1u l=30n\n.ends\n`;
  const all = Array.from({ length: 16 }, (_, k) => k);
  const chain = (gone) =>
    `* chain\n${all.map(cell).join("")}${all.map((k) => (k === gone ? "" : `xg${k} s${k} s${k + 1} vdd 0 c${k}\n`)).join("")}v1 vdd 0 1\n.end\n`;
  const [before, now] = await Promise.all(
    [undefined, 8].map(async (gone) =>
      (await asker(t, { "chain.sp": chain(gone) }))("children", ""),
    ),
  );
  const asked = [];
  const sees = {
    layout: (graph) => {
      asked.push(structuredClone(graph));
      return elk.layout(graph);
    },
  };
  const last = await Schematic.layout(now, sees);
  const isFree = asked[0].children.every(({ x }) => x === undefined);
  const from = asked.length;
  const like = await Schematic.layout(before, sees, false, {
    ...Schematic.placesOf(last),
    wired: [],
  }); // (this elk draws no wires, so all nets are names there)
  assert.deepEqual(
    [last.isBoard, like.isBoard, isFree, like.wrong, jumps(last, like)],
    [true, true, true, [], []],
  );
  const { children, edges, layoutOptions } = asked[from];
  const ends = (net) => {
    const { sources, targets } = edges.find(({ sources: [a] }) => a.endsWith(` ${net}`));
    return [...sources, ...targets].map((end) =>
      children.find(({ id }) => id === end.split(" ")[0]),
    );
  };
  assert.deepEqual(
    ["cycleBreaking", "layering", "crossingMinimization"].map(
      (step) => layoutOptions[`elk.layered.${step}.strategy`],
    ),
    Array(3).fill("INTERACTIVE"),
  );
  const [x2, x3] = ["xg2", "xg3"].map((name) => last.parts.find((p) => p.name === name));
  const [a, b] = ends("s3");
  const [x7, x8] = ends("s8");
  assert.deepEqual(
    [b.x - a.x, b.y - a.y, x8.x, x8.y],
    [x3.x - x2.x, x3.y - x2.y, x7.x + x7.width + 40, x7.y],
  );
});

it("but not if that makes a much worse drawing of it", async (t) => {
  // (XI3 joins two halves of the ring: where it is missing they stand apart)
  const { now, alone, like } = await versions(t, "XOSC", ["XI3 ", "*XI3 "]);
  assert.equal(now.parts.length, alone.parts.length - 1);
  assert.ok(now.cost < alone.cost);
  assert.deepEqual(standing(like), standing(alone));
});

it("another value of a device moves nothing", async (t) => {
  // (a flip-flop that comes out in another way when it is drawn like the other version)
  const deck = fs.readFileSync(
    path.join(__dirname, "../../../../tests/decks/async_sync_dff.cdl"),
    "utf8",
  );
  const now = await (await asker(t, { "dff.cdl": deck }))("children", "ASYNC_SYNC_DFF.X4");
  const last = await Schematic.layout(now, none);
  const before = {
    ...now,
    elements: now.elements.map((e) =>
      e.name === "MM46" ? { ...e, params: { ...e.params, w: 2 * e.params.w, nfin: 4 } } : e,
    ),
  };
  const like = await Schematic.layout(before, none, false, Schematic.placesOf(last));
  assert.notDeepEqual(
    like.parts.find((p) => p.name === "MM46").lines,
    last.parts.find((p) => p.name === "MM46").lines,
  );
  assert.deepEqual([last.parts.length, standing(like)], [32, standing(last)]);
});

it("one half of a pair gets another width: the drawing stays as it is, and is not mirrored", async (t) => {
  const ask = await asker(t, path.join(__dirname, "../example/ldo.sp"));
  const level = await ask("children", "XLDO.XAMP");
  const was = standing(await Schematic.layout(level, elk));
  for (const name of ["MN1", "MN2", "MP3", "MP4"]) {
    const other = structuredClone(level);
    const { params } = other.elements.find((e) => e.name === name);
    params.w *= 1.5;
    // (by itself: also the next time that the netlist is opened)
    assert.deepEqual(standing(await Schematic.layout(other, elk)), was, name);
  }
});

it("the netlist is read again with another value: all in the open drawing stands as it stood", async (t) => {
  // a comparator: its two halves are as good the one way round as the other, so the width of one
  // transistor decides it
  const text = `* a comparator
.subckt sense q qb ck inp inn vdd vss
m1 t ck vss vss nch w=4u l=.1u
m2 a inp t vss nch w=4u l=.1u
m3 b inn t vss nch w=4u l=.1u
m4 qb q a vss nch w=2u l=.1u
m5 q qb b vss nch w=2u l=.1u
m6 qb q vdd vdd pch w=2u l=.1u
m7 q qb vdd vdd pch w=2u l=.1u
m8 qb ck vdd vdd pch w=1u l=.1u
m9 q ck vdd vdd pch w=1u l=.1u
.ends
x1 q qb ck inp inn vdd 0 sense
v1 vdd 0 1
.end
`;
  const page = await pageOf(t, text);
  const places = () =>
    JSON.parse(
      page.see(
        "JSON.stringify(at.drawing.parts.map(({ name, x, y, flip }) => [name, x, y, flip]))",
      ),
    )
      .sort((a, b) => a[2] - b[2] || a[1] - b[1])
      .map(([name, , , flip]) => [name, flip]); // (not where exactly: a longer text needs more room)
  await page.go("x1");
  const was = places();
  const level = await page.ask("children", "x1");
  const read = async (act, version) => {
    act(level);
    page.show(structuredClone(level), { version });
    await page.rest(
      () => page.see("at.version") === version && page.see("at.drawing !== undefined"),
    );
  };
  await read(({ elements }) => (elements.find(({ name }) => name === "m8").params.w *= 1.5), 2);
  assert.deepEqual(places(), was);
  // (in another order, as another netlister writes it)
  await read(({ elements }) => elements.reverse(), 3);
  assert.deepEqual(places(), was);
});

it("a circuit without any order is read again: nothing moves, with another value or with none", async (t) => {
  let seed = 7;
  const any = (most) => (seed = (seed * 1103515245 + 12345) % 2147483648) % most;
  const net = () => `n${any(50)}`;
  const text = `* any\n.subckt any vdd vss n0\n${Array.from({ length: 100 }, (_, k) => `m${k} ${net()} ${net()} ${net()} vss nch w=1u l=.1u`).join("\n")}\n.ends\nx1 vdd 0 a any\nv1 vdd 0 1\n.end\n`;
  const page = await pageOf(t, text);
  const places = () =>
    page.see("JSON.stringify(at.drawing.parts.map(({ name, x, y, flip }) => [name, x, y, flip]))");
  await page.go("x1");
  const was = places();
  const level = await page.ask("children", "x1");
  const read = async (version) => {
    page.show(structuredClone(level), { version });
    await page.rest(
      () => page.see("at.version") === version && page.see("at.drawing !== undefined"),
    );
  };
  await read(2);
  // (it is the drawing that is known: it is not made once more)
  assert.deepEqual([places(), page.see("at.like") === undefined], [was, true]);
  level.elements[1].params.w *= 1.5;
  await read(3);
  const [before, now] = [was, places()].map(
    (all) => new Map(JSON.parse(all).map(([name, ...at]) => [name, at])),
  );
  const names = [...before.keys()];
  const order = (all) =>
    names.flatMap((one, k) =>
      names
        .slice(k + 1)
        .map((other) => [0, 1].map((way) => Math.sign(all.get(one)[way] - all.get(other)[way]))),
    ); // (not where exactly: a longer text needs more room)
  const after = order(now);
  const wrong = order(before).filter((one, k) => after[k].some((way, n) => way * one[n] < 0));
  assert.equal(wrong.length, 0);
});

const block = (name, cell, ...pins) => ({ name, kind: "instance", cell, pins });
const cellOf = (elements, ports) => ({
  path: "x",
  cell: "x",
  count: elements.length,
  ports,
  elements,
});
test("one gate less in a block: the other gates stay where they are", async () => {
  for (const count of [60, 200]) {
    // logic as synthesis makes it: a gate reads what others near to it drive, and now and then
    // something far away
    let seed = 3;
    const chance = (n) => {
      seed = (seed * 48271) % 2147483647;
      return Math.floor((seed / 2147483647) * n);
    };
    const inputs = { inv: 1, nand2: 2, nor2: 2, nand3: 3, aoi21: 3, mux2: 3 };
    const all = Array.from({ length: count }, (_, k) => {
      const cell = Object.keys(inputs)[chance(6)];
      const net = () => {
        const from = k - 1 - chance(chance(5) ? 8 : 60);
        return from < 0 ? `in${chance(9)}` : `n${from}`;
      };
      return block(
        `xu${k}`,
        cell,
        ...["a", "b", "c"].slice(0, inputs[cell]).map((pin) => [pin, net(), "in"]),
        ["y", `n${k}`, "out"],
      );
    });
    const logic = (elements) =>
      cellOf(
        elements,
        Array.from({ length: 9 }, (_, k) => [`in${k}`, `in${k}`, "in"]),
      );
    const now = await Schematic.layout(
      logic(all.filter(({ name }) => name !== `xu${count / 2}`)),
      elk,
    );
    const before = await Schematic.layout(logic(all), elk, false, Schematic.placesOf(now));
    const moved = jumps(now, before).length / ((count * (count - 1)) / 2);
    assert.deepEqual([now.wrong, before.wrong], [[], []]);
    assert.ok(
      moved < 0.05 && before.width < 1.2 * now.width && before.height < 1.2 * now.height,
      `${count} gates: ${Math.round(100 * moved)} % of the pairs, ${now.width} × ${now.height}, and then ${before.width} × ${before.height}`,
    );
  }
});

test("the same nets are wires in both versions of a large level, and none joins two pieces of the other one", () => {
  // `nets`: net → the names of its gates. `there`: the pieces of the other version, and its names
  const wires = (nets, there, others = []) => {
    const groups = new Map(
      Object.values(nets)
        .flat()
        .map((name) => [name, { parts: [{ name }] }]),
    );
    const on = new Map(
      Object.entries(nets).map(([net, all]) => [
        net,
        new Map(all.map((name) => [groups.get(name), 0])),
      ]),
    );
    const like = there && {
      wired: new Map([
        ...there.flatMap(({ wires }) => wires.map((net) => [net, true])),
        ...others.map((net) => [net, false]),
      ]),
      parts: new Map(there.flatMap(({ gates }, piece) => gates.map((name) => [name, { piece }]))),
    };
    const { cut, endsOf } = Schematic.wiresOf([...groups.values()], on, true, { cut: [], like });
    return Object.fromEntries(
      Object.keys(nets).map((net) => [
        net,
        cut.has(net)
          ? "name"
          : endsOf(net)
              .map((g) => g.parts[0].name)
              .join(" "),
      ]),
    );
  };
  // a ring needs a name somewhere: that of the net which comes last, or where the other version has
  // it
  const ring = { n1: ["a", "b"], n2: ["b", "c"], n3: ["c", "a"] };
  assert.deepEqual(wires(ring), { n1: "a b", n2: "b c", n3: "name" });
  assert.deepEqual(wires(ring, [{ gates: ["a", "b", "c"], wires: ["n2", "n3"] }], ["n1"]), {
    n1: "name",
    n2: "b c",
    n3: "c a",
  });
  // `x` is not in the other version, and is on wires of two pieces there: it is at one of them, and
  // has the name of the net at the other one
  const two = [
    { gates: ["a", "b", "c"], wires: ["n1", "n2"] },
    { gates: ["d", "e"], wires: ["n3"] },
    { gates: ["f"], wires: [] },
  ];
  assert.deepEqual(
    wires({ n1: ["a", "b"], n2: ["b", "c", "x"], n3: ["d", "e", "x"], n4: ["x", "f"] }, two),
    { n1: "a b", n2: "b c x", n3: "d e", n4: "name" },
  );
  // `f` was on the wire of another piece
  assert.deepEqual(wires({ n1: ["a", "b"], n2: ["b", "c"], n3: ["d", "e", "f"] }, two), {
    n1: "a b",
    n2: "b c",
    n3: "d e",
  });
  // a buffer between two gates that are joined without it there
  assert.deepEqual(wires({ n1: ["a", "x"], n2: ["b", "c"], y: ["x", "b"] }, two), {
    n1: "a x",
    n2: "b c",
    y: "x b",
  });
});

test("pieces that no line divides stand as they do in the other version, and not all in one row", () => {
  // (four around the fifth, each one beside the next)
  const boxes = {
    n0: [0, 0, 200, 80],
    n1: [240, 0, 80, 200],
    n2: [120, 240, 200, 80],
    n3: [0, 120, 80, 200],
    n4: [120, 120, 80, 80],
  };
  const loose = Object.entries(boxes).map(([id, [, , width, height]]) => ({
    id,
    x: 0,
    y: 0,
    width,
    height,
  }));
  const made = { children: [], edges: [] };
  Schematic.pack(
    made,
    loose,
    (id) => ({ array: +id.slice(1), name: id, x: 0, y: 0 }),
    new Map(Object.entries(boxes).map(([id, [x, y]]) => [id, [x, y]])),
  );
  const at = new Map(made.children.map((one) => [one.id, one]));
  const [n0, n1, n2, n3] = ["n0", "n1", "n2", "n3"].map((id) => at.get(id));
  assert.ok(made.width < 500 && made.height < 500, `${made.width} × ${made.height}`);
  assert.ok(n1.x >= n3.x + n3.width + 40 && n2.y >= n0.y + n0.height + 40);
  for (const [k, a] of loose.entries()) {
    for (const b of loose.slice(k + 1)) {
      assert.ok(
        b.x >= a.x + a.width + 40 ||
          a.x >= b.x + b.width + 40 ||
          b.y >= a.y + a.height + 40 ||
          a.y >= b.y + b.height + 40,
        `${a.id} and ${b.id}`,
      );
    }
  }
});

// ------------------------------------------------------------------- the threads

const level = (name, count = 2) => ({
  path: name,
  cell: name,
  count,
  ports: [
    ["a", "a", "in"],
    ["y", "y", "out"],
    ["vss", "0", "supply"],
  ],
  elements: Array.from({ length: count }, (_, k) => ({
    name: `${name}${k}`,
    kind: "mosfet",
    polarity: "n",
    pins: [
      ["d", k ? `n${k}` : "y"],
      ["g", "a"],
      ["s", k < count - 1 ? `n${k + 1}` : "vss"],
      ["b", "vss"],
    ],
    params: { w: 1e-6, l: 3e-8 },
  })),
});
// The page's module with threads that work here. `isRefused`: VS Code starts none. `log`: what each
// of them got, and `turn` lets the next one answer
function threads({ isRefused } = {}) {
  const log = [];
  const texts = new Map();
  const waiting = [];
  class Worker {
    constructor(url) {
      const own = { number: log.length, levels: [] };
      log.push(own);
      if (isRefused) {
        return void setImmediate(() => this.onerror({ message: "refused", preventDefault() {} }));
      }
      const self = {
        postMessage: (data) =>
          data.isReady
            ? setImmediate(() => this.onmessage({ data }))
            : waiting.push(() => this.onmessage({ data: structuredClone(data) })),
      };
      vm.runInNewContext(texts.get(url), { self, structuredClone, performance });
      this.postMessage = (data) => {
        if (data.level) own.levels.push(data.level.path);
        setImmediate(() => self.onmessage({ data: structuredClone(data) }));
      };
    }
    terminate() {}
  }
  const document = {
    querySelector: () => ({ src: "https://file/media/schematic.js" }),
    head: { append: (node) => setImmediate(node.onload) },
  };
  const fetch = async (url) => ({
    text: async () =>
      url.endsWith("/schematic.js")
        ? fs.readFileSync(require.resolve("../media/schematic.js"), "utf8")
        : "module.exports = class { layout() { throw new Error('elk is not here'); } };",
  });
  const Drawings = load("drawings.js", "Drawings", {
    document,
    fetch,
    Worker,
    Schematic,
    h: (_, props) => props,
    ELK: class {
      layout(graph) {
        return elk.layout(graph);
      }
    },
    Blob: class {
      constructor(all) {
        this.text = all.join("");
      }
    },
    URL: { createObjectURL: ({ text }) => (texts.set("blob:1", text), "blob:1") },
  });
  const turn = async () => {
    for (let k = 0; !waiting.length; k++) {
      assert.ok(k < 2000, "no thread answers");
      await new Promise((done) => setTimeout(done, 1));
    }
    waiting.shift()();
    await new Promise(setImmediate);
  };
  Drawings.start(() => ({ a: 1 }));
  return { Drawings, log, turn };
}

test("a thread gets the places of the other version too, and that is a drawing of its own", async () => {
  const { Drawings, log, turn } = threads();
  const one = level("m");
  const pair = {
    ...one,
    elements: one.elements.map((e, k) => ({
      ...e,
      pins: [
        ["d", `y${k}`],
        ["g", "a"],
        ["s", "vss"],
        ["b", "vss"],
      ],
    })),
  };
  const made = Drawings.of(pair);
  await turn();
  const own = await made;
  const places = Schematic.placesOf(own);
  const [[, first], [, second]] = places.parts;
  const other = {
    ...places,
    parts: [
      ["m0", second],
      ["m1", first],
    ],
  };
  const like = Drawings.of(pair, false, other); // (there the two stand the other way round)
  await turn();
  const sideOf = ({ parts }) =>
    Math.sign(parts.find((p) => p.name === "m1").x - parts.find((p) => p.name === "m0").x);
  assert.notEqual(sideOf(own), 0);
  assert.deepEqual(
    [log.flatMap(({ levels }) => levels), sideOf(await like)],
    [["m", "m"], -sideOf(own)],
  );
  assert.equal(await Drawings.of(pair, false, other), await like);
  assert.equal(await Drawings.of(pair), own);
});

test("a drawing is made in a thread, once", async () => {
  const { Drawings, log, turn } = threads();
  const one = Drawings.of(level("m"));
  const same = Drawings.of(level("m"));
  await turn();
  const drawing = await one;
  assert.deepEqual(
    [
      drawing.parts.map((p) => p.name),
      drawing.wrong,
      drawing.sheet,
      (await same) === drawing,
      Drawings.isAlone(),
    ],
    [["m0", "m1"], [], undefined, true, false],
  );
  assert.equal(await Drawings.of(level("m")), drawing); // (now it is kept)
  assert.deepEqual(
    log.map(({ levels }) => levels),
    [["m"]],
  );
  const plain = await Schematic.layout(level("m"));
  assert.deepEqual(
    [drawing.wires, drawing.ports.map(({ net }) => net), drawing.rails],
    [plain.wires, plain.ports.map(({ net }) => net), plain.rails],
  );
});

test("what the user asks for comes before what is made ahead", async () => {
  const { Drawings, log, turn } = threads();
  const done = [];
  const follow = (name, promise) => promise.then(() => done.push(name));
  follow("next1", Drawings.ahead(level("next1")));
  follow("next2", Drawings.ahead(level("next2")));
  follow("asked", Drawings.of(level("asked")));
  await turn();
  await turn();
  assert.deepEqual([done.sort(), log.length], [["asked", "next1"], 2]);
  assert.deepEqual([...log[0].levels, ...log[1].levels].sort(), ["asked", "next1", "next2"]);
  // what waits, and is asked for now, is not made twice
  const now = Drawings.of(level("next2"));
  await turn();
  assert.equal((await now).parts[0].name, "next20");
  assert.equal(log.flatMap(({ levels }) => levels).length, 3);
});

test("a level that cannot be drawn does not stop the others", async () => {
  const { Drawings, turn } = threads();
  const broken = Drawings.of({ ...level("m", 1), elements: [{ name: "x", kind: "mosfet" }] }).catch(
    (e) => e,
  );
  const good = Drawings.of(level("n"));
  await turn();
  await turn();
  assert.match(String((await broken).message), /not iterable|undefined/);
  assert.equal((await good).parts.length, 2);
});

test("where no thread starts, the page draws alone", async () => {
  const { Drawings, log } = threads({ isRefused: true });
  const all = await Promise.all([
    Drawings.of(level("m")),
    Drawings.of(level("n", 3)),
    Drawings.ahead(level("k")),
  ]);
  assert.deepEqual(
    [
      Drawings.isAlone(),
      all.map((one) => one && one.parts.length),
      log.flatMap(({ levels }) => levels),
    ],
    [true, [2, 3, undefined], []],
  );
  assert.equal(await Drawings.ahead(level("l")), undefined);
  assert.equal((await Drawings.of(level("l"))).parts.length, 2);
});
