// The functions of ../virtuoso.il one by one: those for the way back from a schematic, and those
// that change it
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Fault } = require("../bridge");
const { valueOf, written } = require("../virtuoso");
const { Cadence } = require("./cadence");
const { Direct } = require("./desk");
const { samples, nested, calls } = require("./library");
const { SkillError } = require("./skill");

const skill = fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8");
const HERE = `"comp_lib" "strongarm" "schematic"`;
const WIDTH = '("value" "M7" (("w" "4u" "8u")))';
function start() {
  const v = calls(new Cadence(samples()));
  v.ask(skill);
  const ask = (line) => Object.fromEntries(valueOf(v.ask(line)));
  const own = () => v.held("comp_lib", "strongarm", "schematic");
  return {
    v,
    ask,
    own,
    file: v.file("comp_lib", "strongarm", "schematic"),
    read: () => ask(`CwbRead(${HERE} nil nil t 'hspiceD)`),
    change: (steps, shown = "nil") => ask(`CwbChange(${HERE} '(${steps}) ${shown})`),
    state: () => ask(`CwbStates('((${HERE})))`).states[0].slice(0, 2),
    has: (name) => own().insts.some((one) => one.name === name),
    byHand: {
      save: () => v.save(own()),
      drop: (name) =>
        v.functions.dbDeleteObject[1](own().insts.find((one) => one.name === name).thing),
    },
  }; // (what the designer does there)
}

test("the names that it uses are its own", () => {
  assert.deepEqual(
    [...skill.matchAll(/^procedure\((\w+)/gm)]
      .map(([, name]) => name)
      .filter((name) => !/^Cwb[A-Z]/.test(name)),
    [],
  );
  assert.deepEqual(
    [...new Cadence(samples()).unknown(skill)],
    [
      "CwbVersion",
      "CwbPosts",
      "CwbBars",
      "CwbItem",
      "CwbNote",
      "CwbNetlistItem",
      "CwbToolbar",
      "CwbNetlistAction",
      "CwbQuestion",
      "CwbCopied",
    ],
  ); // (functions that the stand-in does not know, and variables that are not local)
});

test("a schematic that is open for reading is changed, looked at, changed again and saved", () => {
  const { v, ask, own, file, read, change, state } = start();
  v.ask(`CwbJump(${HERE} nil nil)`);
  assert.equal(own().mode, "r");
  assert.deepEqual(
    [change('("drop" "M8")').state, own().mode, state()],
    ["changed", "a", [true, true]],
  );
  const { edited, ours } = read();
  assert.deepEqual([edited, ours], [true, true]);
  assert.equal(change(WIDTH, `'("M7")`).state, "changed");
  assert.deepEqual([file.what.parts.M7[4].w, "M8" in file.what.parts], ["4u", true]); // (not saved)
  assert.equal(ask(`CwbKeep(${HERE})`).state, "saved");
  assert.deepEqual(
    [
      own().mode,
      state(),
      file.what.parts.M7[4].w,
      file.what.parts.M7[4].fw,
      "M8" in file.what.parts,
    ],
    ["r", [true, null], "8u", "8u", false],
  ); // (the width of a finger follows from the form)
});

test("taken back, and open as it was before", () => {
  const { v, ask, own, change, state, has } = start();
  v.ask(`CwbJump(${HERE} nil nil)`);
  change('("drop" "M8")');
  assert.deepEqual(
    [ask(`CwbBack(${HERE})`).state, own().mode, has("M8"), state()],
    ["back", "r", true, [true, null]],
  );
});

test("a jump to a schematic that is changed and not saved loses nothing", () => {
  const { v, ask, own, change, state, has, file } = start();
  change('("drop" "M8")', `'("M7")`);
  const cv = own();
  const windows = v.windows.length;
  const there = ask(`CwbJump(${HERE} '(("mm7" "nch")) nil)`);
  assert.deepEqual(
    [there.found, own() === cv, own().mode, state(), v.windows.length],
    [[["mm7", "M7", "M7"]], true, "a", [true, true], windows],
  );
  assert.deepEqual(
    [has("M8"), "M8" in file.what.parts, ask(`CwbKeep(${HERE})`).state, "M8" in file.what.parts],
    [false, true, "saved", false],
  );
});

test("a schematic that somebody has open, or that nobody may write, is not touched", () => {
  const { v, file, change } = start();
  file.lock = "LoginName anna\nHostName ws12\nProcessIdentifier 4711\n";
  assert.deepEqual([change('("drop" "M8")').state, v.windows.length], ["locked", 0]);
  file.lock = "";
  file.isReadOnly = true;
  assert.equal(change('("drop" "M8")').state, "locked");
});

// ------------------------------------------------------------------- a copy of a schematic

const of = (records, kind) => records.filter(([is]) => is === kind);
const copyOf = (ask, cell = "tb_comp", known = "nil", size = 1000000) =>
  ask(`CwbCopy("comp_lib" "${cell}" "schematic" ${known} 'hspiceD ${size})`);
// What belongs to a symbol: its own record, and the pins and figures after it
const symbolOf = (records, cell) => {
  const at = records.findIndex(([kind, , name]) => kind === "symbol" && name === cell);
  const next = records.findIndex(([kind], k) => k > at && !/^(pin|shape)$/.test(kind));
  return records.slice(at, next);
};

test("a copy: how each cell is drawn, where the devices are, the wires and all texts", () => {
  const { v, ask } = start();
  const { state, unit, edited, current, saved, files, trouble, count, next, records } = copyOf(
    ask,
    "inv",
  );
  assert.deepEqual(
    [state, unit, edited, current, saved, trouble, next, count],
    ["copied", 160, null, true, 1741000000, null, null, records.length],
  );
  assert.deepEqual(
    files.map(([lib, cell, view]) => `${lib}/${cell}/${view}`),
    [
      "comp_lib/inv/schematic",
      "tech/pch/symbol",
      "tech/nch/symbol",
      "analogLib/vdd/symbol",
      "analogLib/gnd/symbol",
      "basic/ipin/symbol",
      "basic/opin/symbol",
    ],
  );
  // a cell in places of its own: its box and its body, what stands for cdsParam(1) and so on, and
  // the rules of the netlister
  const [symbol, ...rest] = symbolOf(records, "nch");
  const figure = (type, purpose = "drawing") =>
    of(rest, "shape").filter((one) => one[3] === type && one[2] === purpose);
  assert.deepEqual(symbol, [
    "symbol",
    "tech",
    "nch",
    "symbol",
    [
      [-4, -44],
      [110, 44],
    ],
    [
      [0, -40],
      [40, 40],
    ],
    [
      ["model", true, "nch"],
      ["w", null, "200n"],
      ["l", null, "30n"],
    ],
    [[null, { word: "nf" }, { word: "fingers" }], ["D", "G", "S", "B"].map((word) => ({ word }))],
  ]);
  assert.deepEqual(of(rest, "pin"), [
    [
      "pin",
      "D",
      [
        [36, 36],
        [44, 44],
      ],
    ],
    [
      "pin",
      "G",
      [
        [-4, -4],
        [4, 4],
      ],
    ],
    [
      "pin",
      "S",
      [
        [36, -44],
        [44, -36],
      ],
    ],
    [
      "pin",
      "B",
      [
        [36, -4],
        [44, 4],
      ],
    ],
  ]);
  assert.deepEqual(
    [
      figure("line").length,
      figure("polygon"),
      rest.filter(([, layer]) => layer === "instance" || layer === "pin"),
    ],
    [
      6,
      [
        [
          "shape",
          "device",
          "drawing",
          "polygon",
          [
            [38, -16],
            [30, -12],
            [30, -20],
          ],
        ],
      ],
      [],
    ],
  ); // (its pins, and the box that selects it, are no figures)
  assert.deepEqual(
    [
      figure("label", "drawing7"),
      figure("label").map((one) => one[4]),
      figure("label", "drawing8").map((one) => one[4]),
    ],
    [
      [
        [
          "shape",
          "annotate",
          "drawing7",
          "label",
          "cdsName()",
          [46, 14],
          "lowerLeft",
          "R0",
          0.0625,
          "ILLabel",
        ],
      ],
      ["cdsParam(1)", "cdsParam(2)", "cdsParam(3)"],
      ['cdsTerm("D")', 'cdsTerm("G")', 'cdsTerm("S")', 'cdsTerm("B")'],
    ],
  );
  // the schematic. A device has a net for each pin of its symbol, and those of its values that the
  // texts of the symbol ask for
  assert.deepEqual(of(records, "device"), [
    ["device", "M1", 0, [160, 200], "R0", 1, null, ["vdd!", "A", "Y", "vdd!"], [["w", "600n"]]],
    ["device", "M0", 1, [160, 80], "R0", 1, null, ["Y", "A", "gnd!", "gnd!"], [["w", "300n"]]],
    ["device", "VDD", 2, [200, 280], "R0", 1, null, ["vdd!"], null],
    ["device", "GND", 3, [200, 0], "R0", 1, null, ["gnd!"], null],
  ]);
  assert.deepEqual(of(records, "port"), [
    [
      "port",
      "A",
      "A",
      1,
      [
        [
          [76, 136],
          [84, 144],
        ],
      ],
      [4, [80, 140], "R0"],
    ],
    [
      "port",
      "Y",
      "Y",
      1,
      [
        [
          [316, 136],
          [324, 144],
        ],
      ],
      [5, [320, 140], "R0"],
    ],
  ]);
  assert.deepEqual(
    [of(records, "wire").length, of(records, "wire")[1], of(records, "dot").length],
    [
      8,
      [
        "wire",
        [
          [160, 200],
          [120, 200],
          [120, 80],
          [160, 80],
        ],
        "A",
        null,
      ],
      4,
    ],
  );
  assert.deepEqual(of(records, "note"), [
    ["note", "pin", "label", "textDisplay", "A", [64, 140], "centerRight", "R0", 0.0625],
    ["note", "pin", "label", "textDisplay", "Y", [336, 140], "centerLeft", "R0", 0.0625],
    [
      "note",
      "text",
      "drawing",
      "label",
      "The output stage.\nBoth are of minimum length",
      [80, 340],
      "lowerLeft",
      "R0",
      0.125,
      "normalLabel",
    ],
    [
      "note",
      "text",
      "drawing",
      "line",
      [
        [80, 330],
        [320, 330],
      ],
    ],
  ]); // (a text that is hidden there is not told)
  // names of wires belong to their wires, an array is one device, and the other kinds of figures
  const all = copyOf(ask).records;
  assert.deepEqual(
    [of(all, "label")[6], of(all, "wire")[6], of(all, "device")[1]],
    [
      ["label", "q<0:1>", [404, 7], "lowerLeft", "R0", 0.0625, 6],
      [
        "wire",
        [
          [400, 0],
          [460, 0],
        ],
        "q<0:1>",
        null,
      ],
      ["device", "I1<0:1>", 1, [320, 0], "R0", 2, null, ["net10,net11", "q<0:1>"], null],
    ],
  );
  assert.deepEqual(
    [
      symbolOf(all, "cap").find((one) => one[3] === "arc"),
      symbolOf(all, "vdc").find((one) => one[3] === "ellipse"),
      symbolOf(all, "strongarm").find((one) => one[3] === "rect"),
    ],
    [
      [
        "shape",
        "device",
        "drawing",
        "arc",
        [
          [-20, -72],
          [20, -32],
        ],
        0.7,
        2.44,
      ],
      [
        "shape",
        "device",
        "drawing",
        "ellipse",
        [
          [-16, -46],
          [16, -14],
        ],
      ],
      [
        "shape",
        "device",
        "drawing",
        "rect",
        [
          [0, -60],
          [120, 60],
        ],
      ],
    ],
  );
  // it was only read: no window came, it is not in memory any more, and its file is as it was
  assert.deepEqual(
    [
      v.windows.length,
      v.held("comp_lib", "inv", "schematic"),
      v.held("comp_lib", "tb_comp", "schematic"),
      v.boxes,
    ],
    [0, undefined, undefined, []],
  );
});

test("a long copy comes in parts, and the last two of them can still be asked for", () => {
  const { v, ask } = start();
  const whole = copyOf(ask).records;
  const more = (number, from, size = 2000) => {
    const text = v.ask(`CwbMore(${number} ${from} ${size})`);
    return text === "nil" ? undefined : Object.fromEntries(valueOf(text));
  };
  const one = copyOf(ask, "tb_comp", "nil", 500);
  const all = [...one.records];
  let parts = 1;
  for (let { next } = one; next; parts++) {
    const some = more(one.number, next);
    all.push(...some.records);
    ({ next } = some);
  }
  assert.ok(parts > 3 && one.records.length < 20, `${parts} parts`);
  assert.deepEqual(all, whole);
  // (one that is told at once takes no place)
  const second = copyOf(ask, "inv", "nil", 500);
  copyOf(ask);
  assert.deepEqual(
    [
      second.number - one.number,
      more(one.number, 100) !== undefined,
      more(second.number, 70).records.length,
    ],
    [1, true, 8],
  );
  copyOf(ask, "tb_comp", "nil", 500);
  assert.deepEqual(
    [more(one.number, 100), more(second.number, 70) !== undefined],
    [undefined, true],
  );
});

test("a long copy over the bridge: its parts are put together, and what Virtuoso has forgotten meanwhile is copied anew", async () => {
  // (a schematic with so many devices that it does not go into one answer)
  const all = samples();
  const { tb_comp } = all.comp_lib;
  const { schematic } = tb_comp;
  const from = { lib: "comp_lib", cell: "tb_comp", view: "schematic" };
  schematic.parts = {
    ...schematic.parts,
    ...Object.fromEntries(
      Array.from({ length: 4000 }, (_, k) => [
        `R${k}`,
        [
          "analogLib",
          "res",
          [2000 + 200 * (k % 60), -200 * Math.floor(k / 60)],
          "R0",
          { r: `${k}` },
        ],
      ]),
    ),
  };
  const v = calls(new Cadence(all));
  const virtuoso = new Direct(v);
  const { state, count, records, files } = await virtuoso.copy(from, undefined, "hspiceD");
  const asked = virtuoso.lines.filter((line) => /CwbMore\(\d+ \d+ 200000\)/.test(line)).length;
  assert.deepEqual(
    [state, records.length, of(records, "device").filter(([, name]) => /^R\d/.test(name)).length],
    ["copied", count, 4000],
  );
  assert.ok(
    asked > 0 && v.held("comp_lib", "tb_comp", "schematic") === undefined,
    `${asked} more parts`,
  );
  assert.deepEqual(await virtuoso.copy(from, files, "hspiceD"), { state: "same", records: [] });
  // somebody else copies two others while its parts come
  const { to } = virtuoso;
  let turns = 0;
  virtuoso.to = function (bridge, line, ...more) {
    if (turns++ === 0) {
      for (let k = 0; k < 2; k++) v.ask(`CwbCopy("comp_lib" "inv" "schematic" nil 'hspiceD 500)`);
    }
    return to.call(this, bridge, line, ...more);
  };
  virtuoso.lines.length = 0;
  assert.deepEqual((await virtuoso.copy(from, undefined, "hspiceD")).records, records);
  assert.equal(virtuoso.lines.filter((line) => line.includes("CwbCopy(")).length, 2);
});

test("a copy is told again only when one of its files is another one", () => {
  const { v, ask, change } = start();
  const known = (files) => written(files);
  const first = copyOf(ask, "strongarm").files;
  const again = (files = first) => copyOf(ask, "strongarm", `'${known(files)}`);
  assert.deepEqual(again(), { state: "same" });
  assert.equal(v.held("comp_lib", "strongarm", "schematic"), undefined);
  v.file("tech", "nch", "symbol").time += 5; // (somebody has drawn this symbol anew)
  const second = again();
  assert.deepEqual(
    [second.state, second.files.find(([, cell]) => cell === "nch")[3], again(second.files).state],
    ["copied", 1741000005, "same"],
  );
  // while there are changes that are not saved, it is told each time, as it is now
  change('("drop" "M8")');
  const now = again(second.files);
  assert.deepEqual(
    [
      now.state,
      now.edited,
      now.files[0],
      of(now.records, "device").some(([, name]) => name === "M8"),
    ],
    ["copied", true, ["comp_lib", "strongarm", "schematic", null], false],
  );
  assert.equal(again(now.files).state, "copied");
});

test("a copy of what is not there, and of a device whose symbol cannot be found", () => {
  const { v, ask, own } = start();
  const absent = (lib, cell, view) => {
    const { state, what, views } = ask(`CwbCopy("${lib}" "${cell}" "${view}" nil 'hspiceD 1000)`);
    return [state, what, views];
  };
  assert.deepEqual(
    [
      absent("other_lib", "inv", "schematic"),
      absent("comp_lib", "nothing", "schematic"),
      absent("comp_lib", "inv", "schematic_old"),
      absent("comp_lib", "inv", "symbol"),
    ],
    [
      ["absent", "library", null],
      ["absent", "cell", null],
      ["absent", "view", ["schematic", "symbol"]],
      ["absent", "schematicSymbol", ["schematic", "symbol"]],
    ],
  );
  v.ask(`CwbJump(${HERE} nil nil)`);
  own().insts.find(({ name }) => name === "M7").thing.facts.master = null;
  const { state, records } = copyOf(ask, "strongarm");
  assert.deepEqual(
    [state, of(records, "lost"), of(records, "device").length],
    [
      "copied",
      [
        [
          "lost",
          "M7",
          "tech",
          "nch",
          "symbol",
          [380, 0],
          "R0",
          1,
          null,
          [
            [376, -44],
            [490, 44],
          ],
          [
            ["D", "net1"],
            ["G", "CLK"],
            ["S", "gnd!"],
            ["B", "gnd!"],
          ],
        ],
      ],
      10,
    ],
  );
  assert.equal(own().mode, "r"); // (the one that is open stays open)
});

// ------------------------------------------------------------------- the way back

const ENTRY = "Show in Circuit Workbench";
const BUTTON = "HSPICE Netlist";
const NETLIST = "HSPICE Netlist in Circuit Workbench";
const entriesOf = (v, text = ENTRY) =>
  [...v.menus.read, ...v.menus.edit].map(
    ([, { items }]) => items.filter((one) => one.text === text).length,
  );
const buttonsOf = (v) =>
  v.windows.map(({ bars }) => bars.flatMap(({ items }) => items.map(({ text }) => text)).join());
// Virtuoso with a folder for what it writes. `wish()`: what is in the file, without the number and
// the time of the wish. (`post` has all)
function startBack(t, options) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "back-"));
  const post = path.join(folder, "wanted");
  const v = calls(new Cadence(nested(), options));
  t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
  v.home = folder;
  v.ask(skill);
  return {
    v,
    folder,
    post,
    ask: (line) => Object.fromEntries(valueOf(v.ask(line))),
    enter: (file = post, start) =>
      Object.fromEntries(
        valueOf(
          v.ask(start === undefined ? `CwbMenu("${file}")` : `CwbEnter("${file}" "${start}")`),
        ),
      ),
    open: (cell) => v.ask(`CwbJump("comp_lib" "${cell}" "schematic" nil nil)`),
    isThere: () => fs.existsSync(post),
    wish: () => {
      const { count, asked, ...what } = Object.fromEntries(valueOf(fs.readFileSync(post, "utf8")));
      return what;
    },
  };
}

const TOLD = [
  'Circuit Workbench: a right click in a schematic has the entry "Show in Circuit Workbench".\n',
  'Circuit Workbench: the toolbar of a schematic has the button "HSPICE Netlist".\n',
];
test("the menus of a right click get our entry once, whatever they tell of what is in them", (t) => {
  for (const menusTell of ["items", "names", "nothing"]) {
    const { v, enter, open } = startBack(t, { menusTell });
    assert.deepEqual(
      [enter(), v.told],
      [{ state: "later", trouble: null, button: "later", buttonTrouble: null }, []],
    ); // (no schematic is open yet, so there are no menus)
    open("tb_comp");
    assert.deepEqual(
      [enter().state, enter("/tmp/other").state, v.triggers.length, new Set(entriesOf(v)), v.told],
      ["there", "there", 1, new Set([1]), TOLD],
    );
    const both = [...v.menus.read.keys()].map((kind) =>
      /^sch(None|Standard)$/.test(kind) ? 1 : 0,
    ); // (the netlist is of the schematic, not of what is under the mouse)
    assert.deepEqual(entriesOf(v, NETLIST), [...both, ...both]);
    // a newer version of the definitions comes, and the older one goes on where it was
    v.ask(
      skill.replaceAll(
        /\bCwbVersion (=+) (\d+)/g,
        (_, is, version) => `CwbVersion ${is} ${+version + 1}`,
      ),
    );
    assert.deepEqual(
      [
        enter().state,
        v.triggers.length,
        new Set(entriesOf(v)),
        buttonsOf(v),
        v.told.length,
        valueOf(v.ask("CwbPosts")).length,
      ],
      ["there", 1, new Set([1]), [BUTTON], 2, 2],
    );
  }
});

test("a session with the version that had no button yet", (t) => {
  const { v, enter, open } = startBack(t, { menusTell: "nothing" });
  enter();
  open("tb_comp");
  // what that one has left: the menus alone, and one word for what was told
  v.values.set(
    "CwbFilled",
    v.values
      .get("CwbFilled")
      .filter(([, { name }]) => name === "CwbItem")
      .map(([menu]) => menu),
  );
  v.values.set("CwbTold", "there");
  for (const { items } of [...v.menus.read.values(), ...v.menus.edit.values()]) {
    if (items.at(-1).text === NETLIST) items.pop();
  }
  v.windows[0].bars = [];
  for (const name of ["CwbBars", "CwbStart", "CwbStarted"]) v.values.delete(name);
  v.told = [];
  v.ask(skill.replace(/CwbVersion == \d+/, "CwbVersion == 0"));
  assert.deepEqual(
    [enter(), new Set(entriesOf(v)), Math.max(...entriesOf(v, NETLIST)), buttonsOf(v), v.told],
    [
      { state: "there", trouble: null, button: "there", buttonTrouble: null },
      new Set([1]),
      1,
      [BUTTON],
      TOLD,
    ],
  );
});

test("each window with a schematic has the button once", (t) => {
  const { v, enter, open } = startBack(t);
  open("tb_chain"); // (this one was open before)
  assert.deepEqual([enter().button, buttonsOf(v)], ["there", [BUTTON]]);
  v.descend("I1"); // (Virtuoso reports the window again)
  v.descend("I2");
  open("strongarm");
  assert.deepEqual([enter().button, buttonsOf(v)], ["there", [BUTTON, BUTTON]]);
  v.shut(v.windows[1]);
  open("tb_comp");
  assert.deepEqual(
    [enter().button, buttonsOf(v), valueOf(v.ask("length(CwbBars)"))],
    ["there", [BUTTON, BUTTON], 2],
  ); // (what is closed is forgotten)
  // a Virtuoso that does not take it: the entry in the menus is there all the same
  for (const hiPlaceToolbar of [
    [null, () => null],
    [
      null,
      () => {
        throw new SkillError("hiPlaceToolbar", "no such window");
      },
    ],
  ]) {
    const other = startBack(t);
    other.v.functions.hiPlaceToolbar = hiPlaceToolbar;
    other.enter();
    other.open("tb_comp");
    const { state, trouble, button, buttonTrouble } = other.enter();
    assert.deepEqual([state, trouble, button, buttonsOf(other.v)], ["there", null, "failed", [""]]);
    assert.match(buttonTrouble, /hiPlaceToolbar/);
    assert.match(
      other.v.told.at(-1),
      /^Circuit Workbench: the toolbar of a schematic could not get its button\. (error: )?hiPlaceToolbar: /,
    );
  }
});

test("what is right-clicked, in which schematic, and on which way the designer came there", (t) => {
  for (const isUpward of [false, true]) {
    const { v, enter, open, wish } = startBack(t, { isUpward });
    const click = (name) => {
      v.rightClick(name, ENTRY);
      return wish();
    };
    const is = (cell, way, insts, nets) => ({
      lib: "comp_lib",
      cell,
      view: "schematic",
      way,
      insts,
      nets,
    });
    enter();
    open("tb_comp");
    assert.deepEqual(
      [click("I0"), click("I1<0:1>"), click()],
      [
        is("tb_comp", null, ["i0"], null),
        is("tb_comp", null, ["i1_0", "i1_1"], null),
        is("tb_comp", null, null, null),
      ],
    );
    v.descend("I1<0:1>", 1);
    const way = [["comp_lib", "tb_comp", "schematic", "i1_1"]];
    assert.deepEqual(
      [click("M0"), click("M0.G"), click("PIN_A"), click("A")],
      [
        is("inv", way, ["m0"], null),
        is("inv", way, ["m0"], null),
        is("inv", way, null, ["a"]),
        is("inv", way, null, ["a"]),
      ],
    );
    open("tb_chain");
    v.descend("I1");
    v.descend("I2");
    assert.deepEqual(
      click("M1"),
      is(
        "inv",
        [
          ["comp_lib", "tb_chain", "schematic", "i1"],
          ["comp_lib", "chain", "schematic", "i2"],
        ],
        ["m1"],
        null,
      ),
    );
    // edited in its place: what is selected is inside, and the window is that of the schematic
    // around it
    open("tb_comp");
    v.editInPlace("I0");
    assert.deepEqual(
      click("M9"),
      is("strongarm", [["comp_lib", "tb_comp", "schematic", "i0"]], ["m9"], null),
    );
  }
});

test("several devices and nets are selected: each one has its name once, and they stay in their order", (t) => {
  const { v, enter, open, wish } = startBack(t);
  enter();
  open("strongarm");
  v.select("M9", "M7", "M9.G", "M3.S", "net3", "PIN_CLK", "CLK", "net1");
  v.rightClick("M7", ENTRY);
  assert.deepEqual(
    [wish().insts, wish().nets],
    [
      ["m9", "m7", "m3"],
      ["net3", "clk", "net1"],
    ],
  );
  open("tb_comp");
  v.select("I1<0:1>", "I0");
  v.rightClick("I0", ENTRY);
  assert.deepEqual([wish().insts, wish().nets], [["i1_0", "i1_1", "i0"], null]);
});

test("a jump to devices and to a net that goes everywhere: all are selected, and the view is on the devices", () => {
  const { v } = start();
  const at = ([[x1, y1], [x2, y2]]) => [x1, y1, x2, y2].map(Math.round);
  const view = (insts, nets) => {
    v.windows[0].box = [
      [-9000, -9000],
      [-8000, -8000],
    ];
    v.ask(`CwbJump(${HERE} ${insts} ${nets})`);
    return [v.windows[0].chosen.length, at(v.windows[0].box)];
  };
  v.ask(`CwbJump(${HERE} '(("mm7" nil)) nil)`); // (a window that is new does not zoom at once)
  const [alone, both, net] = [
    view(`'(("mm9" nil) ("mm8" nil))`, "nil"),
    view(`'(("mm9" nil) ("mm8" nil))`, `'("vdd!")`),
    view("nil", `'("vdd!")`),
  ];
  assert.equal(alone[0], 2);
  assert.ok(both[0] > 10, "the wires of the net");
  assert.deepEqual(both[1], alone[1]);
  assert.ok(net[1][0] < alone[1][0] && net[1][2] > alone[1][2], "the net alone is seen as a whole");
});

const NONE =
  'No answer. Open the netlist that has this schematic there, and try again. The button "HSPICE Netlist" in the toolbar writes one.';
test("somebody takes the file away, or nobody does", (t) => {
  const { v, post, enter, open, isThere } = startBack(t);
  enter();
  open("strongarm");
  v.rightClick("M9", ENTRY);
  fs.rmSync(post); // (a window of ours has it)
  v.pass(6);
  assert.deepEqual([v.boxes, v.timers], [[], []]);
  v.rightClick("M9", ENTRY);
  v.pass(3);
  v.rightClick("M8", ENTRY);
  v.pass(3); // (that the first one was not taken does not matter any more)
  assert.deepEqual([v.boxes, isThere()], [[], true]);
  v.pass(3);
  assert.deepEqual([v.boxes, isThere()], [[NONE], false]);
  // one of two programs is not there any more
  enter(path.join(path.dirname(post), "other"));
  v.rightClick("M9", ENTRY);
  fs.rmSync(post);
  v.pass(6);
  assert.deepEqual([v.boxes.length, fs.readdirSync(path.dirname(post))], [1, []]);
  // the folder is gone
  fs.rmSync(path.dirname(post), { recursive: true });
  v.rightClick("M9", ENTRY);
  assert.match(v.boxes.at(-1), /^What is selected could not be written into a file\./);
});

test("a program on another machine comes to ask", (t) => {
  const { v, ask, enter, open, isThere } = startBack(t);
  open("strongarm");
  assert.equal(enter("").state, "there");
  assert.equal(v.ask("CwbTake()"), "nil");
  v.rightClick("M9", ENTRY);
  assert.deepEqual(
    [isThere(), v.boxes, v.told.at(-1)],
    [false, [], "Circuit Workbench: click into its window now.\n"],
  );
  // it stays there until the program says that it has it: the answer can have come too late for it
  const [one, again] = [ask("CwbTake()"), ask("CwbTake()")];
  assert.deepEqual([one.insts, again], [["m9"], one]);
  v.rightClick("M9", ENTRY); // (and then something else is wanted)
  v.ask(`CwbTaken(${one.count})`);
  const next = ask("CwbTake()");
  assert.deepEqual(
    [next.count, { ...next, count: one.count, asked: one.asked }],
    [one.count + 1, one],
  );
  assert.deepEqual([v.ask(`CwbTaken(${next.count})`), v.ask("CwbTake()")], ["nil", "nil"]);
  v.pass(301);
  assert.deepEqual(v.boxes, []);
  // nobody comes for five minutes
  v.rightClick("M9", ENTRY);
  v.pass(299);
  assert.deepEqual([v.boxes, v.asked.at(-1).startsWith("CwbOver")], [[], false]);
  v.pass(2);
  assert.deepEqual([v.boxes, v.ask("CwbTake()")], [[NONE], "nil"]);
  // it can come the next time
  v.rightClick("M8", ENTRY);
  v.pass(200);
  assert.deepEqual([ask("CwbTake()").insts, v.boxes.length], [["m8"], 1]);
});

// (the line in .cdsinit tells each Virtuoso of the program on its own machine)
test("Virtuoso knows a program on its own machine, and one on another machine", (t) => {
  const { v, ask, enter, open, post, isThere, wish } = startBack(t);
  const START = "start it";
  const HINT = "Circuit Workbench: click into its window now.\n";
  const click = () => {
    v.told = [];
    v.rightClick("M9", ENTRY);
    return v.told.at(-1);
  };
  const take = () => v.ask(`CwbTaken(${ask("CwbTake()").count})`);
  enter(post, START);
  open("strongarm");
  enter("");
  // the one on the other machine was here last: it has five minutes, and none is started here. The
  // file goes after five seconds
  assert.deepEqual([click(), isThere()], [HINT, true]);
  v.pass(6);
  assert.deepEqual([isThere(), v.boxes, ask("CwbTake()").insts], [false, [], ["m9"]]);
  v.pass(200);
  assert.deepEqual(ask("CwbTake()").insts, ["m9"]);
  take();
  v.press(BUTTON);
  v.pass(6);
  assert.deepEqual(
    [v.started, v.boxes, ask("CwbTake()").netlist.endsWith("/input.ckt")],
    [[], [], true],
  );
  take();
  v.pass(301);
  assert.deepEqual([v.boxes, v.timers], [[], []]);
  // who comes first has it, and the other one nothing
  click();
  const { count, asked, ...what } = ask("CwbTake()");
  assert.deepEqual(what, wish());
  v.ask(`CwbTaken(${count})`);
  assert.equal(isThere(), false);
  click();
  fs.rmSync(post);
  assert.equal(v.ask("CwbTake()"), "nil");
  v.pass(301);
  assert.deepEqual([v.boxes, v.timers], [[], []]);
  // it does not come in the five minutes: so nobody is there. The next time one is started here at
  // once
  v.press(BUTTON);
  v.pass(301);
  assert.deepEqual(
    [v.started, v.boxes],
    [
      [],
      [`No answer. Is the program open? The netlist is ${v.told.at(-1).match(/\S+input\.ckt/)}`],
    ],
  );
  v.press(BUTTON);
  v.pass(6);
  assert.deepEqual([v.started.splice(0), isThere(), v.boxes.splice(0).length], [[START], true, 1]);
  fs.rmSync(post);
  // it is here again. Hours later it still has its five minutes: it does not come while the user is
  // at work in Virtuoso alone
  v.ask("CwbTake()");
  for (const seconds of [0, 20000]) {
    v.pass(seconds);
    v.press(BUTTON);
    v.pass(6);
    assert.deepEqual([v.started, isThere(), v.boxes], [[], false, []]);
    take();
  }
  // the one on this machine was here last: all is as if it was alone
  enter(post, START);
  assert.equal(click(), undefined);
  v.pass(6);
  assert.deepEqual([v.boxes.length, v.ask("CwbTake()")], [1, "nil"]);
  enter(post, START); // (it asked in vain: `CwbTake` says that it was here)
  v.press(BUTTON);
  v.pass(6);
  assert.deepEqual([v.started, isThere()], [[START], true]);
});

test("a Virtuoso whose menus are not as they should be", (t) => {
  const { v, enter, open } = startBack(t);
  for (const name of ["schGetPopUpMenu", "schGetViewPopUpMenu"]) delete v.functions[name];
  assert.equal(enter().state, "later");
  open("strongarm");
  assert.deepEqual(
    [enter(), v.told.length],
    [{ state: "failed", trouble: null, button: "there", buttonTrouble: null }, 2],
  );
  const other = startBack(t);
  other.v.functions.hiInsertMenuItem = [
    null,
    () => {
      throw new SkillError("hiInsertMenuItem", "this menu is full");
    },
  ];
  other.open("strongarm");
  const { state, trouble } = other.enter();
  assert.equal(state, "failed");
  assert.match(trouble, /this menu is full/);
});

// ------------------------------------------------------------------- the netlist

const cellsIn = (text) =>
  [...text.matchAll(/^\*\* Cell name: (\w+)\n.*\n(\S+)/gm)].map(([, cell, next]) => [cell, next]);

test("the button writes the netlist of the design in its window", (t) => {
  const { v, folder, enter, open, wish } = startBack(t);
  const project = path.join(folder, "simulation");
  const own = path.join(project, "circuit-workbench/comp_lib");
  const file = path.join(own, "tb_chain/hspiceD/schematic/netlist/input.ckt");
  enter();
  open("tb_chain");
  v.press(BUTTON);
  const { size, mtimeMs } = fs.statSync(file);
  const text = fs.readFileSync(file, "utf8");
  assert.deepEqual(wish(), {
    lib: "comp_lib",
    cell: "tb_chain",
    view: "schematic",
    way: null,
    insts: null,
    nets: null,
    top: ["comp_lib", "tb_chain", "schematic"],
    netlist: file,
    folder: own,
    time: Math.floor(mtimeMs / 1000),
    size,
  });
  assert.deepEqual(
    [v.boxes, v.questions, v.told.slice(-2)],
    [
      [],
      [],
      [
        "Circuit Workbench: hspiceD writes the netlist of tb_chain ...\n",
        `Circuit Workbench: it is ${file}\n`,
      ],
    ],
  );
  assert.deepEqual(cellsIn(text), [
    ["inv", ".subckt"],
    ["chain", ".subckt"],
    ["tb_chain", "xi0"],
  ]); // (a testbench has no pins: its devices are the top level)
  // everything is as it was: the folder of ADE, and no session of OCEAN is left
  assert.deepEqual(
    [v.env.get("asimenv.startup projectDir"), v.ocean, fs.readdirSync(project)],
    ["~/simulation", undefined, ["circuit-workbench"]],
  );

  // two levels down, with a device selected: the same netlist, and the place in it
  v.descend("I1");
  v.descend("I2");
  v.rightClick("M1", ENTRY);
  v.press(BUTTON);
  const { cell, way, insts, top, netlist } = wish();
  assert.deepEqual(
    [cell, way, insts, top, netlist],
    [
      "inv",
      [
        ["comp_lib", "tb_chain", "schematic", "i1"],
        ["comp_lib", "chain", "schematic", "i2"],
      ],
      ["m1"],
      ["comp_lib", "tb_chain", "schematic"],
      file,
    ],
  );

  // from the menu, in a window that was opened with a cell that has pins: they are in the netlist,
  // if this Virtuoso can do that
  open("strongarm");
  v.rightClick(undefined, NETLIST);
  assert.deepEqual(cellsIn(fs.readFileSync(wish().netlist, "utf8")), [["strongarm", ".subckt"]]);
  v.functions.envOption = [
    null,
    () => {
      throw new SkillError("envOption", "no such option");
    },
  ];
  v.press(BUTTON);
  assert.deepEqual(
    [cellsIn(fs.readFileSync(wish().netlist, "utf8")), v.boxes],
    [[["strongarm", "mm7"]], []],
  );
});

test("a session of OCEAN that somebody has begun is there again after it", (t) => {
  const { v, enter, open, isThere } = startBack(t);
  enter();
  open("tb_comp");
  v.ask("simulator('spectre)");
  v.press(BUTTON);
  assert.deepEqual(
    [isThere(), v.ask("simulator()"), v.ocean.folder],
    [true, "spectre", "~/simulation"],
  );
});

test("the design variables are in the netlist", (t) => {
  const { v, enter, open, wish } = startBack(t);
  const params = () => {
    v.press(BUTTON);
    return (/^\.PARAM (.*)$/m.exec(fs.readFileSync(wish().netlist, "utf8")) || [])[1];
  };
  enter();
  open("tb_comp");
  assert.equal(params(), undefined);
  v.variables["comp_lib/tb_comp"] = [
    ["vcm", "500m"],
    ["wn", "4u"],
  ]; // as they were saved with the cell
  assert.equal(params(), "vcm=500e-3 wn=4e-6");
  v.ade = {
    lib: "comp_lib",
    cell: "tb_comp",
    vars: [
      ["vcm", "600m"],
      ["wn", ""],
    ],
  }; // (one without a value: hspiceD would stop there)
  assert.equal(params(), "vcm=600e-3");
  // (ADE is open for another design)
  v.ade = { lib: "comp_lib", cell: "tb_chain", vars: [["vcm", "1"]] };
  assert.equal(params(), "vcm=500e-3 wn=4e-6");
});

test("a schematic with changes: the user says whether they are saved, and nothing is written without that", (t) => {
  const { v, enter, open, isThere, wish } = startBack(t);
  const cv = () => v.held("comp_lib", "strongarm", "schematic");
  const file = v.file("comp_lib", "strongarm", "schematic");
  const drop = (name) =>
    v.functions.dbDeleteObject[1](cv().insts.find((one) => one.name === name).thing);
  enter();
  open("strongarm");
  v.ask(`dbReopen(hiGetCurrentWindow()~>cellView "a")`);
  v.press(BUTTON);
  assert.deepEqual([isThere(), v.questions], [true, []]); // (it can be changed, and it was not)
  fs.rmSync(wish().netlist);
  fs.rmSync(v.values.get("CwbPosts")[0]);
  drop("M8");
  v.answers = [false];
  v.press(BUTTON);
  assert.deepEqual(
    [v.questions, isThere(), cv().isEdited, "M8" in file.what.parts, v.boxes],
    [
      [
        "strongarm has changes that are not checked and saved. Check and save, and then write the netlist?",
      ],
      false,
      true,
      true,
      [],
    ],
  );
  v.answers = [true];
  v.press(BUTTON);
  assert.deepEqual(
    [
      isThere(),
      cv().isEdited,
      "M8" in file.what.parts,
      /^mm8 /m.test(fs.readFileSync(wish().netlist, "utf8")),
    ],
    [true, false, false, false],
  );
  // the check finds an error in it: that net has two names
  fs.rmSync(v.values.get("CwbPosts")[0]);
  v.ask(
    `schCreateWireLabel(hiGetCurrentWindow()~>cellView nth(13 hiGetCurrentWindow()~>cellView~>shapes) list(-0.5 0.0) "other" "lowerLeft" "R0" "stick" 0.0625 nil)`,
  );
  v.answers = [true];
  v.press(BUTTON);
  assert.deepEqual(
    [isThere(), cv().isEdited, v.boxes],
    [
      false,
      true,
      ["strongarm is not saved, and there is no netlist: the check finds errors in it (1)."],
    ],
  );
  // nobody may write it
  v.functions.schCheck = [["db"], () => [0, 0]];
  file.isReadOnly = true;
  v.answers = [true];
  v.press(BUTTON);
  assert.deepEqual(
    [isThere(), v.boxes.at(-1)],
    [false, "strongarm could not be saved, so there is no netlist. "],
  );
});

test("the schematics on the way are asked for as well, and those that are open for reading are left alone", (t) => {
  const { v, enter, isThere } = startBack(t);
  enter();
  v.ask(
    `geOpen(?lib "comp_lib" ?cell "tb_chain" ?view "schematic" ?viewType "schematic" ?mode "a")`,
  );
  v.descend("I0");
  for (const cell of ["tb_chain", "chain"]) {
    v.functions.schCreateWire[1](
      v.held("comp_lib", cell, "schematic").thing,
      "draw",
      "full",
      [
        [0, -5],
        [1, -5],
      ].map((one) => one.map((x) => ({ value: x }))),
      1,
      1,
      0,
    );
  }
  v.answers = [true];
  v.press(BUTTON);
  assert.deepEqual(
    [v.questions, isThere(), v.memory.filter(({ isEdited }) => isEdited)],
    [
      [
        "chain, tb_chain have changes that are not checked and saved. Check and save, and then write the netlist?",
      ],
      true,
      [],
    ],
  );
});

test("a block was changed, and the button is pressed further up: it is asked for, and what the design does not use is not", (t) => {
  const { v, enter, open, isThere, wish } = startBack(t);
  const drop = (cell, name) => {
    const cv = v.held("comp_lib", cell, "schematic");
    cv.mode = "a";
    v.functions.dbDeleteObject[1](cv.insts.find((one) => one.name === name).thing);
  };
  enter();
  open("tb_chain");
  for (const one of ["I1", "I3"]) v.descend(one);
  drop("inv", "M0");
  open("strongarm");
  drop("strongarm", "M8");
  open("tb_chain");
  const inMemory = () => v.memory.map(({ cell }) => cell).sort();
  const before = inMemory();
  v.answers = [true];
  v.press(BUTTON);
  assert.deepEqual(
    [
      v.questions,
      isThere(),
      v.boxes,
      v.memory.filter(({ isEdited }) => isEdited).map(({ cell }) => cell),
    ],
    [
      [
        "inv has changes that are not checked and saved. Check and save, and then write the netlist?",
      ],
      true,
      [],
      ["strongarm"],
    ],
  );
  assert.deepEqual(
    [fs.readFileSync(wish().netlist, "utf8").match(/^mm\d/gm), inMemory()],
    [["mm1"], before],
  );
});

test("there is no netlist: the user is told why", (t) => {
  const { v, folder, enter, open, isThere } = startBack(t);
  const why = () => {
    v.press(BUTTON);
    return [isThere(), v.boxes.at(-1), v.env.get("asimenv.startup projectDir"), v.ocean];
  };
  const no = (text) => [
    false,
    `There is no netlist of tb_comp. ${text}`,
    "~/simulation",
    undefined,
  ];
  enter();
  open("tb_comp");
  v.simulators = ["spectre"];
  assert.deepEqual(why(), no("simulator: the simulator is not registered hspiceD"));
  v.simulators = ["hspiceD"];
  const { createNetlist } = v.functions;
  v.functions.createNetlist = [null, () => null];
  assert.deepEqual(why(), no("The main window of Virtuoso says why."));
  v.functions.createNetlist = createNetlist;
  v.env.set("asimenv.startup projectDir", (v.home = "/proc/nowhere"));
  assert.match(
    why()[1],
    /^There is no netlist of tb_comp\. createDir: cannot create the directory \/proc\/nowhere/,
  );
  // one that was written before is not taken for a new one
  v.env.set("asimenv.startup projectDir", folder);
  v.press(BUTTON);
  fs.rmSync(v.values.get("CwbPosts")[0]);
  v.functions.createNetlist = [null, () => null];
  assert.deepEqual(why().slice(0, 2), no("The main window of Virtuoso says why.").slice(0, 2));
  // something else is in front
  v.shut(v.windows[0]);
  v.ask("CwbNetlist()");
  assert.equal(v.boxes.at(-1), "There is no schematic in this window. ");
});

test("nobody answers: the program is started once, and after that the user is told where the netlist is", (t) => {
  const { v, post, enter, open, isThere, wish } = startBack(t);
  const start = "'/opt/circuit workbench/bin/circuit-workbench' >/dev/null 2>&1 &";
  enter(post, start);
  open("tb_comp");
  v.press(BUTTON);
  const { netlist } = wish();
  v.pass(4);
  assert.deepEqual(v.started, []);
  v.pass(2);
  // (it reads the file when it has come up)
  assert.deepEqual([v.started, isThere(), v.boxes], [[start], true, []]);
  v.pass(50);
  assert.deepEqual([v.started.length, isThere(), v.boxes], [1, true, []]);
  v.pass(20);
  assert.deepEqual(
    [v.started.length, isThere(), v.boxes, v.timers],
    [1, false, [`No answer. Is the program open? The netlist is ${netlist}`], []],
  );
  // the next time it is started again. A right click is no reason for that: a program that has just
  // come up has no netlist
  v.press(BUTTON);
  v.pass(6);
  fs.rmSync(post); // (this one has read it)
  v.pass(70);
  v.rightClick("I0", ENTRY);
  v.pass(6);
  assert.deepEqual([v.started.length, v.boxes.length], [2, 2]);
  // (one that cannot be started from here, or is on another machine, does not change that)
  enter(post, "");
  v.press(BUTTON);
  v.pass(6);
  assert.equal(v.started.length, 3);
  // none that can be started is known
  const other = startBack(t);
  other.enter(other.post, "");
  other.open("tb_comp");
  other.v.press(BUTTON);
  other.v.pass(6);
  assert.deepEqual(
    [other.v.started, other.isThere(), other.v.boxes],
    [
      [],
      false,
      [
        `No answer. Is the program open? The netlist is ${other.folder}/simulation/circuit-workbench/comp_lib/tb_comp/hspiceD/schematic/netlist/input.ckt`,
      ],
    ],
  );
});

test("a program on another machine gets the netlist in parts", (t) => {
  const { v, ask, enter, open, isThere } = startBack(t);
  open("tb_comp");
  enter("");
  v.press(BUTTON);
  const { netlist } = ask("CwbTake()");
  const text = `${fs.readFileSync(netlist, "utf8")}* a "quoted" \\ word\n${"r1 a b 1k\n".repeat(5000)}${`r1 a b 1k $ ${"x".repeat(988)}\n`.repeat(2500)}.end`;
  const parts = [];
  assert.equal(isThere(), false);
  fs.writeFileSync(netlist, text);
  for (let next = 0; next !== null;) {
    const part = ask(`CwbPart("${netlist}" ${next} 1000000)`);
    parts.push(part.text);
    next = part.next;
  }
  assert.deepEqual([parts.join("") === text, parts.length, parts.at(-1)], [true, 4, ""]);
  const { text: few, next, time } = ask(`CwbPart("${netlist}" 0 1000)`);
  assert.deepEqual(
    [few.length >= 1000 && few.length < 1100 && text.startsWith(few), next, time],
    [true, few.length, Math.floor(fs.statSync(netlist).mtimeMs / 1000)],
  );
});

// ------------------------------------------------------------------- a change

test("what the designer has changed there and not saved stays", () => {
  const { v, read, change, has } = start();
  v.ask(
    `dbDeleteObject(car(setof(i geOpen(?lib "comp_lib" ?cell "strongarm" ?view "schematic" ?viewType "schematic" ?mode "a")~>cellView~>instances i~>name == "M9")))`,
  );
  const { edited, ours } = read();
  assert.deepEqual(
    [edited, ours, change('("drop" "M8")').state, has("M8"), has("M9")],
    [true, null, "edited", true, false],
  );
});

test("the designer saves our change there and goes on: what is not saved then is their own work", () => {
  const { ask, own, file, read, change, state, has, byHand } = start();
  change('("drop" "M8")');
  byHand.save();
  assert.deepEqual(
    [ask(`CwbStates('((${HERE})))`).states[0].slice(0, 3), "M8" in file.what.parts],
    [[true, null, null], false],
  );
  byHand.drop("M9");
  const { edited, ours } = read();
  assert.deepEqual([edited, ours], [true, null]);
  for (const [line, is] of [
    [() => change('("make" "M20" "tech" "none" "symbol" (0 0) "R0")'), "edited"],
    [() => ask(`CwbBack(${HERE})`), "closed"],
    [() => ask(`CwbKeep(${HERE})`), "closed"],
  ]) {
    assert.deepEqual(
      [line().state, has("M9"), state(), "M9" in file.what.parts],
      [is, false, [true, true], true],
    );
  }
  // and when that is saved, too, the next change is one of ours again
  byHand.save();
  assert.deepEqual(
    [change(WIDTH).state, read().ours, ask(`CwbBack(${HERE})`).state, own().isEdited],
    ["changed", true, "back", false],
  );
});

test("all steps have to fit, or none is done", () => {
  const { v, change, own } = start();
  const { state, wrong } = change(
    '("drop" "M9") ("value" "M7" (("w" "5u" "8u"))) ("drop" "M77") ("make" "M8" "tech" "pch" "symbol" (0 0) "R0") ("cut" ((1 2) (3 4)))',
  );
  assert.deepEqual(
    [state, wrong.map(([what, name]) => [what, name])],
    [
      "moved",
      [
        ["value", "M7"],
        ["drop", "M77"],
        ["make", "M8"],
        [
          "cut",
          [
            [1, 2],
            [3, 4],
          ],
        ],
      ],
    ],
  );
  assert.deepEqual([own(), v.windows.length], [undefined, 0]);
});

test("the name of a device that goes, or gets another one, is free for the next", () => {
  const { change, own } = start();
  const named = (name) => own().insts.filter((one) => one.name === name).length;
  assert.deepEqual(
    change('("name" "M8" "M9") ("drop" "M9")').wrong.map(([what, name]) => [what, name]),
    [["name", "M8"]],
  ); // (it is not free yet)
  assert.equal(
    change(
      '("drop" "M9") ("name" "M8" "M9") ("name" "M7" "M8") ("make" "M7" "tech" "nch" "symbol" (1200 0) "R0")',
    ).state,
    "changed",
  );
  assert.deepEqual(
    [["M7", "M8", "M9"].map(named), own().insts.find(({ name }) => name === "M9").at],
    [
      [1, 1, 1],
      [520, 440],
    ],
  ); // (M9 is where M8 was)
});

test("a step that fails in the middle: the schematic is as it was", () => {
  const { v, change, own, state, has } = start();
  v.ask(`CwbJump(${HERE} nil nil)`);
  const { state: is, trouble } = change(
    '("drop" "M8") ("make" "M20" "tech" "none" "symbol" (0 0) "R0")',
  );
  assert.deepEqual([is, has("M8"), own().mode, state()], ["failed", true, "r", [true, null]]);
  assert.match(trouble, /no symbol none in tech/);
});

test("the check finds an error: it is not saved", () => {
  const { ask, change, state } = start();
  assert.equal(
    change('("label" "other" (-80 7) "lowerLeft" "R0" 0.0625 ((-80 0) (-40 0)))').errors,
    1,
  ); // (the net has two names)
  assert.deepEqual([ask(`CwbKeep(${HERE})`).state, state()], ["errors", [true, true]]);
});

test("a form whose callback fails", () => {
  const { v, change, own } = start();
  v.functions.techWidth = [
    [],
    () => {
      throw new SkillError("techWidth", "no such device");
    },
  ];
  const { state, trouble } = change(WIDTH, `'("M7")`);
  assert.equal(state, "changed");
  assert.match(trouble, /techWidth: no such device/);
  assert.equal(own().isEdited, true);
});

test("the answer for a large schematic is read in a moment", () => {
  const device = (k) => `("M${k}" "nch" (${k}.5 -160) nil t R0 (("w" "4u") ("l" "30n")))`;
  const text = `(("state" "read") ("parts" (${Array.from({ length: 15000 }, (_, k) => device(k)).join(" ")})))`;
  const start = performance.now();
  const { state, parts } = Object.fromEntries(valueOf(text));
  const time = performance.now() - start;
  assert.deepEqual(
    [state, parts.length, parts[14999]],
    [
      "read",
      15000,
      [
        "M14999",
        "nch",
        [14999.5, -160],
        null,
        true,
        { word: "R0" },
        [
          ["w", "4u"],
          ["l", "30n"],
        ],
      ],
    ],
  );
  // (it takes about 0.1 s, and took more than a minute when each word was taken out of the array)
  assert.ok(time < 3000, `${time} ms`);
  for (const part of ["", "(", '("a" (1 2)', text.slice(0, -1)]) {
    assert.throws(() => valueOf(part), /its answer has no end/);
  }
});

test("values as they stand in a line of SKILL", () => {
  for (const [value, text] of [
    ['a "b" \\c', '"a \\"b\\" \\\\c"'],
    ["two\nlines", '"two\\nlines"'],
    [[1, [], [-2.5, null, true]], "(1 nil (-2.5 nil t))"],
    [{ float: 3 }, "3.0"],
    [{ float: 1e-7 }, "1e-7"],
  ]) {
    assert.equal(written(value), text);
  }
  for (const value of ["bell\x07", NaN, Infinity]) assert.throws(() => written(value), Fault);
});
