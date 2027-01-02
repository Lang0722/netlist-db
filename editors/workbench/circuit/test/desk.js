// The desk of a designer, for the tests: a stand-in for Virtuoso (cadence.js), the netlist that it
// has written, and the part of the workbench that knows both (../sync.js), with the real engine and
// without VS Code.
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("../client");
const { Base } = require("../base");
const { carry } = require("../carry");
const { stampOf } = require("../files");
const { Origins } = require("../origin");
const { Bridge, Fault } = require("../bridge");
const { Sync } = require("../sync");
const { Virtuoso } = require("../virtuoso");
const { Copies, contentOf } = require("../copies");
const { drawnFrom } = require("../drawn");
const { toolsOf } = require("../picture");
const { Cadence } = require("./cadence");
const { samples, calls } = require("./library");
const { netlist, read, differences } = require("./netlister");

const tool = process.env.CIRCUIT_ENGINE;
const STAMP = "Mar  3 10:12:45 2025";
const withText = (text, from, to) => {
  if (!text.includes(from)) throw new Error(`not in the netlist: ${from}`);
  return text.replace(from, to);
};

// The bridge is left out: the lines go to the stand-in. `fault`: what the next one ends with: its
// kind, or [kind, why]. With "off" and "far" nobody is there then, and no other way leads there.
// `more`: other stand-ins, which the designer has open as well
class Direct extends Virtuoso {
  constructor(v) {
    super(path.join(__dirname, "../virtuoso.il"));
    Object.assign(this, {
      v,
      more: [],
      lines: [],
      fault: undefined,
      gone: undefined,
      far: undefined,
    }); // (`far`: the machine, if it is another one)
  }
  async near() {
    const runIn = (v) => async (line) => {
      const [fault, why] = [this.fault].flat();
      this.fault = undefined;
      if (fault === "off" || fault === "far") throw (this.gone = new Fault(fault, "", { why }));
      this.lines.push(line);
      const text = v.ask(line);
      // (Virtuoso has done it, and nobody has heard of it)
      if (fault) throw new Fault(fault, "no answer", { isLost: true });
      return text;
    };
    this.gone = undefined;
    return [
      [this.v, ...this.more].map((v, k) =>
        Object.assign(
          new Bridge({ at: {}, key: "", place: `here:${k + 1}`, port: k + 1, far: this.far }),
          { daemon: {}, heard: Infinity, run: runIn(v) },
        ),
      ),
      new Fault("off", ""),
    ];
  }
  async again(home) {
    if (this.gone) throw this.gone;
    return super.again(home);
  }
}

// `isKit`: the transistors are X lines in the file, as those of many kits are: `xm7 … nch` for M7.
// A test has them as M lines all the same
async function desk(
  t,
  { libraries = samples(), lib = "comp_lib", cell = "tb_comp", options, text, isKit } = {},
) {
  const inFile = (what) => (isKit ? what.replace(/^mm(?=\d)/gm, "xm") : what);
  const inTest = (what) => (isKit ? what.replace(/\bxm(?=\d)/g, "mm") : what);
  const v = calls(new Cadence(libraries, options));
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "desk-"));
  const file = path.join(folder, "netlist");
  const virtuoso = new Direct(v);
  const views = [];
  const write = (what) => fs.writeFileSync(file, inFile(what));
  const base = new Base(path.join(folder, "kept"), 0);
  const sync = new Sync({
    virtuoso,
    base,
    origins: new Origins(base),
    faultOf: ({ kind, message }) => [kind, message],
    tell: (view) => views.push(view),
  });
  let engine;
  const own = {
    v,
    file,
    folder,
    virtuoso,
    sync,
    views,
    write,
    was: text || netlist(v, lib, cell),
    // The netlist is read, as the plugin does it when the file is new
    async read() {
      if (engine) engine.dispose();
      const stamp = await stampOf(file);
      const one = (engine = new Engine(tool, file, () => {}));
      await one.ask("cells");
      const since = async (texts) => {
        const all = Object.entries(texts).map(([name, what], k) => {
          const at = path.join(folder, `old${k}`);
          fs.writeFileSync(at, what, "latin1");
          return [name, at];
        });
        return one.ask("since", ...all.flat());
      };
      await sync.read({
        deck: file,
        files: await one.ask("files"),
        stamp,
        ask: (...question) => one.ask(...question),
        since,
        isOpen: () => one === engine,
        carry: (name, texts) =>
          carry(name, texts, (all) => new Engine(tool, file, () => {}, [], all)),
        put: async (name, what, words, then) => {
          fs.writeFileSync(name, what, "latin1");
          await then();
          await own.read();
          return true;
        },
      });
      return own;
    },
    // [[a text of it, what takes its place]]
    async change(...all) {
      write(
        all.reduce(
          (one, [from, to]) => withText(one, from, to),
          inTest(fs.readFileSync(file, "utf8")),
        ),
      );
      return own.read();
    },
    view: () => sync.view(),
    // What the designer sees: "strongarm mm7 value w: 4e-6 -> 8e-6 do"
    list: () =>
      (sync.view() ? sync.view().sheets : [])
        .flatMap(({ name, rows, why, no }) => [
          ...(why ? [`${name}: ${why[0]}`] : []),
          ...(no ? [`${name}: ${no[0]}`] : []),
          ...rows.flatMap(({ element, is, items, isDone }) =>
            (items.length ? items : [{ what: is }]).map(
              ({ what, name: value, was = "", now = "", state = "?", why: reason, here, note }) =>
                [
                  name,
                  element,
                  what,
                  value && `${value}:`,
                  was || now ? `${was} -> ${now}` : "",
                  isDone ? "done" : state,
                  reason && `(${reason})`,
                  here && `[${here}]`,
                  note && `{${note}}`,
                ]
                  .filter(Boolean)
                  .join(" "),
            ),
          ),
        ])
        .map(inTest),
    schematic: (name) => v.file(lib, name, "schematic").what,
    // Virtuoso netlists again. What is different from the netlist here: nothing, if all of it has
    // come over
    again: () =>
      differences(read(netlist(v, lib, cell)), read(inTest(fs.readFileSync(file, "utf8")))),
    netlist: (date) => netlist(v, lib, cell, { date }),
  };
  t.after(() => {
    if (engine) engine.dispose();
    fs.rmSync(folder, { recursive: true });
  });
  write(own.was);
  fs.utimesSync(file, new Date(STAMP), new Date(STAMP));
  await own.read();
  return own;
}

// The schematics of the comparator as they are copied from there, and its netlist after somebody
// has `changed` it: [[a text of it, what takes its place]]. `drawn(at, cell)`: the level `at` as
// the schematic of that cell has it; `compared(at, cell)`: with the netlist as it was before
async function copier(t, { changed = [] } = {}) {
  const v = calls(new Cadence(samples()));
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "copies-"));
  const file = path.join(folder, "netlist");
  const client = new Direct(v);
  const copies = new Copies(path.join(folder, "copies"), client.version);
  fs.writeFileSync(
    file,
    changed.reduce(
      (text, [from, to]) => withText(text, from, to),
      netlist(v, "comp_lib", "tb_comp"),
    ),
  );
  const engine = new Engine(tool, file, () => {}, []);
  t.after(async () => {
    engine.dispose();
    await copies.last;
    fs.rmSync(folder, { recursive: true, force: true });
  });
  const copy = async (cell) => {
    const from = { lib: "comp_lib", cell, view: "schematic" };
    return copies.keep(cell, from, await client.copy(from, undefined, "hspiceD"));
  };
  const levelOf = (at) => engine.ask("children", at);
  // This netlist beside the one that was written there: what is different in a cell, and both as
  // they are drawn in the schematic
  async function compared(at, cell) {
    const was = path.join(folder, "was");
    fs.writeFileSync(was, netlist(v, "comp_lib", "tb_comp"));
    const { cells } = await engine.ask("before", file, was);
    const level = await levelOf(at);
    const old = await engine.ask("was", "children", at);
    const change = cells.find((one) => one.definition === level.definition);
    const rows = toolsOf().Copied.rowsOf(change);
    const there = await copy(cell);
    return {
      change,
      level,
      old,
      now: drawnFrom(there, level, { rows, isBefore: false }),
      before: drawnFrom(there, old, { rows, isBefore: true }),
    };
  }
  return {
    v,
    client,
    copies,
    folder,
    copy,
    levelOf,
    compared,
    drawn: async (at, cell) => drawnFrom(await copy(cell), await levelOf(at)),
  };
}
// A schematic that nobody draws by hand: `rows` × 40 transistors and a block with 2000 pins
function large(rows) {
  const box = [
    [0, -40],
    [40, 40],
  ];
  const pins = [
    ["D", 40, 40],
    ["G", 0, 0],
    ["S", 40, -40],
    ["B", 40, 0],
  ].map(([name, x, y]) => [
    name,
    [
      [x - 4, y - 4],
      [x + 4, y + 4],
    ],
  ]);
  const width = 2000;
  const records = [
    ["symbol", "tech", "nch", "symbol", box, box, [["w"]], [["w", "w"]]],
    ...pins.map((one) => ["pin", ...one]),
    [
      "shape",
      "device",
      "drawing",
      "line",
      [
        [0, 0],
        [14, 0],
      ],
    ],
    [
      "shape",
      "annotate",
      "drawing",
      "label",
      "cdsParam(1)",
      [46, 0],
      "lowerLeft",
      "R0",
      0.0625,
      "ILLabel",
    ],
  ];
  records.push(
    [
      "symbol",
      "lib",
      "digital",
      "symbol",
      [
        [0, 0],
        [400, width * 10],
      ],
      undefined,
      [],
      [],
    ],
    ...Array.from({ length: width }, (_, k) => [
      "pin",
      `D<${k}>`,
      [
        [-2, k * 10 - 2],
        [2, k * 10 + 2],
      ],
    ]),
  );
  const elements = [];
  const add = (k, x, y, nets) => {
    records.push(["device", `M${k}`, 0, [x, y], "R0", 1, null, nets, [["w", "1u"]]]);
    elements.push({
      name: `mm${k}`,
      kind: "mosfet",
      model: "nch",
      pins: ["d", "g", "s", "b"].map((pin, n) => [pin, nets[n]]),
      params: { w: "1e-06" },
      given: { w: "1e-06" },
    });
  };
  for (let k = 0; k < rows * 40; k++) {
    add(k, (k % 40) * 160, Math.floor(k / 40) * 160, [`n${k}`, `n${k + 1}`, `n${k + 2}`, "vss"]);
  }
  const nets = Array.from({ length: width }, (_, k) => `n${k}`);
  records.push(["device", "I0", 1, [8000, 0], "R0", 1, null, nets, []]);
  elements.push({
    name: "xi0",
    kind: "instance",
    cell: "digital",
    model: "digital",
    pins: nets.map((net, k) => [`d<${k}>`, net]),
    params: {},
    given: {},
  });
  nets.forEach((net, k) =>
    records.push(
      [
        "wire",
        [
          [7900, k * 10],
          [8000, k * 10],
        ],
        net,
        false,
      ],
      ["label", net, [7904, k * 10 + 7], "lowerLeft", "R0", 0.0625, k],
    ),
  );
  return {
    copy: { lib: "l", cell: "c", view: "schematic", content: contentOf({ unit: 160, records }) },
    level: { path: "", ports: [], elements, count: elements.length },
  };
}

module.exports = { desk, copier, large, tool, Direct };
