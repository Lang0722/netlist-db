// A schematic copied from Virtuoso: what is in the copy and how it is kept (copies.js), and what in
// it is what in the netlist (drawn.js). How it is made is in virtuoso.test.js, and how it is drawn
// in copied.test.js.
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { Copies, lookOf, placed } = require("../copies");
const { drawnFrom, textIn, Values } = require("../drawn");
const { copier, large, tool } = require("./desk");

const byLabel = ({ parts }) => new Map(parts.map((one) => [one.label, one]));
const pinsOf = ({ symbols }, { symbol, nets }) =>
  Object.fromEntries(symbols[symbol].pins.map(([pin], k) => [pin, nets[k]]));

test("how a symbol is turned before it goes to its place", () => {
  const all = Object.fromEntries(
    ["R0", "R90", "R180", "R270", "MX", "MY", "MXR90", "MYR90"].map((orient) => [
      orient,
      placed([100, 200], orient).point([30, 10]),
    ]),
  );
  assert.deepEqual(all, {
    R0: [130, 210],
    R90: [90, 230],
    R180: [70, 190],
    R270: [110, 170],
    MX: [130, 190],
    MY: [70, 210],
    MXR90: [110, 230],
    MYR90: [90, 170],
  });
  assert.deepEqual(
    placed([0, 0], "R90").box([
      [0, -40],
      [40, 40],
    ]),
    [
      [-40, 0],
      [40, 40],
    ],
  );
});

test(
  "a schematic is what the netlist says of it: devices, blocks in arrays, buses and supplies",
  { skip: !tool && "CIRCUIT_ENGINE is not set" },
  async (t) => {
    const { drawn } = await copier(t);
    const top = await drawn("", "tb_comp");
    const all = byLabel(top);
    const several = all.get("I1<0:1>");
    assert.deepEqual(
      [top.lib, top.cell, top.unit, top.isEdited, top.differences],
      ["comp_lib", "tb_comp", 160, false, { missing: [], extra: [], values: [], wrong: [] }],
    );
    assert.deepEqual(
      [several.is, several.name, several.elements, several.count, pinsOf(top, several)],
      ["part", "xi1<0>", ["xi1<0>", "xi1<1>"], 2, { A: "net10,net11", Y: "q<0:1>" }],
    );
    assert.deepEqual(
      [
        top.buses,
        top.labels.filter(([text]) => /^q/.test(text)).map(([text, , , , , net]) => [text, net]),
      ],
      [
        { "net10,net11": ["net10", "net11"], "q<0:1>": ["q<0>", "q<1>"] },
        [
          ["q<0:1>", "q<0:1>"],
          ["q<0>", "q<0>"],
          ["q<1>", "q<1>"],
        ],
      ],
    );
    assert.ok(
      top.wires.some(([, net]) => net === "q<0:1>") &&
        top.wires.every(([, net]) => typeof net === "string"),
    );
    // a symbol that names a net is not a device: its wire has the name that the netlist has for it
    assert.deepEqual(
      [
        ...new Set(
          top.parts
            .filter(({ is }) => is === "supply")
            .map((one) => [top.symbols[one.symbol].cell, ...one.nets].join(": ")),
        ),
      ],
      ["vdd: vdd!", "gnd: 0"],
    );
    // the texts of a device: its name, its values, and the names of its nets, at the places that
    // the symbol has for them
    const inner = await drawn("xi0", "strongarm");
    const tail = byLabel(inner).get("M7");
    const { texts } = inner.symbols[tail.symbol];
    assert.deepEqual(
      [
        texts.map(({ is, pin }) => (is === "term" ? inner.symbols[tail.symbol].pins[pin][0] : is)),
        tail.values,
        tail.at,
        tail.orient,
      ],
      [
        ["name", "value", "value", "value", "D", "G", "S", "B"],
        ["nch", "w=4u", "l=30n"],
        [380, 0],
        "R0",
      ],
    );
    assert.deepEqual(pinsOf(inner, tail), { D: "net1", G: "clk", S: "0", B: "0" });
    // the pins of the cell, with the symbols that stand for them, and their names, which are texts
    // beside them
    assert.deepEqual(
      inner.ports.map(({ name, net, figures }) => [name, net, inner.symbols[figures[0][0]].cell]),
      [
        ["CLK", "clk", "ipin"],
        ["INP", "inp", "ipin"],
        ["INN", "inn", "ipin"],
        ["OUTN", "outn", "opin"],
        ["OUTP", "outp", "opin"],
      ],
    );
    // what the designer has written beside it
    const { notes } = await drawn("xi1<0>", "inv");
    assert.deepEqual(
      notes
        .filter(([[, , type]]) => /label|textDisplay/.test(type))
        .map(([[layer, , , text], net]) => [layer, text, net]),
      [
        ["pin", "A", "a"],
        ["pin", "Y", "y"],
        ["text", "The output stage.\nBoth are of minimum length", null],
      ],
    );
  },
);

test(
  "what the netlist has in another way than the schematic",
  { skip: !tool && "CIRCUIT_ENGINE is not set" },
  async (t) => {
    const { drawn, v } = await copier(t, {
      changed: [
        ["w=600e-9", "w=800e-9"],
        ["mm8 outp clk", "mm8 outn clk"],
        ["\nmm9 ", "\nmm19 "],
      ],
    });
    const inner = await drawn("xi0", "strongarm");
    const wrong = inner.parts.findIndex(({ label }) => label === "M8");
    const gone = byLabel(inner).get("M9");
    assert.deepEqual(inner.differences, {
      missing: ["mm19"],
      extra: ["M9"],
      values: [],
      wrong: [{ part: wrong, at: 2, name: "mm8", pin: "d", net: "outn", here: "outp" }],
    });
    assert.deepEqual(
      [gone.is, gone.elements, gone.values[1], pinsOf(inner, gone).G],
      ["apart", undefined, "w=1u", "clk"],
    ); // (its values are those of the schematic)
    // the value of the netlist is shown, as that is simulated
    const pair = await drawn("xi1<0>", "inv");
    assert.deepEqual(
      [pair.differences.values, byLabel(pair).get("M1").values],
      [[{ name: "mm1", field: "w", here: "600n", now: "800n" }], ["pch", "w=800n", "l=30n"]],
    );
    assert.equal(v.windows.length, 0);
  },
);

// Where a device stands that is not turned, and the boxes that it takes: [[x0, y0], [x1, y1]]
const roomOf = ({ symbols, unit }, { at: [x, y], symbol, own }) =>
  (own
    ? [
        [own.hit.x, -own.hit.y - own.hit.height],
        [own.hit.x + own.hit.width, -own.hit.y],
      ].map(([a, b]) => [(a * unit) / 160, (b * unit) / 160])
    : symbols[symbol].box
  ).map(([a, b]) => [a + x, b + y]);
const isOver = ([[a, b], [c, d]], [[x, y], [u, v]]) => a < u && c > x && b < v && d > y;
const FRESH = ["\nmm7 ", "\nmm20 net1 clk 0 0 nch w=2e-6 l=30e-9 m=1\nc20 outp 0 5e-15\nmm7 "];

test(
  "what only the netlist has stands beside what it is connected with, with the names of its nets",
  { skip: !tool && "CIRCUIT_ENGINE is not set" },
  async (t) => {
    const { drawn, levelOf } = await copier(t, { changed: [FRESH] });
    const inner = await drawn("xi0", "strongarm");
    const all = byLabel(inner);
    const [tail, fresh, cap] = ["M7", "M20", "C20"].map((name) => all.get(name));
    // one that is made like another one has its symbol, with its own values. The name is as the
    // schematic has names
    assert.deepEqual(
      [
        fresh.is,
        fresh.isAdded,
        fresh.name,
        fresh.elements,
        fresh.symbol,
        fresh.orient,
        fresh.values,
        pinsOf(inner, fresh),
      ],
      [
        "part",
        true,
        "mm20",
        ["mm20"],
        tail.symbol,
        "R0",
        ["nch", "w=2u", "l=30n"],
        { D: "net1", G: "clk", S: "0", B: "0" },
      ],
    );
    assert.deepEqual(
      [tail.isAdded, tail.at, tail.values, inner.differences],
      [
        undefined,
        [380, 0],
        ["nch", "w=4u", "l=30n"],
        { missing: ["c20", "mm20"], extra: [], values: [], wrong: [] },
      ],
    );
    // of another one the schematic has no symbol: then it is the one of this program
    assert.deepEqual(
      [cap.symbol, cap.own.kind, cap.own.pins.map(([, , , net]) => net), cap.nets, cap.values],
      [undefined, "capacitor", ["outp", "0"], ["outp", "0"], undefined],
    );
    // each has a place of its own on the grid, not far from its neighbour, and nothing is there
    // already
    const rooms = inner.parts
      .filter(({ symbol, own }) => symbol !== undefined || own)
      .map((one) => [one, roomOf(inner, one)]);
    for (const one of [fresh, cap]) {
      assert.ok(
        one.at.every((v) => v % 20 === 0),
        `${one.at}`,
      );
      assert.deepEqual(
        rooms
          .filter(
            ([other, room]) =>
              other !== one && other.nets.length > 1 && isOver(room, roomOf(inner, one)),
          )
          .map(([other]) => other.label),
        [],
        one.label,
      );
    }
    assert.ok(Math.hypot(fresh.at[0] - tail.at[0], fresh.at[1] - tail.at[1]) < 400, `${fresh.at}`);
    // at each pin is a short wire, and its name is as the schematic has it
    const stubs = inner.wires.filter(([, , , isAdded]) => isAdded).map(([, net]) => net);
    const words = inner.labels.slice(-stubs.length).map(([text, , , , , net]) => [text, net]);
    assert.deepEqual(
      [stubs, words, inner.open],
      [
        ["outp", "0", "net1", "clk", "0", "0"],
        [
          ["OUTP", "outp"],
          ["gnd!", "0"],
          ["net1", "net1"],
          ["CLK", "clk"],
          ["gnd!", "0"],
          ["gnd!", "0"],
        ],
        [],
      ],
    );
    // (the schematic is the same with it and without it)
    const { at, ...is } = byLabel(await drawn("xi0", "strongarm")).get("M20");
    assert.deepEqual([at, is], [fresh.at, (({ at: _, ...one }) => one)(fresh)]);
    assert.equal(
      (await levelOf("xi0")).elements.length,
      inner.parts.filter(({ is }) => is === "part").length,
    );
  },
);

test(
  "two versions of the netlist are both drawn as the designer has arranged them",
  { skip: !tool && "CIRCUIT_ENGINE is not set" },
  async (t) => {
    const { compared } = await copier(t, {
      changed: [
        FRESH,
        ["nch l=60e-9 w=6e-6 m=1", "nch l=60e-9 w=9e-6 m=1"],
        ["mm8 outp clk", "mm8 net1 clk"],
        ["\nmm9 outn clk vdd! vdd! pch l=30e-9 w=1e-6 m=1", ""],
      ],
    });
    const { change, now, before } = await compared("xi0", "strongarm");
    assert.deepEqual(change.rows.map(({ element, is }) => `${element} ${is}`).sort(), [
      "c20 new",
      "mm0 changed",
      "mm20 new",
      "mm8 changed",
      "mm9 gone",
    ]);
    const placesOf = ({ parts }) =>
      new Map(parts.map(({ label, at, orient }) => [label, `${at} ${orient}`]));
    const [here, there] = [placesOf(now), placesOf(before)];
    assert.deepEqual(
      [
        [...here].filter(([label, at]) => there.get(label) !== at).map(([label]) => label),
        [...there.keys()].filter((label) => !here.has(label)),
      ],
      [["C20", "M20"], []],
    );
    // what is gone still stands there, and is known by the name that it had
    const [lost, kept] = [now, before].map((one) => byLabel(one).get("M9"));
    assert.deepEqual(
      [
        [lost.is, lost.gone, lost.elements],
        [kept.is, kept.gone, kept.elements],
      ],
      [
        ["apart", ["mm9"], undefined],
        ["part", undefined, ["mm9"]],
      ],
    );
    assert.deepEqual(
      [
        now.differences.missing,
        now.differences.extra,
        now.differences.wrong.map(({ name, net, here }) => [name, net, here]),
      ],
      [["c20", "mm20"], ["M9"], [["mm8", "net1", "outp"]]],
    );
    assert.deepEqual(before.differences, { missing: [], extra: [], values: [], wrong: [] });
  },
);

test(
  "a schematic that is of the later version, and devices that have another name now",
  { skip: !tool && "CIRCUIT_ENGINE is not set" },
  async (t) => {
    // `is`: the name of each device in the netlist → the one of its symbol
    const { copy, levelOf } = await copier(t);
    const there = await copy("strongarm");
    const level = await levelOf("xi0");
    const named = (names) => ({
      ...level,
      elements: level.elements
        .filter(({ name }) => names[name] !== "")
        .map((one) => ({ ...one, name: names[one.name] || one.name })),
    });
    const of = (names, rows, isBefore) => {
      const { parts, differences } = drawnFrom(there, named(names), { rows, isBefore });
      const place = new Map(
        level.elements.map(({ name }) => [
          String(there.content.devices.find((one) => `m${one.name}`.toLowerCase() === name).at),
          name,
        ]),
      );
      return {
        is: Object.fromEntries(
          parts
            .filter(({ is }) => is === "part")
            .map((one) => [one.name, place.get(String(one.at))])
            .filter(([a, b]) => a !== b),
        ),
        labels: parts
          .filter(({ is }) => is === "part")
          .map(({ label }) => label)
          .sort()
          .join(" "),
        gone: parts.flatMap((one) => (one.gone ? [[one.label, ...one.gone]] : [])),
        differences,
      };
    };
    const ALL = "M0 M1 M2 M3 M4 M5 M7 M8 M9";
    const none = { missing: [], extra: [], values: [], wrong: [] };
    // M9 is gone, and mm8 is mm9 now: the schematic still has the old names
    const rows = [
      { element: "mm9", is: "gone" },
      { element: "mm9", was: "mm8", is: "renamed" },
    ];
    assert.deepEqual(of({ mm9: "", mm8: "mm9" }, rows, false), {
      is: { mm9: "mm8" },
      labels: "M0 M1 M2 M3 M4 M5 M7 M9",
      gone: [["M9", "mm9"]],
      differences: { ...none, extra: ["M9"] },
    });
    // the version before that, which is the one of the schematic
    assert.deepEqual(of({}, rows, true), { is: {}, labels: ALL, gone: [], differences: none });
    // two have exchanged their names: that cannot be seen from them, so each is taken by the one
    // that it has now
    assert.deepEqual(
      of(
        { mm4: "mm5", mm5: "mm4" },
        [
          { element: "mm5", was: "mm4", is: "renamed" },
          { element: "mm4", was: "mm5", is: "renamed" },
        ],
        false,
      ).is,
      {},
    );
    // the schematic has the new one already, and the netlist before does not
    const later = of({ mm9: "" }, [{ element: "mm9", is: "new" }], true);
    assert.deepEqual(
      [later.gone, later.differences.extra, later.differences.missing],
      [[["M9", "mm9"]], ["M9"], []],
    );
  },
);

test("new devices of other kinds: another model, a block, pins of a bus, and a place for some of many", () => {
  const { copy, level } = large(3);
  const {
    elements: [one],
  } = level;
  const fresh = (name, more) => ({
    ...one,
    name,
    pins: [
      ["d", "n1"],
      ["g", "n2"],
      ["s", "vss"],
      ["b", "vss"],
    ],
    ...more,
  });
  const of = (more, versions) =>
    drawnFrom(copy, { ...level, elements: [...level.elements, ...more] }, versions);
  const added = ({ parts }) => parts.filter(({ isAdded }) => isAdded);
  // the symbol of another model of its kind, but with its own name
  const other = of([
    fresh("mm900", { model: "nch_lvt", params: { w: "3e-06" }, given: { w: "3e-06" } }),
  ]);
  const [lvt] = added(other);
  assert.deepEqual(
    [lvt.symbol, other.symbols[lvt.symbol].cell, other.symbols.length, lvt.label, lvt.values],
    [2, "nch_lvt", 3, "M900", ["w=3u"]],
  );
  // a block that the schematic does not have: a box of this program, and the pins of a bus are one.
  // There no wire with a name can begin
  const block = {
    name: "xi900",
    kind: "instance",
    cell: "dec",
    model: "dec",
    pins: [
      ["a<1>", "d<1>"],
      ["a<0>", "d<0>"],
      ["en", "n3"],
      ["vss", "vss"],
    ],
    params: {},
    given: {},
  };
  const boxed = of([block]);
  const [box] = added(boxed);
  const [bus] = Object.keys(boxed.buses);
  assert.deepEqual(
    [
      box.label,
      box.own.kind,
      box.own.pins.length,
      box.nets.includes(bus),
      [...boxed.buses[bus]].sort(),
    ],
    ["I900", "block", box.nets.length, true, ["d<0>", "d<1>"]],
  );
  // (each of its pins has one or the other)
  const wired = boxed.wires.filter(([, , , isAdded]) => isAdded);
  assert.deepEqual(
    [...wired.map(([, net]) => net), ...boxed.open.map(({ net }) => net)].sort(),
    box.nets.filter((net) => net !== null).sort(),
  );
  assert.ok(wired.every(([, net, isWide]) => isWide === (net === bus)));
  // at most 40 get one: first those that the version before does not have
  const many = Array.from({ length: 60 }, (_, k) => fresh(`mm${1000 + k}`));
  const rows = many.slice(45).map(({ name }) => ({ element: name, is: "new" }));
  const some = added(of(many, { rows, isBefore: false })).map(({ name }) => +name.slice(2));
  assert.deepEqual(
    [
      some.length,
      some.filter((k) => k >= 1045).length,
      added(of(many))
        .map(({ name }) => +name.slice(2))
        .join(),
    ],
    [40, 15, Array.from({ length: 40 }, (_, k) => 1000 + k).join()],
  );
  // … and no two of them are in the same place
  const all = of(many);
  const rooms = added(all).map((one) => roomOf(all, one));
  assert.ok(rooms.every((room, k) => !rooms.some((next, n) => n !== k && isOver(room, next))));
});

test("the texts of a symbol, as Virtuoso would work them out for a device", () => {
  const symbol = {
    lib: "tech",
    cell: "nch",
    view: "symbol",
    words: [
      ["model", true, "nch"],
      ["w", false, "200n"],
      ["l", false],
    ],
  };
  const pins = new Map([
    ["D", 0],
    ["G", 1],
  ]);
  const device = {
    name: "M7",
    value: (field, usual) => ({ w: "4u", fingers: "2" })[field] ?? usual ?? "",
  };
  const says = (text, how) => {
    const one = textIn(
      [
        "annotate",
        "drawing",
        how ? "label" : "textDisplay",
        text,
        [0, 0],
        "lowerLeft",
        "R0",
        0.0625,
        how,
      ],
      symbol,
      pins,
    );
    return (
      one &&
      (one.of
        ? one.of(device)
        : one.is === "text"
          ? `"${one.text}"`
          : one.is === "pin" || one.is === "term"
            ? [one.is, one.pin]
            : one.is)
    );
  };
  assert.deepEqual(
    [
      "cdsName()",
      "cdsParam(1)",
      "cdsParam(2)",
      "cdsParam(3)",
      "cdsParam(4)",
      'cdsTerm("G")',
      'cdsTerm("X")',
      "strcat(1)",
    ].map((text) => says(text, "ILLabel")),
    ["name", "nch", "w=4u", "", undefined, ["term", 1], undefined, undefined],
  );
  assert.deepEqual(
    [
      "[@instanceName]",
      "[@partName]",
      "[@w:w=%:w=200n]",
      "[@m:m=%:m=1]",
      "[@fingers] of [@w]",
      "[@nothing]",
      "[@cellName] [@instanceName]",
    ].map((text) => says(text, "NLPLabel")),
    ["name", '"nch"', "w=4u", "m=1", "2 of 4u", "", "nch M7"],
  );
  assert.deepEqual(
    [says("D", "normalLabel"), says("a note", "normalLabel"), says("G"), says(" ", "normalLabel")],
    [["pin", 0], '"a note"', ["pin", 1], undefined],
  );
});

test("a value of the netlist takes the place of one of the schematic only where it is another one", () => {
  const values = (given, pairs = [], more = {}) =>
    new Values({ model: "nch", params: {}, given, ...more }, pairs, []);
  const plain = values({ w: "4e-06", l: "3e-08", nf: "2" }, [["nf", "fingers"]]);
  assert.deepEqual(
    [
      ["w", "4u"],
      ["w", "5u"],
      ["w", "2u"],
      ["l", "30n"],
      ["l", "lmin"],
      ["fingers", "2"],
      ["fingers", "4"],
      ["model", "nch"],
      ["model", "nch_lvt"],
      ["bias", "1"],
    ].map(([field, held]) => plain.other(field, held)),
    [undefined, "4u", undefined, undefined, undefined, undefined, "2", undefined, "nch", undefined],
  ); // (2u is the width of one finger; of the formula lmin the netlist has only what comes of it)
  assert.equal(values({ w: "wn*2" }).other("w", "wn"), "wn*2");
});

test(
  "copies are kept for the next time, by the version that has made them",
  { skip: !tool && "CIRCUIT_ENGINE is not set" },
  async (t) => {
    const { client, copies, copy, folder } = await copier(t);
    const first = await copy("inv");
    const at = path.join(folder, "copies");
    const from = (version) => new Copies(at, version).of("inv");
    assert.equal((await copy("inv")).number, first.number); // (nothing in it is different)
    await copies.last;
    const [file, ...others] = fs.readdirSync(at);
    const next = await from(client.version);
    assert.deepEqual(
      [others, fs.statSync(path.join(at, file)).mode & 0o777, next.content, next.saved, next.files],
      [[], 0o600, first.content, first.saved, first.files],
    );
    assert.deepEqual(
      [await from("another"), await new Copies(at, client.version).of("strongarm")],
      [undefined, undefined],
    );
    fs.writeFileSync(path.join(at, file), "broken");
    assert.equal(await from(client.version), undefined);
  },
);

test("a schematic with thousands of devices and a block with thousands of pins", () => {
  const { copy, level } = large(100);
  const start = performance.now();
  const drawn = drawnFrom(copy, level);
  const took = performance.now() - start;
  assert.deepEqual(
    [drawn.parts.length, drawn.parts.filter(({ is }) => is === "part").length, drawn.differences],
    [4001, 4001, { missing: [], extra: [], values: [], wrong: [] }],
  );
  assert.deepEqual(
    [drawn.parts[4000].nets.length, drawn.wires[7][1], drawn.labels[7][5]],
    [2000, "n7", "n7"],
  );
  assert.ok(took < 1500, `it took ${took.toFixed()} ms`);
  assert.equal(lookOf(copy.content).parts.length, 4001);
  // … and with as many new ones as get a place, and a wire at each of their pins
  const more = Array.from({ length: 40 }, (_, k) => ({
    ...level.elements[0],
    name: `mm${9000 + k}`,
    pins: [
      ["d", `n${k * 90}`],
      ["g", `n${k * 90 + 1}`],
      ["s", "vss"],
      ["b", "vss"],
    ],
  }));
  const from = performance.now();
  const { parts, wires, open } = drawnFrom(copy, {
    ...level,
    elements: [...level.elements, ...more],
  });
  const long = performance.now() - from;
  assert.deepEqual(
    [
      parts.filter(({ isAdded }) => isAdded).length,
      wires.filter(([, , , isAdded]) => isAdded).length,
      open.length,
    ],
    [40, 160, 0],
  );
  assert.ok(long < 2500, `it took ${long.toFixed()} ms`);
});
