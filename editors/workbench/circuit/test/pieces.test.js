// What the page has of a large drawing (../media/canvas.js): only what is in the window
// (../media/pieces.js), and from afar the lines of all as a few paths (../media/sketch.js). Here is
// also what it relies on in the drawings of symbols.js and copied.js.
const test = require("node:test");
const assert = require("node:assert/strict");
const { drawnFrom } = require("../drawn");
const { load, toolsOf } = require("../picture");
const { copier, large, tool } = require("./desk");
const { shown, inPage, elk } = require("./shown");

const { Symbols, Copied, Schematic, make } = toolsOf();
const Pieces = load("pieces.js", "Pieces");
const Sketch = load("sketch.js", "Sketch", { make });
const needsTool = { skip: !tool && "CIRCUIT_ENGINE is not set" };
const LEVEL = { path: "", ports: [], elements: [], globals: [], count: 0 };

// ------------------------------------------------------------------ what is in the window

function piecesOf() {
  const there = new Set();
  const log = [];
  const pieces = new Pieces(
    100,
    (one) => {
      assert.ok(!there.has(one), one.name);
      there.add(one);
      log.push(`+${one.name}`);
      for (const more of one.more || []) pieces.add(more);
    },
    (one) => {
      assert.ok(there.delete(one), one.name);
      log.push(`-${one.name}`);
    },
  );
  return {
    pieces,
    add: (name, ...rooms) => pieces.add({ name, rooms }),
    names: () =>
      [...there]
        .map(({ name }) => name)
        .sort()
        .join(" "),
    said: () => log.splice(0).sort().join(" "),
  };
}

test("what is in the window is there, once, and nothing else", () => {
  const { pieces, add, names, said } = piecesOf();
  const shows = (...rooms) => {
    pieces.show(rooms);
    return names();
  };
  add("a", [10, 10, 20, 20]);
  add("b", [260, 20, 250, 10]); // (its corners in any order)
  add("wire", [15, 15, 255, 15], [255, 15, 255, 480]);
  add("above", [-30, -30, -10, -10]);
  assert.equal(names(), "");
  assert.deepEqual([shows([0, 0, 90, 90]), said()], ["a wire", "+a +wire"]);
  // (the wire stays: it is in both)
  assert.deepEqual([shows([200, 0, 290, 90]), said()], ["b wire", "+b -a"]);
  assert.deepEqual([shows([200, 300, 290, 390]), said()], ["wire", "-b"]);
  assert.deepEqual([shows([500, 500, 9000, 9000]), said()], ["", "-wire"]);
  assert.deepEqual([shows([-50, -50, 5, 5]), said()], ["a above wire", "+a +above +wire"]);
  assert.equal(shows([0, 0, 10, 10], [250, 0, 260, 10]), "a b wire"); // two places at once
  assert.equal(shows(), "");
  pieces.showAll();
  assert.equal(names(), "a above b wire");
});

test("what comes later is there at once if its place is, also what comes with another thing", () => {
  const { pieces, add, names, said } = piecesOf();
  pieces.add({
    name: "block",
    rooms: [[0, 0, 80, 250]],
    more: [
      { name: "upper", rooms: [[0, 0, 80, 90]] },
      { name: "lower", rooms: [[0, 210, 80, 250]] },
    ],
  });
  pieces.show([[0, 0, 90, 90]]);
  add("late", [50, 50, 60, 60]);
  add("away", [500, 50, 510, 60]);
  assert.deepEqual([names(), said()], ["block late upper", "+block +late +upper"]);
  pieces.show([[0, 210, 90, 290]]);
  assert.deepEqual([names(), said()], ["block lower", "+lower -late -upper"]);
});

test("what a point is on", () => {
  const { pieces, add } = piecesOf();
  const at = (x, y) =>
    pieces
      .at(x, y)
      .map(({ name }) => name)
      .sort()
      .join(" ");
  add("part", [120, 60, 40, 10]);
  add("wire", [100, 30, 300, 30], [300, 30, 300, 180]);
  assert.deepEqual(
    [at(110, 30), at(110, 31), at(200, 30), at(300, 150), at(300, 190), at(121, 40), at(5000, 5)],
    ["part wire", "part", "wire", "wire", "", "", ""],
  );
});

// --------------------------------------------------------------------- the lines from afar

// How something lies in what is around it, worked out here in another way
const WAYS = {
  translate:
    (x, y) =>
    ([a, b]) => [a + x, b + y],
  rotate:
    (angle, x = 0, y = 0) =>
    ([a, b]) => {
      const w = (angle * Math.PI) / 180;
      const [u, v] = [a - x, b - y];
      return [x + u * Math.cos(w) - v * Math.sin(w), y + u * Math.sin(w) + v * Math.cos(w)];
    },
};
const wayOf = (text) =>
  [...(text || "").matchAll(/(\w+)\(([^)]*)\)/g)]
    .map(([, name, all]) => WAYS[name](...all.split(",").map(Number)))
    .reduceRight(
      (inner, outer) => (point) => outer(inner(point)),
      (point) => point,
    );
// The corners of a path, in the order in which it is drawn. `isIn(point)` says where one is in the
// drawing
function cornersOf(d, isIn = (point) => point) {
  const all = [];
  let [x, y, start] = [0, 0, [0, 0]];
  for (const [, how, rest] of d.matchAll(/([a-z])([^a-z]*)/gi)) {
    const n = (rest.match(/-?[\d.]+/g) || []).map(Number);
    const kind = how.toLowerCase();
    const size = { m: 2, l: 2, h: 1, v: 1, a: 7 }[kind];
    const [u, v] = how === kind ? [1, 1] : [0, 0];
    if (kind === "z") {
      [x, y] = start;
      continue;
    }
    for (let k = 0; k < n.length; k += size) {
      const own = n.slice(k, k + size);
      [x, y] =
        kind === "h"
          ? [own[0] + (u && x), y]
          : kind === "v"
            ? [x, own[0] + (v && y)]
            : [own.at(-2) + (u && x), own.at(-1) + (v && y)];
      if (kind === "m" && k === 0) start = [x, y];
      all.push([
        ...isIn([x, y]),
        kind === "a"
          ? own.slice(0, 2).concat(own.slice(3, 5)).join()
          : kind === "m" && k === 0
            ? "from"
            : "to",
      ]);
    }
  }
  return all;
}
const boxOf = (corners) =>
  [0, 1].flatMap((k) => {
    const all = corners.map((one) => one[k]);
    return [Math.min(...all), Math.max(...all)];
  });
const same = (a, b) =>
  a.length === b.length &&
  a.every((one, k) => (typeof one === "number" ? Math.abs(one - b[k]) < 0.02 : one === b[k]));

// Every line of a node: its classes with those around it, and its corners in the drawing. Of a
// rectangle and a circle the room that they take
function linesIn(node, around = [], outer = (point) => point) {
  const cls = node.attributes.get("class") || "";
  const own = wayOf(node.attributes.get("transform"));
  const isIn = (point) => outer(own(point));
  const n = (name) => +(node.attributes.get(name) || 0);
  const classes = [...around, cls];
  if (node.tag === "g") {
    return node.inside
      .filter((one) => one.attributes)
      .flatMap((one) => linesIn(one, classes, isIn));
  }
  if (node.tag === "path") return [{ classes, corners: cornersOf(node.attributes.get("d"), isIn) }];
  if (node.tag === "rect") {
    return [
      {
        classes,
        box: boxOf(
          [
            [n("x"), n("y")],
            [n("x") + n("width"), n("y") + n("height")],
          ].map(isIn),
        ),
      },
    ];
  }
  if (node.tag === "circle") {
    const [x, y] = isIn([n("cx"), n("cy")]);
    return [{ classes, box: [x - n("r"), x + n("r"), y, y] }];
  } // (its path has only two corners)
  return [];
}
// Are the lines that the page has of a thing from afar those of its node? `at`: the place where the
// thing stands
function isLike(node, lines, [x, y] = [0, 0]) {
  const want = linesIn(node);
  assert.equal(lines.length, want.length);
  lines.forEach((line, k) => {
    const corners = cornersOf(line.steps).map(([u, v, how]) => [u + x, v + y, how]);
    const { classes, box } = want[k];
    assert.deepEqual(line.classes, classes);
    if (box) {
      return assert.ok(same(boxOf(corners), box), `${classes}: ${boxOf(corners)} and not ${box}`);
    }
    assert.equal(corners.length, want[k].corners.length, `${classes}`);
    corners.forEach((one, n) =>
      assert.ok(
        same(one, want[k].corners[n]),
        `${classes}, corner ${n}: ${one} and not ${want[k].corners[n]}`,
      ),
    );
  });
}

test("the steps of a path are its own ones, also if it is turned", () => {
  const steps = (d, lie = [1, 0, 0, 1, 0, 0]) => Sketch.stepsOf(d, lie);
  assert.equal(steps("M10 20H30V50L20 40Z"), "m10 20l20 0l0 30l-10 -10z");
  // (after `z` it is where it has begun)
  assert.equal(steps("M10 20h20v30l-10 -10zm5 5h1"), "m10 20l20 0l0 30l-10 -10zm5 5l1 0");
  assert.equal(steps("M0 0L10 0 10 10"), "m0 0l10 0l0 10");
  // a quarter to the right
  assert.equal(steps("M0 0a5 5 0 0 1 10 0", [0, 1, -1, 0, 100, 0]), "m100 0a5 5 90 0 1 0 10");
  const d = "M3 4H20a4 9 0 0 1 -4 9L7 1V30z m1 2 l3 3";
  const turn = "translate(100,50) rotate(90) rotate(180,30,0)";
  isLike(
    make("g", {}, make("path", { d, transform: turn })),
    Sketch.linesOf(inPage(make("g", {}, make("path", { d, transform: turn })))),
  );
});

// Each device in each way that schematic.js can turn it, twice, with other names and at another
// place
function everyPart() {
  const all = [];
  const ways = (...lists) =>
    lists.reduce(
      (some, list) => some.flatMap((one) => list.map((own) => ({ ...one, ...own }))),
      [{}],
    );
  const either = (name, ...values) => values.map((value) => ({ [name]: value }));
  const add = (own) => {
    for (const k of [0, 1]) {
      all.push({
        name: `p${all.length}`,
        e: { pins: [], ...own.e },
        x: 10 + 170 * (all.length % 40) + 0.5 * k,
        y: 200 * Math.floor(all.length / 40),
        hit: { x: -54, y: -4, width: 118, height: 68 },
        pins: [],
        hasValue: false,
        rails: [],
        lines: k ? ["a_longer_name", "1u/30n", "x2"] : ["m1", "1u/30n"],
        ...own,
      });
    }
  };
  const turns = [either("dir", "v", "h"), either("flip", false, true), either("turn", false, true)];
  const bodies = either(
    "body",
    undefined,
    { tie: "a", net: "s" },
    { tie: "b", net: "s" },
    { tie: "", net: "" },
    { tie: "", net: "b", isSupply: true, isBare: true },
    { tie: "", net: "b", isSupply: true },
    { tie: "", net: "well" },
  );
  ways(
    ...turns,
    either("kind", "mosfet"),
    either("polarity", "n", "p"),
    either("sourceAt", "a", "b"),
    bodies,
  ).forEach(add);
  ways(
    ...turns.slice(1),
    either("kind", "bjt"),
    either("polarity", "n", "p"),
    either("sourceAt", "a", "b"),
    either("dir", "v"),
  ).forEach(add);
  ways(
    ...turns,
    either(
      "kind",
      "resistor",
      "capacitor",
      "inductor",
      "diode",
      "vsource",
      "isource",
      "port",
      "e",
      "f",
      "g",
      "h",
    ),
    either("first", "a", "b"),
  ).forEach(add);
  ways(
    ...turns.slice(1),
    either("kind", "e", "g"),
    either("sourceAt", "a", "b"),
    either("dir", "v"),
    either("e", { pins: [], isControlled: true }),
  ).forEach(add);
  const pins = [
    ["in", 0, 30, "a"],
    ["out", 80, 30, "b"],
  ];
  ways(
    either("kind", "block"),
    either("dir", "x"),
    either("width", 80, 120),
    either("height", 60, 700),
    either("count", undefined, 4),
  ).forEach((own) =>
    add({
      ...own,
      lines: ["x1", "inv"],
      pins,
      rails: ["vdd  vss"],
      e: {
        cell: "inv",
        pins: [
          ["vdd", "vdd"],
          ["vss", "vss"],
        ],
      },
    }),
  );
  return { parts: all, wires: [], dots: [], supplies: [], ports: [], labels: [], notes: [] };
}
const things = (drawing, by = Symbols) =>
  shown(by, drawing).things.map((one) => ({
    ...one,
    lines: Sketch.linesOf(inPage(one.node), one.at),
  }));

test("two parts that look alike have the same lines, and these are those of their nodes", () => {
  const drawing = everyPart();
  const looks = new Map();
  const all = things(drawing).filter(({ part }) => part !== undefined);
  assert.equal(all.length, drawing.parts.length);
  all.forEach(({ node, at, look, lines }, k) => {
    isLike(node, lines, at);
    const { name, ...own } = drawing.parts[k];
    const first = looks.get(look);
    if (first) {
      assert.deepEqual(
        lines,
        first.lines,
        `${JSON.stringify(own)}\nand\n${JSON.stringify(first.own)}`,
      );
    } else looks.set(look, { lines, own });
  });
  // (each stands there twice, with another name)
  assert.ok(looks.size >= 250 && looks.size <= all.length / 2, `${looks.size} of ${all.length}`);
});

test("the same in schematics that are copied from Virtuoso", needsTool, async (t) => {
  const { drawn, levelOf } = await copier(t, {
    changed: [
      ["mm8 outp clk", "mm8 outn clk"],
      ["\nmm9 ", "\nmm19 "],
    ],
  });
  // (with a pin on another net, and a device that the netlist does not have)
  const looks = new Map();
  for (const [at, cell] of [
    ["", "tb_comp"],
    ["xi0", "strongarm"],
    ["xi1<0>", "inv"],
  ]) {
    for (const { node, at: place, look, lines } of things(
      Copied.drawingOf(await drawn(at, cell), await levelOf(at)),
      Copied,
    )) {
      isLike(node, lines, place);
      if (look === undefined || look === "text") continue;
      const key = `${cell} ${look}`; // (each copy counts its symbols anew)
      if (looks.has(key)) assert.deepEqual(lines, looks.get(key), key);
      else looks.set(key, lines);
    }
  }
  assert.ok(looks.size > 15, `${looks.size}`);
});

test("from afar thousands of devices are a few paths, with the classes of what they stand for", () => {
  const { copy, level } = large(50);
  const copied = Copied.drawingOf(drawnFrom(copy, level), { ...LEVEL, ...level });
  for (const [drawing, by] of [
    [everyPart(), Symbols],
    [copied, Copied],
  ]) {
    const all = things(drawing, by).filter(({ look }) => look !== "text");
    const paths = Sketch.pathsOf(all.map(({ lines, at }) => [lines, at || [0, 0]]));
    assert.ok(all.length > 800 && paths.length < 40, `${all.length} things, ${paths.length} paths`);
    const classesOf = (node) => [
      node.attributes.get("class") || "",
      ...(node.tag === "g" ? classesOf(node.inside[0]) : []),
    ];
    const inner = (node) => (node.tag === "g" ? inner(node.inside[0]) : node);
    assert.deepEqual(
      new Set(paths.map((node) => classesOf(node).join("|"))),
      new Set(all.flatMap(({ lines }) => lines.map(({ classes }) => classes.join("|")))),
    );
    // all that is there has gone into them, each at its place
    const corners = (some) => some.reduce((sum, d) => sum + cornersOf(d).length, 0);
    const long = paths.map((node) => inner(node).attributes.get("d"));
    assert.equal(
      corners(long),
      corners(all.flatMap(({ lines }) => lines.map(({ steps }) => `M0 0${steps}`))),
    );
    const [first] = all;
    const line = first.lines.at(-1);
    const [x, y] = first.at;
    assert.ok(long.some((d) => d.includes(`M${x} ${y}${line.steps}`)));
    // what is filled lies behind the rest
    const depths = paths
      .map((node) => {
        const own = ` ${classesOf(node).at(-1)} `;
        return [" back ", " hit ", " box "].findIndex((cls) => own.includes(cls));
      })
      .map((k) => (k < 0 ? 3 : k));
    assert.deepEqual(depths, [...depths].sort());
  }
  // a line is found by its classes there, never by the tag of its node
  for (const { css } of [Symbols, Copied]) assert.doesNotMatch(css, /\b(circle|rect)\b/);
});

// ---------------------------------------------------------- what the page knows of a thing that is
// not there

const inside = (node, all = new Set()) => {
  all.add(node);
  if (node.inside) node.inside.forEach((one) => inside(one, all));
  return all;
};
const mirrors = {
  ...LEVEL,
  path: "x1",
  ports: [
    ["ref", "ref", "in"],
    ["vss", "vss", "supply"],
  ],
  count: 90,
  elements: Array.from({ length: 90 }, (_, k) => ({
    name: `m${k}`,
    kind: "mosfet",
    polarity: "n",
    model: "nch",
    pins: [
      ["d", k ? `i${k}` : "ref"],
      ["g", "ref"],
      ["s", "vss"],
      ["b", k % 9 ? "vss" : "well"],
    ],
    params: { w: 1e-6, l: 3e-8 },
  })),
};
test("the nets and the room of a thing are known before it is made", needsTool, async (t) => {
  const { drawn, levelOf } = await copier(t, { changed: [["mm8 outp clk", "mm8 outn clk"]] });
  const { copy, level } = large(10);
  const all = [
    [everyPart(), Symbols],
    [await Schematic.layout(structuredClone(mirrors), elk), Symbols],
    [Copied.drawingOf(drawnFrom(copy, level), { ...LEVEL, ...level }), Copied],
  ];
  for (const [at, cell] of [
    ["", "tb_comp"],
    ["xi0", "strongarm"],
    ["xi1<0>", "inv"],
  ]) {
    all.push(
      [await Schematic.layout(structuredClone(await levelOf(at)), elk), Symbols],
      [Copied.drawingOf(await drawn(at, cell), await levelOf(at)), Copied],
    );
  }
  for (const [drawing, by] of all) {
    const { nodes, things } = shown(by, drawing);
    const found = new Set();
    const netsOf = new Map(); // (the nets that each node lights up with)
    for (const [net, some] of nodes) {
      for (const node of some) netsOf.set(node, [...(netsOf.get(node) || []), net]);
    }
    for (const { node, rooms, look, nets, at } of things) {
      const own = `${look} at ${at}`;
      const isOfPart = look === "text" && !nets.length; // (a text of a high block goes with that)
      assert.ok(
        rooms.length && rooms.every((room) => room.length === 4 && room.every(Number.isFinite)),
        own,
      );
      for (const net of isOfPart ? [] : [...inside(node)].flatMap((one) => netsOf.get(one) || [])) {
        assert.ok(nets.includes(net), `${own}: ${net}`);
        found.add(net);
      }
      // its lines are where it says that it stands: so one can point at them, also when its node is
      // not there
      const lines = linesIn(node);
      const [a, , c] = [0, 1, 2].map((k) =>
        Math.min(...lines.map(({ box, corners }) => (box || boxOf(corners))[k])),
      );
      const [, b, , d] = [0, 1, 2, 3].map((k) =>
        Math.max(...lines.map(({ box, corners }) => (box || boxOf(corners))[k])),
      );
      const more = 3;
      if (lines.length) {
        assert.ok(
          rooms.some(
            ([x, y, u, v]) =>
              a <= Math.max(x, u) + more &&
              b >= Math.min(x, u) - more &&
              c <= Math.max(y, v) + more &&
              d >= Math.min(y, v) - more,
          ),
          `${own}: ${[a, c, b, d]} is not in ${rooms}`,
        );
      }
    }
    assert.deepEqual(
      [...nodes.keys()].filter((net) => !found.has(net)),
      [],
    );
    // a wire stands where its pieces are
    const ends = (all) => [...new Set(all.map(([x, y]) => `${x} ${y}`))].sort();
    for (const { d, pieces } of drawing.wires) {
      assert.deepEqual(
        ends(
          pieces.flatMap(([x, y, u, v]) => [
            [x, y],
            [u, v],
          ]),
        ),
        ends(cornersOf(d)),
      );
    }
  }
});
