// A stand-in for Virtuoso: libraries with schematics, symbols and forms, windows, and the functions
// that virtuoso.il calls. It is written after what the reference and the examples of
// virtuoso-bridge-lite say of them, and it is strict where Virtuoso is not kind: a dialog that
// would hold all of it is an error here. What is connected follows from the drawing alone:
// `schCheck` works it out from the wires, the pins and the names.
const fs = require("fs");
const os = require("os");
const path = require("path");
const { netlist } = require("./netlister");
const {
  Skill,
  SkillError,
  Thing,
  Key,
  Sym,
  sym,
  real,
  list,
  items,
  amount,
  print,
} = require("./skill");

const UNIT = 160; // (of the database in a unit of the drawing: the grid of 0.0625 is 10 of them)
const TURN = {
  R0: ([x, y]) => [x, y],
  R90: ([x, y]) => [-y, x],
  R180: ([x, y]) => [-x, -y],
  R270: ([x, y]) => [y, -x],
  MX: ([x, y]) => [x, -y],
  MY: ([x, y]) => [-x, y],
  MXR90: ([x, y]) => [y, x],
  MYR90: ([x, y]) => [-y, -x],
};
const put = (at, orient, point) => {
  const [x, y] = TURN[orient](point);
  return [x + at[0], y + at[1]];
};
const boxOf = (points) => [
  [Math.min(...points.map(([x]) => x)), Math.min(...points.map(([, y]) => y))],
  [Math.max(...points.map(([x]) => x)), Math.max(...points.map(([, y]) => y))],
];
const out = ([x, y]) => [real(x / UNIT), real(y / UNIT)];
const outBox = (box) => box.map(out);
const into = (who, point) => {
  if (
    !Array.isArray(point) ||
    point.length !== 2 ||
    !point.every((one) => typeof one === "number" || one.value !== undefined)
  ) {
    throw new SkillError(who, "a point should be two numbers", point);
  }
  return point.map((one) => amount(one) * UNIT);
};
const isIn = ([x, y], [[x1, y1], [x2, y2]]) => x >= x1 && x <= x2 && y >= y1 && y <= y2;
const isOn = ([x, y], [[x1, y1], [x2, y2]]) =>
  (x - x1) * (y2 - y1) === (y - y1) * (x2 - x1) &&
  isIn(
    [x, y],
    boxOf([
      [x1, y1],
      [x2, y2],
    ]),
  );
const pieces = (points) => points.slice(1).map((one, k) => [points[k], one]);
const same = (a, b) => a[0] === b[0] && a[1] === b[1];
const copy = (one) => JSON.parse(JSON.stringify(one));

const HALF = 4;
const square = ([x, y]) => [
  [x - HALF, y - HALF],
  [x + HALF, y + HALF],
]; // (a pin)
const PIN = { input: "ipin", output: "opin", inputOutput: "iopin" };
const ARROW = {
  ipin: [
    [-10, 4],
    [-4, 4],
    [0, 0],
    [-4, -4],
    [-10, -4],
  ],
  opin: [
    [0, 4],
    [6, 4],
    [10, 0],
    [6, -4],
    [0, -4],
  ],
  iopin: [
    [-10, 0],
    [-5, 4],
    [5, 4],
    [10, 0],
    [5, -4],
    [-5, -4],
  ],
};
const NO_VIEW = /^(form|rules|labels)$/; // (what else is told of a cell)
// What is drawn in a symbol, or beside the circuit: [layer, type, ...]. Of a line or a polygon the
// points, of a path also its width, of a rect or an ellipse the box, of an arc the box of the whole
// ellipse and the two angles, of a text { the text, its place, how }
function drawn([layerName, objType, what, at, how]) {
  const base = { objType, layerName, purpose: "drawing", pin: null };
  if (/^(line|polygon|path)$/.test(objType)) {
    return {
      ...base,
      points: what.map(out),
      bBox: outBox(boxOf(what)),
      ...(objType === "path" ? { width: real(at / UNIT) } : {}),
    };
  }
  if (/^(rect|ellipse)$/.test(objType)) return { ...base, bBox: outBox(what) };
  if (objType === "arc") {
    return {
      ...base,
      ellipseBBox: outBox(what),
      startAngle: real(at),
      stopAngle: real(how),
      bBox: outBox([what[0], what[0]]),
    };
  } // (its own box is only that of the part which is drawn)
  const { height = 0.0625, ...more } = how || {};
  const text = {
    ...base,
    xy: out(at),
    justify: "lowerLeft",
    orient: "R0",
    height: real(height),
    bBox: outBox([at, at]),
  };
  if (objType === "label") {
    return {
      ...text,
      theLabel: what,
      labelType: /^\w+\(.*\)$/.test(what)
        ? "ILLabel"
        : /\[@/.test(what)
          ? "NLPLabel"
          : "normalLabel",
      ...more,
    };
  }
  if (objType === "textDisplay") {
    return { ...text, purpose: "label", text: what, isVisible: true, ...more };
  }
  throw new Error(`the stand-in cannot draw a ${objType}`);
}

class Cadence extends Skill {
  // { library: { cell: { form, rules, labels, VIEW: … } } }. A symbol: { body: box, pins: { name:
  // place }, shapes: [as for `drawn`] }; a schematic: { parts: { name: [library, cell, place,
  // orientation, values, properties] }, wires: [points], labels: [[text, place, number of its
  // wire]], ports: { name: [direction, place] }, dots: [place], notes: [as for `drawn`] }.
  // `labels`: which parameters stand beside a device, as its form has that. Places are in units of
  // the database. Of some things it is not known what Virtuoso does, so all ways can be tried: does
  // a label go with its wire (`labelsFollow`), is a net on all of I1<0:1> told as <*2>net, does a
  // menu tell the names of its entries (`menusTell`: as "items", as "names" alone, or as
  // "nothing"), and is the way down told from its end?
  constructor(
    libraries,
    { labelsFollow = true, isRepeated = true, menusTell = "items", isUpward = false } = {},
  ) {
    super();
    Object.assign(this, {
      libraries,
      labelsFollow,
      isRepeated,
      menusTell,
      isUpward,
      files: new Map(),
      memory: [],
      windows: [],
      current: null,
      waiting: [],
      forms: new Map(),
      clock: 1741000000,
      asked: [],
      hidden: new Set(),
      filtered: () => false,
    });
    // (the menus of a right click are there once a schematic is)
    Object.assign(this, { menus: undefined, triggers: [], timers: [], told: [], boxes: [] });
    // Questions that hold all of it, and the answers to the next ones; where `~` is; the lines that
    // were given to a shell; ADE, when it is open: { lib, cell, vars }; the session of OCEAN; the
    // design variables that are stored with a cell, { "library/cell": [[name, value]] }; by how
    // many hours the time of its machine is ahead of ours; how many seconds went by here alone
    // (`pass`)
    Object.assign(this, {
      zone: 0,
      passed: 0,
      questions: [],
      answers: [],
      home: os.homedir(),
      started: [],
      ade: undefined,
      ocean: undefined,
      simulators: ["spectre", "hspiceD"],
      variables: {},
      env: new Map([["asimenv.startup projectDir", "~/simulation"]]),
    });
    libraries.basic ||= Object.fromEntries(
      Object.entries(ARROW).map(([name, points]) => [
        name,
        {
          symbol: {
            body: [
              [-10, -10],
              [10, 10],
            ],
            pins: { PIN: [0, 0] },
            shapes: [["pin", "polygon", points]],
          },
        },
      ]),
    );
    for (const [lib, cells] of Object.entries(libraries)) {
      for (const [cell, one] of Object.entries(cells)) {
        for (const [view, what] of Object.entries(one)) {
          if (NO_VIEW.test(view)) continue;
          this.files.set(this.path(lib, cell, view), {
            type: what.pins ? "schematicSymbol" : what.parts ? "schematic" : "text",
            what: copy(what),
            time: this.clock,
            isReadOnly: false,
            lock: "",
          });
        }
      }
    }
    Object.assign(this.functions, functionsOf(this));
  }
  path(lib, cell, view) {
    return `/work/${lib}/${cell}/${view}/sch.oa`;
  }
  file(lib, cell, view) {
    return this.files.get(this.path(lib, cell, view));
  }

  // As a program of the bridge has it run: the value as a text. What was put off is done after that
  ask(text) {
    this.asked.push(text);
    const value = print(this.run(text));
    for (const one of this.waiting.splice(0)) this.run(one);
    return value;
  }

  // ------------------------------------------------------------------- what the designer does
  // there Goes down into the schematic of a device, in the same window. `member`: of I1<0:1>, 1 is
  // I1<1>
  descend(name, member = 0) {
    const win = this.current;
    const inst = win.cv.insts.find((one) => one.name === name);
    win.steps.push([inst.thing, member]);
    Object.assign(win, {
      cv: this.open(inst.lib, inst.cell, "schematic", win.cv.mode),
      chosen: [],
    });
    this.report(win);
  }
  // Who has asked for it is told of a window with a schematic, also when another schematic comes
  // into it
  report(win) {
    for (const name of this.triggers) this.call(name, [[null, sym("window"), win.thing]]);
  }
  shut(win) {
    this.windows.splice(this.windows.indexOf(win), 1);
    win.thing.isGone = true;
    if (this.current === win) this.current = this.windows[0] || null;
    this.close(win.cv);
  }
  // The same, and the schematic around it stays in sight
  editInPlace(name, member) {
    const { cv } = this.current;
    this.descend(name, member);
    this.current.around = cv;
  }
  // What can be selected: a device (M9), a pin of it (M9.G), a pin of the schematic (PIN_A) or the
  // first wire of a net
  figure(name) {
    const { cv } = this.current;
    const [of, pin] = name.split(".");
    const inst = cv.insts.find((one) => one.name === of);
    const shape = cv.shapes.find(({ kind, net }) => kind === "wire" && net && net.name === of);
    if (!inst && !shape) throw new Error(`there is no ${name} in ${cv.cell}`);
    if (pin) {
      return {
        kind: "instPin",
        thing: new Thing("db", {
          objType: "instPin",
          name: pin,
          cellName: null,
          purpose: null,
          pin: null,
          inst: inst.thing,
          net: () => inst.terms.get(pin).thing,
        }),
      };
    }
    return inst
      ? { kind: inst.purpose === "pin" ? "schPin" : "instance", thing: inst.thing }
      : { kind: "wire", thing: shape.thing };
  }
  select(...names) {
    this.current.chosen = names.map((name) => this.figure(name).thing);
  }
  // A right click on one of them, or beside all (nothing), and then the entry `text` in the menu
  // that comes. What was not selected is selected then; and when several are, it is another menu
  rightClick(name, text) {
    const { cv, chosen } = this.current;
    const one = name && this.figure(name);
    if (!one || !chosen.includes(one.thing)) this.current.chosen = one ? [one.thing] : [];
    const kind = !one ? "schNone" : this.current.chosen.length > 1 ? "schMultiple" : one.kind;
    const entries = this.menus[cv.mode === "r" ? "read" : "edit"]
      .get(kind)
      .items.filter((item) => item.text === text);
    if (entries.length !== 1) {
      throw new Error(`the menu of ${kind} has ${entries.length} entries ${text}`);
    }
    return this.ask(entries[0].callback);
  }
  // The button `text` in the toolbar of the window in front
  press(text) {
    const all = this.current.bars.flatMap((bar) => bar.items).filter((one) => one.text === text);
    if (all.length !== 1) throw new Error(`the toolbar has ${all.length} buttons ${text}`);
    return this.ask(all[0].callback);
  }
  // `seconds` go by
  pass(seconds) {
    this.passed += seconds;
    const due = this.timers.filter((one) => (one.time -= seconds * 10) <= 0);
    this.timers = this.timers.filter((one) => !due.includes(one));
    for (const { text } of due) this.ask(text);
  }

  // ------------------------------------------------------------------- cell views
  held(lib, cell, view) {
    return this.memory.find((one) => one.lib === lib && one.cell === cell && one.view === view);
  }
  open(lib, cell, view, mode) {
    const file = this.file(lib, cell, view);
    if (!file || (mode === "a" && (file.isReadOnly || file.lock))) return null;
    let cv = this.held(lib, cell, view);
    if (!cv) {
      this.memory.push(
        (cv = this.load({ lib, cell, view, mode, count: 0, isEdited: false }, file)),
      );
    }
    if (mode === "a") cv.mode = "a";
    cv.count++;
    return cv;
  }
  close(cv) {
    if (--cv.count > 0 || this.windows.some((win) => win.cv === cv)) return;
    this.memory.splice(this.memory.indexOf(cv), 1);
    this.empty(cv);
    cv.thing.isGone = true;
  }
  empty(cv) {
    for (const one of [...(cv.insts || []), ...(cv.shapes || []), ...(cv.pins || [])]) {
      one.thing.isGone = true;
    }
  }
  load(cv, { type, what }) {
    const { lib, cell, view } = cv;
    const facts = {
      objType: "cellView",
      libName: lib,
      cellName: cell,
      viewName: view,
      cellViewType: type,
      DBUPerUU: real(UNIT),
      mode: () => cv.mode,
      modifiedButNotSaved: () => (cv.isEdited ? true : null),
      bBox: () => outBox(cv.box()),
    };
    cv.thing ||= new Thing("db", facts);
    cv.thing.cv = cv;
    if (type === "schematicSymbol") {
      cv.what = what;
      cv.box = () =>
        boxOf([
          ...what.body,
          ...(what.texts || []).flat(),
          ...Object.values(what.pins).flatMap((at) => square(at)),
        ]);
      const pins = Object.entries(what.pins).map(([name, at]) => {
        const pin = new Thing("db", { name });
        const fig = new Thing("db", { ...drawn(["pin", "rect", square(at)]), master: null, pin });
        return {
          fig,
          thing: new Thing("db", {
            name,
            numBits: 1,
            pins: () => [new Thing("db", { figs: () => [fig] })],
          }),
        };
      });
      Object.assign(facts, {
        terminals: list(pins.map(({ thing }) => thing)),
        shapes: [
          ...pins.map(({ fig }) => fig),
          new Thing("db", drawn(["instance", "rect", what.body])),
          ...(what.shapes || []).map((one) => new Thing("db", drawn(one))),
        ],
      });
      return cv;
    }
    this.empty(cv);
    Object.assign(cv, { insts: [], shapes: [], pins: [], nets: new Map(), isChecked: true });
    cv.box = () =>
      boxOf([
        [0, 0],
        ...cv.insts.flatMap((one) => one.box()),
        ...cv.shapes.flatMap((one) => one.points || []),
      ]);
    Object.assign(facts, {
      instances: () => list(cv.insts.map(({ thing }) => thing)),
      shapes: () => list(cv.shapes.map(({ thing }) => thing)),
      nets: () => list([...cv.nets.values()].map(({ thing }) => thing)),
      terminals: () => list(cv.pins.map(({ thing }) => thing)),
    });
    for (const [
      name,
      [library, master, at, orient = "R0", values = {}, props = {}],
    ] of Object.entries(what.parts)) {
      this.place(cv, {
        name,
        lib: library,
        cell: master,
        view: "symbol",
        at,
        orient,
        values: { ...values },
        props,
      });
    }
    for (const [name, [way, at]] of Object.entries(what.ports || {})) {
      const inst = this.place(cv, {
        name: `PIN_${name}`,
        lib: "basic",
        cell: PIN[way],
        view: "symbol",
        at,
        orient: "R0",
        values: {},
        purpose: "pin",
      });
      const pin = (inst.pin = { name, inst, net: null });
      pin.thing = new Thing("db", {
        name,
        numBits: 1,
        direction: way,
        net: () => pin.net && pin.net.thing,
        pins: () => [new Thing("db", { figs: () => [inst.thing] })],
      });
      cv.pins.push(pin);
    }
    const wires = (what.wires || []).map((points) => this.wire(cv, points));
    for (const [name, k] of Object.entries(what.nets || {})) wires[k].net = this.net(cv, name, []);
    for (const [text, at, k, more = {}] of what.labels || []) {
      this.label(cv, k === undefined ? null : wires[k], {
        text,
        at,
        justify: "lowerLeft",
        orient: "R0",
        height: 0.0625,
        ...more,
      });
    }
    for (const at of what.dots || []) {
      this.shape(
        cv,
        { kind: "dot", at },
        {
          objType: "ellipse",
          purpose: "drawing",
          bBox: outBox([
            [at[0] - 2, at[1] - 2],
            [at[0] + 2, at[1] + 2],
          ]),
        },
      );
    }
    for (const note of what.notes || []) this.shape(cv, { kind: "note", note }, drawn(note));
    this.check(cv);
    cv.isEdited = false;
    return cv;
  }
  place(cv, inst) {
    // (a device holds its symbol in memory)
    inst.master = this.open(inst.lib, inst.cell, inst.view, "r");
    if (!inst.master) throw new Error(`the stand-in has no ${inst.lib}/${inst.cell}/${inst.view}`);
    inst.terms = new Map();
    inst.box = () => {
      const [[x1, y1], [x2, y2]] = inst.master.box();
      return boxOf(
        [
          [x1, y1],
          [x1, y2],
          [x2, y1],
          [x2, y2],
        ].map((one) => put(inst.at, inst.orient, one)),
      );
    };
    inst.thing = new Thing(
      "db",
      {
        objType: "inst",
        cellView: () => cv.thing,
        pin: () => (inst.pin ? inst.pin.thing : null),
        name: () => inst.name,
        libName: () => inst.lib,
        cellName: () => inst.cell,
        viewName: () => inst.view,
        purpose: inst.purpose || "drawing",
        xy: () => out(inst.at),
        orient: () => inst.orient,
        transform: () => [out(inst.at), inst.orient],
        numInst: () =>
          (/<(\d+):(\d+)>$/.exec(inst.name) || [0, 0, 0])
            .slice(1)
            .reduce((a, b) => Math.abs(a - b)) + 1,
        bBox: () => outBox(inst.box()),
        master: () => inst.master.thing,
        net: null,
        prop: () =>
          list(
            Object.entries({ ...inst.values, ...inst.props }).map(
              ([name, value]) => new Thing("db", { name, value }),
            ),
          ),
        instTerms: () =>
          list(
            [...inst.terms].map(([name, net]) => {
              const n = inst.thing.facts.numInst();
              return new Thing("db", {
                name,
                net: () =>
                  this.isRepeated && n > 1 && !/[<,]/.test(net.name)
                    ? new Thing("db", { objType: "net", name: `<*${n}>${net.name}`, numBits: n })
                    : net.thing,
              });
            }),
          ),
      },
      {
        name: (name) => {
          this.edit(cv, "inst~>name");
          if (cv.insts.some((one) => one !== inst && one.name === name)) {
            throw new SkillError("inst~>name", "another instance has this name", name);
          }
          inst.name = name;
        },
        master: ({ cv: symbol }) => {
          this.edit(cv, "inst~>master");
          symbol.count++;
          this.close(inst.master);
          Object.assign(inst, {
            master: symbol,
            lib: symbol.lib,
            cell: symbol.cell,
            view: symbol.view,
          });
        },
      },
    );
    inst.thing.inst = inst;
    inst.cv = cv;
    cv.insts.push(inst);
    return inst;
  }
  shape(cv, one, facts) {
    one.thing = new Thing("db", {
      layerName: "wire",
      cellName: null,
      name: null,
      master: null,
      pin: null,
      inst: null,
      net: () => (one.net ? one.net.thing : null),
      ...facts,
    });
    one.thing.shape = one;
    one.cv = cv;
    cv.shapes.push(one);
    return one;
  }
  wire(cv, points, width = 0) {
    return this.shape(
      cv,
      { kind: "wire", points },
      {
        objType: width ? "path" : "line",
        purpose: width ? "wide" : "drawing",
        points: points.map(out),
        bBox: outBox(boxOf(points)),
      },
    );
  }
  label(cv, wire, { text, at, justify, orient, height }) {
    return this.shape(
      cv,
      { kind: "label", text, at, wire },
      {
        objType: "label",
        purpose: "label",
        theLabel: text,
        xy: out(at),
        justify,
        orient,
        height: real(height),
        parent: () => (wire && !wire.thing.isGone ? wire.thing : null),
        bBox: outBox([at, [at[0] + 6 * text.length, at[1] + 10]]),
      },
    );
  }
  edit(cv, who) {
    if (cv.mode === "r") throw new SkillError(who, "cellview is not editable", cv.thing);
    Object.assign(cv, { isEdited: true, isChecked: false });
  }
  // What is saved is what is read again
  save(cv) {
    const file = this.file(cv.lib, cv.cell, cv.view);
    const wires = cv.shapes.filter(({ kind }) => kind === "wire");
    if (file.isReadOnly || cv.mode === "r") return false;
    file.what = copy({
      parts: Object.fromEntries(
        cv.insts
          .filter(({ purpose }) => !purpose)
          .map((one) => [one.name, [one.lib, one.cell, one.at, one.orient, one.values, one.props]]),
      ),
      ports: Object.fromEntries(
        cv.pins.map(({ name, thing, inst }) => [name, [thing.facts.direction, inst.at]]),
      ),
      wires: wires.map(({ points }) => points),
      nets: Object.fromEntries(
        wires.flatMap(({ net }, k) => (net && /^net\d+$/.test(net.name) ? [[net.name, k]] : [])),
      ),
      dots: cv.shapes.filter(({ kind }) => kind === "dot").map(({ at }) => at),
      notes: cv.shapes.filter(({ kind }) => kind === "note").map(({ note }) => note),
      labels: cv.shapes
        .filter(({ kind }) => kind === "label")
        .map(({ text, at, wire, thing: { facts } }) => [
          text,
          at,
          wires.includes(wire) ? wires.indexOf(wire) : undefined,
          { justify: facts.justify, orient: facts.orient, height: facts.height.value },
        ]),
    });
    file.time = ++this.clock;
    cv.isEdited = false;
    return true;
  }

  // ------------------------------------------------------------------- what is connected
  // [errors, warnings]. A wire that ends on another one or on a pin is connected with it; two wires
  // that only cross are not, except where a dot is. Equal names are one net
  check(cv) {
    const wires = cv.shapes.filter(({ kind }) => kind === "wire");
    const dots = cv.shapes.filter(({ kind }) => kind === "dot");
    const labels = cv.shapes.filter(({ kind }) => kind === "label");
    const pins = cv.insts.flatMap((inst) =>
      Object.entries(inst.master.what.pins).map(([name, at]) => ({
        inst,
        name,
        at: put(inst.at, inst.orient, at),
      })),
    );
    const group = new Map([...wires, ...pins].map((one) => [one, one]));
    const top = (one) => {
      while (group.get(one) !== one) one = group.get(one);
      return one;
    };
    const join = (a, b) => group.set(top(a), top(b));
    const passes = (wire, at) => pieces(wire.points).some((one) => isOn(at, one));
    const ends = ({ points }) => [points[0], points[points.length - 1]];
    wires.forEach((a) =>
      wires.forEach((b) => a !== b && ends(a).some((at) => passes(b, at)) && join(a, b)),
    );
    for (const { at } of dots) {
      const all = wires.filter((one) => passes(one, at));
      all.slice(1).forEach((one) => join(one, all[0]));
    }
    for (const pin of pins) {
      for (const wire of wires) {
        if (passes(wire, pin.at) || ends(wire).some((at) => isIn(at, square(pin.at)))) {
          join(wire, pin);
        }
      }
    }
    pins.forEach((a, k) => pins.slice(k + 1).forEach((b) => same(a.at, b.at) && join(a, b)));
    const names = new Map();
    const name = (one, text) =>
      names.set(top(one), new Set([...(names.get(top(one)) || []), text]));
    for (const { text, wire } of labels) if (wire && !wire.thing.isGone) name(wire, text);
    for (const pin of pins) {
      if (pin.inst.purpose === "pin") name(pin, pin.inst.name.slice(4));
      else if (/!$/.test(pin.name)) name(pin, pin.name);
    }
    const all = new Map();
    for (const one of [...wires, ...pins]) all.set(top(one), [...(all.get(top(one)) || []), one]);
    // a net without a name keeps the one that it had, or gets the next free number
    const taken = new Set([...names.values()].flatMap((one) => [...one]));
    const before = (one) => (one.points ? one.net : one.inst.terms.get(one.name));
    const found = new Map();
    let errors = 0;
    let warnings = 0;
    let number = 1;
    const later = [];
    for (const [key, members] of all) {
      const [first, ...others] = names.get(key) || [];
      errors += others.length;
      const old =
        first ||
        members
          .map(before)
          .filter(Boolean)
          .map((net) => net.name)
          .find((one) => /^net\d+$/.test(one) && !taken.has(one));
      if (old) {
        taken.add(old);
        found.set(old, [...(found.get(old) || []), ...members]);
      } else later.push(members);
    }
    for (const members of later) {
      while (taken.has(`net${number}`)) number++;
      taken.add(`net${number}`);
      found.set(`net${number}`, members);
    }
    cv.nets = new Map([...found].map(([text, members]) => [text, this.net(cv, text, members)]));
    for (const inst of cv.insts) inst.terms = new Map();
    for (const pin of cv.pins) pin.net = null;
    for (const net of cv.nets.values()) {
      const own = net.members.filter(({ inst }) => inst);
      if (own.length < 2) warnings++;
      for (const one of net.members) {
        if (one.points) one.net = net;
        else {
          one.inst.terms.set(one.name, net);
          const pin = cv.pins.find(({ inst }) => inst === one.inst);
          if (pin) pin.net = net;
        }
      }
    }
    for (const label of labels) label.net = label.wire && label.wire.net;
    cv.isChecked = true;
    return [errors, warnings];
  }
  net(cv, name, members) {
    const net = cv.nets.get(name) || { name };
    net.members = members;
    net.thing ||= new Thing("db", {
      objType: "net",
      name,
      numBits: 1,
      figs: () =>
        list(
          [
            ...net.members.filter(({ points }) => points),
            ...cv.shapes.filter((one) => one.kind === "label" && one.net === net),
          ].map(({ thing }) => thing),
        ),
    });
    return net;
  }

  // ------------------------------------------------------------------- forms
  form(lib, cell) {
    const { form, rules = {}, labels } = (this.libraries[lib] || {})[cell] || {};
    const key = `${lib}/${cell}`;
    if (!form) return null;
    if (!this.forms.has(key)) {
      this.forms.set(
        key,
        this.cdf(form, rules, (one) => one.value, labels),
      );
    }
    return this.forms.get(key);
  }
  cdf(form, rules, valueOf, labels = null) {
    const all = form.map((one) => {
      const param = { ...one, now: valueOf(one) };
      param.thing = new Thing(
        "cdfParam",
        {
          name: one.name,
          value: () => param.now,
          defValue: one.value,
          paramType: one.type || "string",
          callback: one.callback || null,
          editable: one.locked ? "nil" : null,
          units: one.units || null,
        },
        {
          value: (value) => {
            param.now = value;
          },
        },
      );
      return param;
    });
    const plist = (map) => [
      null,
      ...Object.entries(map).flatMap(([name, value]) => [sym(name), value]),
    ];
    const thing = new Thing("cdf", {
      parameters: list(all.map((one) => one.thing)),
      paramLabelSet: labels,
      simInfo: plist(
        Object.fromEntries(
          Object.entries(rules).map(([name, { propMapping = {}, termOrder = [] }]) => [
            name,
            plist({
              propMapping: plist(
                Object.fromEntries(Object.entries(propMapping).map(([a, b]) => [a, sym(b)])),
              ),
              termOrder: list(
                termOrder.map((one) => (Array.isArray(one) ? list(one.map(sym)) : sym(one))),
              ),
            }),
          ]),
        ),
      ),
    });
    thing.facts = new Proxy(thing.facts, {
      has: () => true,
      get: (facts, name) =>
        name in facts
          ? facts[name]
          : (all.find((one) => one.name === name) || { thing: null }).thing,
    }); // (a form gives its parameters by name, and nil for others)
    return Object.assign(thing, { all });
  }
}

const functionsOf = (v) => {
  const theWindow = (cv) => v.windows.find((win) => win.cv === cv);
  const show = (lib, cell, view, mode) => {
    const cv = v.open(lib, cell, view, mode);
    const win = {
      cv,
      box: [
        [-1000, -1000],
        [1000, 1000],
      ],
      isNew: true,
      chosen: [],
      steps: [],
      bars: [],
    };
    win.thing = new Thing("window", { cellView: () => (win.around || win.cv).thing });
    win.thing.win = win;
    v.windows.push(win);
    v.current = win;
    v.menus ||= { edit: menusOf(), read: menusOf() };
    v.report(win);
    return win;
  };
  // (one menu can be that of several things)
  const menusOf = () => {
    const menus = ["instance", "schPin", "wire", "schMultiple", "schNone", "instPin"].map(
      (kind) => [
        kind,
        Object.assign(new Thing("menu", {}), {
          items: [itemOf(sym("schObjectProperties"), "Properties...", "schHiObjectProperty()")],
        }),
      ],
    );
    return new Map([...menus, ["label", menus[2][1]], ["schStandard", menus[4][1]]]);
  };
  const itemOf = (name, text, callback) =>
    Object.assign(
      new Thing("menuItem", v.menusTell === "items" ? { _name: name } : { _name: null }),
      { name, text, callback },
    );
  const menuOf = (mode, kind) => (v.menus && v.menus[mode].get(kind)) || null;
  const named = (given) =>
    Object.fromEntries(given.flatMap((one, k) => (k % 2 ? [[given[k - 1].name, one]] : [])));
  const say = (who, text, all) => v.functions.sprintf[1].call(v, null, text, ...all);
  const libOf = (lib) => (lib instanceof Thing ? lib.facts.name : lib);
  const dialog = (text) => {
    throw new Error(`Virtuoso waits at a dialog: ${text}`);
  };
  const onDisk = (name) => {
    try {
      return fs.statSync(name);
    } catch {
      return undefined;
    }
  };
  const isRight = (one, is) =>
    Object.entries(is).every(([key, type]) =>
      type instanceof Function ? type(one[key]) : typeof one[key] === type,
    );
  return {
    // ---- libraries
    ddGetObj: [
      ["text|dd", "text?", "text?", "text?"],
      (lib, cell, view, file) => {
        lib = libOf(lib);
        const cells = v.libraries[lib];
        const views = cells && cell && cells[cell];
        const all = views && Object.keys(views).filter((name) => !NO_VIEW.test(name));
        if (!cells || (cell && !views) || (view && !all.includes(view))) return null;
        const one = (name) => new Thing("dd", { name });
        if (file) return new Thing("dd", { readPath: v.path(lib, cell, view), lib, cell, view });
        return new Thing(
          "dd",
          view
            ? { name: view }
            : cell
              ? { name: cell, lib, views: () => list(all.map(one)) }
              : { name: lib, cells: () => list(Object.keys(cells).map(one)) },
        );
      },
    ],
    ddGetLibList: [[], () => Object.keys(v.libraries).map((name) => new Thing("dd", { name }))],
    ddMapGetFileViewType: [["dd"], ({ facts }) => v.file(facts.lib, facts.cell, facts.view).type],
    fileTimeModified: [
      ["text"],
      (name) => {
        const own = v.files.get(name);
        const other = onDisk(name);
        if (!own && !other) throw new SkillError("fileTimeModified", "no such file", name);
        return own ? own.time : Math.floor(other.mtimeMs / 1000);
      },
    ],
    isWritable: [
      ["text"],
      (path) => (v.files.get(path) && !v.files.get(path).isReadOnly ? true : null),
    ],
    isFile: [
      ["text"],
      (path) =>
        path.endsWith(".cdslck")
          ? v.files.get(path.slice(0, -7)).lock
            ? true
            : null
          : v.files.has(path) || (onDisk(path) && onDisk(path).isFile())
            ? true
            : null,
    ],
    isDir: [["text"], (name) => (onDisk(name) && onDisk(name).isDirectory() ? true : null)],
    createDir: [
      ["text"],
      (name) => {
        if (onDisk(name)) return null;
        try {
          fs.mkdirSync(name);
        } catch (e) {
          throw new SkillError("createDir", "cannot create the directory", name, e.code);
        }
        return true;
      },
    ],
    simplifyFilename: [
      ["text", "any?"],
      (name) => path.resolve(name.replace(/^~(?=\/|$)/, v.home)),
    ],
    fileLength: [
      ["text"],
      (name) => {
        if (!onDisk(name)) throw new SkillError("fileLength", "no such file", name);
        return onDisk(name).size;
      },
    ],
    infile: [
      ["text"],
      (name) => {
        const lock = name.endsWith(".cdslck") && v.files.get(name.slice(0, -7));
        return lock || onDisk(name)
          ? Object.assign(new Thing("port", {}), {
              from: lock ? lock.lock : fs.readFileSync(name, "latin1"),
              at: 0,
            })
          : null;
      },
    ],
    fileSeek: [
      ["port", "whole", "whole"],
      (port, at, whence) => {
        if (whence !== 0) throw new Error("the stand-in goes only from the start of a file");
        port.at = at;
        return true;
      },
    ],
    fileTell: [["port"], (port) => port.at],
    gets: [
      ["symbol", "port"],
      (name, port) => {
        const end = port.from.indexOf("\n", port.at) + 1 || port.from.length;
        const line = port.from.slice(port.at, end) || null;
        port.at = end;
        v.values.set(name.name, line);
        return line;
      },
    ],
    close: [
      ["port"],
      (port) => {
        port.isGone = true;
        if (port.path) fs.writeFileSync(port.path, port.text);
        return true;
      },
    ],
    // (what is written is in the file when it is closed)
    outfile: [
      ["text", "text?"],
      (path) => {
        try {
          fs.writeFileSync(path, "");
        } catch {
          return null;
        }
        return Object.assign(new Thing("port", {}), { path, text: "" });
      },
    ],
    system: [
      ["text"],
      (line) => {
        v.started.push(line);
        return 0;
      },
    ],
    getCurrentTime: [
      [],
      () => {
        const [, month, day, year, time] = String(new Date(Date.now() + v.passed * 1000)).split(
          " ",
        );
        return `${month} ${day} ${time} ${year}`;
      },
    ],
    compareTime: [["text", "text"], (one, other) => (Date.parse(one) - Date.parse(other)) / 1000],
    load: [
      ["text"],
      (name) => {
        v.ask(fs.readFileSync(name, "utf8"));
        return true;
      },
    ],
    fprintf: [
      ["port", "text", "any*"],
      (port, text, ...all) => {
        port.text += say("fprintf", text, all);
        return true;
      },
    ],
    printf: [
      ["text", "any*"],
      (text, ...all) => {
        v.told.push(say("printf", text, all));
        return true;
      },
    ],
    deleteFile: [
      ["text"],
      (path) => {
        if (!fs.existsSync(path)) return null;
        fs.unlinkSync(path);
        return true;
      },
    ],
    // ---- cell views
    dbOpenCellViewByType: [
      ["text|dd", "text", "text", "text|nil?", "text?"],
      (lib, cell, view, type, mode = "r") => {
        const file = v.file(libOf(lib), cell, view);
        if (file && type && type !== file.type) {
          throw new SkillError("dbOpenCellViewByType", "the view type does not match", type);
        }
        const cv = v.open(libOf(lib), cell, view, mode);
        return cv && cv.thing;
      },
    ],
    dbClose: [
      ["db"],
      ({ cv }) => {
        v.close(cv);
        return true;
      },
    ],
    dbGetOpenCellViews: [[], () => list(v.memory.map(({ thing }) => thing))],
    dbReopen: [
      ["db", "text"],
      ({ cv }, mode) => {
        if (
          mode === "a" &&
          (v.file(cv.lib, cv.cell, cv.view).isReadOnly || v.file(cv.lib, cv.cell, cv.view).lock)
        ) {
          return null;
        }
        if (cv.isEdited) dialog("save the changes?");
        cv.mode = mode;
        return true;
      },
    ],
    dbRefreshCellView: [
      ["db"],
      ({ cv }) => {
        v.load(cv, v.file(cv.lib, cv.cell, cv.view));
        return true;
      },
    ],
    dbIsConnCurrent: [["db"], ({ cv }) => (cv.isChecked ? true : null)],
    dbSave: [["db"], ({ cv }) => (v.save(cv) ? true : null)],
    dbProduceMemName: [
      ["text"],
      (name) => {
        const [, base, ranges] = /^([^<]*)<([\d:,]+)>$/.exec(name) || [];
        if (!ranges) throw new SkillError("dbProduceMemName", "bad name", name);
        return ranges.split(",").flatMap((one) => {
          const [a, b = a] = one.split(":").map(Number);
          return Array.from(
            { length: Math.abs(a - b) + 1 },
            (_, k) => `${base}<${a + k * Math.sign(b - a)}>`,
          );
        });
      },
    ],
    dbTransformBBox: [
      ["list", "list"],
      (box, [at, orient]) =>
        outBox(
          boxOf(
            box.map((one) =>
              put(into("dbTransformBBox", at), orient, into("dbTransformBBox", one)),
            ),
          ),
        ),
    ],
    dbDeleteObject: [
      ["db"],
      (thing) => {
        const { inst, shape } = thing;
        if (!inst && !shape) {
          throw new Error("the stand-in deletes only devices, wires, labels and dots");
        }
        const { cv } = inst || shape;
        v.edit(cv, "dbDeleteObject");
        thing.isGone = true;
        if (inst) cv.insts.splice(cv.insts.indexOf(inst), 1);
        else {
          cv.shapes.splice(cv.shapes.indexOf(shape), 1);
          if (shape.kind === "wire" && v.labelsFollow) {
            for (const one of cv.shapes.filter(({ wire }) => wire === shape)) {
              one.thing.isGone = true;
              cv.shapes.splice(cv.shapes.indexOf(one), 1);
            }
          }
        }
        return true;
      },
    ],
    dbCreateInst: [
      ["db", "db", "text", "list", "text"],
      ({ cv }, { cv: master }, name, at, orient) => {
        v.edit(cv, "dbCreateInst");
        if (!TURN[orient]) throw new SkillError("dbCreateInst", "bad orientation", orient);
        return cv.insts.some((one) => one.name === name)
          ? null
          : v.place(cv, {
              name,
              lib: master.lib,
              cell: master.cell,
              view: master.view,
              at: into("dbCreateInst", at),
              orient,
              values: {},
            }).thing;
      },
    ],
    schCreateWire: [
      ["db", "text", "text", "list", "number", "number", "number", "text|nil?", "text|nil?"],
      ({ cv }, how, way, points, _x, _y, width) => {
        v.edit(cv, "schCreateWire");
        if (
          !["draw", "route"].includes(how) ||
          !["full", "flight", "direct"].includes(way) ||
          points.length < 2
        ) {
          throw new SkillError("schCreateWire", "bad arguments", how, way, points);
        }
        const all = points.map((one) => into("schCreateWire", one));
        if (all.flat().some((one) => one % 10)) {
          throw new SkillError("schCreateWire", "a point is not on the grid", points);
        }
        return pieces(all).map((one) => v.wire(cv, one, amount(width)).thing);
      },
    ],
    schCreateWireLabel: [
      ["db", "db|nil", "list", "text", "text", "text", "text", "number", "any"],
      ({ cv }, wire, at, text, justify, orient, _font, height) => {
        v.edit(cv, "schCreateWireLabel");
        if (!/^(lower|center|upper)(Left|Center|Right)$/.test(justify) || !TURN[orient]) {
          throw new SkillError("schCreateWireLabel", "bad arguments", justify, orient);
        }
        return v.label(cv, wire && wire.shape, {
          text,
          at: into("schCreateWireLabel", at),
          justify,
          orient,
          height: amount(height),
        }).thing;
      },
    ],
    schCheck: [
      ["db"],
      ({ cv }) => {
        v.edit(cv, "schCheck");
        return v.check(cv);
      },
    ],
    // ---- windows
    hiGetWindowList: [[], () => list(v.windows.map(({ thing }) => thing))],
    hiGetCurrentWindow: [[], () => (v.current ? v.current.thing : null)],
    hiSetCurrentWindow: [
      ["window"],
      ({ win }) => {
        v.current = win;
        return true;
      },
    ],
    hiGetWindowIconifyState: [["window"], ({ win }) => (v.hidden.has(win) ? [[0, 0]] : null)],
    hiDeiconifyWindow: [
      ["window"],
      ({ win }) => {
        v.hidden.delete(win);
        return true;
      },
    ],
    hiRaiseWindow: [
      ["window"],
      ({ win }) => {
        v.windows.splice(v.windows.indexOf(win), 1);
        v.windows.unshift(win);
        return true;
      },
    ],
    hiGetViewBBox: [["window"], ({ win }) => outBox(win.box)],
    hiZoomIn: [
      ["window", "list"],
      ({ win }, box) => {
        if (!win.isNew) win.box = box.map((one) => into("hiZoomIn", one));
        return true;
      },
    ],
    hiRedraw: [
      ["window"],
      ({ win }) => {
        win.drawn = win.cv.shapes.length + win.cv.insts.length;
        return true;
      },
    ],
    hiEnqueueCmd: [
      ["text"],
      (text) => {
        v.windows.forEach((win) => {
          win.isNew = false;
        });
        v.waiting.push(text);
        return true;
      },
    ],
    hiRegTimer: [
      ["text", "whole"],
      (text, time) => {
        if (time > 10) v.timers.push({ text, time });
        else v.waiting.push(text);
        return true;
      },
    ],
    hiDisplayAppDBox: [
      null,
      (...given) => {
        const { dboxText, dialogStyle, buttonLayout } = named(given);
        if (dialogStyle === sym("modal") && buttonLayout === sym("YesNo") && v.answers.length) {
          v.questions.push(dboxText);
          return v.answers.shift() ? true : null;
        }
        if (
          typeof dboxText !== "string" ||
          dialogStyle !== sym("modeless") ||
          buttonLayout !== sym("Close")
        ) {
          dialog(`a box that holds all of it: ${dboxText}`);
        }
        v.boxes.push(dboxText);
        return true;
      },
    ],
    // ---- toolbars. One is in one window
    hiCreateAction: [
      null,
      (...given) => {
        const one = named(given);
        if (
          !isRight(one, {
            name: (is) => is instanceof Sym,
            iconText: "string",
            toolTip: "string",
            callback: "string",
          })
        ) {
          throw new SkillError("hiCreateAction", "bad arguments", given);
        }
        return Object.assign(new Thing("action", {}), {
          text: one.iconText,
          callback: one.callback,
        });
      },
    ],
    hiCreateToolbar: [
      null,
      (...given) => {
        const one = named(given);
        if (
          !isRight(one, {
            name: (is) => is instanceof Sym,
            title: "string",
            toolButtonStyle: (is) => is === sym("textOnly"),
            items: (all) => items(all).length && all.every(({ kind }) => kind === "action"),
          })
        ) {
          throw new SkillError("hiCreateToolbar", "bad arguments", given);
        }
        return Object.assign(new Thing("toolbar", {}), { items: one.items });
      },
    ],
    hiPlaceToolbar: [
      ["window", "toolbar", "symbol"],
      ({ win }, bar, side) => {
        if (!["top", "bottom", "left", "right"].includes(side.name) || bar.win) {
          throw new SkillError("hiPlaceToolbar", "bad arguments", side);
        }
        bar.win = win;
        win.bars.push(bar);
        return true;
      },
    ],
    // ---- the menus of a right click
    schGetPopUpMenu: [["text"], (kind) => menuOf("edit", kind)],
    schGetViewPopUpMenu: [["text"], (kind) => menuOf("read", kind)],
    hiIsMenu: [["any"], (one) => (one instanceof Thing && one.kind === "menu" ? true : null)],
    hiGetMenuItems: [
      ["menu"],
      ({ items: all }) => list(v.menusTell === "names" ? all.map(({ name }) => name) : [...all]),
    ],
    hiCreateMenuItem: [
      null,
      (...given) => {
        const { name, itemText, callback } = named(given);
        if (
          !given.every((one, k) => k % 2 || one instanceof Key) ||
          !(name instanceof Sym) ||
          typeof itemText !== "string" ||
          typeof callback !== "string"
        ) {
          throw new SkillError("hiCreateMenuItem", "bad arguments", given);
        }
        return itemOf(name, itemText, callback);
      },
    ],
    hiInsertMenuItem: [
      ["menu", "menuItem", "whole"],
      ({ items: all }, item, at) => {
        if (at > all.length) throw new SkillError("hiInsertMenuItem", "there is no such place", at);
        all.splice(at, 0, item);
        return true;
      },
    ],
    deRegUserTriggers: [
      ["text", "symbol|nil?", "symbol|nil?", "symbol|nil?"],
      (type, _data, _menu, after) => {
        if (type === "schematic" && after) v.triggers.push(after);
        return true;
      },
    ],
    geOpen: [
      null,
      (...given) => {
        const { lib, cell, view, viewType, mode } = named(given);
        const held = v.held(lib, cell, view);
        const file = v.file(lib, cell, view);
        if (!file || viewType !== file.type) dialog("there is no such view");
        if (held && held.mode !== mode && theWindow(held)) dialog("change the edit mode?");
        if (mode === "a" && (file.isReadOnly || file.lock)) dialog("it cannot be edited");
        return show(lib, cell, view, mode).thing;
      },
    ],
    geGetEditCellView: [["window?"], ({ win } = v.current.thing) => win.cv.thing],
    geGetSelSet: [
      ["window?"],
      ({ win } = v.current.thing) => list(win.chosen.filter((one) => !one.isGone)),
    ],
    geGetHierMemInst: [
      ["window?"],
      ({ win } = v.current.thing) => list(v.isUpward ? [...win.steps].reverse() : [...win.steps]),
    ],
    geDeselectAll: [
      ["window?"],
      ({ win } = v.current.thing) => {
        win.chosen = [];
        return true;
      },
    ],
    geDeselectAllFig: [
      ["db|window?"],
      (one = v.current.thing) => {
        (one.win || theWindow(one.cv)).chosen = [];
        return true;
      },
    ],
    geSelectFig: [
      ["db"],
      (fig) => {
        if (v.filtered(fig)) return null;
        const win = theWindow((fig.inst || fig.shape).cv);
        win.chosen.push(fig);
        return true;
      },
    ],
    // ---- the netlister, as a script of OCEAN uses it
    envGetVal: [
      ["text", "text"],
      (tool, name) => {
        if (!v.env.has(`${tool} ${name}`)) {
          throw new SkillError("envGetVal", "no such variable", tool, name);
        }
        return v.env.get(`${tool} ${name}`);
      },
    ],
    envSetVal: [
      ["text", "text", "symbol", "text"],
      (tool, name, type, value) => {
        if (!v.env.has(`${tool} ${name}`) || type !== sym("string")) {
          throw new SkillError("envSetVal", "no such variable", tool, name);
        }
        v.env.set(`${tool} ${name}`, value);
        return true;
      },
    ],
    // (where it writes is what the variable says at this moment)
    simulator: [
      ["symbol?"],
      (name) => {
        if (!name) return v.ocean ? v.ocean.name : null;
        if (!v.simulators.includes(name.name)) {
          throw new SkillError("simulator", "the simulator is not registered", name);
        }
        v.ocean = { name, folder: v.env.get("asimenv.startup projectDir"), vars: [], options: {} };
        return name;
      },
    ],
    design: [
      ["text", "text", "text", "text?"],
      (lib, cell, view, mode = "a") => {
        if (!v.ocean) throw new SkillError("design", "there is no simulator");
        if (mode !== "r") dialog("the schematic is open for reading: change that?");
        if (!v.file(lib, cell, view)) return null;
        v.ocean.design = { lib, cell, view };
        return `${lib}/${cell}/${view}`;
      },
    ],
    envOption: [
      ["symbol", "any"],
      (name, value) => {
        v.ocean.options[name.name] = value;
        return true;
      },
    ],
    desVar: [
      ["text", "any"],
      (...one) => {
        v.ocean.vars.push(one);
        return true;
      },
    ],
    createNetlist: [
      null,
      (...given) => {
        const { recreateAll, display } = named(given);
        const { design: { lib, cell, view } = {}, folder, options, vars } = v.ocean || {};
        if (!lib) throw new SkillError("createNetlist", "there is no design");
        if (recreateAll !== true || display !== null) {
          throw new Error("an old netlist, or one in a window");
        }
        const text = netlist(v, lib, cell, {
          date: new Date(Date.now() + v.zone * 3600000)
            .toString()
            .replace(/^\w+ (\w+ \d+) (\d+) (\S+).*$/, "$1 $3 $2"),
          vars,
          isCell: options.setTopLevelAsSubckt === true,
        });
        const old = v.memory.filter(
          (cv) =>
            cv.insts &&
            (cv.isEdited || !cv.isChecked) &&
            text.includes(`** Library name: ${cv.lib}\n** Cell name: ${cv.cell}\n`),
        );
        if (old.length) {
          v.told.push(...old.map((cv) => `ERROR: ${cv.cell} was changed since it was checked\n`));
          return null;
        }
        const file = path.join(
          folder.replace(/^~/, v.home),
          cell,
          "hspiceD",
          view,
          "netlist",
          "input.ckt",
        );
        fs.mkdirSync(path.dirname(file), { recursive: true });
        fs.writeFileSync(file, text);
        return file;
      },
    ],
    ocnCloseSession: [
      [],
      () => {
        if (!v.ocean) throw new SkillError("ocnCloseSession", "there is no session");
        v.ocean = undefined;
        return true;
      },
    ],
    asiGetCurrentSession: [[], () => (v.ade ? new Thing("session", {}) : null)],
    asiGetTopCellView: [
      ["session"],
      () => new Thing("db", { libName: v.ade.lib, cellName: v.ade.cell }),
    ],
    asiGetDesignVarList: [["session"], () => list(v.ade.vars)],
    artGetCellViewDesignVarList: [["db"], ({ cv }) => list(v.variables[`${cv.lib}/${cv.cell}`])],
    // ---- forms
    cdfGetCellCDF: [["dd"], ({ facts }) => v.form(facts.lib, facts.name)],
    cdfGetInstCDF: [
      ["db"],
      ({ inst }) => {
        const { form, rules = {} } = v.libraries[inst.lib][inst.cell];
        return form
          ? v.cdf(form, rules, (one) =>
              one.name in inst.values ? inst.values[one.name] : one.value,
            )
          : null;
      },
    ],
    // (it takes what stands in the form of the cell at this moment)
    cdfUpdateInstParam: [
      ["db"],
      ({ inst }) => {
        v.edit(inst.cv, "cdfUpdateInstParam");
        for (const { name, value, now } of v.form(inst.lib, inst.cell).all) {
          if (now !== value || name in inst.values) inst.values[name] = now;
        }
        return true;
      },
    ],
  };
};

module.exports = { Cadence, UNIT, TURN, put };
