// The whole way of a change, from the netlist into the schematics, at the desk of a designer
// (desk.js). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { desk, tool } = require("./desk");
const { samples, sized, calls } = require("./library");
const { Fault } = require("../bridge");
const { Cadence } = require("./cadence");
const { netlist } = require("./netlister");

const WIDTH = ["net1 clk gnd! gnd! nch l=30e-9 w=4e-6", "net1 clk gnd! gnd! nch l=30e-9 w=8e-6"];
// of mm7 in strongarm, and of c0 in tb_comp
const LOAD = ["c0 q<0> gnd! 5e-15", "c0 q<0> gnd! 7e-15"];
const at = (name) => `"comp_lib" "${name}" "schematic"`;
const IDS = { strongarm: "comp_lib/strongarm/schematic", tb_comp: "comp_lib/tb_comp/schematic" };
const it = (name, run) => test(name, { skip: !tool }, run);
const sheetOf = (d, name) => d.view().sheets.find((one) => one.name === name);
const unsaved = (d) =>
  d
    .view()
    .unsaved.map(({ name }) => name)
    .join();
const widthOf = (d) => d.schematic("strongarm").parts.M7[4].w;
// What somebody does in Virtuoso itself
const byHand = {
  width: (d, from, to) => {
    d.v.ask(`CwbChange(${at("strongarm")} '(("value" "M7" (("w" "${from}" "${to}")))) nil)`);
    d.v.ask(`CwbKeep(${at("strongarm")})`);
  },
  edit: (d, name, part) =>
    d.v.ask(
      `dbDeleteObject(car(setof(i geOpen(?lib "comp_lib" ?cell "${name}" ?view "schematic" ?viewType "schematic" ?mode "a")~>cellView~>instances i~>name == "${part}")))`,
    ),
};

it("a change of two schematics: looked at, made, saved, and netlisted again", async (t) => {
  const d = await desk(t);
  assert.deepEqual([d.view().count, d.view().sheets.length, d.view().isSure], [0, 0, true]);
  await d.change(WIDTH, LOAD);
  assert.deepEqual(
    [d.view().count, d.list()],
    [2, ["tb_comp c0 changed ?", "strongarm mm7 changed ?"]],
  );
  assert.equal(d.virtuoso.lines.length, 0); // (nobody has asked Virtuoso yet)
  await d.sync.look();
  assert.deepEqual(d.list(), [
    "tb_comp c0 value c: 5e-15 -> 7e-15 do",
    "strongarm mm7 value w: 4e-6 -> 8e-6 do",
  ]);
  assert.deepEqual(
    [
      sheetOf(d, "strongarm").check,
      unsaved(d),
      widthOf(d),
      d.v.memory.every((cv) => cv.mode === "r"),
    ],
    [{ devices: 9, isAll: true, wrong: [], missing: [] }, "", "4u", true],
  );
  await d.sync.change();
  assert.deepEqual(d.list(), [
    "tb_comp c0 value c: 5e-15 -> 7e-15 is",
    "strongarm mm7 value w: 4e-6 -> 8e-6 is",
  ]);
  // (what is on the disk is as before)
  assert.deepEqual([d.view().count, unsaved(d), widthOf(d)], [0, "tb_comp,strongarm", "4u"]);
  await d.sync.keep();
  assert.deepEqual(
    [
      d.list().map((one) => one.split(" ").pop()),
      unsaved(d),
      widthOf(d),
      sheetOf(d, "strongarm").said,
    ],
    [["done", "done"], "", "8u", ["good", "It is checked and saved", ""]],
  );
  assert.deepEqual(d.again(), []);
  await d.read();
  assert.deepEqual([d.view().count, d.view().sheets.length], [0, 0]);
  // and the page was told of each step
  const steps = d.views
    .filter(Boolean)
    .map(({ atWork, now }) => [atWork, now].filter(Boolean).join(" "));
  for (const step of ["look strongarm", "change strongarm", "keep tb_comp"]) {
    assert.ok(steps.includes(step), step);
  }
});

it("a change that is left out stays in the list", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  await d.sync.change({ [IDS.strongarm]: ["mm7"] });
  assert.deepEqual(
    [d.list(), unsaved(d)],
    [
      ["tb_comp c0 value c: 5e-15 -> 7e-15 is", "strongarm mm7 value w: 4e-6 -> 8e-6 do"],
      "tb_comp",
    ],
  );
  await d.sync.keep();
  await d.read();
  assert.deepEqual([d.view().count, d.list(), widthOf(d)], [1, ["strongarm mm7 changed ?"], "4u"]);
});

it("the open schematic is changed last, so it is in front", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  await d.sync.change({}, sheetOf(d, "tb_comp").definition);
  assert.equal(d.v.current.cv.cell, "tb_comp");
});

it("devices and wires: a new one, one that goes away, another net", async (t) => {
  const d = await desk(t);
  await d.change(
    [
      "mm8 outp clk vdd! vdd! pch l=30e-9 w=1e-6 m=1\n",
      "mm20 outp clk vdd! vdd! pch l=30e-9 w=3e-6 m=1\n",
    ],
    ["c1 q<1> gnd! 5e-15", "c1 q<0> gnd! 5e-15"],
  );
  await d.sync.look();
  assert.deepEqual(
    d.list().map((one) => one.split(" ").pop()),
    ["do", "do", "do"],
  );
  await d.sync.change();
  await d.sync.keep();
  assert.deepEqual(
    [
      d.again(),
      Object.keys(d.schematic("strongarm").parts).includes("M8"),
      sheetOf(d, "strongarm").check.isAll,
    ],
    [[], false, true],
  );
});

// Names that go from one device or net to another. One press brings all of it over, a further one
// finds nothing to do, and when it is saved nothing is left
const M9 = "mm9 outn clk vdd! vdd! pch l=30e-9 w=1e-6 m=1";
const M8 = "mm8 outp clk vdd! vdd! pch l=30e-9 w=1e-6 m=1";
const M0 = "mm0 net4 inn net1 gnd! nch l=60e-9 w=6e-6 m=1";
const M7 = "mm7 net1 clk gnd! gnd! nch l=30e-9 w=4e-6 m=2";
for (const [title, changes, list, lib = samples] of [
  [
    "M9 is M10 now, and M8 is M9 and wider",
    [
      ["mm9 outn", "mm10 outn"],
      [M8, M8.replace("mm8", "mm9").replace("w=1e-6", "w=3e-6")],
    ],
    ["mm10 name mm9 -> mm10", "mm9 value w: 1e-6 -> 3e-6", "mm9 name mm8 -> mm9"],
  ],
  [
    "M9 is gone, and M8 is M9 now",
    [
      [`${M9}\n`, ""],
      ["mm8 outp", "mm9 outp"],
    ],
    ["mm9 name mm8 -> mm9", "mm9 gone mm9: pch l=30e-9 w=1e-6 -> "],
  ],
  [
    "M0 is M50 now, and another M0 is new",
    [[M0, `${M0.replace("mm0", "mm50")}\n${M0.replace("net4", "outp")}`]],
    ["mm50 name mm0 -> mm50", "mm0 new mm0:  -> nch l=60e-9 w=6e-6"],
  ],
  [
    "two have each other's names, and one of them is wider",
    [
      [M0, M0.replace("mm0", "mm7")],
      [M7, M7.replace("mm7", "mm0").replace("4e-6", "7e-6")],
    ],
  ],
  [
    "drain and source stand the other way round, and are on other nets",
    [["mm0 net4 inn net1 gnd!", "mm0 net1 clk gnd! gnd!"]],
  ],
  [
    "the ends of a capacitor, too",
    [["c0 q<0> gnd! 5e-15", "c0 vdd! q<0> 5e-15"]],
    ["c0 pin 1: 0 -> vdd!"],
  ],
  [
    "a cascode: the net above it has a new name",
    [
      ["mm1 net3 inp net1", "mm20 net20 clk net1 gnd! nch l=30e-9 w=4e-6 m=1\nmm1 net3 inp net20"],
      ["mm0 net4 inn net1", "mm0 net4 inn net20"],
    ],
  ],
  [
    "a net has another name, all that is on it is changed, and a capacitor is new there",
    [
      [M7, `${M7.replace("net1", "tail").replace("4e-6", "8e-6")}\nc9 tail gnd! 1e-15`],
      ["mm1 net3 inp net1 gnd! nch l=60e-9 w=6e-6", "mm1 net3 inp tail gnd! nch l=60e-9 w=5e-6"],
      [M0, M0.replace("net1", "tail").replace("6e-6", "5e-6")],
    ],
    [
      "mm7 value w: 4e-6 -> 8e-6",
      "c9 new c9:  -> c=1e-15",
      "mm1 value w: 6e-6 -> 5e-6",
      "mm0 value w: 6e-6 -> 5e-6",
    ],
  ],
  [
    "the same for a net that has its name in Virtuoso, too",
    [
      ["xi0 clk vin vip net10", "xi0 clk vcm net10 vip"],
      ["v0 vip vin DC=1e-3", "v0 vip vcm DC=2e-3"],
      ["v4 vin gnd! DC=500e-3", "v4 vcm gnd! DC=600e-3\nc9 vcm gnd! 1e-15"],
    ],
    [
      "xi0 pin inp: vip -> net10",
      "xi0 pin outn: net10 -> vip",
      "v0 value dc: 1e-3 -> 2e-3",
      "v4 value dc: 500e-3 -> 600e-3",
      "c9 new c9:  -> c=1e-15",
    ],
  ],
  [
    "two nets have each other's names",
    [
      ["mm1 net3 inp net1", "mm1 net4 inp net1"],
      [M0, M0.replace("net4", "net3").replace("6e-6", "5e-6")],
      ["mm3 outn outp net3", "mm3 outn outp net4"],
      ["mm2 outp outn net4", "mm2 outp outn net3"],
    ],
    ["mm0 value w: 6e-6 -> 5e-6"],
  ],
]) {
  it(`names: ${title}`, async (t) => {
    for (const { isKit, ...options } of [
      {},
      { labelsFollow: true },
      { isRepeated: true },
      { isKit: true },
    ]) {
      const d = await desk(t, { libraries: lib(), options, isKit });
      const inShort = () => d.list().map((line) => line.replace(/^\S+ /, ""));
      await d.change(...changes);
      await d.sync.look();
      if (list) assert.deepEqual(inShort().sort(), list.map((line) => `${line} do`).sort());
      assert.deepEqual(
        inShort().filter((line) => !/ do( |$)/.test(line)),
        [],
      );
      await d.sync.change();
      assert.deepEqual(
        [d.view().fault, d.again(), inShort().filter((line) => !/ is( |$)/.test(line))],
        [undefined, [], []],
      );
      const { length } = d.virtuoso.lines;
      await d.sync.change();
      assert.equal(d.virtuoso.lines.length, length);
      await d.sync.keep();
      assert.equal(
        d.view().sheets.every(({ check }) => check.isAll),
        true,
      );
      await d.read();
      await d.sync.look();
      assert.deepEqual([d.view().count, d.view().sheets, d.again()], [0, [], []]);
    }
  });
}

it("two devices have each other's names, and nothing else is changed: that is for the designer", async (t) => {
  const d = await desk(t);
  await d.change([M0, M0.replace("mm0", "mm7")], [M7, M7.replace("mm7", "mm0")]);
  await d.sync.look();
  assert.deepEqual(d.list(), [
    "strongarm mm0 name mm7 -> mm0 hand (the schematic has another M0)",
    "strongarm mm7 name mm0 -> mm7 hand (the schematic has another M7)",
  ]);
  await d.sync.settle(IDS.strongarm, "mm0"); // (that is so for both)
  assert.deepEqual(
    [d.view().count, sheetOf(d, "strongarm").rows.map(({ isDone }) => isDone)],
    [0, [true, true]],
  );
  await d.read();
  assert.deepEqual([d.view().count, d.view().sheets], [0, []]);
});

it("names that go on, and one of the devices has something left for the designer", async (t) => {
  const d = await desk(t);
  const kept = async () =>
    (await d.sync.base.text(d.file))
      .split("\n")
      .filter((line) => /^mm(4|8|9|10) /.test(line))
      .map((line) => line.split(" ")[0]);
  const left = "strongarm mm9 value delvto:  -> 10e-3 hand (its form has no field for delvto)";
  const names = ["mm8 name mm4 -> mm8", "mm10 name mm9 -> mm10", "mm9 name mm8 -> mm9"].map(
    (line) => `strongarm ${line}`,
  );
  await d.change(
    ["mm9 outn", "mm10 outn"],
    [M8, `${M8.replace("mm8", "mm9")} delvto=10e-3`],
    ["mm4 outp", "mm8 outp"],
  );
  await d.sync.look();
  assert.deepEqual(d.list().sort(), [...names.map((line) => `${line} do`), left].sort());
  await d.sync.settle(IDS.strongarm, "mm9"); // (that cannot be: the other M9 is there still)
  assert.deepEqual([d.view().count, await kept()], [3, ["mm4", "mm9", "mm8"]]);
  for (const step of ["change", "keep", "read", "look"]) {
    await (step === "read" ? d.read() : d.sync[step]());
  }
  // the kept netlist has them all as they were, and not two with one name
  assert.deepEqual(
    [d.list().sort(), d.view().count, await kept()],
    [[...names.map((line) => `${line} is`), left].sort(), 1, ["mm4", "mm9", "mm8"]],
  );
  await d.sync.settle(IDS.strongarm, "mm9");
  assert.deepEqual([d.view().count, await kept()], [0, ["mm8", "mm10", "mm9"]]);
  await d.read();
  assert.deepEqual([d.view().count, d.view().sheets], [0, []]);
});

it("a new net that has the name of another one gets a free name there", async (t) => {
  const d = await desk(t);
  const wires = () =>
    d
      .netlist()
      .split("\n")
      .filter((line) => /^mm(20|0|1|7) /.test(line))
      .slice(0, 4)
      .map((line) => line.split(" ").slice(0, 4).join(" "));
  await d.change(
    ["mm1 net3 inp net1", "mm20 tail clk net1 gnd! nch l=30e-9 w=4e-6 m=1\nmm1 net3 inp tail"],
    ["mm0 net4 inn net1", "mm0 net4 inn tail"],
    ["mm9 outn clk", "mm9 outn net4"],
  );
  await d.sync.look();
  assert.deepEqual(
    d.list().sort(),
    [
      "mm20 new mm20:  -> nch l=30e-9 w=4e-6 do {The schematic has another net1, so this one is net1_2 there}",
      "mm7 pin d: net1 -> net1 do {The schematic has another net1, so this one is net1_2 there}",
      "mm9 pin g: clk -> net4 do",
    ].map((line) => `strongarm ${line}`),
  );
  await d.sync.change();
  await d.sync.keep();
  assert.deepEqual(
    [wires().sort(), d.again()],
    [["mm0 net4 inn net1", "mm1 net3 inp net1", "mm20 net1 clk net1_2", "mm7 net1_2 clk gnd!"], []],
  );
});

// The samples with M30<0:1> in strongarm: one instance is two devices of the netlist
function withTwo() {
  const libraries = samples();
  const {
    strongarm: {
      schematic: { parts, wires, labels, ...rest },
      ...more
    },
  } = libraries.comp_lib;
  const pins = [
    ["OUTP", [1040, 40], [0, 40]],
    ["CLK", [1000, 0], [-40, 0]],
    ["gnd!", [1040, -40], [0, -40]],
    ["gnd!", [1040, 0], [40, 0]],
  ];
  libraries.comp_lib.strongarm = {
    ...more,
    schematic: {
      ...rest,
      parts: { ...parts, "M30<0:1>": ["tech", "nch", [1000, 0], "R0", { w: "4u", fw: "4u" }] },
      wires: [
        ...wires,
        ...pins.map(([, [x, y], [dx, dy]]) => [
          [x, y],
          [x + dx, y + dy],
        ]),
      ],
      labels: [
        ...labels,
        ...pins.map(([net, [x, y], [dx, dy]], k) => [
          net,
          [x + dx / 2, y + dy / 2 + (dx ? 7 : 0)],
          wires.length + k,
        ]),
      ],
    },
  };
  return libraries;
}
it("new parts of an instance that the schematic has: each one is compared", async (t) => {
  const d = await desk(t, {
    libraries: withTwo(),
    text: netlist(new Cadence(samples()), "comp_lib", "tb_comp"),
  });
  await d.change([
    M7,
    `${M7}\nmm30<0> outp clk gnd! gnd! nch l=30e-9 w=4e-6 m=1\nmm30<1> outp clk gnd! gnd! nch l=30e-9 w=9e-6 m=1`,
  ]);
  await d.sync.look();
  assert.deepEqual(d.list(), [
    "strongarm mm30<0> new mm30<0>:  -> nch l=30e-9 w=4e-6 done",
    "strongarm mm30<1> new mm30<1>:  -> nch l=30e-9 w=9e-6 other [w=4u]",
  ]);
});

it("an instance goes when all of its parts are gone, and until then none of them is told as done", async (t) => {
  const d = await desk(t, { libraries: withTwo() });
  const all = (state) =>
    ["mm30<0>", "mm30<1>"].map(
      (name) => `strongarm ${name} gone ${name}: nch l=30e-9 w=4e-6 ->  ${state}`,
    );
  await d.change([
    "mm30<0> outp clk gnd! gnd! nch l=30e-9 w=4e-6 m=1\nmm30<1> outp clk gnd! gnd! nch l=30e-9 w=4e-6 m=1\n",
    "",
  ]);
  for (let k = 0; k < 2; k++) {
    // (what a look finds done is not told again)
    await d.sync.look();
    assert.deepEqual(d.list(), all("do"));
    await d.read();
  }
  await d.sync.look();
  await d.sync.change();
  assert.deepEqual(d.list(), all("is"));
  await d.sync.keep();
  assert.deepEqual(d.again(), []);
});

it("one of two devices with one name is changed by hand", async (t) => {
  const d = await desk(t);
  await d.change(["xi1<0> net10 q<0> inv", "xi1<0> net10 q<1> inv"]);
  await d.sync.look();
  assert.deepEqual(d.list(), [
    "tb_comp xi1<0> pin y: q<0> -> q<1> hand (I1<0:1> stands for 2 devices)",
  ]);
  const { length } = d.virtuoso.lines;
  await d.sync.change();
  assert.deepEqual([d.virtuoso.lines.length, unsaved(d), d.view().count], [length, "", 1]);
  // it is done there, and the designer says so
  await d.sync.settle(IDS.tb_comp, "xi1<0>");
  assert.deepEqual([d.view().count, sheetOf(d, "tb_comp").rows[0].isDone], [0, true]);
  await d.read();
  assert.equal(d.view().sheets.length, 0);
});

it("somebody changes the schematic between the look and the change", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  byHand.width(d, "4u", "5u");
  await d.sync.change();
  assert.deepEqual(
    [d.list(), sheetOf(d, "strongarm").said[1], widthOf(d), unsaved(d)],
    [
      ["strongarm mm7 value w: 4e-6 -> 8e-6 other [5u]"],
      "Nothing is changed yet: it was changed in Virtuoso meanwhile",
      "5u",
      "",
    ],
  );
  await d.sync.change(); // (what somebody has changed there is never written over)
  assert.equal(widthOf(d), "5u");
});

// The netlist is as it was at first with these changes, and the schematics have what was done in
// them meanwhile
async function onlyHere(d, ...all) {
  const copy = path.join(d.folder, "copy.sp");
  fs.writeFileSync(copy, d.was);
  d.write(d.was);
  await d.change(...all);
  await d.sync.take(copy);
  await d.sync.look();
}

it("somebody has changed the same in the schematic: that is written over when the designer says so, and not before", async (t) => {
  const d = await desk(t);
  const OTHER = "strongarm mm7 value w: 4e-6 -> 8e-6 other [5u]";
  await d.change(WIDTH, ["nch l=30e-9 w=8e-6 m=2", "nch l=30e-9 w=8e-6 m=4"]);
  await d.sync.look();
  byHand.width(d, "4u", "5u");
  await d.sync.look();
  assert.deepEqual(
    [d.list(), sheetOf(d, "strongarm").rows[0].items.map(({ isFree }) => isFree)],
    [
      [OTHER, "strongarm mm7 value m: 2 -> 4 do"],
      [true, undefined],
    ],
  );
  await d.sync.change();
  assert.deepEqual(
    [d.list(), sheetOf(d, "strongarm").said],
    [[OTHER, "strongarm mm7 value m: 2 -> 4 is"], undefined],
  ); // (and nobody says that Virtuoso has not taken it)
  await d.sync.change({}, undefined, { over: { [IDS.strongarm]: ["mm7"] } });
  await d.sync.keep();
  assert.deepEqual(
    [d.list().map((one) => one.split(" ").pop()), widthOf(d), d.again()],
    [["done", "done"], "8u", []],
  );
});

it("the same for a pin, a model, and a device that is new on both sides", async (t) => {
  const libraries = samples();
  const LVT = ["mm5 outn outp vdd! vdd! pch ", "mm5 outn outp vdd! vdd! pch_lvt "];
  libraries.tech.pch_hvt = {
    ...libraries.tech.pch_lvt,
    form: libraries.tech.pch_lvt.form.map((one) =>
      one.name === "model" ? { ...one, value: "pch_hvt" } : one,
    ),
  };
  const d = await desk(t, { libraries });
  const GATE = (net) => ["mm4 outp outn vdd!", `mm4 outp ${net} vdd!`];
  const NEW = (...words) => ["xi0 clk vin", `c9 ${words.join(" ")}\nxi0 clk vin`];
  await d.change(GATE("inp"), NEW("clk", "gnd!", "3e-15"));
  await d.sync.look();
  await d.sync.change();
  await d.sync.keep();
  d.v.ask(`CwbChange(${at("strongarm")} '(("symbol" "M5" "tech" "pch_hvt" "symbol")) nil)`);
  d.v.ask(`CwbKeep(${at("strongarm")})`);
  await onlyHere(d, GATE("clk"), NEW("vin", "gnd!", "2e-15"), LVT);
  const rows = d.view().sheets.flatMap((sheet) => sheet.rows);
  assert.deepEqual(d.list(), [
    "tb_comp c9 new c9:  -> c=2e-15 other [1 on CLK, c=3f]",
    "strongarm mm5 model pch -> pch_lvt other [pch_hvt]",
    "strongarm mm4 pin g: outn -> clk other [INP]",
  ]);
  assert.ok(rows.every(({ items }) => items.every(({ isFree }) => isFree)));
  await d.sync.change();
  assert.equal(unsaved(d), ""); // (nothing was asked for)
  await d.sync.change({}, undefined, {
    over: { [IDS.strongarm]: ["mm5", "mm4"], [IDS.tb_comp]: ["c9"] },
  });
  await d.sync.keep();
  assert.deepEqual(
    [d.list().map((one) => one.split(" ").pop()), d.again()],
    [["done", "done", "done"], []],
  );
});

it("what cannot be written over from here: one of several fingers, and one of two devices", async (t) => {
  const d = await desk(t, { text: undefined });
  const part = (name) => d.schematic("strongarm").parts[name][4];
  await d.change(["nch l=30e-9 w=4e-6 m=2", "nch l=30e-9 w=8e-6 nf=2 m=2"]);
  await d.sync.look();
  byHand.width(d, "4u", "5u");
  await d.sync.look();
  assert.deepEqual(
    [d.list(), sheetOf(d, "strongarm").rows[0].items.map(({ isFree }) => isFree)],
    [
      ["strongarm mm7 value w: 4e-6 -> 8e-6 other [5u]", "strongarm mm7 value nf: 1 -> 2 do"],
      [undefined, undefined],
    ],
  );
  await d.sync.change({}, undefined, { over: { [IDS.strongarm]: ["mm7"] } });
  assert.deepEqual([part("M7").w, unsaved(d)], ["5u", "strongarm"]);
});

it("updated, checked and saved in one step", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  await d.sync.change({}, undefined, { isKept: true });
  assert.deepEqual(
    [
      d.list().map((one) => one.split(" ").pop()),
      unsaved(d),
      widthOf(d),
      sheetOf(d, "strongarm").said,
      d.again(),
    ],
    [["done", "done"], "", "8u", ["good", "It is checked and saved", ""], []],
  );
  assert.deepEqual(
    d.views
      .filter(Boolean)
      .map(({ atWork, now }) => [atWork, now].filter(Boolean).join(" "))
      .filter((one, k, all) => one !== all[k - 1])
      .slice(-7),
    ["", "change", "change tb_comp", "change strongarm", "keep tb_comp", "keep strongarm", ""],
  );
});

it("updated and saved in one step, and something is wrong with one of them: that one waits for the designer", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  byHand.width(d, "4u", "5u");
  await d.sync.change({}, undefined, { isKept: true });
  assert.deepEqual(
    [d.list(), unsaved(d), widthOf(d)],
    [
      ["tb_comp c0 value c: 5e-15 -> 7e-15 done", "strongarm mm7 value w: 4e-6 -> 8e-6 other [5u]"],
      "",
      "5u",
    ],
  );
  assert.deepEqual(
    [sheetOf(d, "tb_comp").said[1], sheetOf(d, "strongarm").said[1]],
    ["It is checked and saved", "Nothing is changed yet: it was changed in Virtuoso meanwhile"],
  );
});

it("the designer comes back from Virtuoso: the list is as the schematic is now", async (t) => {
  const d = await desk(t);
  const looks = () => d.virtuoso.lines.filter((line) => /CwbRead\(/.test(line)).length;
  await d.sync.lookBack();
  await d.change(WIDTH);
  await d.sync.lookBack();
  assert.equal(d.virtuoso.lines.length, 0); // (nobody has asked Virtuoso yet)
  await d.sync.look();
  const before = looks();
  await d.sync.lookBack();
  assert.equal(looks(), before); // (nothing has happened)
  byHand.width(d, "4u", "5u");
  d.v.file("comp_lib", "strongarm", "schematic").time += 60;
  await d.sync.lookBack();
  assert.deepEqual(
    [d.list(), looks()],
    [["strongarm mm7 value w: 4e-6 -> 8e-6 other [5u]"], before + 1],
  );
  // it is open there to be edited, and then it is not
  const file = d.v.file("comp_lib", "strongarm", "schematic");
  file.lock = "LoginName anna\n";
  await d.sync.look();
  assert.equal(sheetOf(d, "strongarm").no[0], "anna has it open to edit it");
  file.lock = "";
  await d.sync.lookBack();
  assert.equal(sheetOf(d, "strongarm").no, undefined);
});

it("no Virtuoso was there, and now there is one: the list can look again", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  d.virtuoso.fault = "off";
  await d.sync.look();
  assert.deepEqual(d.view().fault, ["off", ""]);
  d.virtuoso.near = async () => [[], new Fault("off", "")];
  await d.sync.lookBack();
  assert.deepEqual(d.view().fault, ["off", ""]); // (still nobody)
  delete d.virtuoso.near;
  await d.sync.lookBack();
  // (the page looks then)
  assert.deepEqual([d.view().fault, sheetOf(d, "strongarm").isLooked], [undefined, false]);
});

it("a change that the schematic has already is not one any more", async (t) => {
  const d = await desk(t);
  d.v.ask(fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8"));
  byHand.width(d, "4u", "8u");
  await d.change(WIDTH);
  assert.equal(d.view().count, 1);
  await d.sync.look();
  assert.deepEqual([d.view().count, d.list()], [0, ["strongarm mm7 value w: 4e-6 -> 8e-6 done"]]);
});

it("schematics that cannot be changed now, and why", async (t) => {
  const d = await desk(t);
  const file = d.v.file("comp_lib", "strongarm", "schematic");
  const why = async () => {
    await d.sync.look();
    const { length } = d.virtuoso.lines;
    await d.sync.change();
    return [
      sheetOf(d, "strongarm").no[0],
      d.virtuoso.lines.length - length,
      sheetOf(d, "strongarm").rows[0].state,
    ];
  };
  await d.change(WIDTH);
  file.lock = "LoginName anna\nHostName ws12\nProcessIdentifier 4711\n";
  assert.deepEqual(await why(), ["anna has it open to edit it on ws12", 0, "do"]);
  file.lock = "";
  file.isReadOnly = true;
  assert.deepEqual(await why(), ["You may not write it", 0, "do"]);
  file.isReadOnly = false;
  byHand.edit(d, "strongarm", "M9");
  assert.deepEqual(
    [await why(), unsaved(d)],
    [["It has changes in Virtuoso that are not saved", 0, "do"], ""],
  );
  // (and what the designer has done there is told)
  assert.match(sheetOf(d, "strongarm").check.missing.join(), /mm9/);
});

it("somebody opens it right after the look", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  d.v.file("comp_lib", "strongarm", "schematic").lock = "LoginName anna\n";
  await d.sync.change();
  assert.deepEqual(
    [sheetOf(d, "strongarm").no[0], unsaved(d), widthOf(d)],
    ["anna has it open to edit it", "", "4u"],
  );
});

it("the change is taken back", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  await d.sync.back();
  assert.deepEqual(
    [d.list(), unsaved(d), sheetOf(d, "strongarm").said, widthOf(d), d.view().count],
    [
      ["strongarm mm7 value w: 4e-6 -> 8e-6 do"],
      "",
      ["good", "The edits are discarded", "The schematic is as it was saved."],
      "4u",
      1,
    ],
  );
  await d.sync.change();
  await d.sync.keep();
  assert.deepEqual([widthOf(d), d.again()], ["8u", []]);
});

it("the designer saves it in Virtuoso, or closes it there", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  await d.sync.change();
  await d.sync.lookBack();
  assert.equal(unsaved(d), "tb_comp,strongarm"); // (nothing has happened to them)
  d.v.ask(`CwbKeep(${at("strongarm")})`);
  d.v.ask(`CwbBack(${at("tb_comp")})`);
  await d.sync.lookBack();
  assert.deepEqual(
    [unsaved(d), d.list(), d.view().count],
    ["", ["tb_comp c0 value c: 5e-15 -> 7e-15 do", "strongarm mm7 value w: 4e-6 -> 8e-6 done"], 1],
  );
});

it("the designer saves it in Virtuoso and goes on there: that is never thrown away, and not saved from here", async (t) => {
  for (const next of ["lookBack", "look", "back", "keep"]) {
    const d = await desk(t);
    const cv = () => d.v.held("comp_lib", "strongarm", "schematic");
    await d.change(WIDTH);
    await d.sync.look();
    await d.sync.change();
    d.v.save(cv());
    byHand.edit(d, "strongarm", "M9");
    await d.sync[next]();
    const { no, said = [] } = sheetOf(d, "strongarm");
    assert.deepEqual(
      [unsaved(d), no[0], cv().insts.some(({ name }) => name === "M9"), cv().isEdited, widthOf(d)],
      ["", "It has changes in Virtuoso that are not saved", false, true, "8u"],
      next,
    );
    assert.equal(
      said[1],
      next === "back" ? "It was saved in Virtuoso meanwhile, so nothing is discarded" : undefined,
    );
  }
});

it("the check of Virtuoso finds errors, so it is not saved", async (t) => {
  const d = await desk(t);
  const [form, check] = d.v.functions.schCheck;
  await d.change(WIDTH);
  await d.sync.look();
  d.v.functions.schCheck = [
    form,
    (...all) => {
      const [, warnings] = check(...all);
      return [2, warnings];
    },
  ];
  await d.sync.change();
  assert.equal(sheetOf(d, "strongarm").said[1], "The check of Virtuoso finds 2 errors in it");
  await d.sync.keep();
  assert.deepEqual(
    [sheetOf(d, "strongarm").said[1], unsaved(d), widthOf(d)],
    ["The check of Virtuoso finds 2 errors, so it is not saved", "strongarm", "4u"],
  );
  d.v.functions.schCheck = [form, check];
  await d.sync.keep();
  assert.deepEqual([unsaved(d), widthOf(d)], ["", "8u"]);
});

it("the form makes another value of it", async (t) => {
  const d = await desk(t);
  await d.change([
    "net1 clk gnd! gnd! nch l=30e-9 w=4e-6",
    "net1 clk gnd! gnd! nch l=20e-9 w=4e-6",
  ]); // (nothing shorter than 30 nm can be made)
  await d.sync.look();
  await d.sync.change();
  const { said, rows } = sheetOf(d, "strongarm");
  assert.deepEqual(
    [said[0], said[1], rows[0].isDone],
    ["warning", "Virtuoso has not taken all of it as it is in the netlist: M7", false],
  );
});

it("a fault of this program is told, and the next look begins anew", async (t) => {
  const d = await desk(t);
  const { read } = d.virtuoso;
  await d.change(WIDTH);
  d.virtuoso.read = () => {
    throw new TypeError("x is not a function");
  };
  await assert.rejects(d.sync.look(), /x is not a function/);
  assert.deepEqual(
    [d.view().fault, d.view().atWork, d.view().count],
    [["A fault of this program", "x is not a function"], undefined, 1],
  );
  d.virtuoso.read = read;
  await d.sync.look();
  assert.deepEqual([d.view().fault, sheetOf(d, "strongarm").isLooked], [undefined, true]);
});
it("no Virtuoso answers", async (t) => {
  for (const kind of ["off", "far"]) {
    // (on this machine, or on another one)
    const d = await desk(t);
    await d.change(WIDTH);
    d.virtuoso.fault = [kind, "none"];
    await d.sync.look();
    assert.deepEqual(
      [d.view().fault[0], d.view().atWork, sheetOf(d, "strongarm").isLooked, d.view().count],
      [kind, undefined, false, 1],
    );
    await d.sync.look();
    assert.deepEqual([d.view().fault, sheetOf(d, "strongarm").isLooked], [undefined, true]);
  }
});

it("the answer to a change does not come: the next look finds what has become of it", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  d.virtuoso.fault = "slow";
  await d.sync.change();
  assert.deepEqual(
    [d.view().fault[0], unsaved(d), sheetOf(d, "strongarm").isLooked],
    ["slow", "strongarm", false],
  ); // (it can be done, and is not saved then: so it is in the list until somebody has looked)
  await d.sync.look();
  assert.deepEqual(
    [d.view().fault, unsaved(d), d.list()],
    [undefined, "strongarm", ["strongarm mm7 value w: 4e-6 -> 8e-6 is"]],
  );
});

it("the line to Virtuoso breaks while it makes a change: the schematic is looked at, and tells what became of it", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  d.virtuoso.fault = "line";
  await d.sync.change();
  assert.deepEqual(
    [d.view().fault, unsaved(d), d.list(), sheetOf(d, "strongarm").said],
    [
      undefined,
      "strongarm",
      ["strongarm mm7 value w: 4e-6 -> 8e-6 is"],
      [
        "warning",
        "The line to Virtuoso broke while it was changed",
        "The list shows it as it is now.",
      ],
    ],
  );
  // (it is not made twice)
  assert.equal(d.virtuoso.lines.filter((line) => line.includes('CwbChange("')).length, 1);
  await d.sync.keep();
  assert.deepEqual([unsaved(d), widthOf(d)], ["", "8u"]);
});

// A designer can have two of them open that know the library. Each one has its own copy of a
// schematic that is open in it
it("a change stays with the Virtuoso in which it was made, whatever another one says of the schematic", async (t) => {
  const d = await desk(t);
  const other = calls(new Cadence(samples()));
  const IS = "strongarm mm7 value w: 4e-6 -> 8e-6";
  const strongarm = { lib: "comp_lib", cell: "strongarm", view: "schematic" };
  other.files = d.v.files; // (the disk is the same)
  d.virtuoso.more.push(other);
  // the first one waits at a dialog for a moment, so the other one shows the schematic, and is the
  // one that was used last
  const showInOther = async () => {
    d.virtuoso.fault = "busy";
    await d.virtuoso.jump(strongarm, [], []);
    assert.deepEqual([d.virtuoso.last, other.current.cv.cell], ["here:2", "strongarm"]);
  };
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  await showInOther();
  await d.sync.lookBack();
  assert.deepEqual([d.list(), unsaved(d)], [[`${IS} is`], "strongarm"]);
  await d.sync.look();
  assert.deepEqual([d.list(), unsaved(d)], [[`${IS} is`], "strongarm"]);
  // it is saved there. The other one still has the copy from before
  await showInOther();
  d.v.save(d.v.held("comp_lib", "strongarm", "schematic"));
  await d.sync.look();
  assert.deepEqual([d.list(), unsaved(d), widthOf(d)], [[`${IS} done`], "", "8u"]);
  // the next change is made where the schematic was looked at the last time, and that is where the
  // designer has worked last
  assert.equal(d.virtuoso.last, "here:1");
});
it("the schematic is changed meanwhile: it is looked at where that was said", async (t) => {
  const d = await desk(t);
  const other = calls(new Cadence(samples()));
  other.files = d.v.files;
  await d.change(WIDTH);
  await d.sync.look();
  byHand.width(d, "4u", "6u");
  d.virtuoso.more.push(other);
  d.virtuoso.last = "here:2";
  await d.sync.change();
  assert.deepEqual(
    [sheetOf(d, "strongarm").said[1], other.memory.length],
    ["Nothing is changed yet: it was changed in Virtuoso meanwhile", 0],
  );
});

it("Virtuoso is closed, and the change was not saved", async (t) => {
  const lookBack = (d) => d.sync.lookBack();
  const keep = (d) => d.sync.keep();
  for (const [fault, next] of [
    ["off", lookBack],
    ["off", keep],
    [["far", "none"], lookBack],
    [["far", "key"], lookBack],
    [["far", "other"], lookBack],
  ]) {
    // (somebody else can be at its port now)
    const d = await desk(t);
    await d.change(WIDTH);
    await d.sync.look();
    await d.sync.change();
    d.virtuoso.fault = fault;
    await next(d);
    assert.deepEqual(
      [unsaved(d), d.view().count, sheetOf(d, "strongarm").isLooked],
      ["", 1, false],
    );
  }
});

it("the way to another machine breaks for a moment: what is not saved there stays in the list", async (t) => {
  for (const why of ["silent", "closed", "name"]) {
    const d = await desk(t);
    await d.change(WIDTH);
    await d.sync.look();
    await d.sync.change();
    d.virtuoso.fault = ["far", why];
    await d.sync.lookBack();
    assert.deepEqual([unsaved(d), d.view().fault, d.view().count], ["strongarm", undefined, 0]);
    d.virtuoso.fault = ["far", why];
    await d.sync.keep();
    assert.deepEqual([unsaved(d), d.view().fault[0], widthOf(d)], ["strongarm", "far", "4u"]);
    await d.sync.keep();
    assert.deepEqual([unsaved(d), d.view().fault, widthOf(d)], ["", undefined, "8u"]);
  }
});

it("a library, a cell or a view that this Virtuoso does not have", async (t) => {
  const why = async (change) => {
    const libraries = samples();
    change(libraries);
    const d = await desk(t, { text: WAS, libraries });
    await d.change(WIDTH);
    await d.sync.look();
    const {
      why: [text],
      rows,
      isLooked,
    } = sheetOf(d, "strongarm");
    return [text, rows[0].state, isLooked];
  };
  const WAS = (await desk(t)).was;
  assert.deepEqual(
    await why((all) => {
      delete all.comp_lib;
    }),
    ["This Virtuoso does not know the library comp_lib", undefined, true],
  );
  assert.deepEqual(
    await why((all) => {
      delete all.comp_lib.strongarm;
    }),
    ["The library comp_lib has no cell strongarm", undefined, true],
  );
  assert.deepEqual(
    await why((all) => {
      delete all.comp_lib.strongarm.schematic;
    }),
    ["The cell strongarm has no view schematic", undefined, true],
  );
});

it("a value is changed once more before the schematic is saved", async (t) => {
  for (const end of ["keep", "back", "by hand"]) {
    const d = await desk(t);
    await d.change(WIDTH);
    await d.sync.look();
    await d.sync.change();
    await d.change([WIDTH[1], WIDTH[1].replace("8e-6", "9e-6")], LOAD);
    assert.deepEqual(
      [unsaved(d), d.view().count, d.list()],
      [
        "strongarm",
        2,
        [
          "tb_comp c0 changed ?",
          "strongarm mm7 changed ?",
          "strongarm mm7 value w: 4e-6 -> 8e-6 is",
        ],
      ],
    ); // (what is in it, and not saved, stays in the list)
    await d.sync.look();
    assert.deepEqual(d.list(), [
      "tb_comp c0 value c: 5e-15 -> 7e-15 do",
      "strongarm mm7 value w: 8e-6 -> 9e-6 do",
      "strongarm mm7 value w: 4e-6 -> 8e-6 is",
    ]);
    if (end === "keep") {
      // the first change is saved, and then the second one
      await d.sync.keep();
      assert.deepEqual(
        [d.list()[1], widthOf(d), unsaved(d)],
        ["strongarm mm7 value w: 8e-6 -> 9e-6 do", "8u", ""],
      );
      await d.sync.look();
    } else if (end === "back") {
      await d.sync.back();
      assert.deepEqual(
        [d.list()[1], widthOf(d), unsaved(d)],
        ["strongarm mm7 value w: 4e-6 -> 9e-6 do", "4u", ""],
      );
      await d.sync.look();
    }
    await d.sync.change();
    if (end === "by hand") {
      d.v.ask(`CwbKeep(${at("strongarm")})`);
      await d.sync.lookBack();
    }
    await d.sync.keep();
    assert.deepEqual([d.again(), widthOf(d), d.view().count], [[], "9u", 0]);
    await d.read();
    assert.deepEqual([d.view().count, d.view().sheets], [0, []]);
  }
});

it("the netlist is changed back while the schematic is not saved", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  await d.change([WIDTH[1], WIDTH[0]]);
  // (the netlist is as Virtuoso wrote it, and the schematic in Virtuoso is not)
  assert.equal(d.view().count, 1);
  await d.sync.look();
  assert.equal(d.list()[0], "strongarm mm7 value w: 8e-6 -> 4e-6 do");
  await d.sync.change();
  await d.sync.keep();
  await d.read();
  assert.deepEqual([d.again(), widthOf(d), d.view().count], [[], "4u", 0]);
});

it("the netlist is read again while the first of two schematics is changed: the other one is left", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  const { change } = d.virtuoso;
  let changed = 0;
  d.virtuoso.change = async (...all) => {
    changed++;
    const is = await change.apply(d.virtuoso, all);
    await d.change([WIDTH[1], WIDTH[1].replace("8e-6", "9e-6")]);
    return is;
  };
  await d.sync.change();
  assert.deepEqual(
    [changed, unsaved(d), d.view().sheets.map(({ isLooked }) => isLooked)],
    [1, "tb_comp", [false, false]],
  );
});

it("the netlist gets another value while Virtuoso saves the schematic", async (t) => {
  const d = await desk(t);
  const { read } = d.virtuoso;
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  d.virtuoso.read = (...all) => {
    d.write(fs.readFileSync(d.file, "utf8").replace("w=8e-6", "w=9e-6"));
    return read.apply(d.virtuoso, all);
  }; // (and nobody has read it yet)
  await d.sync.keep();
  d.virtuoso.read = read;
  await d.read();
  await d.sync.look();
  assert.deepEqual([widthOf(d), d.list()], ["8u", ["strongarm mm7 value w: 8e-6 -> 9e-6 do"]]);
});

it("another netlist is opened while a schematic is not saved", async (t) => {
  const d = await desk(t);
  const other = path.join(d.folder, "own.sp");
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  fs.writeFileSync(other, "* made by hand\nr1 a 0 1k\n");
  await d.sync.read({
    deck: other,
    files: [other],
    stamp: "",
    ask: async () => ({}),
    since: async () => ({}),
    isOpen: () => true,
  });
  assert.deepEqual([unsaved(d), d.view().sheets, d.view().count], ["strongarm", [], 0]);
  d.v.functions.dbSave = [d.v.functions.dbSave[0], () => null];
  await d.sync.keep();
  assert.deepEqual(d.view().fault, [
    "strongarm: Virtuoso did not save it",
    "Its main window says why.",
  ]);
  await d.sync.back();
  assert.equal(d.view(), undefined); // (nothing to say of a netlist that Virtuoso has not written)
});

it("the netlist to compare with: another file, or the one that is there now", async (t) => {
  const d = await desk(t);
  const copy = path.join(d.folder, "copy.sp");
  await d.change(WIDTH);
  await d.sync.take();
  assert.deepEqual([d.view().count, d.view().isSure], [0, true]);
  fs.writeFileSync(copy, d.was);
  await d.sync.take(copy);
  assert.deepEqual([d.view().count, d.list()], [1, ["strongarm mm7 changed ?"]]);
});

it("a netlist that does not say when it was written", async (t) => {
  const d = await desk(t, { text: undefined });
  const text = d.was.replace(/^\*\* Generated.*\n/gm, "");
  const copy = path.join(d.folder, "copy.sp");
  d.write(text.replace(...WIDTH));
  await d.read();
  assert.deepEqual([d.view().isUnknown, d.view().count], [true, 0]);
  fs.writeFileSync(copy, text);
  await d.sync.take(copy);
  assert.deepEqual([d.view().isUnknown, d.view().count], [false, 1]);
  await d.sync.look();
  assert.deepEqual(d.list(), ["strongarm mm7 value w: 4e-6 -> 8e-6 do"]);
});

// Virtuoso writes the netlist again, on the 4th of March at this time
async function netlisted(d, time = "09:00:00") {
  const date = `Mar  4 ${time} 2025`;
  d.write(d.netlist(date));
  fs.utimesSync(d.file, new Date(date), new Date(date));
  await d.read();
}

it("Virtuoso writes the netlist anew before the changes are in the schematics: they are missing, and go into the new one, too", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  assert.deepEqual([d.view().count, d.view().missing], [2, undefined]);
  await netlisted(d);
  assert.deepEqual([d.view().count, d.view().made], [0, "Mar  4 09:00:00 2025"]);
  assert.deepEqual(d.view().missing, {
    count: 2,
    words: ["the top level: c0 C 5 → 7 fF", "strongarm: mm7 W 4 → 8 µm"],
    left: [],
  });
  assert.ok(await d.sync.bring());
  assert.deepEqual(
    [d.view().missing, d.view().count, d.list()],
    [undefined, 2, ["tb_comp c0 changed ?", "strongarm mm7 changed ?"]],
  );
  await d.sync.look();
  await d.sync.change();
  await d.sync.keep();
  assert.deepEqual(
    [d.list().map((one) => one.split(" ").pop()), widthOf(d), d.again()],
    [["done", "done"], "8u", []],
  );
  await netlisted(d, "10:00:00");
  // (all of it is there)
  assert.deepEqual([d.view().count, d.view().missing, d.again()], [0, undefined, []]);
});

it("a change that the schematic has got by hand meanwhile is not missing, and one that nobody wants is not told again", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  byHand.width(d, "4u", "8u");
  await netlisted(d);
  assert.deepEqual(d.view().missing, {
    count: 1,
    words: ["the top level: c0 C 5 → 7 fF"],
    left: [],
  });
  await netlisted(d, "10:00:00"); // (nobody has answered, and it is still missing)
  assert.deepEqual(d.view().missing.words, ["the top level: c0 C 5 → 7 fF"]);
  await d.sync.drop();
  assert.equal(d.view().missing, undefined);
  await d.read();
  assert.equal(d.view().missing, undefined);
});

it("somebody has changed the same in Virtuoso: that stays, and is told", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  byHand.width(d, "4u", "5u");
  await netlisted(d);
  const text = fs.readFileSync(d.file, "utf8");
  assert.deepEqual(d.view().missing, {
    count: 0,
    words: [],
    left: [
      {
        cell: "strongarm",
        element: "mm7",
        words: "W 4 → 8 µm",
        why: "it was changed in Virtuoso, too, to W 5 µm",
      },
    ],
  });
  assert.equal(await d.sync.bring(), undefined);
  assert.equal(fs.readFileSync(d.file, "utf8"), text);
});

it("a resistor goes before a gate here, and somebody deletes that transistor in Virtuoso: the open end is told before it goes into the new netlist", async (t) => {
  const d = await desk(t);
  await d.change(["mm7 net1 clk gnd!", "rg clk gate 1000\nmm7 net1 gate gnd!"]);
  await d.sync.look();
  byHand.edit(d, "strongarm", "M7");
  d.v.ask(`CwbKeep(${at("strongarm")})`);
  await netlisted(d);
  const { count, words, left, found } = d.view().missing;
  assert.deepEqual(
    [count, words, left.map(({ element, why }) => [element, why])],
    [1, ["strongarm: new rg (1 kΩ)"], [["mm7", "it is gone in the new netlist"]]],
  );
  assert.deepEqual(found, [
    {
      cell: "strongarm",
      title: "One end of rg is open",
      more: "Its net gate has no other connection.",
    },
  ]);
  assert.ok(await d.sync.bring());
  assert.equal(d.view().missing, undefined);
});

it("somebody changes the new netlist before what is missing goes into it", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await netlisted(d);
  // (and nobody has read it yet)
  fs.writeFileSync(d.file, fs.readFileSync(d.file, "utf8").replace(...LOAD));
  assert.equal((await d.sync.bring()).count, 1);
  assert.deepEqual(
    [d.view().missing, d.list()],
    [undefined, ["tb_comp c0 changed ?", "strongarm mm7 changed ?"]],
  );
});

it("Virtuoso writes the netlist anew while the schematic is changed and not saved", async (t) => {
  const d = await desk(t);
  const saved = netlist(new Cadence(samples()), "comp_lib", "tb_comp", {
    date: "Mar  4 09:00:00 2025",
  }); // (the schematic as it is on the disk)
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  d.write(saved);
  await d.read();
  assert.deepEqual(
    [d.list(), unsaved(d), d.view().missing.words],
    [["strongarm mm7 value w: 4e-6 -> 8e-6 is"], "strongarm", ["strongarm: mm7 W 4 → 8 µm"]],
  ); // (it is there and not saved, and nothing asks for the old value)
  await d.sync.keep();
  assert.deepEqual([d.list(), unsaved(d), widthOf(d)], [[], "", "8u"]);
  assert.ok(await d.sync.bring());
  await d.sync.look();
  assert.deepEqual(
    [d.list(), d.view().count, d.again()],
    [["strongarm mm7 value w: 4e-6 -> 8e-6 done"], 0, []],
  );
});

it("a new cell in a place that is hard to read, and a new pin of a cell", async (t) => {
  const d = await desk(t);
  await d.change(
    [
      ".subckt strongarm clk inn",
      ".subckt keeper a y\nr0 a y 1e3\n.ends keeper\n.subckt strongarm clk en inn",
    ],
    ["xi0 clk vin", "xi2 net10 q2 keeper\nxi0 clk vdd! vin"],
    ["nch l=30e-9 w=4e-6 m=2", "nch l=30e-9 w=8e-6 m=2"],
  );
  await d.sync.look();
  assert.deepEqual(
    d.view().sheets.map(({ name, ports }) => [name, Boolean(ports)]),
    [
      ["tb_comp", false],
      ["strongarm", true],
    ],
  );
  assert.deepEqual(d.list().sort(), [
    "strongarm mm7 value w: 4e-6 -> 8e-6 do",
    "tb_comp xi0 pin en:  -> vdd! hand (the symbol of strongarm has no pin en yet)",
    "tb_comp xi2 new xi2:  -> keeper hand (no library has a symbol for keeper yet)",
  ]);
  await d.sync.change();
  await d.sync.keep();
  assert.match(d.again().join(), /en/); // (what is left is to be done by hand)
});
it("a cell gets other pins: the designer changes its symbol, and then a new pin is connected", async (t) => {
  const PINS = "strongarm clk inn inp outn outp";
  const CALL = "xi0 clk vin vip net10";
  const rows = (state) =>
    ["en:  -> clk", "trim:  -> vtrim"].map(
      (what) => `tb_comp xi0 pin ${what} ${state.replace("NAME", what.split(":")[0])}`,
    );
  for (const termOrder of [[], ["CLK", "INN", "INP", "OUTN", "OUTP"]]) {
    // (one from before says nothing about a new pin)
    const libraries = samples();
    Object.assign(libraries.comp_lib.strongarm, { form: [], rules: { hspiceD: { termOrder } } });
    const d = await desk(t, { libraries });
    const { pins } = d.v.file("comp_lib", "strongarm", "symbol").what;
    const look = () => {
      d.v.memory.length = 0;
      return d.sync.look();
    };
    await d.change(
      [PINS, "strongarm clk en inn trim inp outn outp"],
      [CALL, "xi0 clk clk vin vtrim vip net10"],
    ); // (one on the net of another pin, one on a new net)
    await look();
    assert.deepEqual(d.list(), rows("hand (the symbol of strongarm has no pin NAME yet)"));
    Object.assign(pins, { EN: [40, -80], TRIM: [80, -80] });
    await look();
    assert.deepEqual(d.list(), rows("do"));
    await d.sync.change();
    await d.sync.keep();
    assert.deepEqual([d.list(), d.again()], [rows("done"), []]);
    await d.sync.take(); // (the netlist as it is now, and then one of them goes again)
    await d.change([" trim ", " "], [" vtrim ", " "]);
    await look();
    assert.deepEqual(d.list(), [
      "tb_comp xi0 pin trim: vtrim ->  hand (the symbol of strongarm still has this pin)",
    ]);
    delete pins.TRIM;
    await look();
    assert.deepEqual(d.list(), ["tb_comp xi0 pin trim: vtrim ->  done"]);
  }
});

it("neither the names of the pins nor their order are known: a net tells which one it is, if no other pin can be on it", async (t) => {
  const libraries = samples();
  const { schematic } = libraries.comp_lib.tb_comp;
  const isOfC1 = ([, [x]]) => x > 720;
  const rows = (...states) =>
    [`c0 pin 1: q<0> -> net10 ${states[0]}`, `c1 pin 2: 0 -> q<1> ${states[1]}`].map(
      (line) => `tb_comp ${line}`,
    );
  delete libraries.analogLib.cap.rules;
  libraries.comp_lib.tb_comp = {
    schematic: {
      ...schematic,
      labels: schematic.labels.map((one) => (isOfC1(one) ? ["gnd!", ...one.slice(1)] : one)),
    },
  }; // (both of its ends are on ground)
  const d = await desk(t, { libraries });
  await d.change(["c0 q<0> gnd!", "c0 net10 gnd!"], ["c1 gnd! gnd!", "c1 gnd! q<1>"]);
  await d.sync.look();
  assert.deepEqual(d.list(), rows("do", "hand (it is not clear which pin of C1 this is)"));
  // the designer does it in Virtuoso: the end that is on ground still is not the one
  d.schematic("tb_comp").labels.find(isOfC1)[0] = "q<1>";
  d.v.memory.length = 0;
  await d.sync.look();
  assert.deepEqual(d.list(), rows("do", "done"));
});

it("the pins of a device of a kit have other names in its cell: the order tells them, also with an expression for the bulk", async (t) => {
  const libraries = samples();
  const cell = ".subckt nch 1 2 3 4 l=1 w=1 m=1\nr1 1 3 1k\n.ends\n\n";
  libraries.tech.nch.rules.hspiceD.termOrder = ["D", "G", "S", ["progn", "bn"]];
  const d = await desk(t, {
    libraries,
    isKit: true,
    text: netlist(new Cadence(samples()), "comp_lib", "tb_comp").replace(
      "** Library",
      `${cell}** Library`,
    ),
  });
  // (two pins were on ground, so the net does not tell it)
  await d.change(["mm7 net1 clk gnd! gnd!", "mm7 net1 clk net3 gnd!"]);
  await d.sync.look();
  assert.deepEqual(d.list(), ["strongarm mm7 pin 3: 0 -> net3 do"]);
  await d.sync.change();
  await d.sync.keep();
  assert.match(d.netlist(), /^mm7 net1 clk net3 gnd! /m);
});

it("a cell with a parameter: formulas go over as they are written, also those of a new device", async (t) => {
  const d = await desk(t, { libraries: sized() });
  const partsOf = (name) => d.schematic(name).parts;
  await d.change(
    [
      "gnd! gnd! nch l=30e-9 w='wn' m=1",
      "gnd! gnd! nch l=30e-9 w='2 * wn' m=1\nmm5 y a gnd! gnd! nch l=30e-9 w='wn\n+ + 1u' m=1",
    ],
    ["q<0> inv wn=1e-6", "q<0> inv wn='wx / 2'"],
    [
      "q<1> inv wn=1e-6",
      "q<1> inv wn='wx / 2'\nxi7 net10 q7 inv wn='3 * wx'\nr3 q7 gnd! '2 * rx'\nv5 vb gnd! DC='vh / 2'",
    ],
  );
  await d.sync.look();
  assert.deepEqual(d.list().sort(), [
    "inv mm0 value w: wn -> 2 * wn do",
    "inv mm5 new mm5:  -> nch l=30e-9 w=wn + 1u do",
    "tb_comp r3 new r3:  -> r=2 * rx do",
    "tb_comp v5 new v5:  -> dc=vh / 2 do",
    "tb_comp xi1<0> value wn: 1e-6 -> wx / 2 do",
    "tb_comp xi1<1> value wn: 1e-6 -> wx / 2 do",
    "tb_comp xi7 new xi7:  -> inv wn=3 * wx do",
  ]);
  await d.sync.change();
  assert.deepEqual(
    d.list().filter((line) => !/ is$/.test(line)),
    [],
  ); // (what is there now is compared with the netlist)
  await d.sync.keep();
  assert.deepEqual(
    [
      partsOf("inv").M0[4].w,
      partsOf("inv").M5[4].w,
      partsOf("tb_comp")["I1<0:1>"][4].wn,
      partsOf("tb_comp").I7[4].wn,
      partsOf("tb_comp").R3[4].r,
      partsOf("tb_comp").V5[4].vdc,
    ],
    ['2 * pPar("wn")', 'pPar("wn") + 1u', "wx / 2", "3 * wx", "2 * rx", "vh / 2"],
  );
  assert.deepEqual(d.again(), []);
});

it("waveforms: a formula with blanks is one value, and a PWL goes over as a whole or not at all", async (t) => {
  const d = await desk(t);
  const PULSE = "PULSE 0 900e-3 1e-9 20e-12 20e-12 480e-12 1e-9";
  const points = (n) =>
    Array.from({ length: n }, (_, k) => `${k}e-9 ${k % 2 ? "'vh / 2'" : 0}`).join(" ");
  await d.change(
    [PULSE, "PULSE 0 '0.9 * vh' 1e-9 20e-12 20e-12"],
    [
      "v0 vip vin",
      `v5 n5 gnd! SIN 'vh / 2' 0.4 1e9\nv6 n6 gnd! PWL ${points(4)}\nv7 n7 gnd! PWL ${points(20)}\nv0 vip vin`,
    ],
  );
  await d.sync.look();
  const [{ rows }] = d.view().sheets;
  assert.deepEqual(
    d.list().filter((line) => /v1/.test(line)),
    [
      "tb_comp v1 value v2: 900e-3 -> 0.9*vh do",
      "tb_comp v1 value pw: 480e-12 ->  do",
      "tb_comp v1 value per: 1e-9 ->  do",
    ],
  );
  assert.deepEqual(
    rows
      .filter(({ is }) => is === "new")
      .map(({ element, items }) => [element, ...items.map(({ state, why }) => why || state)]),
    [
      ["v5", "do"],
      ["v6", "do"],
      ["v7", "do", "its form cannot hold this waveform"],
    ],
  );
  await d.sync.change();
  await d.sync.keep();
  const { V1, V5, V6, V7 } = d.schematic("tb_comp").parts;
  assert.deepEqual(
    [V1[4], V5[4], V7[4]],
    [
      { v1: "0", v2: "0.9*vh", td: "1n", tr: "20p", tf: "20p", pw: "", per: "" },
      { sinedc: "vh/2", va: "400m", freq: "1G" },
      {},
    ],
  );
  assert.deepEqual(V6[4], {
    tvpairs: "4",
    t1: "0",
    v1: "0",
    t2: "1n",
    v2: "vh/2",
    t3: "2n",
    v3: "0",
    t4: "3n",
    v4: "vh/2",
  });
  // that one is left to the designer: it stays in the list until they have done it
  assert.deepEqual([d.again().map((line) => line.slice(0, 9)), d.view().count], [[": v7 wave"], 1]);
  await d.read();
  await d.sync.look();
  assert.deepEqual(
    d
      .view()
      .sheets[0].rows.map(({ element, state, items }) => [
        element,
        state,
        ...items.map((one) => one.state),
      ]),
    [["v7", "hand", "is", "hand"]],
  );
  await d.sync.settle(IDS.tb_comp, "v7");
  await d.read();
  assert.deepEqual([d.view().count, d.view().sheets], [0, []]);
});

it("values that the form of a new device does not have, or does not take", async (t) => {
  const d = await desk(t);
  const of = (name) =>
    d
      .list()
      .filter((line) => line.includes(` ${name} value `))
      .map((line) => line.replace(/^.* value /, ""));
  await d.change([
    "c1 q<1> gnd! 5e-15",
    "c1 q<1> gnd! 5e-15\nc7 q<1> gnd! 5e-15 tc1=1e-3 m=1\nv7 n7 gnd! DC=1 m=1\nxi7 net10 q7 inv wn=1e-6",
  ]);
  await d.sync.look();
  assert.deepEqual(
    [of("c7"), of("v7"), of("xi7")],
    [
      ["tc1:  -> 1e-3 hand (its form has no field for tc1)"],
      [],
      ["wn:  -> 1e-6 hand (its form has no field for wn)"],
    ],
  ); // (m=1 is so without a field)
});

it("values of the layout, commands, parameters and new cells", async (t) => {
  const d = await desk(t);
  await d.change(["nch l=30e-9 w=4e-6 m=2", "nch l=30e-9 w=4e-6 m=2 ad=1e-12 as=1e-12"]);
  assert.deepEqual([d.view().count, d.view().sheets], [0, []]); // (the kit works them out)
  await d.change(
    [".TRAN 10e-12 20e-9 START=0.0", ".TRAN 10e-12 40e-9 START=0.0\n.PARAM vcm=0.5"],
    [".END\n", "xi9 clk net77 buf\n.subckt buf a y\nr1 a y 1000\n.ends buf\n.END\n"],
  );
  await d.sync.look();
  const { new: added, params, lines, count } = d.view();
  assert.deepEqual(
    [added.map(({ cell }) => cell), params, lines.length, d.list(), count],
    [
      ["buf"],
      [["vcm", "", "0.5"]],
      1,
      ["tb_comp xi9 new xi9:  -> buf hand (no library has a symbol for buf yet)"],
      2,
    ],
  );
});

it("a net becomes one of all levels", async (t) => {
  const d = await desk(t);
  const [line] = /^\.GLOBAL .*$/m.exec(d.was);
  await d.change([line, `${line} vss! net77`]); // (vss! is one in Virtuoso by its name)
  const { globals, lines, count, sheets } = d.view();
  assert.deepEqual([globals, lines, count, sheets], [[["", ".global net77"]], [], 1, []]);
  await d.sync.take();
  assert.equal(d.view().count, 0);
});

// Netlists that are changed at random. After it the netlist that Virtuoso writes has to be the same
// circuit, as far as it could be brought over
it("random changes, in both ways in which Virtuoso can treat labels and buses", async (t) => {
  let seed = 11;
  let whole = 0;
  const chance = (n) => {
    seed = (seed * 1103515245 + 12345) % 2147483648;
    return Math.floor((seed / 2147483648) * n);
  };
  const one = (all) => all[chance(all.length)];
  const mutate = (text) => {
    const lines = text.split("\n");
    const rows = [];
    let cell = "";
    lines.forEach((line, k) => {
      const [, name] = /^\.subckt (\S+)/.exec(line) || [];
      if (name) cell = name;
      if (/^\.ends/.test(line)) cell = "";
      if (/^[mc]/.test(line)) rows.push([cell, k]);
    });
    const [own, k] = one(rows);
    const nets = [
      ...new Set(
        rows
          .filter(([other]) => other === own)
          .flatMap(([, n]) => lines[n].split(" ").slice(1, lines[n][0] === "m" ? 5 : 3)),
      ),
    ];
    const words = lines[k].split(" ");
    const pins = words[0][0] === "m" ? 4 : 2;
    const what = chance(4);
    if (what === 0 && rows.length > 6) return lines.filter((_, n) => n !== k).join("\n");
    if (what === 1) words[1 + chance(pins)] = one(nets);
    else if (what === 2) {
      const last = words.length - 1;
      const value = `${1 + chance(90)}e-${pins === 2 ? 15 : 7}`;
      const text = chance(3) ? value : `'${value}~*~wn'`;
      words[pins === 2 ? 3 : 7] = pins === 2 ? text : `w=${text}`;
      if (pins === 4) words[last] = `m=${1 + chance(6)}`;
    } else {
      const fresh = [...words];
      fresh[0] = `${words[0].replace(/\d+$/, "")}${20 + chance(900)}`;
      for (let pin = 1; pin <= pins; pin++) if (chance(2)) fresh[pin] = one(nets);
      lines.splice(k + 1, 0, fresh.join(" "));
      return lines.join("\n");
    }
    lines[k] = words.join(" ");
    return lines.join("\n");
  };
  // Some transistors of a cell get each other's names: the last one that of the first, or a new
  // one, or it is gone. A new transistor can have the name that is free then. The same with the
  // nets inside of the cell
  const renamed = (text) => {
    const mixed = (all) =>
      all
        .map((what) => [chance(1e6), what])
        .sort((a, b) => a[0] - b[0])
        .map(([, what]) => what);
    const start = one([".subckt strongarm ", ".subckt inv "]);
    const lines = text.split("\n");
    const from = lines.findIndex((line) => line.startsWith(start));
    const to = lines.findIndex((line, k) => k > from && /^\.ends/.test(line));
    const ports = lines[from].split(" ").slice(2);
    const devices = lines
      .slice(from + 1, to)
      .filter((line) => /^mm/.test(line))
      .map((line) => line.split(" "));
    const some = mixed(devices).slice(0, chance(2) * (2 + chance(3)));
    const names = some.map(([name]) => name);
    const last = one(["the first", "new", "gone"]);
    for (const [k, words] of some.entries()) {
      words[0] = names[k + 1] || (last === "the first" ? names[0] : `mm${60 + chance(30)}`);
      if (chance(2)) words[7] = `w=${1 + chance(90)}e-7`;
    }
    const all = devices.filter((words) => last !== "gone" || words !== some[some.length - 1]);
    if (some.length && last !== "the first" && chance(2)) {
      const fresh = [names[0], ...some[0].slice(1)];
      fresh[1 + chance(4)] = one(all)[1 + chance(4)];
      all.push(fresh);
    }
    const inner = [...new Set(all.flatMap((words) => words.slice(1, 5)))].filter(
      (net) => !ports.includes(net) && !/!$/.test(net),
    );
    const nets = mixed(inner).slice(0, chance(4));
    const isRing = chance(2) > 0;
    const now = new Map(nets.map((net, k) => [net, nets[k + 1] || (isRing ? nets[0] : "tail")]));
    for (const words of all) {
      for (let pin = 1; pin < 5; pin++) words[pin] = now.get(words[pin]) || words[pin];
    }
    // (a new net, with the name that is free)
    if (nets.length && !isRing) one(all)[1 + chance(3)] = nets[0];
    return [
      ...lines.slice(0, from + 1),
      ...lines.slice(from + 1, to).filter((line) => !/^mm/.test(line)),
      ...all.map((words) => words.join(" ")),
      ...lines.slice(to),
    ].join("\n");
  };
  for (let round = 0; round < 40; round++) {
    const d = await desk(t, {
      libraries: round % 8 > 3 ? sized() : samples(),
      options: { labelsFollow: round % 2 > 0, isRepeated: round % 4 > 1 },
      isKit: round % 3 > 1,
    });
    let text = round < 16 ? d.was : renamed(d.was);
    for (let n = round < 16 ? 1 + chance(5) : chance(2); n; n--) text = mutate(text);
    d.write(text.replace(/~/g, " ")); // (a formula with blanks is one word above)
    await d.read();
    await d.sync.look();
    const before = d.list();
    await d.sync.change();
    assert.equal(d.view().fault, undefined);
    const after = d.list();
    const byHands = before.filter((line) => !/ do( |$)/.test(line));
    for (const [k, line] of before.entries()) {
      if (/ do( |$)/.test(line)) assert.match(after[k], / is( |$)/, `round ${round}: ${line}`);
    }
    await d.sync.keep();
    assert.equal(
      unsaved(d),
      "",
      `round ${round}: ${JSON.stringify(d.view().sheets.map(({ said }) => said))}`,
    );
    if (!byHands.length) {
      whole++;
      assert.deepEqual(
        d.again().filter((line) => !/is in one of them only/.test(line)),
        [],
        `round ${round}: ${before.join("; ")}`,
      );
    }
    await d.read();
    await d.sync.look();
    assert.deepEqual(
      d
        .list()
        .filter((line) => / do( |$)/.test(line) || (!byHands.length && !/ is( |$)/.test(line))),
      [],
      `round ${round}: ${before.join("; ")}`,
    );
  }
  assert.ok(whole > 25, `${whole} of 40 came over as a whole`);
});
