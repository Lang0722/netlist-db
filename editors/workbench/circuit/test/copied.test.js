// The drawing of a schematic that is copied from Virtuoso (media/copied.js): figures, texts and
// pins in each way that a symbol can be turned, what the page finds in it, and what one is told of
// its differences. What is in a copy is in drawn.test.js.
const test = require("node:test");
const assert = require("node:assert/strict");
const { placed } = require("../copies");
const { drawnFrom } = require("../drawn");
const { toolsOf } = require("../picture");
const { copier, large, tool } = require("./desk");
const { shown } = require("./shown");

const { Copied, Schematic } = toolsOf();
const needsTool = { skip: !tool && "CIRCUIT_ENGINE is not set" };
const WAYS = ["R0", "R90", "R180", "R270", "MX", "MY", "MXR90", "MYR90"];
const near = (a, b, far = 0.02) => Math.abs(a - b) <= far;
const LEVEL = { path: "", ports: [], elements: [], globals: [], count: 0 };
const NONE = { missing: [], extra: [], wrong: [], values: [] };

// A copy by hand: 1 px of the drawing for 1 of its numbers, but there y goes up. `own`: what a
// symbol has, of which one stands at `at`
const copyOf = (own, orient = "R0", at = [0, 0]) => ({
  unit: 160,
  symbols: [
    {
      cell: "s",
      box: [
        [0, 0],
        [0, 0],
      ],
      body: undefined,
      pins: [],
      shapes: [],
      texts: [],
      ...own,
    },
  ],
  parts: [{ is: "mark", symbol: 0, label: "I1", at, orient, nets: [], values: [] }],
  wires: [],
  dots: [],
  labels: [],
  ports: [],
  notes: [],
  buses: {},
  differences: NONE,
});
const drawingOf = (...copy) => Copied.drawingOf(copyOf(...copy), LEVEL);
// The corners of a path in the drawing, and what of it goes round
function pointsOf(d) {
  const all = [];
  let [x, y] = [0, 0];
  for (const [, how, rest] of d.matchAll(/([MLHVAZ])([^MLHVAZ]*)/g)) {
    const n = rest.trim().split(/[ ,]+/).map(Number);
    if (how === "Z") continue;
    [x, y] = how === "H" ? [n[0], y] : how === "V" ? [x, n[0]] : n.slice(-2);
    all.push([x, y]);
  }
  return all;
}
// The nodes of a drawing with a class: `[text or path, the node]`
function nodesOf(node, cls, all = []) {
  if (!node.attributes) return all;
  if (
    String(node.attributes.get("class") || "")
      .split(" ")
      .includes(cls)
  ) {
    all.push(node);
  }
  node.inside.forEach((one) => nodesOf(one, cls, all));
  return all;
}
const textOf = (node) =>
  node.inside.map((one) => (typeof one === "string" ? one : textOf(one))).join("");

test("the lines, arrows and arcs of a symbol are where Virtuoso has them, however it is turned", () => {
  const line = [
    [0, 0],
    [30, 0],
    [30, 50],
  ];
  const arrow = [
    [30, 40],
    [36, 44],
    [36, 36],
  ];
  const rect = [
    [-20, -10],
    [60, 70],
  ];
  const shapes = [
    ["device", "drawing", "line", line],
    ["device", "drawing", "polygon", arrow],
    ["instance", "drawing", "rect", rect],
  ];
  for (const orient of WAYS) {
    const [mark] = drawingOf({ box: rect, shapes }, orient, [200, 100]).marks;
    const there = placed([200, 100], orient).point;
    const { figures } = mark.look;
    const own = (cls) =>
      pointsOf(figures.find((one) => one.class === cls).d).map(([x, y]) => [
        x + mark.x,
        y + mark.y,
      ]);
    const want = (points) => points.map(there).map(([x, y]) => [x, -y]);
    assert.deepEqual([own("wire"), own("arrow")], [want(line), want(arrow)], orient);
    assert.deepEqual(
      own("box").sort().map(String),
      want([
        [-20, -10],
        [-20, 70],
        [60, -10],
        [60, 70],
      ])
        .sort()
        .map(String),
      orient,
    );
    assert.deepEqual(
      figures.map((one) => one.class),
      ["box", "wire", "arrow"],
    ); // (what lies behind comes first)
  }
  // an arc goes against the clock from its start, and with it if the symbol is mirrored
  const arcOf = (
    start,
    stop,
    orient,
    box = [
      [0, 0],
      [20, 20],
    ],
  ) =>
    drawingOf({ box, shapes: [["device", "drawing", "arc", box, start, stop]] }, orient).marks[0]
      .look.figures[0].d;
  assert.deepEqual(
    ["R0", "MY", "R90"].map((orient) => arcOf(0, Math.PI / 2, orient)),
    ["M20 10A10 10 0 0 0 10 0", "M0 10A10 10 0 0 1 10 0", "M10 0A10 10 0 0 0 0 10"],
  );
  assert.deepEqual(
    [arcOf(Math.PI / 2, 2 * Math.PI, "R0"), arcOf(-Math.PI / 2, Math.PI / 2, "R0")],
    ["M10 0A10 10 0 1 0 20 10", "M10 20A10 10 0 0 0 10 0"],
  );
  // … also one of an ellipse, which lies when its symbol is turned
  const [[x, y]] = pointsOf(
    arcOf(Math.PI / 4, Math.PI, "R0", [
      [0, 0],
      [40, 20],
    ]),
  );
  assert.ok(
    near((x - 20) ** 2 / 400 + (y - 10) ** 2 / 100, 1) && near(x - 20, 10 - y),
    `${x} ${y}`,
  );
  assert.equal(
    arcOf(0, Math.PI, "R90", [
      [0, 0],
      [40, 20],
    ]),
    "M10 0A10 20 0 0 0 10 40",
  );
  // what is broken is left out, and a symbol without lines has its frame
  assert.deepEqual(
    [
      arcOf(0, 1, "R0", [
        [0, 0],
        [0, 20],
      ]),
      drawingOf({
        box: [
          [0, 0],
          [30, 20],
        ],
      }).marks[0].look.figures,
    ],
    ["M0 0H0V20H0Z", [{ d: "M0 0H30V20H0Z", class: "box" }]],
  );
});

test("a text of a symbol keeps its room when that is turned, and can always be read", () => {
  const [text, size] = ["in<3:0>", 12];
  const wide = Schematic.style.measure(text, size);
  for (const orient of WAYS) {
    for (const own of ["R0", "R90"]) {
      for (const justify of [
        "lowerLeft",
        "centerCenter",
        "upperRight",
        "lowerRight",
        "upperLeft",
        "centerLeft",
      ]) {
        const high = /^(lower|center|upper)/.exec(justify)[1];
        const side = /(Left|Center|Right)$/.exec(justify)[1];
        const x = { Left: 0, Center: -wide / 2, Right: -wide }[side];
        const y = { lower: 0, center: -size / 2, upper: -size }[high];
        const drawing = drawingOf(
          { texts: [{ is: "text", text, at: [0, 0], justify, orient: own, height: size / 160 }] },
          orient,
          [500, 300],
        );
        const what = `${justify} ${own} in ${orient}`;
        const corners = [
          [x, y],
          [x + wide, y + size],
        ]
          .map(placed([0, 0], own).point)
          .map(placed([500, 300], orient).point);
        const [[a, b], [c, d]] = [0, 1].map((k) => [
          Math.min(corners[0][k], corners[1][k]),
          Math.max(corners[0][k], corners[1][k]),
        ]);
        const { box } = drawing;
        const room = [box.x + 8, box.x + box.width - 8, -(box.y + box.height - 8), -(box.y + 8)];
        assert.ok(
          [a, b, c, d].every((want, k) =>
            near(room[k], want, high === "center" ? size / 18 : 0.05),
          ),
          `${what}: ${room} and not ${[a, b, c, d]}`,
        ); // (the middle is that of its large letters)
        // it goes from the left to the right, or upwards
        const [node] = nodesOf(Copied.draw(drawing).world, "cell");
        const turned = /rotate\((-?\d+)\)/.exec(node.attributes.get("transform") || "");
        assert.deepEqual(
          [turned ? turned[1] : "0", node.attributes.get("style")],
          [b - a > d - c ? "0" : "-90", "font-size: 12px"],
          what,
        );
      }
    }
  }
  // several lines, and what a designer has moved with spaces
  const { world } = Copied.draw(
    drawingOf({ texts: [{ is: "text", text: "a  b\n\nc", at: [0, 0], justify: "upperLeft" }] }),
  );
  const [node] = nodesOf(world, "cell");
  const [first, ...more] = node.inside;
  assert.deepEqual(
    [
      first,
      more.map((one) => [one.tag, one.attributes.get("y"), textOf(one)]),
      node.attributes.get("y"),
    ],
    ["a\u00a0\u00a0b", [["tspan", 33, "c"]], 8],
  );
});

test(
  "the devices, wires and pins of a schematic meet where they do in Virtuoso",
  needsTool,
  async (t) => {
    const { drawn, levelOf } = await copier(t);
    for (const [at, cell, parts, supplies] of [
      ["", "tb_comp", 9, 8],
      ["xi0", "strongarm", 9, 2],
      ["xi1<0>", "inv", 2, 2],
    ]) {
      const drawing = Copied.drawingOf(await drawn(at, cell), await levelOf(at));
      const { box } = drawing;
      const isIn = (x, y) =>
        x >= box.x && y >= box.y && x <= box.x + box.width && y <= box.y + box.height;
      assert.deepEqual(
        [cell, drawing.parts.length, drawing.supplies.length, drawing.wrongs, drawing.marks],
        [cell, parts, supplies, [], []],
      );
      const isOn = (net, x, y) =>
        drawing.wires.some(
          (wire) =>
            wire.net === net &&
            wire.pieces.some(
              ([a, b, c, d]) =>
                x >= Math.min(a, c) &&
                x <= Math.max(a, c) &&
                y >= Math.min(b, d) &&
                y <= Math.max(b, d),
            ),
        );
      for (const p of drawing.parts) {
        assert.ok(p.pins.length >= 2);
        for (const [pin, x, y, net] of p.pins) {
          assert.ok(
            isOn(net, p.x + x, p.y + y) && isIn(p.x + x, p.y + y),
            `${cell}: ${p.name}, pin ${pin} on ${net}`,
          );
        }
      }
      for (const dot of drawing.dots) {
        assert.ok(isOn(dot.net, dot.x, dot.y), `${cell}: the dot on ${dot.net}`);
      }
      // all that has a net is found by its name
      const { nodes, things } = shown(Copied, drawing);
      assert.ok(
        [...drawing.wires, ...drawing.labels, ...drawing.ports, ...drawing.supplies].every(
          ({ net }) => net && nodes.get(net).length,
        ),
        cell,
      );
      assert.ok(
        things.length >= drawing.parts.length + drawing.supplies.length + drawing.ports.length &&
          things.every(({ rooms, at }) =>
            (at
              ? [at]
              : rooms.flatMap(([x, y, u, v]) => [
                  [x, y],
                  [u, v],
                ])
            ).every(([x, y]) => isIn(x, y)),
          ),
        cell,
      );
    }
  },
);

test("a part of the drawing is what it is in the netlist", needsTool, async (t) => {
  const { drawn, levelOf } = await copier(t);
  const top = Copied.drawingOf(await drawn("", "tb_comp"), await levelOf(""));
  const find = (name) => top.parts.find((one) => one.name === name);
  // of an array one is drawn, and it stands for all
  const several = find("xi1<0>");
  assert.deepEqual(
    [
      several.label,
      several.count,
      several.kind,
      several.e.name,
      several.e.mosfets,
      several.pins.map(([pin, , , net]) => [pin, net]),
    ],
    [
      "I1<0:1>",
      2,
      "block",
      "I1<0:1>",
      4,
      [
        ["A", "net10,net11"],
        ["Y", "q<0:1>"],
      ],
    ],
  );
  assert.deepEqual(
    [
      [...top.drawnAs],
      [...top.buses.get("q<0:1>")],
      find("xi0").kind,
      find("c0").kind,
      find("c0").count,
    ],
    [[["xi1<1>", "xi1<0>"]], ["q<0>", "q<1>"], "block", "capacitor", undefined],
  );
  const { world } = Copied.draw(top);
  const blocks = nodesOf(world, "block").map(({ attributes }) => [
    attributes.get("data-name"),
    attributes.get("data-cell"),
  ]);
  assert.deepEqual(blocks, [
    ["xi0", "strongarm"],
    ["xi1<0>", "inv"],
  ]);
  // each device has its texts: the name in the schematic, and the values
  const inner = Copied.drawingOf(await drawn("xi0", "strongarm"), await levelOf("xi0"));
  const tail = nodesOf(Copied.draw(inner).world, "part").find(
    ({ attributes }) => attributes.get("data-name") === "mm7",
  );
  assert.deepEqual(
    [
      ["name", "size"].map((cls) => nodesOf(tail, cls).map(textOf)),
      inner.parts.find((one) => one.name === "mm7").polarity,
      inner.rails.get("vdd!"),
    ],
    [[["M7"], ["nch", "w=4u", "l=30n"]], "n", "p"],
  );
  // the pins of the cell have their names from the texts beside them, and these are not notes as
  // well
  assert.deepEqual(
    [inner.ports.map(({ name, net, says }) => [name, net, says.text]), inner.notes],
    [
      [
        ["CLK", "clk", "CLK"],
        ["INP", "inp", "INP"],
        ["INN", "inn", "INN"],
        ["OUTN", "outn", "OUTN"],
        ["OUTP", "outp", "OUTP"],
      ],
      [],
    ],
  );
});

test("what the designer has written and drawn beside it", needsTool, async (t) => {
  const { drawn, levelOf } = await copier(t);
  const copy = await drawn("xi1<0>", "inv");
  const level = await levelOf("xi1<0>");
  const drawing = Copied.drawingOf(copy, level);
  const { world, nodes } = shown(Copied, drawing);
  const [note] = nodesOf(world, "note");
  assert.deepEqual(
    [
      drawing.notes.map(({ text }) => text),
      textOf(note),
      drawing.figures.map((one) => one.class),
      [...nodes.keys()].sort(),
    ],
    [
      ["The output stage.\nBoth are of minimum length"],
      "The output stage.Both are of minimum length",
      ["wire of-text"],
      ["0", "a", "vdd!", "y"],
    ],
  );
  const {
    notes: [own],
    box,
  } = drawing;
  assert.ok(
    own.x >= box.x &&
      own.y >= box.y &&
      box.width > Schematic.style.measure("Both are of minimum length", own.size),
  );
  // the frame of a sheet is around all of it: it is drawn, but one looks at what is in it
  const [x, y] = [box.x - 300, box.y + box.height + 300];
  const frame = {
    cell: "Asize",
    box: [
      [0, 0],
      [2000, 2000],
    ],
    pins: [],
    shapes: [],
    texts: [],
  };
  const framed = Copied.drawingOf(
    {
      ...copy,
      symbols: [...copy.symbols, frame],
      parts: [
        ...copy.parts,
        {
          is: "mark",
          symbol: copy.symbols.length,
          label: "I9",
          at: [x, -y],
          orient: "R0",
          nets: [],
          values: [],
        },
      ],
    },
    level,
  );
  assert.deepEqual(
    [framed.box, framed.marks.length, nodesOf(Copied.draw(framed).world, "mark").length],
    [box, 1, 1],
  );
  // … unless there is nothing else, and a schematic without anything has room, too
  assert.deepEqual(
    [[], [frame]].map(
      (symbols) =>
        Copied.drawingOf(
          {
            ...copyOf({}),
            symbols,
            parts: symbols.map((_, symbol) => ({
              is: "mark",
              symbol,
              label: "I9",
              at: [0, 0],
              orient: "R0",
              nets: [],
              values: [],
            })),
          },
          LEVEL,
        ).box,
    ),
    [
      { x: -8, y: -8, width: 16, height: 16 },
      { x: -8, y: -2008, width: 2016, height: 2016 },
    ],
  );
});

test("wires: those of a net are one, wide ones are wide, and one that nobody knows is only drawn", () => {
  const wires = [
    [
      [
        [0, 0],
        [100, 0],
        [100, 50],
      ],
      "a",
      false,
    ],
    [
      [
        [100, 50],
        [140, 90],
      ],
      "a",
      false,
    ],
    [
      [
        [0, 20],
        [60, 20],
      ],
      "d<0:1>",
      true,
    ],
    [
      [
        [0, 40],
        [60, 40],
      ],
      null,
      false,
    ],
    [
      [
        [5, 5],
        [5, 5],
      ],
      "b",
      false,
    ],
  ];
  const drawing = Copied.drawingOf(
    {
      ...copyOf({}),
      parts: [],
      wires,
      dots: [
        [
          [
            [97, 47],
            [103, 53],
          ],
          "a",
        ],
      ],
      buses: { "d<0:1>": ["d<0>", "d<1>"] },
    },
    LEVEL,
  );
  const { world, nodes } = shown(Copied, drawing);
  assert.deepEqual(drawing.wires, [
    {
      net: "a",
      isBus: false,
      d: "M0 0H100V-50M100 -50L140 -90",
      pieces: [
        [0, 0, 100, 0],
        [100, 0, 100, -50],
        [100, -50, 140, -90],
      ],
    },
    { net: "d<0:1>", isBus: true, d: "M0 -20H60", pieces: [[0, -20, 60, -20]] },
    { net: null, isBus: false, d: "M0 -40H60", pieces: [[0, -40, 60, -40]] },
  ]);
  assert.deepEqual(
    [
      nodesOf(world, "wire").map(({ attributes }) => [
        attributes.get("class"),
        attributes.get("data-net"),
      ]),
      [...nodes].map(([net, own]) => [net, own.length]),
      drawing.dots,
    ],
    [
      [
        ["wire", "a"],
        ["wire bus", "d<0:1>"],
        ["wire", undefined],
      ],
      [
        ["a", 2],
        ["d<0:1>", 1],
      ],
      [{ net: "a", x: 100, y: -50 }],
    ],
  );
});

test("where the netlist and the schematic are not the same", needsTool, async (t) => {
  const { drawn, levelOf } = await copier(t, {
    changed: [
      ["w=600e-9", "w=800e-9"],
      ["mm8 outp clk", "mm8 outn clk"],
      ["\nmm9 ", "\nmm19 "],
    ],
  });
  const copy = await drawn("xi0", "strongarm");
  const drawing = Copied.drawingOf(copy, await levelOf("xi0"));
  const { world, nodes } = shown(Copied, drawing);
  const about = { isNewer: true, isEdited: false, isCurrent: true };
  // at the pin stands the net of the netlist, as that is what is simulated. The device that it does
  // not have is dim
  const [other] = nodesOf(world, "other");
  const [{ x, y, net, here }] = drawing.wrongs;
  const eighth = drawing.parts.find((one) => one.name === "mm8");
  const [, u, v] = eighth.pins.find(([pin]) => pin === "D");
  assert.deepEqual(
    [
      net,
      here,
      x,
      y,
      nodes.get("outn").includes(other),
      nodesOf(other, "ring").length,
      textOf(other),
    ],
    [
      "outn",
      "outp",
      eighth.x + u,
      eighth.y + v,
      true,
      1,
      "outnIn the netlist this pin is on outn. In the schematic it is on outp",
    ],
  );
  assert.deepEqual(
    [
      drawing.marks.map((one) => [one.label, one.isApart]),
      nodesOf(world, "apart").map((node) => textOf(node.inside.at(-1))),
      drawing.parts
        .map(({ name, label, isAdded }) => [name, label, isAdded])
        .filter(([, , isAdded]) => isAdded),
      drawing.parts.length,
    ],
    [
      [["M9", true]],
      ["M9 is in the schematic, but not in this netlist"],
      [["mm19", "M19", true]],
      9,
    ],
  );
  assert.deepEqual(Copied.doubtsOf({ ...copy, ...about }), [
    [
      "1 pin on another net",
      [["mm8, pin d: on outn in the netlist, on outp in the schematic", "mm8"]],
    ],
    ["1 element only in the netlist", [["mm19", "mm19"]]],
    ["1 element only in the schematic", "M9 is dim in the drawing."],
    [
      "The schematic is newer",
      "It was saved after this netlist was written: that can be why. Write the netlist again, so that both are the same. What was changed only in the netlist is not in the new one: update the schematic first.",
    ],
  ]);
  const pair = await drawn("xi1<0>", "inv");
  assert.deepEqual(
    Copied.doubtsOf({
      ...pair,
      ...about,
      isNewer: false,
      isCurrent: false,
      fault: ["Virtuoso is not connected", "Start it."],
    }),
    [
      [
        "1 value not as in the schematic",
        [["mm1: w is 800n in the netlist, and is drawn so. In the schematic it is 600n", "mm1"]],
      ],
      [
        "It was not checked",
        "It was changed in Virtuoso after the last “Check and Save”, so a wire can be on another net than it says.",
      ],
      [
        "It can be another one by now",
        "Virtuoso was asked whether it is still the same. Virtuoso is not connected.",
      ],
    ],
  );
  assert.deepEqual(
    Copied.doubtsOf({ differences: NONE, isNewer: true, isEdited: true, isCurrent: false }),
    [],
  ); // (a newer one that is the same is no matter)
});

const NEW = [
  "\nmm7 ",
  "\nmm20 net1 clk gnd! gnd! nch w=2e-6 l=30e-9 m=1\nc20 outp gnd! 5e-15\nmm7 ",
];
const LESS = ["\nmm9 outn clk vdd! vdd! pch l=30e-9 w=1e-6 m=1", ""];
test(
  "what only the netlist has is drawn as its like, or as in the other drawings",
  needsTool,
  async (t) => {
    const { drawn, levelOf } = await copier(t, { changed: [NEW] });
    const drawing = Copied.drawingOf(await drawn("xi0", "strongarm"), await levelOf("xi0"));
    const [like, own] = ["mm20", "c20"].map((name) =>
      drawing.parts.find((one) => one.name === name),
    );
    assert.deepEqual(
      [
        like.label,
        like.kind,
        like.isAdded,
        like.texts.filter(({ is }) => is === "name" || is === "value").map(({ text }) => text),
        like.look === drawing.parts.find(({ name }) => name === "mm7").look,
      ],
      ["M20", "mosfet", true, ["M20", "nch", "w=2u", "l=30n"], true],
    );
    assert.deepEqual(
      [own.label, own.kind, own.isOwn, own.isAdded, own.lines, own.e.name],
      ["C20", "capacitor", true, true, ["C20", "5f"], "c20"],
    );
    // both can be found, by their names and by their nets, and their wires are dashed
    const { world, nodes } = shown(Copied, drawing, {
      values: new Map([
        ["c20", "1nA"],
        ["mm20", "12uA"],
      ]),
      volts: new Map(),
    });
    const nodeOf = (name) =>
      nodesOf(world, "part").find(({ attributes }) => attributes.get("data-name") === name);
    assert.deepEqual(
      [
        nodesOf(nodeOf("c20"), "name").map(textOf),
        nodesOf(nodeOf("c20"), "value").map(textOf),
        nodesOf(nodeOf("mm20"), "value").map(textOf),
      ],
      [["C20"], ["1nA"], ["12uA"]],
    );
    assert.deepEqual(
      nodesOf(world, "added").map(({ attributes }) => [
        attributes.get("class"),
        attributes.get("data-net"),
      ]),
      [
        ["wire added", "outp"],
        ["wire added", "0"],
        ["wire added", "net1"],
        ["wire added", "clk"],
      ],
    );
    for (const [one, spots] of [
      [own, 2],
      [like, 4],
    ]) {
      const on = one.pins.filter(([, x, y, net]) =>
        drawing.wires.some(
          (wire) =>
            wire.isAdded &&
            wire.net === net &&
            wire.pieces.some(([a, b]) => near(a, one.x + x) && near(b, one.y + y)),
        ),
      );
      assert.equal(on.length, spots, one.name);
      assert.ok(one.x > drawing.box.x && one.y > drawing.box.y && nodes.get("net1").length > 3);
    }
    // a pin for which there is no room has a ring, and the name of its net
    const [ring] = nodesOf(
      Copied.draw(
        Copied.drawingOf(
          { ...copyOf({}), parts: [], open: [{ at: [10, 20], net: "d<1:0>", isLeft: true }] },
          LEVEL,
        ),
      ).world,
      "end",
    );
    assert.deepEqual(
      [
        ring.attributes.get("transform"),
        textOf(ring),
        nodesOf(ring, "net")[0].attributes.get("text-anchor"),
      ],
      ["translate(10,-20)", "d<1:0>This pin is on d<1:0>", "end"],
    );
  },
);

test(
  "two versions in one schematic: when both are drawn so, and what has to be told of it then",
  needsTool,
  async (t) => {
    const { compared } = await copier(t, {
      changed: [
        NEW,
        LESS,
        ["mm8 outp clk", "mm8 net1 clk"],
        ["nch l=60e-9 w=6e-6 m=1", "nch l=60e-9 w=9e-6 m=1"],
        ["w=600e-9", "w=800e-9"],
      ],
    });
    const { change, now, before, level, old } = await compared("xi0", "strongarm");
    const about = { isCurrent: true };
    const few = (n, is) => ({
      rows: Array.from({ length: n }, (_, k) => ({ element: `m${k}`, is })),
    });
    assert.deepEqual(
      [
        Copied.isFor(undefined),
        Copied.isFor(change),
        Copied.isFor(few(40, "new")),
        Copied.isFor(few(41, "gone")),
        Copied.isFor(few(900, "changed")),
      ],
      [true, true, true, false, true],
    );
    assert.deepEqual(
      [
        Copied.rowsOf(undefined),
        Copied.rowsOf({
          rows: [
            { element: "m1", is: "changed", values: [] },
            { element: "m2", was: "m3", is: "changed", values: [] },
            { element: "m4", is: "gone", about: "" },
          ],
        }),
      ],
      [
        [],
        [
          { element: "m2", was: "m3", is: "changed" },
          { element: "m4", was: undefined, is: "gone" },
        ],
      ],
    );
    // the marks say all of it, so there is no more to tell, but it is the other version
    assert.deepEqual(
      [
        Copied.doubtsOf({ ...now, ...about }, change),
        Copied.differencesOf(now, change).isOther,
        Copied.doubtsOf({ ...before, ...about }, change, true),
        Copied.differencesOf(before, change, true).isOther,
      ],
      [[], true, [], false],
    );
    assert.equal(Copied.doubtsOf({ ...now, ...about }).length, 4); // (without a comparison)
    // … and what has nothing to do with the change is told
    const more = {
      ...now,
      differences: {
        ...now.differences,
        missing: [...now.differences.missing, "mm77"],
        values: [...now.differences.values, { name: "mm1", field: "w", here: "1u", now: "2u" }],
      },
    };
    assert.deepEqual(
      Copied.doubtsOf({ ...more, ...about }, change).map(([title, , note]) => [title, note]),
      [
        ["1 element only in the netlist", "At most 40 of them get a place in this drawing."],
        ["1 value not as in the schematic", undefined],
      ],
    );
    // (one name can be another device in each of them. What both have, and the schematic does not,
    // is not of the change)
    const both = (missing) => ({ differences: { missing, extra: [], wrong: [], values: [] } });
    const renamed = {
      rows: [
        { element: "mm20", is: "new" },
        { element: "mm21", was: "mm20", is: "renamed" },
      ],
    };
    assert.deepEqual(
      [
        Copied.differencesOf(both(["mm20"]), renamed, true),
        Copied.differencesOf(both(["mm20", "mm21"]), renamed, false),
      ].map(({ missing, isOther }) => [missing, isOther]),
      [
        [["mm20"], false],
        [["mm21"], true],
      ],
    );
    // all that is in both stands in the same place
    const [a, b] = [Copied.drawingOf(now, level), Copied.drawingOf(before, old)];
    const there = new Map(b.parts.map((p) => [p.name, p]));
    assert.ok(
      b.parts.length === 9 &&
        a.parts.every(
          (p) => p.isAdded || (p.x === there.get(p.name).x && p.y === there.get(p.name).y),
        ),
    );
    assert.deepEqual(
      a.marks.map(({ label, gone }) => [label, gone]),
      [["M9", ["mm9"]]],
    );
  },
);

test("the operating point in a copied schematic", needsTool, async (t) => {
  const { drawn, levelOf } = await copier(t);
  const [top, inner] = [
    Copied.drawingOf(await drawn("", "tb_comp"), await levelOf("")),
    Copied.drawingOf(await drawn("xi0", "strongarm"), await levelOf("xi0")),
  ];
  const point = {
    values: new Map([
      ["xi0", "supply 250uA"],
      ["xi1<0>", "supply 9uA"],
      ["mm7", "12uA"],
      ["c0", "0A"],
    ]),
    volts: new Map([
      ["net1", "52mV"],
      ["clk", "900mV"],
      ["vdd!", "900mV"],
      ["0", "0V"],
      ["q<0>", "1mV"],
    ]),
  };
  // below the texts of a device; at a block above its name, as below it is its frame
  for (const [drawing, name, side] of [
    [inner, "mm7", 1],
    [top, "c0", 1],
    [top, "xi0", -1],
    [top, "xi1<0>", -1],
  ]) {
    const { x, y, look, texts } = drawing.parts.find((one) => one.name === name);
    const node = nodesOf(Copied.draw(drawing, point).world, "part").find(
      ({ attributes }) => attributes.get("data-name") === name,
    );
    const [value] = nodesOf(node, "value");
    const own = nodesOf(node, "name")[0].attributes;
    assert.equal(textOf(value), point.values.get(name));
    assert.ok(side * (value.attributes.get("y") - own.get("y")) > 9, name);
    assert.ok(
      side > 0 || value.attributes.get("y") <= -10,
      `${name}: above the frame (${x} ${y} ${look.height} ${texts.length})`,
    );
  }
  // each voltage stands beside the name of its net, and once at the wire of one without a name. A
  // bus has none, and that of the ground is known
  const volts = nodesOf(Copied.draw(inner, point).world, "volt")
    .map(textOf)
    .map((text) => text.trim())
    .sort();
  const named = [...inner.labels, ...inner.ports].filter(({ net }) => net === "clk").length;
  assert.deepEqual(
    volts,
    [
      ...Array(
        named +
          inner.supplies.filter(({ net }) => net === "vdd!").length +
          inner.labels.filter(({ net }) => net === "vdd!").length,
      ).fill("900mV"),
      "52mV",
      ...Array(inner.labels.filter(({ net }) => net === "0").length).fill("0V"),
    ].sort(),
  );
  assert.deepEqual(
    nodesOf(Copied.draw(top, point).world, "net")
      .map(textOf)
      .filter((text) => /^q/.test(text))
      .sort(),
    ["q<0:1>", "q<0>\u00a01mV", "q<1>"],
  );
});

test("a copied schematic with thousands of devices and a block with thousands of pins", () => {
  const { copy, level } = large(100);
  const drawn = drawnFrom(copy, level);
  const start = performance.now();
  const drawing = Copied.drawingOf(drawn, { ...LEVEL, ...level });
  const { nodes, things } = shown(Copied, drawing);
  const took = performance.now() - start;
  assert.deepEqual(
    [
      drawing.parts.length,
      drawing.wires.length,
      nodes.get("n7").length,
      drawing.parts.at(-1).pins.length,
    ],
    [4001, 2000, 2, 2000],
  );
  assert.ok(things.length >= 8000 && took < 1500, `it took ${took.toFixed()} ms`);
  // (each symbol is worked out once)
  assert.equal(new Set(drawing.parts.map(({ look }) => look)).size, 2);
});
