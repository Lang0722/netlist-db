// Makes a schematic of one level of a netlist, which knows no places and no wires.
//
// 1. Every element gets its direction: what carries current from a supply to ground stands
//    upright, what passes a signal on (switches, coupling capacitors) lies between its nets.
// 2. Rows and columns: devices in series form a column, differential halves are mirrored, and
//    the order of the columns is the one with the shortest wires and the fewest crossings.
// 3. A router draws the wires on a grid where a track belongs to one net. So wires of two nets
//    never lie on each other, never meet without crossing straight, and never pass through a
//    symbol or a text. A connection that would be long or cross much becomes a pair of names.
//
// All of this is geometry without a browser: symbols.js draws the result.
const Schematic = (() => {
  const G = 10; // the grid, in px; a transistor is 6 high, its gate pin is 5 from its channel
  const uniq = (list) => [...new Set(list)];
  // Names of supplies. `isPlain`: always one. `starts`: one unless the name or the use says
  // otherwise (`vdd_ok`). `holds`: only if the use says so, since signals are called
  // `ENABLE_VDDIO_LV` as well.
  const NAMES = {
    p: {
      isPlain: /^([adp]?v(dd|cc)[adhioqlp\d]{0,4}|vcc_io|vpwr)!?$/i,
      starts: /^([a-z]{0,2}|io|hv|lv|mv)_?v(dd|cc|pwr)/i,
      holds: /v(dd|cc|pwr)/i,
    },
    n: {
      isPlain: /^(0|[adp]?(v?gnd|vss)[adhioqlp\d]{0,4})!?$/i,
      starts: /^([a-z]{0,2}|io|hv|lv|mv)_?(v?gnd|vss)/i,
      holds: /gnd|vss/i,
    },
  };
  const SIGNAL =
    /(^|_)(ok|good|en|enable|sel|det|present|pd|pu|b|n|bar|sense|ref|mode|ctl|ctrl|rdy|ready|valid|uv|ov|por|div|mon)\d*(_|$)/i;

  // The width of a text, in px: page.js puts in one that asks the browser for its font
  const style = {
    measure(text, size) {
      let sum = 0;
      for (const c of String(text)) {
        sum += /[MWmw@%]/.test(c)
          ? 0.87
          : /[A-Z×+<>=_]/.test(c)
            ? 0.68
            : /[iljtfrI.,:;'|![\]()/ -]/.test(c)
              ? 0.33
              : 0.57;
      }
      return sum * size;
    },
  };

  const engineering = (x) => {
    if (typeof x === "string") return x; // (a formula, as the netlist has it)
    if (!x) return "0";
    const power = Math.floor(Math.log10(Math.abs(x)) / 3 + 1e-9);
    const unit = {
      "-5": "f",
      "-4": "p",
      "-3": "n",
      "-2": "u",
      "-1": "m",
      0: "",
      1: "k",
      2: "M",
      3: "G",
    }[power];
    return unit === undefined ? x.toPrecision(3) : +(x / 1000 ** power).toPrecision(3) + unit;
  };
  const UNITS = {
    "": 1,
    f: 1e-15,
    p: 1e-12,
    n: 1e-9,
    u: 1e-6,
    m: 1e-3,
    k: 1e3,
    x: 1e6,
    meg: 1e6,
    g: 1e9,
    t: 1e12,
  };
  // A parameter of an element: a number, or of an X line what is written there, if it is a formula
  // that nobody could calculate
  // (an RF transistor, a resistor)
  const ALSO = { w: ["wr", "wf"], l: ["lr", "lf"], nf: ["nr", "ng", "fingers"] };
  function valueOf(element, name) {
    for (const known of [element.params, element.calculated]) {
      for (const [key, value] of Object.entries(known || {})) {
        if (key.toLowerCase() === name) return value;
      }
    }
    for (const [key, text] of Object.entries(element.given || {})) {
      if (key.toLowerCase() === name) {
        const number = /^([-+]?[\d.]+(?:e[-+]?\d+)?)(meg|[fpnumkxgt]?)$/i.exec(text);
        return number ? number[1] * UNITS[number[2].toLowerCase()] : text;
      }
    }
    for (const other of ALSO[name] || []) {
      const value = valueOf(element, other);
      if (value !== undefined) return value;
    }
    return undefined;
  }
  const TIMES = ["m", "multi", "mult"];
  const timesOf = (e) =>
    e.times || TIMES.reduce((product, name) => product * (+valueOf(e, name) || 1), 1);
  // (of a FinFET the fins, not the width that some netlists have as well)
  const SIZE = ["w", "l", "nf", "nfin"];
  function sizeOf(e) {
    const [w, l, nf, fins] = SIZE.map((name) => valueOf(e, name));
    const m = timesOf(e);
    const many = m > 1 ? "×" + +m.toPrecision(6) : "";
    const width = fins
      ? typeof fins === "string"
        ? fins
        : `${+fins.toPrecision(6)}fin`
      : w && l
        ? engineering(w)
        : "";
    const size =
      width &&
      [l ? `${width}/${engineering(l)}` : width, nf > 1 && "nf" + nf].filter(Boolean).join(" ");
    if (e.kind === "mosfet") return [size, many].filter(Boolean).join(" ");
    const value =
      valueOf(e, { resistor: "r", capacitor: "c", inductor: "l" }[e.kind]) ?? valueOf(e, "area");
    return [
      value !== undefined && !(e.given && e.kind === "inductor")
        ? formula(value)
        : e.kind === "bjt"
          ? e.model || ""
          : size,
      many,
    ]
      .filter(Boolean)
      .join(" ");
  }
  // (`1000*(1+v(a,b))` is too long)
  const formula = (x) => (typeof x === "string" && x.length > 14 ? "formula" : engineering(x));

  // ---- what is said of a source, a transmission line, coupled inductors

  const SOURCE = /^(vsource|isource|port|[efgh])$/; // the first pin is the plus
  // `pulse 0…1.8`, `sin 1MHz`: what it does over time
  function waveOf({ wave = "", values = [], range }) {
    const name = wave.toLowerCase();
    const hertz = /^(sin|cos)$/.test(name) && values[2];
    return [name, hertz ? engineering(hertz) + "Hz" : range && range.map(engineering).join("…")]
      .filter(Boolean)
      .join(" ");
  }
  // Up to two lines
  function sourceText(e) {
    const [dc, ac, gain, z0] = ["dc", "ac", "gain", "z0"].map((name) => valueOf(e, name));
    const text = valueOf(e, "vol") ?? valueOf(e, "cur");
    const [by] = e.controls || [];
    const m = timesOf(e);
    const controlled =
      gain === undefined
        ? text !== undefined
          ? formula(text)
          : e.form
        : by && by.length < 11
          ? `${engineering(gain)}×I(${by})`
          : `${e.kind === "g" ? "gm" : "gain"} ${engineering(gain)}`;
    const first = [
      z0 && engineering(z0) + "Ω",
      (dc || (dc === 0 && !e.wave)) && engineering(dc),
      waveOf(e),
      controlled,
      m > 1 && "×" + +m.toPrecision(6),
    ];
    return [first.filter(Boolean).join(" "), ac && `ac ${engineering(ac)}`].filter(Boolean);
  }

  // ---- the operating point of a simulation: the voltage of a net after its name, and a line more
  // at a device

  // These texts keep their places free, whatever the values are: so the drawing stays as it is at
  // another point
  const VOLTS = " -451mV";
  const CURRENT = "-88.8mA";
  const AT_MOS = "margin -451mV";
  const OF_BLOCK = "supply 88.8mA";
  // (HSPICE prints none of a capacitor, and always 0 of an inductor)
  const HAS_CURRENT = /^(mosfet|bjt|jfet|resistor|diode|vsource|port|[efgh])$/;

  // `1.234V`, `451mV`, `45.1mV`: not longer than `VOLTS`
  function voltText(x) {
    const size = Math.abs(x);
    const less = x < 0 ? 1 : 0;
    if (size < 1e-6) return "0V";
    const [unit, by, most] =
      size >= 0.9995
        ? ["V", 1, (size < 1 ? 3 : 4) - less]
        : size >= 0.9995e-3
          ? ["mV", 1e3, size < 0.09995 ? 3 - less : 3]
          : ["uV", 1e6, size < 0.09995e-3 ? 3 - less : 3];
    return +(x * by).toPrecision(most) + unit;
  }
  const withUnit = (x, unit) => (Math.abs(x) < 1e-15 ? "0" : engineering(+x.toPrecision(3))) + unit;

  // How a transistor works, in one word; nothing for the usual. (A MOS amplifies in saturation, a
  // bipolar one does not)
  function regionText({ kind, op }) {
    const region = op.region || "";
    const isBipolar = kind === "bjt" || kind === "npn" || kind === "pnp";
    if (!region || (isBipolar ? /^(fwd|forward|active)/ : /^sat/).test(region)) return "";
    return /^sat/.test(region)
      ? "sat"
      : /^lin/.test(region)
        ? "linear"
        : /^cut/.test(region)
          ? "off"
          : /^sub/.test(region)
            ? "weak"
            : region.slice(0, 6);
  }

  // What can stand beside the transistors: `[key, words, text]`. The text is that of all in
  // parallel, which are alike
  const sumOf = (all, name) => all.reduce((sum, { op }) => sum + Math.abs(op[name] ?? NaN), 0);
  const volts =
    (name, words) =>
    ([{ op }]) =>
      op[name] === undefined ? "" : `${words} ${voltText(op[name])}`;
  const marginOf = ({ vds, vdsat }) =>
    vds === undefined || vdsat === undefined ? undefined : Math.abs(vds) - Math.abs(vdsat);
  // What flows through the diodes between the bulk of a transistor and its source and drain, if one
  // of them conducts. Else 0
  function bulkOf({ vbs, vds, ibs, ibd }, isPmos) {
    const sign = isPmos ? -1 : 1;
    const forward = (v, i) => (sign * v > 0.2 && sign * i > 1e-6 ? sign * i : 0);
    return forward(vbs, ibs) + forward(vbs - vds, ibd);
  }
  const AT_TRANSISTORS = [
    [
      "current",
      "Current",
      (all) => {
        const sum = sumOf(all, "id" in all[0].op ? "id" : "ic");
        const bulk = all.reduce((most, e) => most + bulkOf(e.op, e.polarity === "p"), 0);
        return Number.isNaN(sum)
          ? ""
          : bulk > sum
            ? `bulk ${withUnit(bulk, "A")}`
            : [withUnit(sum, "A"), regionText(all[0])].filter(Boolean).join(" ");
      },
    ],
    [
      "margin",
      "Margin to saturation, Vds − Vdsat",
      ([{ op }]) => {
        const x = marginOf(op);
        return x === undefined ? "" : /^cut/.test(op.region) ? "off" : `margin ${voltText(x)}`;
      },
    ],
    [
      "overdrive",
      "Overdrive, Vgs − Vth",
      ([
        {
          op: { vgs, vth },
          polarity,
        },
      ]) =>
        vgs === undefined || vth === undefined
          ? ""
          : `Vov ${voltText((polarity === "p" ? -1 : 1) * (vgs - vth))}`,
    ],
    ["vgs", "Vgs", volts("vgs", "Vgs")],
    ["vds", "Vds", volts("vds", "Vds")],
    [
      "gm",
      "gm",
      (all) => {
        const sum = sumOf(all, "gm");
        return Number.isNaN(sum) ? "" : `gm ${withUnit(sum, "S")}`;
      },
    ],
    [
      "efficiency",
      "gm / Id",
      ([{ op }]) => {
        const current = Math.abs(op.id ?? op.ic);
        return op.gm > 0 && current > 1e-12 ? `gm/Id ${+(op.gm / current).toPrecision(3)}` : "";
      },
    ],
  ];
  // The line at a device or a block, `what` of a transistor. `all`: what is drawn as one. Nothing:
  // it is not known
  function valueText(all, what, rail) {
    const [one] = all;
    if (one.kind === "mosfet" || one.kind === "bjt" || one.kind === "jfet") {
      return (AT_TRANSISTORS.find(([key]) => key === what) || AT_TRANSISTORS[0])[2](all);
    }
    if (one.op.into) {
      const sum = supplySum(all, rail);
      return sum === undefined ? "" : `supply ${withUnit(sum, "A")}`;
    }
    const isDiode = one.op.id !== undefined;
    // (without a current: NaN)
    const sum = isDiode ? sumOf(all, "id") : all.reduce((most, { op }) => most + op.i, 0);
    return Number.isNaN(sum) ? "" : withUnit(one.kind === "resistor" ? Math.abs(sum) : sum, "A");
  }
  // What a block takes from each power supply: `[[net, current]]`; NaN: it is not known. (What
  // flows out of a pin feeds others: it is the output of a regulator, or the way back). `rail`:
  // which supply a net is, as `suppliesOf` a drawing tells it
  function supplyOf({ pins, op }, rail) {
    const all = new Map();
    const add = (net, way, x) =>
      isFeed(rail, net, way) && all.set(net, (all.get(net) || 0) + (x ?? NaN));
    pins.forEach(([, net, way], k) => add(net, way, op.into[k]));
    for (const [net, x] of Object.entries(op.shared || {})) add(net, "", x);
    return [...all].filter(([, x]) => !(x < -1e-12)).map(([net, x]) => [net, x < 0 ? 0 : x]);
  }
  // What several blocks take together from all supplies. Undefined: it is not known
  function supplySum(all, rail) {
    const from = all.flatMap((e) => supplyOf(e, rail));
    const sum = from.reduce((total, [, x]) => total + x, 0);
    return !from.length || Number.isNaN(sum) ? undefined : sum;
  }
  // The same for a list of the blocks of a level, without a drawing of it: a function of the blocks
  function currentsOf(level) {
    const rail = supplies(level.elements.map(withPolarity), portsOf(level));
    return (all) => (all[0].op && all[0].op.into ? supplySum(all, rail) : undefined);
  }
  // The texts of a drawing: `volts` by the net, `values` by the part. `level` can be of another
  // point than the one it was made for
  function pointOf(level, drawing, what) {
    const parts = new Map();
    const volts = new Map(Object.entries(level.volts || {}).map(([net, x]) => [net, voltText(x)]));
    const values = new Map();
    const rail = suppliesOf(drawing);
    for (const e of level.elements) {
      if (e.op) {
        const name = drawing.drawnAs.get(e.name) || e.name;
        parts.set(name, [...(parts.get(name) || []), withPolarity(e)]);
      }
    }
    for (const [name, all] of parts) {
      const text = valueText(all, what, rail);
      if (text) values.set(name, text);
    }
    return { volts, values };
  }
  // All that a drawing is made from: so all copies of a cell have the same one. A ground needs a
  // name where its voltage is not 0
  const keyOf = ({ cell, globals, ports, elements, volts, open, rails, stands }, hasPoint) =>
    JSON.stringify([
      !elements.length && cell,
      globals,
      ports.map(([pin, , way]) => [pin, way]),
      elements.map(({ op, ...e }) => e),
      hasPoint && liftedOf(volts),
      open,
      rails,
      stands,
    ]);
  const liftedOf = (volts) =>
    Object.keys(volts || {}).filter(
      (net) => NAMES.n.isPlain.test(net) && Math.abs(volts[net]) > 1e-3,
    );

  const LINE = "transmission line";
  const KINDS = {
    e: "VCVS",
    g: "VCCS",
    f: "CCCS",
    h: "CCVS",
    k: "coupling",
    t: LINE,
    w: LINE,
    u: LINE,
    b: "IBIS buffer",
    s: "S-parameters",
    jfet: "JFET",
    other: "",
  };
  // The lines in the box of an element that has no symbol
  function boxText(e) {
    const unit = (name, sign) => {
      const x = valueOf(e, name);
      return x === undefined ? "" : engineering(x) + sign;
    };
    if (e.kind === "k") {
      const all = e.controls || [];
      const coupling = valueOf(e, "coupling");
      return [
        all.slice(0, 3).join(", ") + (all.length > 3 ? " …" : "") || "coupled inductors",
        coupling === undefined ? "" : `coupling ${+coupling.toPrecision(3)}`,
      ];
    }
    return [
      e.model || KINDS[e.kind] || e.kind,
      KINDS[e.kind] === LINE
        ? [unit("z0", "Ω"), unit("td", "s")].filter(Boolean).join(" ")
        : SOURCE.test(e.kind)
          ? sourceText(e)[0]
          : "",
    ];
  }

  // ------------------------------------------------- the elements of a level

  const BIT = /^(.*)([[<])(\d+)[\]>]$/;
  // hspiceD writes the bit `d<0>` as `d_0`. Nothing tells that from a name which somebody has
  // chosen: `joinBits` finds out what is a bus
  const bitOf = (name) => BIT.exec(name) || /^(.*_)()(\d+)$/.exec(name);

  // `XPAD<0:199>`: what differs only in one number, as one, in the order of `texts`; `<0…199>`, if
  // some of the numbers are missing, or in another order. Undefined, if it differs in more.
  function vector(texts) {
    if (texts.every((t) => t === texts[0])) return texts[0];
    const parts = texts.map((t) => /^(.*?)(\d+)(\D*)$/.exec(t));
    if (!parts.every((p) => p && p[1] === parts[0][1] && p[3] === parts[0][3])) return undefined;
    const numbers = parts.map((p) => +p[2]);
    const first = numbers[0];
    const last = numbers[numbers.length - 1];
    const step = numbers[1] - first;
    const isRun = Math.abs(step) === 1 && numbers.every((n, k) => n === first + k * step);
    const ends = [Math.min(...numbers), Math.max(...numbers)];
    const range = (first > last ? ends.reverse() : ends).join(isRun ? ":" : "…");
    return /[<[]$/.test(parts[0][1])
      ? parts[0][1] + range + parts[0][3]
      : `${parts[0][1]}<${range}>${parts[0][3]}`;
  }

  // Whether a level writes its buses as `<7:0>`, or as `<0:7>`
  function isFalling({ ports, elements }) {
    let sum = 0;
    const follow = (names) =>
      names
        .map((name) => BIT.exec(name))
        .forEach((bit, k, all) => {
          if (bit && all[k - 1] && bit[1] === all[k - 1][1]) {
            sum += Math.sign(all[k - 1][3] - bit[3]);
          }
        });
    follow(ports.map((p) => p[0]));
    follow(elements.map((e) => e.name));
    for (const e of elements) if (e.cell) follow(e.pins.map((p) => p[0]));
    return sum > 0;
  }

  // The names that stand for several nets. One name is always the same nets, and never one that the
  // netlist itself has for another net: beside a bus `d<0:3>`, the nets `d0` ... `d3` get no name
  // together.
  class Buses {
    constructor(elements) {
      this.nets = new Map();
      this.written = new Set();
      for (const e of elements) {
        for (const [, net] of e.pins) {
          if (!this.nets.has(net)) {
            const bit = BIT.exec(net);
            this.nets.set(net, [net]);
            if (bit) this.written.add(bit[1]);
          }
        }
      }
    }
    take(name, nets) {
      const all = uniq(nets).sort();
      const known = this.nets.get(name);
      if (!known) this.nets.set(name, all);
      return !known || (known.length === all.length && known.every((net, k) => net === all[k]));
    }
    nameOf(nets) {
      const name = vector(nets);
      if (
        name === undefined ||
        (name !== nets[0] &&
          !BIT.test(nets[0]) &&
          this.written.has(name.slice(0, name.lastIndexOf("<"))))
      ) {
        return undefined;
      }
      return this.take(name, nets) ? name : undefined;
    }
  }

  // Instances of one cell are an array, `XI0<3>` as it is written, or ten and more like `XPAD12`,
  // if each of their pins is on one net or on a bus. So nothing gets lost: what has other wires
  // stays apart.
  function arrays(elements, isSupply, drawnAs, all, falls) {
    const groups = new Map();
    for (const e of elements) {
      const m = e.cell && /^(.*?)([<[]?)\d+[>\]]?$/.exec(e.name);
      const key = m ? [m[1], m[2] ? "<" : "", e.cell].join("\t") : e.name;
      if (!groups.has(key)) groups.set(key, []);
      groups.get(key).push(e);
    }
    return [...groups.values()].flatMap((g) => {
      const isWritten = /[>\]]$/.test(g[0].name);
      if (g.length < (isWritten ? 2 : g[0].pins.every(([, net]) => isSupply(net)) ? 3 : 10)) {
        return g;
      }
      const at = (e) => +/(\d+)\D*$/.exec(e.name)[1];
      const row = [...g].sort((a, b) => (falls ? at(b) - at(a) : at(a) - at(b)));
      const nets = g[0].pins.map((_, k) => all.nameOf(row.map((e) => (e.pins[k] || [])[1])));
      if (nets.includes(undefined)) return g;
      for (const e of g) drawnAs.set(e.name, g[0].name);
      return [
        {
          ...g[0],
          name: vector(row.map((e) => e.name)),
          first: g[0].name,
          count: g.length,
          mosfets: g[0].mosfets * g.length,
          pins: g[0].pins.map(([pin, , way], k) => [pin, nets[k], way]),
        },
      ];
    });
  }

  // `d[0]` ... `d[31]` on the nets `x[0]` ... `x[31]`, or `x[31]` ... `x[0]`, are one pin,
  // `d[0:31]`. `isBus` says of the nets of `d_0` ... `d_31` whether they are a bus, and `wayOf`
  // which pin of the cell a net is, if it is one
  function buses(pins, all, falls, wayOf, isBus) {
    const groups = new Map();
    for (const one of pins) {
      const p = bitOf(one[0]);
      const n = p && bitOf(one[1]);
      const key =
        p && n ? [p[1], p[2], n[1], n[2], one[2], wayOf(one[1])].join("\t") : one[0] + "\t";
      if (!groups.has(key)) groups.set(key, []);
      groups.get(key).push({ one, p, n, at: p && +p[3], to: n && +n[3] });
    }
    return [...groups.values()].flatMap((g) => {
      if (g.length === 1) return [g[0].one];
      const runs = [];
      for (const bit of g.sort((a, b) => a.at - b.at)) {
        // (each run without a gap)
        const run = runs[runs.length - 1];
        const last = run && run[run.length - 1];
        const step = run && bit.to - last.to;
        if (
          run &&
          bit.at === last.at + 1 &&
          Math.abs(step) === 1 &&
          (run.length === 1 || step === last.to - run[run.length - 2].to)
        ) {
          run.push(bit);
        } else runs.push([bit]);
      }
      const range = (m, from, to) =>
        `${m[1]}${m[2] || "<"}${from}:${to}${m[2] === "[" ? "]" : ">"}`;
      return runs.flatMap((run) => {
        const bits = run.map((bit) => bit.one);
        const [{ p, n }] = run;
        if (
          run.length === 1 ||
          (!(p[2] && n[2]) && (all.written.has(n[1]) || !isBus(bits.map((one) => one[1]))))
        ) {
          return bits;
        }
        if (falls) run.reverse();
        const [first, last] = [run[0], run[run.length - 1]];
        const net = range(first.n, first.to, last.to);
        return all.take(
          net,
          bits.map((one) => one[1]),
        )
          ? [[range(first.p, first.at, last.at), net, first.one[2]]]
          : bits;
      });
    });
  }

  // The pins of the blocks, their bits joined to buses. Without brackets around the numbers it is a
  // bus where a block has very many pins, and nobody could read them all, and then also at the
  // other blocks; or where 8 and more nets all go to the same places
  const MANY_PINS = 48;
  function joinBits(elements, ports, isSupply, all, falls) {
    const isBlock = (e) => e.cell && !isDevice(e);
    const wayOf = (net) => ports.get(net);
    const joined = new Set();
    const done = new Map();
    let places; // net → where it goes
    const placesOf = (net) => {
      if (!places) {
        const base = (name) => {
          const bit = bitOf(name);
          return bit ? bit[1] : name;
        };
        const add = (net, where) => places.set(net, (places.get(net) || "") + where + "\n");
        places = new Map();
        for (const e of elements) {
          for (const [pin, net] of e.pins) if (bitOf(net)) add(net, `${e.name}\t${base(pin)}`);
        }
        for (const [net] of ports) add(net, base(net));
      }
      return places.get(net);
    };
    for (const e of elements) {
      if (
        isBlock(e) &&
        e.pins.length > MANY_PINS &&
        e.pins.filter(([, net]) => !isSupply(net)).length > MANY_PINS
      ) {
        done.set(
          e,
          buses(e.pins, all, falls, wayOf, (nets) => {
            if (nets.length > 3) for (const net of nets) joined.add(net);
            return nets.length > 3;
          }),
        );
      }
    }
    const isBus = (nets) =>
      nets.length > 3 &&
      (nets.every((net) => joined.has(net)) ||
        (nets.length > 7 && nets.every((net) => placesOf(net) === placesOf(nets[0]))));
    return elements.map((e) =>
      isBlock(e) ? { ...e, pins: done.get(e) || buses(e.pins, all, falls, wayOf, isBus) } : e,
    );
  }

  // An X line can be a device of a PDK, `X1 d g s b nch_mac`: the engine tells these by their cells
  const PDK = {
    nmos: ["mosfet", "n"],
    pmos: ["mosfet", "p"],
    npn: ["bjt", "n"],
    pnp: ["bjt", "p"],
  };
  function asDevice(e) {
    if (!e.device) return e;
    const [kind, polarity] = PDK[e.device] || [e.device];
    return { ...e, kind, polarity, model: e.model || e.cell };
  }

  // An element with the polarity that its symbol shows. (The engine tells it, but for a bipolar
  // transistor whose model tells nothing)
  function withPolarity(element) {
    const e = asDevice(element);
    return (e.kind === "mosfet" || e.kind === "bjt") && !e.polarity ? { ...e, polarity: "n" } : e;
  }
  // `pmos`, `npn`, `resistor`, `block` ...: for what is said of it beside the drawing
  const TYPES = {
    "mosfet n": "nmos",
    "mosfet p": "pmos",
    "bjt n": "npn",
    "bjt p": "pnp",
    instance: "block",
  };
  const kindOf = (element) => {
    const e = withPolarity(element);
    return TYPES[e.kind] || TYPES[`${e.kind} ${e.polarity}`] || e.kind;
  };

  // The pins of these have only numbers in a netlist: `texts` are their names in the manual of
  // HSPICE
  function withTexts(e) {
    const isLine = e.kind === "t" && e.pins.length === 4;
    const isControlled = (e.kind === "e" || e.kind === "g") && e.pins.length > 2;
    if (isLine) return { ...e, texts: ["in", "refin", "out", "refout"] };
    if (!isControlled) return e;
    const pairs = e.pins.length / 2 - 1;
    const texts = e.pins.map(
      (_, k) => (k < 2 ? "n" : pairs > 1 ? "in" + (k >> 1) : "in") + "+−"[k & 1],
    );
    return { ...e, texts, pins: e.pins.map(([pin, net], k) => [pin, net, k < 2 ? "out" : "in"]) };
  }
  const textOf = (e, k) => (e.texts || {})[k] ?? e.pins[k][0];
  // `E1 out 0 in 0 1000`: measured from a supply, it has one input, as a transistor has. So it is
  // drawn like one.
  function asControlled(e, isSupply) {
    const [plus, minus, input, base, ...more] = e.pins;
    return (e.kind === "e" || e.kind === "g") &&
      base &&
      !more.length &&
      isSupply(base[1]) &&
      !isSupply(input[1])
      ? { ...e, isControlled: true, pins: [plus, input, minus, base] }
      : e;
  }

  const isThree = (e) =>
    (e.kind === "mosfet" || e.kind === "bjt" || e.isControlled) && e.pins.length > 2;
  const isDevice = (e) =>
    isThree(e) ||
    (/^(resistor|capacitor|inductor|diode)$/.test(e.kind) && e.pins.length > 1) ||
    (e.kind !== "instance" && e.pins.length === 2);
  // the nets of a device that the current flows between
  const endsOf = (e) => [e.pins[0][1], e.pins[isThree(e) ? 2 : 1][1]];
  const nameOf = (e) => e.first || e.name; // of its symbol: an array has that of its first element

  // Equal devices in parallel are drawn as one: `×4`
  function joined(elements, drawnAs) {
    const same = new Map();
    for (const e of elements) {
      const [a, b, ...more] = e.pins.map((p) => p[1]);
      const ends = !isDevice(e)
        ? [e.name]
        : e.kind === "mosfet" && isThree(e)
          ? [...[a, more[0]].sort(), b, ...more.slice(1)]
          : /^(resistor|capacitor|inductor)$/.test(e.kind)
            ? [...[a, b].sort(), ...more]
            : [a, b, ...more];
      // (of a transistor the size counts, not what its place in the layout does to it; of the
      // others everything, `segs` too)
      const size =
        e.kind === "mosfet"
          ? SIZE.map((name) => valueOf(e, name))
          : Object.entries({ ...e.params, ...e.given })
              .filter(([name]) => !TIMES.includes(name.toLowerCase()))
              .map((one) => one.join("="))
              .sort();
      const time = e.wave && [
        e.wave,
        ...e.values,
        ...(e.numbers > e.values.length ? [e.name] : []),
      ]; // (of a long one only the start is known)
      const key = [
        e.kind,
        ...ends,
        e.polarity,
        e.model || e.cell,
        ...size,
        time,
        e.form,
        e.controls,
      ].join("\t");
      if (!same.has(key)) same.set(key, []);
      same.get(key).push(e);
    }
    return [...same.values()].map((g) => {
      if (g.length === 1) return g[0];
      for (const e of g) drawnAs.set(nameOf(e), nameOf(g[0]));
      return {
        ...g[0],
        label: `${g[0].name} +${g.length - 1}`,
        times: g.reduce((sum, e) => sum + timesOf(e), 0),
      };
    });
  }

  // Which nets are supplies: "n" for a ground, "p" for a power, "" for none. A name is only a hint,
  // what counts is the use: the bulk of transistors and the supply pins of blocks are on a supply,
  // gates and inputs on a signal. Without such a name, a port is one if it is the source and the
  // bulk of several transistors (`vin` of a regulator), or of one if there is such a port for NMOS
  // and one for PMOS. And in a test bench it is what a voltage source gives to nothing but the
  // supply pins of blocks.
  function supplies(elements, ports) {
    const uses = new Map();
    const feet = { n: new Set(), p: new Set() };
    const use = (net) => {
      if (!uses.has(net)) {
        uses.set(net, {
          bulks: 0,
          feeds: 0,
          gates: 0,
          ins: 0,
          outs: 0,
          feet: { n: 0, p: 0 },
          drains: { n: 0, p: 0 },
          sources: { n: 0, p: 0 },
        });
      }
      return uses.get(net);
    };
    for (const e of elements) {
      if (e.kind === "mosfet") {
        const [d, g, s, b] = e.pins.map((pin) => pin[1]);
        use(g).gates++;
        use(d).drains[e.polarity]++;
        use(s).sources[e.polarity]++;
        if (b === undefined) continue;
        use(b).bulks++;
        if (s === b || d === b) {
          use(b).feet[e.polarity]++;
          feet[e.polarity].add(b);
        }
      } else if (e.kind === "vsource" && e.pins.length > 1) {
        const [plus, minus] = e.pins.map((pin) => pin[1]);
        if (NAMES.n.isPlain.test(minus)) {
          use(plus).held = (e.range ? e.range[1] : valueOf(e, "dc")) <= 0 ? "n" : "p";
        } else if (NAMES.n.isPlain.test(plus)) use(minus).held = "n";
      } else if (!isDevice(e)) {
        for (const [, net, way] of e.pins) {
          if (way === "supply") use(net).feeds++;
          if (way === "in") use(net).ins++;
          if (way === "out") use(net).outs++;
        }
      }
    }
    const isPort = (net) => ports.get(net) === "supply";
    const isCmos = [...feet.n].some(isPort) && [...feet.p].some(isPort);
    const tell = (net) => {
      const u = use(net);
      const isFed = u.bulks + u.feeds > 0;
      const isDriven = u.outs > 0 || ports.get(net) === "out" || (u.drains.n > 0 && u.drains.p > 0);
      for (const type of ["n", "p"]) {
        const { isPlain, starts, holds } = NAMES[type];
        const isOther = NAMES[type === "n" ? "p" : "n"].holds.test(net);
        if (isPlain.test(net)) return type;
        if (
          starts.test(net) &&
          (isFed
            ? !u.outs || u.feeds > 4
            : ports.has(net) && !isDriven && !SIGNAL.test(net) && (!u.gates || u.sources[type]))
        ) {
          return type;
        }
        if (holds.test(net) && !isOther && isFed && !isDriven && !u.gates && !u.ins) return type;
      }
      if (u.held && u.feeds && !u.ins && !u.outs && !u.gates && !ports.has(net)) return u.held;
      return ["n", "p"].find((type) => isPort(net) && u.feet[type] > (isCmos ? 0 : 1)) || "";
    };
    const known = new Map();
    return (net) => {
      if (!known.has(net)) known.set(net, tell(net));
      return known.get(net);
    };
  }

  // A block takes its current from there. `rail`: which supply a net is
  const isFeed = (rail, net, way) => rail(net) === "p" || (way === "supply" && rail(net) !== "n");
  // The same of a drawing. (A block can also use a global net that is at no pin of the level: the
  // name tells what that is)
  const suppliesOf =
    ({ rails }) =>
    (net) =>
      rails.get(net) || ["n", "p"].find((type) => NAMES[type].isPlain.test(net)) || "";
  const portsOf = (level) => new Map(level.ports.map(([name, , way]) => [name, way]));
  // The supplies of a level, for a drawing that was not made here: a Map as in `rails`
  function railsOf(level) {
    const all = level.elements.map((e) => withTexts(withPolarity(e)));
    const tell = supplies(all, portsOf(level));
    return new Map(
      uniq([
        ...level.ports.map(([name]) => name),
        ...all.flatMap((e) => e.pins.map((pin) => pin[1])),
      ])
        .map((net) => [net, tell(net)])
        .filter(([, type]) => type),
    );
  }

  // The level as if it had only these of its elements, to draw them alone. `nets` are those on
  // them, as the engine tells them (its question `around`). A net that leads to other elements gets
  // a pin, `open` has their names. Each pin points as these elements need it, also one of the cell:
  // what only drives them is an input. What a supply is, the whole level tells (`rails`), if it is
  // there, and how each element stands (`stands`): so a part looks as it does in the drawing of the
  // whole
  function onlyOf(level, names, nets) {
    const chosen = new Set(names);
    const elements = level.elements.filter((e) => chosen.has(e.name));
    const above = new Map(level.ports.map((port) => [port[0], port]));
    const isWhole = level.count === level.elements.length;
    const tell = isWhole
      ? supplies(
          level.elements.map((e) => withTexts(withPolarity(e))),
          portsOf(level),
        )
      : () => undefined;
    const isOpen = ({ net, others }) => others > 0 && !above.has(net) && !tell(net);
    const ports = nets
      .filter((one) => above.has(one.net) || isOpen(one))
      .map(({ net, way }) => {
        const [, whole, own] = above.get(net) || [net, "", ""];
        return [net, whole, way === "in" || way === "out" ? way : own || way];
      });
    const all = isWhole && level.elements.length <= MOST ? standsOf(level) : undefined;
    return {
      ...level,
      elements,
      count: elements.length,
      ports,
      open: nets.filter(isOpen).map(({ net }) => net),
      rails: isWhole ? nets.map(({ net }) => [net, tell(net)]) : undefined,
      stands:
        all && elements.filter((e) => all.has(e.name)).map((e) => [e.name, ...all.get(e.name)]),
    };
  }
  // Some elements of a level, each as it is drawn when it stands alone: `[its name, one of the
  // parts of a drawing (toDrawing), its buses]`. For a drawing that was not made here, and that has
  // a place for it, but no symbol
  function symbolsOf(level, names) {
    const wanted = new Set(names);
    const rails = [...railsOf(level)];
    const state = { flip: false, turn: false };
    return level.elements
      .filter(({ name }) => wanted.has(name))
      .map((element) => {
        const ctx = prepare({ ...level, elements: [element], count: 1, ports: [], rails }, false);
        const parts = toParts(ctx.elements.filter(isDevice), ctx);
        const others = ctx.elements.filter((e) => !isDevice(e));
        orient(parts, others, ctx);
        const [one] = [...parts, ...toBlocks(others, parts, ctx)];
        const p = Object.assign(one, state);
        // (the signs of supplies are no part of it)
        const shape = geometry(p, Object.assign(Object.create(ctx), { isSupply: () => false }));
        return [
          element.name,
          toDrawing({
            width: 0,
            height: 0,
            nets: [],
            flags: [],
            ctx,
            parts: [{ p, x: 0, y: 0, shape, state }],
          }).parts[0],
          [...ctx.buses],
        ];
      });
  }
  // How the devices of a level stand: `[dir, isUp]` by their names, `isUp` if the first end is the
  // upper or the left one
  const standing = new WeakMap();
  function standsOf(level) {
    if (standing.has(level)) return standing.get(level);
    const ctx = prepare(level, false);
    const parts = toParts(ctx.elements.filter(isDevice), ctx);
    const byName = new Map(parts.map((p) => [p.name, p]));
    const all = new Map();
    orient(
      parts,
      ctx.elements.filter((e) => !isDevice(e)),
      ctx,
    );
    for (const one of level.elements) {
      const e = withPolarity(one);
      const p = byName.get(ctx.drawnAs.get(e.name) || e.name);
      if (!p) continue;
      // (equal ones in parallel can have their drain and source the other way round; those of an
      // array are on other nets)
      const k = endsOf(e).indexOf(p.a);
      all.set(e.name, [p.dir, k < 0 ? p.a === p.ends[0] : k === 0]);
    }
    standing.set(level, all);
    return all;
  }

  // The elements as they are drawn, and what is known about their nets
  function prepare(level, hasPoint) {
    const drawnAs = new Map(); // an element that is drawn as part of another one → that one
    const mos = level.elements.map((e) => withTexts(withPolarity(e)));
    const ports = portsOf(level);
    const rails = new Map();
    const known = new Map(level.rails);
    const own = supplies(mos, ports);
    const tell = (net) => known.get(net) ?? own(net);
    const rail = (net) => (rails.has(net) ? rails.get(net) : tell(net));
    const isSupply = (net) => rail(net) !== "";
    const all = new Buses(mos);
    const falls = isFalling(level);
    const elements = joinBits(
      joined(arrays(mos, isSupply, drawnAs, all, falls), drawnAs),
      ports,
      isSupply,
      all,
      falls,
    ).map((e) => asControlled(e, isSupply));
    // (an array can be drawn as part of another one)
    for (const [name, as] of drawnAs) drawnAs.set(name, drawnAs.get(as) || as);
    for (const [name, nets] of all.nets) {
      if (nets.length > 1) {
        // a bus is what its bits are: a supply, a pin of the cell
        const same = (what) => {
          const [one, ...more] = uniq(nets.map(what));
          return more.length ? "" : one;
        };
        rails.set(name, same(tell));
        if (nets.every((net) => ports.has(net))) {
          ports.set(
            name,
            same((net) => ports.get(net)),
          );
        }
      }
    }
    // The only ground needs no name at its symbol; beside `vss`, the net `0` is another one
    const grounds = uniq(elements.flatMap((e) => e.pins.map((pin) => pin[1]))).filter(
      (net) => /^(0|v?gnd|vss)!?$/i.test(net) && rail(net) === "n",
    );
    const several = new Map([...all.nets].filter(([, nets]) => nets.length > 1));
    // the name of a bus → its nets in the netlist
    const isOn = new Set(elements.flatMap((e) => e.pins.map((pin) => pin[1])));
    const bits = new Set(
      [...several].filter(([name]) => isOn.has(name)).flatMap(([, nets]) => nets),
    ); // (those of the buses that are drawn)
    const lifted = hasPoint ? liftedOf(level.volts) : [];
    const isPower = (net) => rail(net) === "p";
    const isGround = (net) => rail(net) === "n";
    const isBare = (net) => grounds.length === 1 && net === grounds[0] && !lifted.includes(net);
    return {
      elements,
      ports,
      drawnAs,
      buses: several,
      bits,
      isPower,
      isGround,
      isSupply,
      rail,
      isBare,
      named: new Set(),
      cut: new Set(),
      notes: [],
      hasPoint,
      isFed: (level.globals || []).some(isPower),
      open: new Set(level.open),
      isPart: level.open !== undefined,
      stands: new Map((level.stands || []).map(([name, ...how]) => [name, how])),
    };
  }

  // ------------------------------------------- 1. the direction of each device

  // The substrate of a bipolar transistor or a resistor is only named where it is not on the one
  // ground of this sheet
  function substrateOf(elements, { isGround }) {
    const drawn = new Set();
    for (const e of elements) {
      e.pins.forEach(([, net], k) => {
        if ((k < 3 || !isDevice(e)) && isGround(net)) drawn.add(net);
      });
    }
    return drawn.size === 1 ? [...drawn][0] : undefined;
  }

  // `value`: the text whose room is kept for the one of the operating point, below the others
  const withValue = (part, { hasPoint }, value) =>
    hasPoint && value ? Object.assign(part, { value, lines: part.lines.filter(Boolean) }) : part;
  const roomOf = (p) => (p.value ? [...p.lines, p.value] : p.lines);

  // Devices get `ends` (the nets that the current flows between) and `gate`, and a MOS transistor
  // its `body`, if the netlist has it
  function toParts(elements, ctx) {
    const ground = substrateOf(elements, ctx);
    return elements.map((e) => {
      const nets = e.pins.map((p) => p[1]);
      const three = isThree(e);
      const part = {
        e,
        name: nameOf(e),
        kind: e.kind,
        polarity: e.polarity,
        ends: endsOf(e),
        gate: three ? nets[1] : undefined,
      };
      part.size = [
        ...[...SIZE, "r", "c", "gain"].map((name) => valueOf(e, name)),
        timesOf(e),
      ].join();
      part.lines = [e.label || e.name, ...(SOURCE.test(e.kind) ? sourceText(e) : [sizeOf(e)])];
      const [bulk, ...rest] = nets.slice(three ? 3 : 2);
      // (the wells around a transistor are on supplies)
      const more = three ? rest.filter((net) => !ctx.isSupply(net)) : rest;
      if (e.kind === "mosfet" && three) {
        part.body = bulk;
        if (more.length) part.lines.push("well " + more.join(" "));
      } else if (more.length || (bulk !== undefined && bulk !== ground)) {
        if (!e.isControlled) part.lines.push("bulk " + [bulk, ...more].join(" "));
        else if (bulk !== "0") part.lines.push(`v(${part.gate},${bulk})`);
      }
      return withValue(
        part,
        ctx,
        HAS_CURRENT.test(e.kind) || (e.kind === "isource" && valueOf(e, "dc") === undefined)
          ? e.kind === "mosfet" || e.kind === "bjt"
            ? AT_MOS
            : CURRENT
          : "",
      );
    });
  }

  // A block: what comes in on the left, what goes out on the right. Its supplies are a text.
  const OUTPUT = /out|^[oqyz]n?\d*$/i; // the name of a pin whose direction is not known
  const shortCount = (n) =>
    n >= 1e6
      ? (n / 1e6).toFixed(1) + "M"
      : n >= 1e4
        ? Math.round(n / 1e3) + "k"
        : n.toLocaleString("en-US");
  function toBlocks(elements, parts, ctx) {
    const { ports, isSupply, rail, like } = ctx;
    // (a net that feeds the supply pins of some blocks is drawn as a wire, if something here drives
    // or reads it)
    const drives = new Set();
    const reads = new Set();
    const feeds = new Map();
    const given = new Set();
    for (const [net, way] of ports) {
      if (way === "in") drives.add(net);
      if (way === "out") reads.add(net);
    }
    for (const p of parts) {
      if (p.gate !== undefined) {
        reads.add(p.gate);
        if (p.dir === "v") for (const net of p.ends) drives.add(net);
      }
    }
    for (const p of parts) {
      if (p.dir === "v" && p.gate === undefined && SOURCE.test(p.kind)) {
        for (const net of p.ends) given.add(net);
      }
    }
    for (const e of elements) {
      for (const [, net, way] of e.pins) {
        if (way === "out") drives.add(net);
        if (way === "in") reads.add(net);
        if (way === "supply") feeds.set(net, (feeds.get(net) || 0) + 1);
      }
    }
    const blocks = elements.map((e) => {
      const west = [];
      const east = [];
      const rails = [];
      const { pins: known = new Map() } = (like && like.parts.get(nameOf(e))) || {};
      e.pins.forEach(([pin, net, way], at) => {
        const isRail =
          isSupply(net) ||
          (way === "supply" && (feeds.get(net) > 4 || !(drives.has(net) || reads.has(net))));
        const text = textOf(e, at);
        if (isRail) {
          return rails.push(text.toLowerCase() === net.toLowerCase() ? text : `${text}=${net}`);
        }
        const isFree = way !== "in" && way !== "out" && way !== "supply";
        const driven = drives.has(net);
        const read = reads.has(net);
        // (a source is there: so it is an input)
        const isGiven = isFree && given.has(net) && !OUTPUT.test(text);
        const isEast =
          way === "out" ||
          (isFree &&
            (known.has(pin)
              ? known.get(pin).isEast
              : !isGiven &&
                (driven === read ? OUTPUT.test(text) || west.length > east.length : read)));
        (isEast ? east : west).push({
          pin,
          text,
          net,
          way: isGiven ? "in" : isFree ? "" : way === "supply" ? "in" : way,
          isFree,
          at,
        });
      });
      const p = { e, name: nameOf(e), kind: "block", dir: "x", west, east, rails: [] };
      p.lines = [
        e.name,
        ...(e.cell || e.kind === "instance"
          ? [
              (e.cell || e.model || "?") + (e.count ? " ×" + e.count : ""),
              e.mosfets ? shortCount(e.mosfets) + " MOS" : "",
            ]
          : boxText(e)),
      ].filter(Boolean);
      withValue(
        p,
        ctx,
        e.cell
          ? ctx.isFed || e.pins.some(([, net, way]) => isFeed(rail, net, way))
            ? OF_BLOCK
            : ""
          : HAS_CURRENT.test(e.kind)
            ? CURRENT
            : "",
      );
      const longest = (list) => Math.max(0, ...list.map((q) => style.measure(q.text, 11)));
      const inner = Math.max(
        76,
        style.measure(p.lines[0], 11.6) + 20,
        ...roomOf(p)
          .slice(1)
          .map((text) => style.measure(text, 10) + 20),
        longest(west) + longest(east) + 34,
      );
      for (const text of rails) {
        const last = p.rails.length - 1;
        if (
          last >= 0 &&
          style.measure(p.rails[last] + "  " + text, 9) + 14 <= Math.max(inner, 160)
        ) {
          p.rails[last] += "  " + text;
        } else p.rails.push(text);
      }
      p.width =
        2 * Math.ceil(Math.max(inner, ...p.rails.map((text) => style.measure(text, 9) + 14)) / 20);
      p.head = 3 + roomOf(p).length;
      const n = Math.max(west.length, east.length);
      p.height = p.head + (n ? 2 * n - 1 : -1) + Math.ceil(p.rails.length * 1.1);
      p.span = 1 + Math.max(0, Math.ceil((p.height - 12) / 14));
      for (const list of known.size ? [west, east] : []) {
        byHeight(list, ({ pin }) => (known.get(pin) || {}).y);
      }
      spread(p);
      return p;
    });
    // (those of one cell are equally wide, though their names are not)
    const cells = new Map();
    for (const p of blocks) {
      if (p.e.cell) {
        if (!cells.has(p.e.cell)) cells.set(p.e.cell, []);
        cells.get(p.e.cell).push(p);
      }
    }
    for (const all of cells.values()) {
      for (const list of alike(all, (p) => [p.width * G])) {
        const most = Math.max(...list.map((p) => p.width));
        for (const p of list) p.width = most;
      }
    }
    return blocks;
  }
  // Pins in the order of their heights; one without keeps its place after the one before it
  function byHeight(list, heightOf) {
    let last = -1;
    const keys = new Map(list.map((q) => [q, (last = heightOf(q) ?? last + 0.001)]));
    list.sort((a, b) => keys.get(a) - keys.get(b));
  }
  const spread = (p) => {
    for (const list of [p.west, p.east]) {
      list.forEach((q, k) => {
        q.y = p.head + 2 * k;
        q.isEast = list === p.east;
      });
    }
  };

  // `isPart`: the elements are only some of their level, `open` are the nets that lead to the
  // others. How these ones stand in the whole level is in `stands`, if it is known
  function orient(parts, blocks, { isPower, isGround, isSupply, ports, open, isPart, stands }) {
    const isPort = (net) => ports.has(net);
    const isOwn = (net) => isPort(net) && !open.has(net);
    const pins = new Map(); // net → how many pins are on it
    for (const p of parts) {
      for (const net of [...p.ends, p.gate]) pins.set(net, (pins.get(net) || 0) + 1);
    }
    const outputs = new Set(); // of the blocks
    for (const e of blocks) {
      for (const [, net, way] of e.pins) {
        pins.set(net, (pins.get(net) || 0) + 1);
        if (way === "out") outputs.add(net);
      }
    }
    const conducts = (p) => !/^(capacitor|isource|[fg])$/.test(p.kind);
    const on = new Map(); // net → what carries current from it: [part, net at its other end]
    for (const p of parts) {
      if (conducts(p) && p.ends[0] !== p.ends[1]) {
        for (const k of [0, 1]) {
          const net = p.ends[k];
          if (isSupply(net)) continue;
          if (!on.has(net)) on.set(net, []);
          on.get(net).push([p, p.ends[1 - k]]);
        }
      }
    }

    // How far each net is from a rail over what `carries` its current
    const passing = new Set();
    const distance = (isRail, carries) => {
      const far = new Map();
      let now = [...on.keys()].filter((net) =>
        on.get(net).some(([p, other]) => isRail(other) && carries(p)),
      );
      for (let k = 1; now.length; k++) {
        for (const net of now) far.set(net, k);
        now = uniq(
          now.flatMap((net) =>
            on
              .get(net)
              .filter(([p]) => carries(p) && !passing.has(p))
              .map(([, other]) => other),
          ),
        ).filter((net) => on.has(net) && !far.has(net));
      }
      return far;
    };
    // And its voltage, when every device is the same resistor
    const down = distance(isGround, () => true);
    const up = distance(isPower, () => true);
    const volt = new Map();
    for (const net of on.keys()) {
      const d = down.get(net);
      const u = up.get(net);
      if (d !== undefined || u !== undefined) {
        volt.set(net, d === undefined ? 1 - u / 100 : u === undefined ? d / 100 : d / (d + u));
      }
    }
    const both = [...on.keys()].filter((net) => down.has(net) && up.has(net));
    for (let k = 0; k < 60; k++) {
      for (const net of both) {
        const list = on.get(net);
        let sum = 0;
        let weight = 0;
        for (const [, other] of list) {
          sum += isPower(other) ? 1 : isSupply(other) ? 0 : volt.get(other);
          weight++;
        }
        if (list.length === 1 && list[0][0].gate !== undefined) {
          sum += list[0][0].polarity === "p" ? 0 : 0.3;
          weight += 0.3;
        } // an open drain
        volt.set(net, sum / weight);
      }
    }

    const key = (p) => [...p.ends].sort().join("\t");
    const across = new Map();
    for (const p of parts) {
      if (p.kind === "mosfet") {
        if (!across.has(key(p))) across.set(key(p), []);
        across.get(key(p)).push(p);
      }
    }
    // Driven by an N and a P with one gate: the output of a gate
    const isDriven = (net, but) => {
      if (outputs.has(net)) return true;
      const list = (on.get(net) || []).filter(
        ([p]) => p.kind === "mosfet" && !but.includes(p) && !passing.has(p),
      );
      return list.some(
        ([n, a]) =>
          n.polarity !== "p" &&
          list.some(([p, b]) => p.polarity === "p" && p.gate === n.gate && a !== b),
      );
    };
    const hasOther = (net, but) => (on.get(net) || []).some(([p]) => !but.includes(p));
    // Upright, the end of a transistor that is nearer to its own rail; undefined: a switch between
    // two signals
    let far;
    const nearEnd = (p) => {
      const [x, y] = p.ends;
      for (const net of p.ends) if (p.polarity === "p" ? isPower(net) : isGround(net)) return net;
      if (isSupply(x) || isSupply(y)) return isSupply(x) ? y : x;
      if (parts.length === 1) return y;
      const same = across.get(key(p));
      if (
        same.some((q) => q.polarity !== p.polarity) &&
        (isDriven(x, same) || isDriven(y, same) || !hasOther(x, same) || !hasOther(y, same))
      ) {
        return undefined;
      }
      const [a, b] = p.ends.map((net) => far[p.polarity === "p" ? 1 : 0].get(net) ?? 99);
      const [u, v] = p.ends.map((net) => volt.get(net) ?? 0);
      // (where a part has no supply, nothing says that it is a switch)
      if (a === b && Math.abs(u - v) < 0.004) return isPart && a > 98 ? y : undefined;
      const near = a !== b ? (a < b ? x : y) : u < v === (p.polarity !== "p") ? x : y;
      if (isDriven(near, same)) return undefined;
      const isPair = parts.some(
        (q) =>
          q !== p && q.kind === "mosfet" && q.ends[1] === y && q.size === p.size && q.ends[0] !== x,
      );
      return isOwn(x) && isOwn(y) && !isPair ? undefined : near;
    };
    for (let k = 0; k < 4; k++) {
      // without the switches, other transistors can be switches too
      const was = passing.size;
      far = [
        distance(isGround, (p) => p.kind !== "mosfet" || p.polarity !== "p"),
        distance(isPower, (p) => p.kind !== "mosfet" || p.polarity === "p"),
      ];
      for (const p of parts) {
        if (p.kind === "mosfet" && !passing.has(p) && nearEnd(p) === undefined) passing.add(p);
      }
      if (passing.size === was) break;
    }
    const passes = (p) => {
      if (p.kind === "mosfet") return passing.has(p);
      if (p.ends.some(isSupply) || p.gate !== undefined) return false;
      const [x, y] = p.ends;
      return (
        p.kind === "capacitor" ||
        !volt.has(x) ||
        !volt.has(y) ||
        Math.abs(volt.get(x) - volt.get(y)) < 0.004
      );
    };

    // Two-terminal devices in series are one, from its first net to its last one
    const done = new Set();
    const twos = parts.filter((p) => p.gate === undefined);
    const inner = (net) =>
      !isSupply(net) &&
      !isPort(net) &&
      pins.get(net) === 2 &&
      twos.filter((p) => p.ends.includes(net)).length === 2;
    for (const p of twos) {
      if (done.has(p)) continue;
      const chain = [p];
      const ends = [...p.ends];
      done.add(p);
      for (const k of [0, 1]) {
        for (
          let next;
          inner(ends[k]) && (next = twos.find((q) => !done.has(q) && q.ends.includes(ends[k])));
        ) {
          done.add(next);
          if (k) chain.push(next);
          else chain.unshift(next);
          ends[k] = next.ends[0] === ends[k] ? next.ends[1] : next.ends[0];
        }
      }
      const flat = !ends.some(isSupply) && (chain.some((q) => !conducts(q)) || chain.some(passes));
      const height = (net) => (isPower(net) ? 2 : isSupply(net) ? -1 : (volt.get(net) ?? 0.5));
      const turn = (list, from, isDown) => {
        for (const q of list) {
          const to = q.ends[0] === from ? q.ends[1] : q.ends[0];
          q.dir = flat ? "h" : "v";
          [q.a, q.b] = flat || isDown ? [from, to] : [to, from];
          q.first = q.a === q.ends[0] ? "a" : "b";
          from = to;
        }
        return from;
      };
      if (chain.length < 2 || ends[0] !== ends[1] || !isSupply(ends[0])) {
        turn(chain, ends[0], height(ends[0]) >= height(ends[1]));
        continue;
      }
      // `V1 a 0` and `R1 a 0`: both stand on the ground, side by side, and not one on the other
      const source = chain.findIndex((q) => SOURCE.test(q.kind));
      const last = chain.length - 1;
      const isHigh = isPower(ends[0]);
      const cut = source < 0 ? (last + 1) >> 1 : source === last ? source : source + 1;
      turn(chain.slice(cut), turn(chain.slice(0, cut), ends[0], isHigh), !isHigh);
    }
    for (const p of parts) {
      if (p.gate !== undefined) {
        const [x, y] = p.ends; // drain and source, or collector and emitter
        p.dir = passes(p) ? "h" : "v";
        const height = (net) => (isPower(net) ? 2 : isSupply(net) ? -1 : (volt.get(net) ?? 0.5));
        let isUp = p.polarity !== "p"; // the first end is the upper one
        if (p.kind !== "mosfet") isUp = height(x) > height(y) || (height(x) === height(y) && isUp);
        else if (p.dir === "v" && x !== y) isUp = (nearEnd(p) === y) === (p.polarity !== "p");
        [p.a, p.b] = isUp || p.dir === "h" ? [x, y] : [y, x];
        p.sourceAt = isUp || p.dir === "h" ? "b" : "a";
      }
    }
    for (const p of parts) {
      const [dir, isUp] = stands.get(p.name) || [];
      if (dir === undefined) continue;
      p.dir = dir;
      [p.a, p.b] = isUp ? p.ends : [p.ends[1], p.ends[0]];
      if (p.gate === undefined) p.first = isUp ? "a" : "b";
      else p.sourceAt = isUp ? "b" : "a";
    }
  }

  // ------------------------------------------------------ 2. rows and columns

  const union = () => {
    const root = new Map();
    const find = (x) => {
      if (!root.has(x)) root.set(x, x);
      while (root.get(x) !== x) x = root.get(x);
      return x;
    };
    return { find, join: (a, b) => root.set(find(a), find(b)) };
  };
  const eachPin = (p, use) => {
    if (p.dir === "x") {
      return [p.west, p.east].forEach((list) => list.forEach((q) => use(q.net, p, q)));
    }
    use(p.a, p, "a");
    use(p.b, p, "b");
    if (p.gate !== undefined) use(p.gate, p, "g");
  };
  // What a pin does with the signal of its net: 1 drives it, -1 reads it, 0 is not known
  const roleOf = (p, pin) =>
    p.dir === "x"
      ? (pin.way === "out") - (pin.way === "in")
      : pin === "g"
        ? -1
        : p.dir === "h"
          ? p.from
            ? pin === p.from
              ? -1
              : 1
            : 0
          : p.gate === undefined
            ? +(p.drives || []).includes(p[pin])
            : 1;

  // What stands on one net is a group; what lies between the same two nets is one too, and so is a
  // block. A net that `isApart` (a supply, or one that is only shown by its name) joins nothing.
  function toGroups(parts, { isPower, isGround, isApart }) {
    const u = union();
    parts.forEach((p, k) => {
      if (p.dir === "x") return u.find(k);
      if (p.dir === "h") return u.join("h " + [p.a, p.b].sort().join("\t"), k);
      for (const net of [p.a, p.b]) if (!isApart(net)) u.join("n " + net, k);
    });
    const groups = new Map();
    parts.forEach((p, k) => {
      const r = u.find(k);
      if (!groups.has(r)) groups.set(r, { parts: [], version: 0 });
      groups.get(r).parts.push(p);
    });
    for (const g of groups.values()) {
      const { parts } = g;
      for (const p of parts) p.group = g;
      g.line = Math.min(...parts.map((p) => p.e.line || 0));
      g.lies = parts[0].dir === "h";
      g.isBlock = parts[0].dir === "x";
      if (g.isBlock) {
        Object.assign(parts[0], { top: 0, low: parts[0].span - 1, isUpper: true });
        g.tall = parts[0].span;
        continue;
      }
      if (g.lies) {
        parts.sort((p, q) => (q.polarity === "p") - (p.polarity === "p"));
        parts.forEach((p, k) => {
          if (p.a !== parts[0].a) {
            [p.a, p.b] = [p.b, p.a];
            for (const at of ["sourceAt", "first"]) if (p[at]) p[at] = p[at] === "a" ? "b" : "a";
          }
          Object.assign(p, {
            top: k,
            low: parts.length - 1 - k,
            isUpper: true,
            flip: k > 0 && k === parts.length - 1,
          });
        });
        g.tall = parts.length;
        continue;
      }
      const above = new Map();
      const below = new Map();
      const add = (map, net, p) => {
        if (isApart(net)) return;
        if (!map.has(net)) map.set(net, []);
        map.get(net).push(p);
      };
      for (const p of parts) {
        p.top = p.low = undefined;
        add(above, p.b, p);
        add(below, p.a, p);
      }
      const depth = (p, map, side, name, busy) => {
        if (p[name] !== undefined) return p[name];
        if (busy.has(p)) return 0;
        busy.add(p);
        const next = (!isApart(p[side]) && map.get(p[side])) || [];
        return (p[name] = Math.max(0, ...next.map((q) => depth(q, map, side, name, busy) + 1)));
      };
      for (const p of parts) {
        depth(p, above, "a", "top", new Set());
        depth(p, below, "b", "low", new Set());
      }
      for (const p of parts) {
        p.isUpper =
          p.kind === "mosfet"
            ? p.polarity === "p" && !(isGround(p.b) && p.top > 0)
            : isPower(p.a) || (!isGround(p.b) && p.top < p.low);
      }
      g.tall = 1 + Math.max(...parts.map((p) => p.top + p.low));
      Object.assign(g, { above, below });
    }
    return [...groups.values()];
  }

  // Which end of a switch or of a coupling device a signal comes from: that which something else
  // drives, else the other one than that which something reads. A block can be a switch as well.
  // A source drives the net that it stands on, if nothing else does: so it is on the left.
  function followSignals(parts, { ports, isApart }) {
    const passers = [];
    const driven = new Set();
    const read = new Set();
    for (const p of parts) p.drives = undefined;
    for (const [net, way] of ports) {
      if (way === "in") driven.add(net);
      if (way === "out") read.add(net);
    }
    for (const p of parts) {
      if (p.dir === "h") {
        passers.push({
          ends: [
            [p.a, "a"],
            [p.b, "b"],
          ],
          set: (end, isIn) => (p.from = isIn === (end === "a") ? "a" : "b"),
          clear: () => (p.from = undefined),
        });
      }
      if (p.dir !== "x") continue;
      const free = [...p.west, ...p.east].filter((q) => q.isFree && !isApart(q.net));
      if (free.length > 1) {
        passers.push({
          ends: free.map((q) => [q.net, q]),
          set: (q, isIn) => (q.way = isIn ? "in" : "out"),
          clear: () => free.forEach((q) => (q.way = "")),
        });
      }
    }
    for (const one of passers) one.clear();
    for (const p of parts) {
      eachPin(p, (net, q, pin) => {
        const role = isApart(net) ? 0 : roleOf(q, pin);
        if (role > 0) driven.add(net);
        if (role < 0) read.add(net);
      });
    }
    for (const p of parts) {
      if (p.dir === "v" && p.gate === undefined && SOURCE.test(p.kind)) {
        p.drives = [p.a, p.b].filter((net) => !isApart(net) && !driven.has(net));
      }
    }
    for (const p of parts) for (const net of p.drives || []) driven.add(net);
    let rest = passers;
    for (const known of [driven, read]) {
      for (let more = true; more;) {
        const next = rest.filter(
          ({ ends }) =>
            ends.some(([net]) => known.has(net)) && ends.some(([net]) => !known.has(net)),
        );
        for (const one of next) {
          for (const [net, end] of one.ends) one.set(end, known.has(net) === (known === driven));
        }
        for (const one of next) for (const [net] of one.ends) known.add(net);
        rest = rest.filter((one) => !next.includes(one));
        more = next.length > 0;
      }
    }
  }

  // The height of a pin, in rows: a device in row r is from r to r + 1
  const PITCH = 14; // from one row to the next, about
  const heightOf = (p, pin) =>
    p.dir === "x"
      ? p.row + p.span / 2 + (pin.y - p.height / 2) / PITCH
      : p.dir === "h"
        ? p.row + (pin !== "g" ? (p.gate === undefined ? 0.5 : p.flip ? 0.2 : 0.8) : p.flip ? 1 : 0)
        : pin === "a"
          ? p.row
          : pin === "b"
            ? p.row + 1
            : p.row + 0.5;

  // Every group moves up or down, and apart between its PMOS and its NMOS, to where its nets need
  // the least height
  function toRows(groups, isApart) {
    const rows = Math.max(...groups.map((g) => g.tall));
    const nets = new Map();
    for (const g of groups) {
      for (const p of g.parts) {
        eachPin(p, (net, part, pin) => {
          if (isApart(net)) return;
          if (!nets.has(net)) nets.set(net, []);
          nets.get(net).push([part, pin]);
        });
      }
    }
    const set = (g, high, low) => {
      for (const p of g.parts) p.row = p.isUpper ? high + p.top : rows - 1 - low - p.low;
    };
    const upsideDown = (g) => {
      // how many rows something is below what it stands on
      let sum = 0;
      if (g.above) {
        for (const [net, over] of g.above) {
          if (g.below.has(net)) {
            let low = 0;
            let high = Infinity;
            for (const p of over) if (p.row > low) low = p.row;
            for (const p of g.below.get(net)) if (p.row < high) high = p.row;
            if (low >= high) sum += low - high + 1;
          }
        }
      }
      return sum;
    };
    const costOf = (list) => {
      let sum = 0;
      for (const all of list) {
        let min = Infinity;
        let max = -Infinity;
        for (const [p, pin] of all) {
          const y = heightOf(p, pin);
          if (y < min) min = y;
          if (y > max) max = y;
        }
        sum += (max - min) * (all.length > 8 ? 0.2 : 1);
      }
      return sum;
    };
    // Logic keeps together, with its outputs on one line; analog stages reach for the rails
    const main = [...groups]
      .sort((a, b) => b.tall - a.tall || b.parts.length - a.parts.length)
      .find(
        (g) =>
          !g.lies &&
          !g.isBlock &&
          g.parts.some((p) => p.isUpper) &&
          g.parts.some((p) => !p.isUpper),
      );
    const line = main
      ? Math.max(...main.parts.filter((p) => p.isUpper).map((p) => p.top)) + 1
      : Math.floor(rows / 2);
    for (const g of groups) {
      set(g, 0, rows - g.tall);
      const own = new Set();
      for (const p of g.parts) {
        eachPin(p, (net) => {
          if (nets.has(net) && nets.get(net).length > 1) own.add(net);
        });
      }
      g.nets = [...own].map((net) => nets.get(net));
      const gates = new Set(g.parts.filter((p) => p.polarity !== "p").map((p) => p.gate));
      g.isLogic =
        !g.lies &&
        !g.isBlock &&
        g.parts.some((p) => p.polarity === "p" && p.gate !== undefined && gates.has(p.gate));
    }
    for (let turn = 0; turn < 4 && rows > 1; turn++) {
      for (const g of groups) {
        const room = rows - g.tall;
        if (!room) {
          set(g, 0, 0);
          continue;
        }
        let best = Infinity;
        let at;
        for (let high = 0; high <= room; high++) {
          for (let low = 0; low <= room - high; low++) {
            if ((g.lies || g.isLogic || g.isBlock) && high + low !== room) continue;
            set(g, high, low);
            const last = g.isLogic
              ? Math.max(-1, ...g.parts.filter((p) => p.isUpper).map((p) => p.row)) + 1
              : 0;
            const cost =
              costOf(g.nets) +
              5 * upsideDown(g) +
              (g.isLogic ? 0.6 * Math.abs(last - line) : 0.02 * (high + low));
            if (cost < best - 1e-9) {
              best = cost;
              at = [high, low];
            }
          }
        }
        set(g, ...at);
      }
    }
    return rows;
  }

  // One drawing can be for many cells that are equal but for their names (`piecesOf`). While it is
  // made, a text has the room of the longest one of theirs: `longest` has the width of that one,
  // for the size 10
  let longest = new Map();
  const widthOf = (text, size) =>
    Math.max(style.measure(text, size), ((longest.get(text) || 0) * size) / 10);
  const voltWidth = (net, { hasPoint, buses }) =>
    hasPoint && !buses.has(net) ? style.measure(VOLTS, 10) : 0;
  // (the voltage of a pin of the cell is beside it)
  const pinWidth = (net) => Math.ceil((widthOf(net, 12) + 26) / G);
  const flagWidth = (net, isPort, ctx) =>
    isPort
      ? pinWidth(net) + Math.ceil(voltWidth(net, ctx) / G)
      : Math.ceil((widthOf(net, 10) + voltWidth(net, ctx) + 4) / G);
  const textWidth = (p, ctx) =>
    Math.ceil(
      Math.max(
        Math.max(...roomOf(p).map((text, k) => widthOf(text, k ? 10 : 11.6))) +
          (p.e.isControlled ? 19 : 10),
        p.dir === "v" && hasLead(p) ? 15 + leadWidth(p, ctx) : 0,
      ) / G,
    );
  // The body of a MOS transistor is opposite to its gate. Where it is on the net of the source, or
  // of the drain, a line in the symbol leads to that one: `tieOf` tells to which end. Else it has a
  // lead of its own, and the name of its net there
  const tieOf = (p) =>
    p.body === undefined
      ? undefined
      : [p.sourceAt, "a", "b"].find((end) => p[end] === p.body) || "";
  const hasLead = (p) => tieOf(p) === "";
  // (the sign of the only ground needs no name)
  const leadWidth = (p, ctx) => (ctx.isBare(p.body) ? 5 : widthOf(p.body, 10));
  // of one that lies
  const leadHalf = (p, ctx) => Math.max(1, Math.ceil((leadWidth(p, ctx) / 2 + 1) / G));

  // Pairs of a differential circuit: from two equal devices on one net along equal ones, upwards
  // and downwards. Where none are equal, from two of any size: a pair of which somebody has made
  // one half wider is still one, and its drawing does not change for that
  function mirrors(g, isApart, isAnySize = false) {
    const near = (p) => (p.polarity === "p" ? p.a : p.b);
    const far = (p) => (p.polarity === "p" ? p.b : p.a);
    const on = new Map();
    for (const p of g.parts) {
      for (const net of [p.a, p.b]) {
        if (!isApart(net)) {
          if (!on.has(net)) on.set(net, []);
          on.get(net).push(p);
        }
      }
    }
    const found = [];
    const tried = new Set();
    const mos = g.parts.filter((p) => p.gate !== undefined);
    for (const p of mos) {
      for (const q of mos) {
        if (
          p === q ||
          tried.has(q.name + "\t" + p.name) ||
          p.polarity !== q.polarity ||
          (!isAnySize && p.size !== q.size) ||
          near(p) !== near(q) ||
          far(p) === far(q) ||
          isApart(far(p)) ||
          isApart(far(q)) ||
          (isApart(near(p)) && !(p.gate === far(q) && q.gate === far(p)))
        ) {
          continue;
        }
        tried.add(p.name + "\t" + q.name);
        const nets = new Map();
        const pair = new Map();
        const queue = [];
        const link = (n, m) => {
          if (isApart(n) || isApart(m)) return n === m;
          if (nets.has(n) || nets.has(m)) return nets.get(n) === m && nets.get(m) === n;
          nets.set(n, m);
          nets.set(m, n);
          queue.push([n, m]);
          return true;
        };
        const match = (a, b) => {
          pair.set(a, b);
          pair.set(b, a);
          link(a.a, b.a);
          link(a.b, b.b);
        };
        match(p, q);
        while (queue.length) {
          const [n, m] = queue.shift();
          for (const strict of [true, false]) {
            for (const a of on.get(n) || []) {
              if (pair.has(a)) continue;
              const side = a.a === n ? "a" : "b";
              const other = side === "a" ? "b" : "a";
              const b = (on.get(m) || []).find(
                (b) =>
                  b !== a &&
                  !pair.has(b) &&
                  b[side] === m &&
                  b.kind === a.kind &&
                  b.polarity === a.polarity &&
                  (!strict || b.size === a.size) &&
                  (isApart(a[other]) || isApart(b[other])
                    ? a[other] === b[other] && n !== m
                    : nets.has(a[other]) || nets.has(b[other])
                      ? nets.get(a[other]) === b[other]
                      : n !== m || a[other] !== b[other]),
              );
              if (b) match(a, b);
            }
          }
        }
        found.push({ pair, left: p, tail: near(p) });
      }
    }
    return found.length || isAnySize
      ? found.sort((a, b) => b.pair.size - a.pair.size).slice(0, 4)
      : mirrors(g, isApart, true);
  }

  // Which of the devices above a net stands on which one below it (where they are: a ring has no
  // top)
  function chainsOf(parts, g) {
    const next = new Map();
    const prev = new Map();
    const own = new Set(parts);
    for (const net of uniq(parts.map((p) => p.b)).filter(
      (net) => g.above.has(net) && g.below.has(net),
    )) {
      const pairs = [];
      for (const p of g.above.get(net)) {
        for (const q of g.below.get(net)) {
          if (own.has(p) && own.has(q) && p.row < q.row) {
            pairs.push([
              (p.polarity === q.polarity) * 2 +
                (p.gate !== undefined && p.gate === q.gate) * 3 +
                (p.size === q.size) +
                (p.top + q.low) / 10 +
                (p.e.kind === q.e.kind),
              p,
              q,
            ]);
          }
        }
      }
      for (const [, p, q] of pairs.sort((a, b) => b[0] - a[0])) {
        if (!next.has(p) && !prev.has(q)) {
          next.set(p, q);
          prev.set(q, p);
        }
      }
    }
    return parts
      .filter((p) => !prev.has(p))
      .map((p) => {
        const chain = [p];
        while (next.has(p)) chain.push((p = next.get(p)));
        return chain;
      });
  }

  const permutations = (list) =>
    list.length < 2
      ? [list]
      : list.flatMap((x, k) =>
          permutations([...list.slice(0, k), ...list.slice(k + 1)]).map((rest) => [x, ...rest]),
        );

  const xOf = (p, pin) => {
    const { x } = p.column;
    if (p.dir === "x") return x + (pin.isEast !== !!p.flip ? p.width : 0);
    if (p.dir === "h") return x + (pin === "g" ? 3 : (pin === "a") === !p.column.turn ? 0 : 6);
    return pin === "g" ? x + (p.flip ? 5 : -5) : x;
  };

  // The columns of a group from left to right, as near as their rows allow. What has room stands in
  // the middle of what it carries. (All distances are even: so the middle is on the grid.)
  function settle(g, air) {
    if (g.settled === g.version && g.air === air) return;
    const { columns } = g;
    const n = columns.length;
    const between = (c, d) => {
      let space = -1;
      for (let r = 0; r < c.right.length; r++) {
        if (c.right[r] >= 0 && d.left[r] >= 0) space = Math.max(space, c.right[r] + d.left[r]);
      }
      return space < 0 ? -1 : space + (space & 1) + air;
    };
    const gap = columns.map((c, i) => columns.map((d, j) => (j > i ? between(c, d) : -1)));
    columns.forEach((c, i) => {
      c.at = i ? columns[i - 1].at : 0;
      for (let j = 0; j < i; j++) {
        if (gap[j][i] >= 0) c.at = Math.max(c.at, columns[j].at + gap[j][i]);
      }
    });
    for (let turn = 0; turn < 3; turn++) {
      columns.forEach((c, i) => {
        if (!c.links.length) return;
        let low = -Infinity;
        let high = Infinity;
        for (let j = 0; j < i; j++) {
          if (gap[j][i] >= 0) low = Math.max(low, columns[j].at + gap[j][i]);
        }
        for (let j = i + 1; j < n; j++) {
          if (gap[i][j] >= 0) high = Math.min(high, columns[j].at - gap[i][j]);
        }
        const want = c.links.reduce((sum, d) => sum + d.at, 0) / c.links.length;
        if (low <= high) c.at = Math.round(Math.min(high, Math.max(low, want)));
      });
    }
    g.settled = g.version;
    g.air = air;
  }

  // Groups beside each other: each one as it is, as near to those before it as their rows allow
  function place(groups, rows, air = 0) {
    const edge = new Float64Array(rows).fill(-1e9);
    let last = 0;
    for (const g of groups) {
      settle(g, air);
      const first = Math.min(...g.columns.map((c) => c.at));
      let x = last - first;
      for (const c of g.columns) {
        for (let r = 0; r < rows; r++) {
          if (c.left[r] >= 0) x = Math.max(x, edge[r] + c.left[r] + air - c.at);
        }
      }
      x += x & 1;
      for (const c of g.columns) {
        c.x = c.at + x;
        for (let r = 0; r < rows; r++) {
          if (c.right[r] >= 0) edge[r] = Math.max(edge[r], c.x + c.right[r]);
        }
      }
      last = x + first;
    }
  }

  // Between which rows the wire of a net runs along the rows
  function toBars(groups, isApart) {
    const others = new Map();
    const bars = new Map();
    for (const g of groups) {
      for (const p of g.parts) {
        eachPin(p, (net, part, pin) => {
          if (isApart(net) || (p.dir === "v" && pin !== "g")) return;
          if (!others.has(net)) others.set(net, []);
          others.get(net).push(heightOf(p, pin));
        });
      }
    }
    for (const g of groups) {
      if (g.above) {
        for (const net of uniq([...g.above.keys(), ...g.below.keys()])) {
          const over = (g.above.get(net) || []).map((p) => p.row + 1);
          const under = (g.below.get(net) || []).map((p) => p.row);
          const low = over.length ? Math.max(...over) : Math.min(...under);
          const high = under.length ? Math.max(low, Math.min(...under)) : low;
          const pins = others.get(net);
          const want = pins ? pins.reduce((a, b) => a + b, 0) / pins.length : (low + high) / 2;
          bars.set(net, Math.min(high, Math.max(low, Math.round(want))));
        }
      }
    }
    return bars;
  }

  // Another version of the cell can be drawn `like` the one that is known: then nothing jumps when
  // one looks at both, and what is different is what one sees. That one is `{ isBoard, lines,
  // parts: name → { at, x, y, flip, turn, line } }` here; `at`: where it is in the whole row, if
  // all lines of a sheet stand beside each other. An order that is against the one there costs as
  // much as longer wires do, and a symbol that is turned a bit
  const MOVED = 3;
  const TURNED = 8;
  const KEPT = 0.7;
  function wasAt(parts, { like }, name = "at") {
    const all = like ? parts.map((p) => like.parts.get(p.name)).filter(Boolean) : [];
    return all.length ? all.reduce((sum, one) => sum + one[name], 0) / all.length : undefined;
  }
  function against(groups, { parts }) {
    let cost = 0;
    let edge = -Infinity;
    for (const g of groups) {
      for (const c of g.columns) {
        if (c.was === undefined) continue;
        if (c.was < edge) cost += MOVED * (edge - c.was);
        else edge = c.was;
        for (const p of c.parts) {
          const one = parts.get(p.name);
          if (
            one &&
            (p.dir === "h" && p.gate === undefined ? one.turn !== !!c.turn : one.flip !== !!p.flip)
          ) {
            cost += TURNED;
          }
        }
      }
    }
    return cost;
  }
  // The same order; what is new comes after that which is before it in `groups`
  function asThere(groups, ctx) {
    let last = -Infinity;
    const at = new Map(groups.map((g) => [g, (last = wasAt(g.parts, ctx) ?? last)]));
    return [...groups].sort((a, b) => at.get(a) - at.get(b));
  }
  // What `layout` takes of a drawing for that. `wired`: see `drawBoard`
  const placesOf = ({ isBoard, cost, wired, parts, ports }) => ({
    isBoard,
    cost,
    wired,
    ports: ports.map(({ net, x, y }) => [net, [x, y]]),
    parts: parts.map(({ name, dir, x, y, flip, turn, line = 0, piece, pins }) => [
      name,
      {
        x,
        y,
        flip,
        turn: !!turn,
        line,
        piece,
        pins: dir === "x" ? pins.map(([pin, x, y]) => [pin, { isEast: x > 0 !== flip, y }]) : [],
      },
    ]),
  });
  function likeOf({ isBoard, wired = [], parts, ports }) {
    let wide = 0;
    let lines = 1;
    for (const [, { x, line }] of parts) {
      wide = Math.max(wide, x / G + 20);
      lines = Math.max(lines, line + 1);
    }
    return {
      isBoard,
      lines,
      wired: new Map(wired),
      ports: new Map(ports),
      parts: new Map(
        parts.map(([name, one]) => [
          name,
          { ...one, at: one.x / G + one.line * wide, pins: new Map(one.pins) },
        ]),
      ),
    };
  }

  // What an order of groups costs: the length of its wires, their crossings, and signals that run
  // backwards
  const CROSSING = 14;
  const ROW = 11;
  const BACK = 10;
  function evaluator(groups, bars, rows, { isApart, ports, cut, like }) {
    const nets = new Map();
    const parts = groups.flatMap((g) => g.parts);
    const columns = uniq(parts.map((p) => p.column));
    for (const p of parts) {
      eachPin(p, (net, part, pin) => {
        if (isApart(net)) return;
        if (!nets.has(net)) {
          nets.set(net, { net, pins: [], bar: bars.get(net), port: ports.get(net) });
        }
        nets.get(net).pins.push({
          p,
          pin,
          role: roleOf(p, pin),
          y: heightOf(p, pin),
          stands: p.dir === "v" && pin !== "g",
          x: 0,
        });
      });
    }
    const all = [...nets.values()];
    const list = all.filter((n) => n.pins.length > 1);
    const outer = all.filter((n) => n.port);
    for (const n of list) {
      if (!n.pins.some((q) => q.stands)) n.bar = undefined;
      n.top = Math.min(...n.pins.map((q) => q.y));
      n.end = Math.max(...n.pins.map((q) => q.y));
      n.sources = n.pins.filter((q) => q.role > 0);
      // (it has a wire where its devices stand on each other, and names at its other pins)
      n.isCut = cut.has(n.net);
      // (of a block: what stands there is its load)
      const isOutput = n.sources.some((q) => q.p.dir === "x");
      n.readers =
        n.sources.length && !n.isCut
          ? n.pins.filter(
              (q) =>
                (q.role < 0 || (isOutput && !q.role && q.stands)) &&
                !n.sources.some((o) => o.p.group === q.p.group),
            )
          : [];
    }
    const gaps = Array.from({ length: rows + 1 }, () => ({ bars: [], passes: [] }));
    const isBelow = (q, bar) => q.y > bar || (q.y === bar && q.pin === "a" && q.stands);
    const crossings = (gap, bar) => {
      let count = 0;
      for (const w of gap.passes) if (w.net !== bar.net && w.x > bar.min && w.x < bar.max) count++;
      for (const o of gap.bars) {
        if (o.max < bar.min || o.min > bar.max) continue;
        const within = (xs, one) => {
          let k = 0;
          for (const x of xs) if (x > one.min && x < one.max) k++;
          return k;
        };
        count += Math.min(
          within(bar.downs, o) + within(o.ups, bar),
          within(o.downs, bar) + within(bar.ups, o),
        );
      }
      return count;
    };
    const lay = (n, bar, pins) => {
      const one = { net: n.net, min: Infinity, max: -Infinity, ups: [], downs: [] };
      let tall = 0;
      for (const q of pins) {
        one.min = Math.min(one.min, q.x);
        one.max = Math.max(one.max, q.x);
        (isBelow(q, bar) ? one.downs : one.ups).push(q.x);
        tall += Math.abs(q.y - bar);
      }
      return [one, tall];
    };
    const passBy = (n, bar, pins) => {
      for (const q of pins) {
        if (isBelow(q, bar)) {
          for (let g = bar + 1; g <= Math.floor(q.y); g++) {
            gaps[g].passes.push({ net: n.net, x: q.x });
          }
        } else {
          for (let g = Math.ceil(q.y); g < bar; g++) gaps[g].passes.push({ net: n.net, x: q.x });
        }
      }
    };
    const isClear = (n) => {
      // nothing stands between its pins
      const from = Math.floor(n.top);
      const to = Math.min(rows - 1, Math.floor(n.end));
      for (const c of columns) {
        if (c.x > n.min && c.x < n.max) {
          for (let r = from; r <= to; r++) {
            if (c.right[r] >= 0 && !n.pins.some((q) => q.p.column === c)) return false;
          }
        }
      }
      return true;
    };
    const evaluate = (groups) => {
      place(groups, rows);
      for (const g of gaps) {
        g.bars.length = 0;
        g.passes.length = 0;
      }
      let cost = 0;
      let left = Infinity;
      let right = -Infinity;
      for (const c of columns) {
        if (c.x < left) left = c.x;
        if (c.x > right) right = c.x;
      }
      for (const p of parts) {
        if (p.flip && p.dir !== "h") cost += p.dir === "x" ? 12 : p.isPaired ? 0 : 1.5;
      }
      // the order of the netlist is often that of the schematic
      for (let k = 1; k < groups.length; k++) if (groups[k].line < groups[k - 1].line) cost += 0.7;
      for (const n of outer) {
        // the inputs on the left, the outputs on the right
        let min = Infinity;
        let max = -Infinity;
        for (const q of n.pins) {
          const x = xOf(q.p, q.pin);
          if (x < min) min = x;
          if (x > max) max = x;
        }
        cost +=
          0.12 *
          (n.port === "in"
            ? min - left
            : n.port === "out"
              ? right - max
              : 0.5 * Math.min(min - left, right - max));
      }
      const later = [];
      let back = 0;
      for (const n of list) {
        n.min = Infinity;
        n.max = -Infinity;
        for (const q of n.pins) {
          q.x = xOf(q.p, q.pin);
          if (q.x < n.min) n.min = q.x;
          if (q.x > n.max) n.max = q.x;
        }
        if (n.readers.length) {
          let from = 0;
          for (const q of n.sources) from += q.x / n.sources.length;
          for (const q of n.readers) if (q.x < from) back += BACK + (from - q.x) * 0.15;
        }
        n.wide = n.isCut || n.max - n.min > 100;
        if (n.bar !== undefined) passBy(n, n.bar, n.wide ? n.pins.filter((q) => q.stands) : n.pins);
        else later.push(n);
      }
      cost += back + (right - left) * 0.15;
      if (like) cost += against(groups, like);
      evaluate.taste = cost;
      for (const n of list) {
        if (n.bar === undefined) continue;
        const pins = n.wide ? n.pins.filter((q) => q.stands) : n.pins;
        const [one, tall] = lay(n, n.bar, pins);
        cost +=
          one.max -
          one.min +
          tall * ROW +
          crossings(gaps[n.bar], one) * CROSSING +
          (n.wide ? 40 + 10 * n.pins.length : 0);
        gaps[n.bar].bars.push(one);
      }
      for (const n of later) {
        const names = 40 + 12 * n.pins.length;
        if (n.wide) {
          cost += names;
          continue;
        }
        if (n.end - n.top < 1.2 && isClear(n)) {
          cost += n.max - n.min + (n.end - n.top) * ROW;
          continue;
        }
        let best = names;
        let at;
        for (let g = Math.floor(n.top); g <= Math.ceil(n.end); g++) {
          const [one, tall] = lay(n, g, n.pins);
          const c = one.max - one.min + tall * ROW + 4 + crossings(gaps[g], one) * CROSSING;
          if (c < best) {
            best = c;
            at = [g, one];
          }
        }
        cost += best;
        if (at) {
          gaps[at[0]].bars.push(at[1]);
          passBy(n, at[0], n.pins);
        }
      }
      return cost;
    };
    return evaluate;
  }

  const MANY = 40; // devices on one net: their order stays as it is found
  function arrange(groups, rows, ctx) {
    const { isSupply, isApart, ports, named, cut, like } = ctx;
    const bars = toBars(groups, isApart);
    const users = new Map(); // net → how many pins are on it
    for (const g of groups) {
      for (const p of g.parts) eachPin(p, (net) => users.set(net, (users.get(net) || 0) + 1));
    }
    // The room beside a pin: for the name of its net, or for the pin of the cell, or for wires
    const roomFor = (net, own = 1) =>
      named.has(net) || cut.has(net) || users.get(net) <= own
        ? flagWidth(net, ports.has(net), ctx) + 2
        : 0;
    const rails = new Map();
    const rail = (net, out) => {
      // the room that a supply needs to the left and to the right of its pin
      const key = net + "\t" + out;
      if (!rails.has(key)) rails.set(key, isSupply(net) ? railOf(net, out, ctx).box : undefined);
      return rails.get(key);
    };
    const measure = (c) => {
      c.left.fill(-1);
      c.right.fill(-1);
      const grow = (row, l, r) => {
        if (l > c.left[row]) c.left[row] = l;
        if (r > c.right[row]) c.right[row] = r;
      };
      const stand = (row, at, net, out) => {
        const box = rail(net, out);
        if (box) grow(row, -box[0] - at, box[2] + at);
      };
      for (const [low, high] of c.extra) for (let r = low; r < high; r++) grow(r, 1, 1);
      for (const p of c.parts) {
        const text = p.dir === "x" ? 0 : textWidth(p, ctx) + 1;
        if (p.dir === "x") {
          const [l, r] = (p.flip ? [p.east, p.west] : [p.west, p.east]).map((list) =>
            Math.max(2 + Math.min(4, list.length >> 1), ...list.map((q) => roomFor(q.net))),
          );
          for (let row = p.row; row < p.row + p.span; row++) grow(row, l, p.width + r);
        } else if (p.dir === "h") {
          const [l, r] = (c.turn ? [p.b, p.a] : [p.a, p.b]).map((net) =>
            rail(net, 2) ? 1 - rail(net, 2)[0] : Math.max(2, roomFor(net, c.parts.length)),
          );
          if (p.gate !== undefined) stand(p.row, 3, p.gate, p.flip ? 1 : 3);
          const over =
            p.gate === undefined
              ? Math.max(1, Math.ceil(text / 2) - 2)
              : hasLead(p)
                ? leadHalf(p, ctx) - 3
                : 0; // of the text in the middle
          grow(
            p.row,
            Math.max(l, over),
            6 + Math.max(r, over, p.gate === undefined ? 0 : text - 2),
          );
        } else {
          stand(p.row, 0, p.a, 3);
          stand(p.row, 0, p.b, 1);
          if (p.gate === undefined) {
            grow(p.row, 2, 1 + text);
            continue;
          }
          const lead =
            5 + (rail(p.gate, 2) ? 1 - rail(p.gate, 2)[0] : Math.max(3, roomFor(p.gate)));
          if (p.flip) grow(p.row, 1 + text, lead);
          else grow(p.row, lead, 1 + text);
        }
      }
      if (c.group) c.group.version++;
    };
    const column = (parts) => {
      const c = {
        parts,
        group: parts[0].group,
        left: new Int32Array(rows),
        right: new Int32Array(rows),
        x: 0,
        at: 0,
        links: [],
        extra: [],
      };
      if (parts[0].dir === "v") {
        parts.forEach((p, k) => {
          const before = parts[k - 1];
          const after = parts[k + 1];
          if (before) c.extra.push([before.row + 1, p.row]);
          else if (!isApart(p.a)) c.extra.push([bars.get(p.a), p.row]);
          if (!after && !isApart(p.b)) c.extra.push([p.row + 1, bars.get(p.b)]);
        });
      }
      for (const p of parts) p.column = c;
      c.was = wasAt(parts, ctx);
      measure(c);
      return c;
    };
    const linkUp = (columns) => {
      const on = new Map();
      const nets = (c) =>
        c.parts.flatMap((p) => (p.dir === "v" ? [p.a, p.b] : [])).filter((net) => !isApart(net));
      for (const c of columns) {
        for (const net of nets(c)) {
          if (!on.has(net)) on.set(net, new Set());
          on.get(net).add(c);
        }
      }
      for (const c of columns) {
        c.links = uniq(nets(c).flatMap((net) => [...on.get(net)])).filter((d) => d !== c);
      }
    };
    const use = (g, columns) => {
      g.columns = columns;
      g.version++;
      return [g];
    };
    const take = (g, state) => {
      g.parts.forEach((p, k) => {
        p.flip = state.flips[k];
        p.isPaired = state.isPaired[k];
      });
      g.toggles = state.toggles;
      for (const c of state.columns) {
        for (const p of c.parts) p.column = c;
        measure(c);
      }
      use(g, state.columns);
    };
    const flipOf = (p) => () => {
      p.flip = !p.flip;
      measure(p.column);
    };
    const improve = (toggles, cost, turns = 2) => {
      let now = cost();
      for (let k = 0; k < turns; k++) {
        let better = false;
        for (const toggle of toggles) {
          toggle();
          const c = cost();
          if (c < now - 1e-6) {
            now = c;
            better = true;
          } else toggle();
        }
        if (!better) break;
      }
      return now;
    };
    // An order by moves of one item, where trying all orders takes too long
    const byMoves = (list, cost, budget = 1500, reach = 99) => {
      let now = cost(list);
      let tries = 0;
      for (let better = true; better && tries < budget;) {
        better = false;
        for (let i = 0; i < list.length && tries < budget; i++) {
          for (let j = Math.max(0, i - reach); j <= Math.min(list.length - 1, i + reach); j++) {
            if (i === j) continue;
            const next = [...list];
            next.splice(j, 0, ...next.splice(i, 1));
            tries++;
            const c = cost(next);
            if (c < now - 1e-6) {
              now = c;
              list = next;
              better = true;
            }
          }
        }
      }
      return [now, list];
    };

    // Each group for itself
    for (const g of groups) {
      for (const p of g.parts) if (!g.lies) p.flip = false;
      g.toggles = g.parts.filter((p) => p.gate !== undefined).map(flipOf);
      if (g.lies || g.isBlock) {
        const c = column(g.parts);
        use(g, [c]);
        if (g.isBlock) g.toggles.push(flipOf(g.parts[0]));
        else {
          if (g.parts[0].from) c.turn = g.parts[0].from === "b";
          measure(c);
          g.toggles.push(() => {
            c.turn = !c.turn;
            measure(c);
          });
        }
        continue;
      }
      if (g.parts.length > MANY) {
        use(
          g,
          chainsOf(g.parts, g)
            .sort((a, b) => b.length - a.length)
            .map(column),
        );
        g.toggles = [];
        continue;
      }
      for (const p of g.parts) p.isPaired = false;
      const states = [];
      const save = (cost, columns, toggles) =>
        states.push({
          cost,
          columns,
          toggles,
          flips: g.parts.map((p) => p.flip),
          isPaired: g.parts.map((p) => p.isPaired),
        });
      // As one half and its mirror image, around what both share
      for (const { pair, left: first } of mirrors(g, isApart)) {
        if (pair.size < 2 || pair.size * 2 < g.parts.length) continue;
        // (the half that is on the left in the other version)
        const left = wasAt([first], ctx) > wasAt([pair.get(first)], ctx) ? pair.get(first) : first;
        const lefts = new Set([left]);
        for (const more of [1, 2, 3, 4, 5, 6]) {
          for (const p of g.parts) {
            // a side for each pair: that of its neighbours
            if (!pair.has(p) || lefts.has(p) || lefts.has(pair.get(p))) continue;
            const touches = (p, q) =>
              [...lefts].some((l) =>
                [l.a, l.b].some(
                  (net) =>
                    !isApart(net) && (net === p.a || net === p.b) && !(net === q.a || net === q.b),
                ),
              );
            if (touches(p, pair.get(p))) lefts.add(p);
            else if (touches(pair.get(p), p)) lefts.add(pair.get(p));
            else if (more === 6) lefts.add(p);
          }
        }
        const half = g.parts.filter((p) => lefts.has(p));
        const rest = g.parts.filter((p) => !pair.has(p));
        const own = new Set(half.flatMap((p) => [p.a, p.b]));
        const others = new Set(half.map((p) => pair.get(p)).flatMap((p) => [p.a, p.b]));
        const at = { left: [], right: [], middle: [] };
        for (const p of rest) {
          const nets = [p.a, p.b].filter((net) => !isApart(net));
          const l = nets.some((net) => own.has(net) && !others.has(net));
          const r = nets.some((net) => others.has(net) && !own.has(net));
          at[l && !r ? "left" : r && !l ? "right" : "middle"].push(p);
        }
        const chains = chainsOf(half, g);
        for (const p of g.parts) p.isPaired = pair.has(p);
        for (const order of chains.length < 5 ? permutations(chains) : [chains]) {
          for (const p of g.parts) p.flip = pair.has(p) && !lefts.has(p);
          const L = order.map(column);
          const R = order.map((chain) => column(chain.map((p) => pair.get(p)))).reverse();
          const [l, m, r] = [at.left, at.middle, at.right].map((list) =>
            chainsOf(list, g).map(column),
          );
          const columns = [...l, ...L, ...m, ...R, ...r];
          linkUp(columns);
          const cost = evaluator([g], bars, rows, ctx);
          const set = use(g, columns);
          const toggles = [
            ...half.map((p) => () => {
              const q = pair.get(p);
              p.flip = !p.flip;
              q.flip = !p.flip;
              measure(p.column);
              measure(q.column);
            }),
            ...rest.filter((p) => p.gate !== undefined).map(flipOf),
          ];
          // (a circuit is easier to read by its symmetry)
          save(improve(toggles, () => cost(set)) - 40, columns, toggles);
        }
      }
      if (!states.length) {
        for (const p of g.parts) p.flip = false;
        const columns = chainsOf(g.parts, g)
          .sort((a, b) => b.length - a.length)
          .map(column);
        linkUp(columns);
        const cost = evaluator([g], bars, rows, ctx);
        const costOf = (order) => cost(use(g, order));
        const orders =
          columns.length < 6
            ? permutations(columns)
                .map((order) => [costOf(order), order])
                .sort((a, b) => a[0] - b[0])
                .slice(0, 4)
            : [byMoves(columns, costOf, 600)];
        for (const [, order] of orders) {
          for (const p of g.parts) p.flip = false;
          order.forEach(measure);
          const set = use(g, order);
          const toggles = g.parts.filter((p) => p.gate !== undefined).map(flipOf);
          save(
            improve(toggles, () => cost(set)),
            order,
            toggles,
          );
        }
      }
      g.states = states
        .sort((a, b) => a.cost - b.cost)
        .filter((one, k) => !k || one.cost > states[k - 1].cost + 1e-6)
        .slice(0, 4);
      take(g, g.states[0]);
    }

    // The groups along the signals: first what the inputs drive, then what that drives
    const drives = new Map();
    const reads = new Map();
    const add = (map, net, g) => {
      if (!map.has(net)) map.set(net, new Set());
      map.get(net).add(g);
    };
    for (const g of groups) {
      for (const p of g.parts) {
        eachPin(p, (net, q, pin) => {
          if (isApart(net)) return;
          const role = roleOf(q, pin);
          if (role <= 0) add(reads, net, g);
          if (role >= 0) add(drives, net, g);
        });
      }
    }
    const inputs = (g) => {
      let count = 0;
      for (const p of g.parts) {
        eachPin(p, (net) => {
          if (ports.get(net) === "in") count++;
        });
      }
      return count;
    };
    const needs = (g) => {
      const nets = new Set();
      for (const p of g.parts) {
        eachPin(p, (net, q, pin) => {
          if (roleOf(q, pin) < 0 && drives.has(net) && !drives.get(net).has(g)) nets.add(net);
        });
      }
      return nets.size;
    };
    const order = [];
    const seen = new Set();
    const visit = (g) => {
      if (seen.has(g)) return;
      seen.add(g);
      for (const p of g.parts) {
        eachPin(p, (net, q, pin) => {
          if (roleOf(q, pin) >= 0) {
            for (const next of reads.get(net) || []) if (next !== g) visit(next);
          }
        });
      }
      order.unshift(g);
    };
    for (const [, , g] of groups
      .map((g) => [needs(g), inputs(g), g])
      .sort((a, b) => a[0] - b[0] || b[1] - a[1])
      .reverse()) {
      visit(g);
    }
    if (like) order.splice(0, Infinity, ...asThere(order, ctx));
    // From some first orders to the best one near each. What the best ones really cost, the router
    // tells.
    const found = [];
    const keep = (list, cost) => {
      const value = cost(list);
      const taste = cost.taste;
      const states = list.map((g) => ({
        g,
        columns: [...g.columns],
        turns: g.columns.map((c) => c.turn),
        flips: g.parts.map((p) => p.flip),
      }));
      const take = () => {
        for (const { g, columns, turns, flips } of states) {
          g.parts.forEach((p, k) => (p.flip = flips[k]));
          columns.forEach((c, k) => {
            c.turn = turns[k];
            for (const p of c.parts) p.column = c;
            measure(c);
          });
          use(g, columns);
        }
        return list;
      };
      if (found.every((one) => Math.abs(one.value - value) > 1e-6)) {
        found.push({ value, taste, take });
      }
    };
    const byLine = [...groups].sort((a, b) => a.line - b.line);
    if (groups.length === 1 && !groups[0].states) keep(groups, evaluator(groups, bars, rows, ctx));
    else if (groups.length > MANY) {
      found.push({ value: 0, taste: 0, take: () => (place(order, rows), order) });
    } else {
      const main = [...groups].sort((a, b) => b.parts.length - a.parts.length)[0];
      const isSmall = groups.length < 16;
      for (const state of main.states && isSmall ? main.states : [undefined]) {
        for (const start of groups.length < 6 || !isSmall ? [order] : [order, byLine]) {
          if (state) take(main, state);
          const cost = evaluator(groups, bars, rows, ctx);
          const turnGroup = (g) => () => {
            if (g.isBlock) return;
            g.columns.reverse();
            g.version++;
            for (const c of g.columns) {
              if (g.lies) c.turn = !c.turn;
              else for (const p of c.parts) p.flip = !p.flip;
              measure(c);
            }
          };
          const toggles = [...groups.map(turnGroup), ...groups.flatMap((g) => g.toggles)];
          let list = start;
          for (let turn = 0; turn < 2; turn++) {
            const was = list;
            [, list] =
              groups.length < 6
                ? permutations(start)
                    .map((o) => [cost(o), o])
                    .sort((a, b) => a[0] - b[0])[0]
                : byMoves(list, cost, isSmall ? 1500 : 600, isSmall ? 99 : 5);
            if (turn && was.every((g, k) => g === list[k])) break;
            improve(toggles, () => cost(list));
          }
          keep(list, cost);
        }
      }
    }
    return { found: found.sort((a, b) => a.value - b.value), bars };
  }

  // ------------------------------------------------------------ 3. the wires

  // The directions: right, down, left, up. A node of a net knows by one bit each where its wires go
  const DX = [1, 0, -1, 0];
  const DY = [0, 1, 0, -1];
  const LEVEL = 1 | 4;
  const UPRIGHT = 2 | 8;
  const ARMS = Array.from(
    { length: 16 },
    (_, bits) => [1, 2, 4, 8].filter((bit) => bits & bit).length,
  );
  const STEP = 1;
  const BEND = 5;
  const CROSS = 14;
  const SIDEWAYS = 4;
  const TEE = 1;
  const FARTHEST = 130; // a wire that costs more becomes two names
  // of an end, a corner, a branch, by its directions
  const COSTS = ARMS.map((count) => [0, 0, BEND, TEE, 4 * TEE][count]);
  const FAR = 32767;
  const SEARCHABLE = 4e6; // nodes of a sheet on which the router searches
  // to so few pins the way to each is measured: to more, the search spreads until it meets one
  const AIMED = 9;

  // What a search needs, for all sheets; `steps` counts the work, so that a limit of it always ends
  // at the same place. A state is a node and the direction it was reached in, `4 * node +
  // direction`. `dist` is what the way to it costs, or `~cost` when nothing can be cheaper any
  // more, and `from` the direction before that one, or START. What waits is in a list for each
  // cost: `heads` has its last one, `held` what that is (a state, or `~state` for an end), and
  // `next` the one before it.
  const desk = {
    dist: new Int16Array(0),
    from: new Uint8Array(0),
    heads: new Int32Array(0),
    held: new Int32Array(1 << 14),
    next: new Int32Array(1 << 14),
    go: new Int32Array(4),
    steps: 0,
  };
  const START = 4;
  const longer = (list) => {
    const more = new Int32Array(2 * list.length);
    more.set(list);
    return more;
  };
  // What is on a node (`Sheet.busy`): nothing else has to be looked at where this is 0
  const CLOSED = 1;
  const HOR = 2;
  const VER = 4;
  const UNDER = 8;

  // The symbol of a supply at a pin that looks to `out`: above or below it, or, at one that looks
  // sideways, one step before it and with its name on the outer side. `box` is what it fills, from
  // the pin.
  function railOf(net, out, ctx) {
    const isGround = ctx.isGround(net);
    const isShort = ctx.isBare(net);
    const up = out === 3 || (out !== 1 && !isGround);
    const shift = out & 1 ? 0 : DX[out];
    const width = widthOf(net, 10) + voltWidth(net, ctx);
    const wide = Math.ceil(width / G);
    const half = Math.max(1, Math.ceil(width / 2 / G));
    const [l, r] = isShort
      ? [1, 1]
      : isGround
        ? [1, 2 + wide]
        : shift && wide > 2
          ? [1, wide - 1]
          : [half, half];
    const isLeft = shift < 0;
    return {
      up,
      shift,
      isGround,
      isShort,
      anchor: isGround || r > l ? (isLeft ? "end" : "start") : "middle",
      box: [shift - (isLeft ? r : l), up ? -2 : 1, shift + (isLeft ? l : r), up ? -1 : 2],
    };
  }

  // Where the pins of a part are, and which boxes its symbol and its text fill
  function geometry(p, ctx) {
    // (`p` as it stands: with its `flip` and `turn`)
    const f = p.flip ? -1 : 1;
    const box = (x0, y0, x1, y1) => [
      Math.min(x0, x1),
      Math.min(y0, y1),
      Math.max(x0, x1),
      Math.max(y0, y1),
    ];
    if (p.dir === "x") {
      const pins = [...p.west, ...p.east].map((q) => ({
        net: q.net,
        pin: q.pin,
        text: q.text,
        x: q.isEast !== !!p.flip ? p.width : 0,
        y: q.y,
        out: q.isEast !== !!p.flip ? 0 : 2,
      }));
      return { pins, boxes: [[0, 0, p.width, p.height]] };
    }
    const wide = textWidth(p, ctx);
    const boxes = [];
    const room = roomOf(p);
    const rows = p.value
      ? room.length
      : p.lines[2]
        ? 3
        : p.lines[1] || p.gate !== undefined
          ? 2
          : 1;
    let pins;
    if (p.dir === "v") {
      pins = [
        { net: p.a, pin: "a", x: 0, y: 0, out: 3 },
        { net: p.b, pin: "b", x: 0, y: 6, out: 1 },
      ];
      const [first, last] = rows > 3 || hasLead(p) ? [1, 5] : [2, rows + 2];
      if (p.gate === undefined) boxes.push([-1, 1, 1, 5], [2, first, 1 + wide, last]);
      else {
        pins.push({ net: p.gate, pin: "g", x: -5 * f, y: 3, out: f > 0 ? 2 : 0, isGate: true });
        boxes.push(box(-4 * f, 0, -f, 6), [0, 1, 0, 5], box(f, first, f * wide, last));
      }
    } else {
      const [a, b] = p.turn ? [6, 0] : [0, 6];
      pins = [
        { net: p.a, pin: "a", x: a, y: 0, out: a ? 0 : 2 },
        { net: p.b, pin: "b", x: b, y: 0, out: b ? 0 : 2 },
      ];
      if (p.gate === undefined) {
        boxes.push([1, -1, 5, 1]);
        room.forEach((text, k) => {
          const half = Math.ceil((widthOf(text, k ? 10 : 11.6) / 2 + 1) / G);
          if (text) boxes.push([3 - half, k ? k + 1 : -2, 3 + half, k ? k + 1 : -2]);
        });
      } else {
        const g = p.flip ? 1 : -1;
        pins.push({ net: p.gate, pin: "g", x: 3, y: 5 * g, out: g > 0 ? 1 : 3, isGate: true });
        boxes.push(
          box(0, g, 6, 3 * g),
          [1, 0, 5, 0],
          box(1, 3 * g, 3 + wide, (rows > 2 ? 5 : 4) * g),
        );
        // (what stands there would touch the value)
        if (p.value && wide > 3) boxes.push(box(7, 2 * g, 3 + wide, 2 * g));
        if (hasLead(p)) boxes.push(box(3 - leadHalf(p, ctx), -g, 3 + leadHalf(p, ctx), -2 * g));
      }
    }
    for (const pin of pins) {
      if (ctx.isSupply(pin.net)) {
        const { x, y } = pin;
        const rail = (pin.rail = railOf(pin.net, pin.out, ctx));
        const [x0, y0, x1, y1] = rail.box;
        boxes.push([x + x0, y + y0, x + x1, y + y1], box(x, y, x + rail.shift, y));
      }
    }
    return { pins, boxes };
  }

  const flagBox = (type, wide, x, y, d) =>
    type === "port"
      ? d === 0
        ? [x + 1, y - 1, x + wide, y + 1]
        : [x - wide, y - 1, x - 1, y + 1]
      : d === 0
        ? [x + 1, y, x + wide, y]
        : d === 2
          ? [x - wide, y, x - 1, y]
          : [x - Math.ceil(wide / 2), y + DY[d], x + Math.ceil(wide / 2), y + DY[d]];

  // A sheet: parts at their places, and for each net its wires (node → bits) and its flags, which
  // are names, pins of the cell, and on a sheet that is a piece of a larger one the ends at its
  // edges
  class Sheet {
    constructor(width, height, parts, ctx) {
      Object.assign(this, {
        width,
        height,
        parts,
        ctx,
        nets: [],
        ids: new Map(),
        changes: 0,
        tried: new Map(),
        placed: 0,
      });
      for (const one of parts) {
        one.shape = one.shape || geometry(Object.assign(one.p, one.state), ctx);
      }
      for (const one of parts) for (const pin of one.shape.pins) if (!pin.rail) this.netOf(pin.net);
      this.fill();
    }

    netOf(net) {
      if (!this.ids.has(net)) {
        this.ids.set(net, this.nets.length);
        this.nets.push({
          net,
          id: this.nets.length + 1,
          tree: new Map(),
          flags: [],
          pins: [],
          pieces: 1,
          least: 0,
        });
      }
      return this.nets[this.ids.get(net)];
    }

    // All flags, in the order in which they were put there
    get flags() {
      return this.nets.flatMap((n) => n.flags).sort((a, b) => a.at - b.at);
    }
    addFlags(n, flags) {
      for (const f of flags) {
        f.at = ++this.placed;
        n.flags.push(f);
      }
    }

    // Who has each node: a symbol or a text (`solid`), the upper or lower rim of a pin of the cell,
    // which two of them can share (`rim`), a wire along the rows (`hor`) or the columns (`ver`).
    // `under` a name no other net may run along the row: the name would seem to be the one of that
    // wire. `busy` tells in one look which of these there are
    fill() {
      const { width: W, height: H } = this;
      const N = W * H;
      Object.assign(this, {
        solid: new Uint8Array(N),
        rim: new Uint8Array(N),
        under: new Int32Array(N),
        hor: new Int32Array(N),
        ver: new Int32Array(N),
        busy: new Uint8Array(N),
        out: new Int8Array(N).fill(-1),
        isPin: new Uint8Array(N),
        goal: new Uint8Array(N),
        rows: [],
      });
      this.block([0, 0, W - 1, 0], 1);
      this.block([0, H - 1, W - 1, H - 1], 1);
      this.block([0, 0, 0, H - 1], 1);
      this.block([W - 1, 0, W - 1, H - 1], 1);
      for (const n of this.nets) n.pins = [];
      for (const { x, y, shape } of this.parts) {
        for (const [x0, y0, x1, y1] of shape.boxes) this.block([x + x0, y + y0, x + x1, y + y1], 1);
      }
      for (const { x, y, shape } of this.parts) {
        for (const pin of shape.pins) {
          if (!pin.rail) {
            const at = (y + pin.y) * W + x + pin.x;
            const n = this.netOf(pin.net);
            n.pins.push(at);
            this.solid[at] = 0;
            this.hor[at] = this.ver[at] = n.id;
            this.busy[at] = (this.busy[at] & ~CLOSED) | HOR | VER;
            this.isPin[at]++;
            if (!pin.isGate) this.out[at] = pin.out;
          }
        }
      }
      for (const f of this.flags) this.put(f, true);
      for (const n of this.nets) this.mark(n, true);
    }

    put(f, isOn) {
      const { net, type, box, y } = f;
      const { width: W, rim, solid, under, busy, rows } = this;
      if (!box) return;
      for (let row = box[1]; row <= box[3]; row++) {
        // (which names are in a row)
        if (isOn) (rows[row] || (rows[row] = new Set())).add(f);
        else if (rows[row]) rows[row].delete(f);
      }
      if (type !== "port") {
        const [x0, , x1, y1] = box;
        const from = (y1 + 1) * W;
        const id = isOn ? this.netOf(net).id : 0;
        for (let k = from + x0; k <= from + x1; k++) {
          under[k] = id;
          if (isOn) busy[k] |= UNDER;
          else busy[k] &= ~UNDER;
        }
        return this.block(box, isOn ? 1 : 0);
      }
      this.block([box[0], y, box[2], y], isOn ? 1 : 0);
      for (const row of [y - 1, y + 1]) {
        for (let k = row * W + box[0], end = row * W + box[2]; k <= end; k++) {
          rim[k] += isOn ? 1 : -1;
          if (rim[k] || solid[k]) busy[k] |= CLOSED;
          else busy[k] &= ~CLOSED;
        }
      }
    }

    block([x0, y0, x1, y1], value) {
      const { width: W, solid, rim, busy } = this;
      for (let y = y0; y <= y1; y++) {
        for (let k = y * W + x0, end = y * W + x1; k <= end; k++) {
          solid[k] = value;
          if (value || rim[k]) busy[k] |= CLOSED;
          else busy[k] &= ~CLOSED;
        }
      }
    }

    isFree([x0, y0, x1, y1], isPort) {
      const { width: W, busy, solid, rim } = this;
      if (x0 < 1 || y0 < 1 || x1 > W - 2 || y1 > this.height - 2) return false;
      for (let y = y0; y <= y1; y++) {
        for (let k = y * W + x0, end = y * W + x1; k <= end; k++) {
          const what = busy[k];
          if (
            what &&
            (what & (HOR | VER) || solid[k] || (rim[k] && (!isPort || 2 * y === y0 + y1)))
          ) {
            return false;
          }
        }
      }
      return true;
    }

    // (nothing is in the row below but wires that cross it, or that are of this net)
    isClear([x0, , x1, y1], id) {
      const { hor } = this;
      for (let k = (y1 + 1) * this.width + x0, end = k + x1 - x0; k <= end; k++) {
        if (hor[k] && hor[k] !== id) return false;
      }
      return true;
    }

    // A wire that only passes takes one direction of a node; an end, a corner or a branch takes the
    // node
    mark(n, isOn) {
      const { hor, ver, busy, isPin } = this;
      const { id } = n;
      for (const [k, bits] of n.tree) {
        if (isPin[k]) continue;
        if (!isOn) {
          if (hor[k] === id) {
            hor[k] = 0;
            busy[k] &= ~HOR;
          }
          if (ver[k] === id) {
            ver[k] = 0;
            busy[k] &= ~VER;
          }
          continue;
        }
        if (bits !== UPRIGHT) {
          hor[k] = id;
          busy[k] |= HOR;
        }
        if (bits !== LEVEL) {
          ver[k] = id;
          busy[k] |= VER;
        }
      }
    }

    // The cheapest way from one of `starts` (node → bits), if it costs no more than `limit`: to one
    // of the `goals`, which are pins, or without them to a place that `place` accepts: it returns
    // what that costs in addition, or -1. (`edge`: all those places are in this column, and a way
    // comes there from the inside of the sheet.) What leads to the goals comes first: a way costs
    // at least the steps and bends to the nearest one. (Nearly all the time of a drawing goes into
    // this loop, so it calls nothing and leaves no garbage.) `wave`: the many pins of a net are
    // joined one after the other, and each search goes on where the last one stood. `nodes` have
    // come to the net since then: from there, some ways are shorter now. `size`: how much is held.
    // At the end it has to be put away (`calm`)
    search(id, starts, limit, goals, place, edge = -1, wave) {
      const { width: W, busy, hor, ver, under, out, goal } = this;
      const N = W * this.height;
      const steps = [1, W, -1, -W];
      if (N > SEARCHABLE) return undefined;
      if (desk.dist.length < N * 4) {
        desk.dist = new Int16Array(N * 5).fill(FAR);
        desk.from = new Uint8Array(N * 5);
      }
      if (desk.heads.length <= limit) desk.heads = new Int32Array(2 * limit + 1);
      const { dist, from, heads, go } = desk;
      const isNew = !wave || !wave.size;
      const count = !goals || wave ? 0 : goals.length;
      const gx = [];
      const gy = [];
      const nodes = isNew ? [...starts.keys()] : wave.nodes;
      for (let i = 0; i < count; i++) {
        gx.push(goals[i] % W);
        gy.push((goals[i] / W) | 0);
      }
      let { held, next } = desk;
      let size = isNew ? 0 : wave.size;
      let touched = 0;
      let whole = 0;
      let found = -1;
      if (isNew) heads.fill(-1, 0, limit + 1);
      for (let turn = 0; ; turn++) {
        let k;
        // the node to go on from, and what a step costs from there in each direction (`go`, 0:
        // there is none)
        let before;
        if (turn < nodes.length) {
          k = nodes[turn];
          if (busy[k] & (HOR | VER) && ((hor[k] && hor[k] !== id) || (ver[k] && ver[k] !== id))) {
            continue;
          }
          const bits = starts.get(k);
          const way = out[k];
          const first = STEP + (bits ? TEE : 0);
          before = START;
          for (let d = 0; d < 4; d++) {
            go[d] = bits & (1 << d) ? 0 : way >= 0 && d !== way ? first + SIDEWAYS : first;
          }
        } else {
          while (whole <= limit && heads[whole] < 0) whole++;
          if (whole > limit) break;
          const top = heads[whole];
          const s = held[top];
          heads[whole] = next[top];
          if (s < 0) {
            if (wave && !goal[~s >> 2]) continue;
            found = ~s;
            break;
          } // (else that pin is joined already)
          const cost = dist[s];
          if (cost < 0) continue; // (it has been there on a cheaper way)
          dist[s] = ~cost;
          k = s >> 2;
          before = s & 3;
          go[0] = go[1] = go[2] = go[3] = 0;
          if (
            !(busy[k] & (HOR | VER)) ||
            ((!hor[k] || hor[k] === id) && (!ver[k] || ver[k] === id))
          ) {
            // (else it only crosses a wire)
            const more = place
              ? place(k, before)
              : !goal[k]
                ? -1
                : out[k] >= 0 && before !== (out[k] ^ 2)
                  ? SIDEWAYS
                  : 0;
            if (more >= 0) {
              if (cost + more <= limit) {
                if (size === held.length) {
                  held = desk.held = longer(held);
                  next = desk.next = longer(next);
                }
                held[size] = ~s;
                next[size] = heads[cost + more];
                heads[cost + more] = size++;
              }
              if (goal[k]) continue;
            }
            go[(before + 1) & 3] = go[(before + 3) & 3] = cost + STEP + BEND;
          }
          go[before] = cost + STEP;
        }
        const y0 = count ? (k / W) | 0 : 0;
        const x0 = count ? k - y0 * W : 0;
        for (let d = 0; d < 4; d++) {
          let cost = go[d];
          if (!cost) continue;
          const m = k + steps[d];
          const what = busy[m];
          if (what) {
            if (what & CLOSED) continue;
            if (d & 1) {
              if (what & VER && ver[m] !== id) continue;
              if (what & HOR && hor[m] !== id) cost += CROSS;
            } else {
              if ((what & HOR && hor[m] !== id) || (what & UNDER && under[m] !== id)) continue;
              if (what & VER && ver[m] !== id) cost += CROSS;
            }
          }
          const s = m * 4 + d;
          const was = dist[s];
          // (from the later nodes of a wave there can be a cheaper way to where it was)
          if (cost > limit || (was <= cost && (was >= 0 || !wave || ~was <= cost))) continue;
          let all = cost;
          if (count) {
            const x = x0 + DX[d];
            const y = y0 + DY[d];
            let least = FAR;
            for (let i = 0; i < count; i++) {
              const dx = gx[i] - x;
              const dy = gy[i] - y;
              const far = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
              if (far >= least) continue;
              const isX = dx > 0 ? d === 0 : dx < 0 && d === 2;
              const isY = dy > 0 ? d === 1 : dy < 0 && d === 3;
              const bends = !far
                ? 0
                : dx && dy
                  ? isX || isY
                    ? 1
                    : 2
                  : isX || isY
                    ? 0
                    : (d & 1) === (dy ? 1 : 0)
                      ? 2
                      : 1;
              if (far + bends * BEND < least) least = far + bends * BEND;
            }
            all += least;
            if (all > limit) continue;
          } else if (edge >= 0) {
            const x = m % W;
            if (x !== edge) {
              all +=
                x > edge
                  ? x - edge + (d === 2 ? 0 : d ? BEND : 2 * BEND)
                  : edge - x + (d === 0 ? 0 : d === 2 ? 2 * BEND : BEND);
            }
            if (all > limit) continue;
          }
          if (was === FAR) touched++;
          dist[s] = cost;
          from[s] = before;
          if (size === held.length) {
            held = desk.held = longer(held);
            next = desk.next = longer(next);
          }
          held[size] = s;
          next[size] = heads[all];
          heads[all] = size++;
        }
      }
      desk.steps += touched;
      let way;
      if (found >= 0) {
        const path = []; // the states from its end to its start
        for (let s = found; ;) {
          path.push(s);
          const k = (s >> 2) - steps[s & 3];
          const before = from[s];
          if (before === START) {
            way = { path, start: k, end: found >> 2, dir: found & 3 };
            break;
          }
          s = k * 4 + before;
        }
      }
      if (wave) {
        Object.assign(wave, {
          size,
          nodes: way ? [way.start, ...way.path.map((s) => s >> 2)] : [],
        });
      } else Sheet.calm(size);
      return way;
    }
    static calm(size) {
      const { dist, held } = desk;
      for (let i = 0; i < size; i++) if (held[i] >= 0) dist[held[i]] = FAR;
    } // (the desk is empty again)

    static draw(tree, { path, start }) {
      const add = (k, bit) => tree.set(k, (tree.get(k) || 0) | bit);
      path.forEach((s, i) => {
        const d = s & 3;
        add(s >> 2, 1 << (d ^ 2));
        add(i + 1 < path.length ? path[i + 1] >> 2 : start, 1 << d);
      });
    }

    // Joins the pins of a net by wires that cost up to `farthest`, and returns the pieces. When it
    // is clear that the net costs `most` or more in the end, it returns nothing. (A search counts
    // up to 13 more than `measure`, and each way that starts at a corner, or a name there, can make
    // the net cheaper by 3.)
    connect(
      n,
      most = Infinity,
      farthest = (this.ctx.named.has(n.net) || n.isCut ? FARTHEST / 3 : FARTHEST) | 0,
    ) {
      const { goal } = this;
      const pieces = [];
      let rest = uniq(n.pins);
      let cost = 0; // of the pieces
      while (rest.length) {
        const tree = new Map([[rest.shift(), 0]]);
        let own = 0;
        let limit = Infinity;
        let wave = { size: 0 };
        for (const k of rest) goal[k] = 1;
        while (rest.length) {
          if (wave && rest.length <= AIMED) {
            Sheet.calm(wave.size);
            wave = undefined;
          } // (straight to the last ones)
          limit = Math.min(
            limit,
            farthest,
            most + 2 * SIDEWAYS,
            most - cost - own + 12 + 3 * rest.length,
          );
          const way =
            limit > 0 ? this.search(n.id, tree, limit, rest, undefined, -1, wave) : undefined;
          if (!way) break;
          if (wave) {
            // (a large net is not counted anew for each pin, but only where it is another one now)
            const nodes = uniq(wave.nodes);
            const costOf = () =>
              this.costOf(
                n,
                nodes.map((k) => [k, tree.get(k) || 0]),
              );
            const was = costOf();
            Sheet.draw(tree, way);
            own += costOf() - was;
          } else {
            Sheet.draw(tree, way);
            if (most < Infinity) own = this.costOf(n, tree);
          }
          goal[way.end] = 0;
          rest = rest.filter((k) => k !== way.end);
        }
        for (const k of rest) goal[k] = 0;
        if (wave) Sheet.calm(wave.size);
        pieces.push(tree);
        cost += own + (rest.length ? FARTHEST : 0);
        if (cost - 3 * rest.length - 3 >= most) return undefined;
      }
      n.pieces = pieces.length;
      n.tree =
        pieces.length > 1 ? new Map(pieces.flatMap((tree) => [...tree])) : pieces[0] || new Map();
      this.mark(n, true);
      return pieces;
    }

    // A name or a pin of the cell at the nearest place that is free for it, or an end at the edge
    // of the sheet. The way there costs no more than `limit`
    flag(n, tree, type, way, limit = Infinity) {
      const { width: W, busy } = this;
      const steps = [1, W, -1, -W];
      const isEnd = type === "west" || type === "east";
      const wide = isEnd ? 0 : flagWidth(n.net, type === "port", this.ctx);
      const accept = isEnd
        ? (k, d) =>
            (type === "west" ? d === 2 && k % W === 1 : d === 0 && k % W === W - 2) ? 0 : -1
        : (k, d) => {
            // (mostly something stands already where it would begin)
            if ((type === "port" && d & 1) || busy[k + steps[d]] & ~UNDER) return -1;
            const more =
              type === "port"
                ? way === "out"
                  ? d === 0
                    ? 0
                    : 12
                  : d === 2
                    ? 0
                    : 4
                : d & 1
                  ? 2
                  : 0;
            const box = flagBox(type, wide, k % W, (k / W) | 0, d);
            return this.isFree(box, type === "port") && (type === "port" || this.isClear(box, n.id))
              ? more
              : -1;
          };
      // (nor may the way to it run under it)
      const isUnder = ({ end, dir, path }) => {
        const [x0, y0, x1, y1] = flagBox(type, wide, end % W, (end / W) | 0, dir);
        return path.some((s) => {
          const k = s >> 2;
          return k % W >= x0 && k % W <= x1 && k >= y0 * W && k < (y1 + 1) * W;
        });
      };
      const not = new Set();
      const most = Math.min(limit, isEnd ? 3 * W : FARTHEST);
      const edge = !isEnd ? -1 : type === "west" ? 1 : W - 2;
      const find = () =>
        this.search(
          n.id,
          tree,
          most,
          undefined,
          not.size ? (k, d) => (not.has(k * 4 + d) ? -1 : accept(k, d)) : accept,
          edge,
        );
      const first = find();
      let found = first;
      while (!isEnd && found && isUnder(found) && not.size < 12) {
        not.add(found.end * 4 + found.dir);
        found = find();
      }
      if (!isEnd && (!found || isUnder(found))) found = first; // (still better than none)
      if (!found) return false;
      this.mark(n, false);
      Sheet.draw(tree, found);
      for (const [k, bits] of tree) n.tree.set(k, bits);
      this.mark(n, true);
      const x = found.end % W;
      const y = (found.end / W) | 0;
      const f = {
        net: n.net,
        type,
        way,
        x,
        y,
        d: found.dir,
        wide,
        box: isEnd ? undefined : flagBox(type, wide, x, y, found.dir),
      };
      this.addFlags(n, [f]);
      this.put(f, true);
      return true;
    }

    remove(n) {
      this.mark(n, false);
      n.tree = new Map();
      for (const f of n.flags) this.put(f, false);
      n.flags = [];
    }

    // A net anew. `most`: if it would cost that or more, this is not finished, and the answer is
    // false
    route(n, most) {
      this.remove(n);
      const pieces = this.connect(n, most);
      return pieces !== undefined && this.name(n, pieces, most);
    }

    name(n, pieces, most = Infinity) {
      const { ports, named, cut, ends } = this.ctx;
      const { width: W } = this;
      const isPort = ports.has(n.net);
      const way = ports.get(n.net);
      const end = ends && ends.get(n.net);
      n.isLost = false;
      if (
        !end &&
        !isPort &&
        !named.has(n.net) &&
        !cut.has(n.net) &&
        pieces.length < 2 &&
        n.pins.length > 1
      ) {
        return true;
      }
      const middle = (tree) => {
        let x = 0;
        for (const k of tree.keys()) x += k % W;
        return x / tree.size;
      };
      const into = n.into && (n.into.one.y + n.into.y) * W + n.into.one.x + n.into.x;
      const isNear = ([k]) =>
        Math.abs((k % W) - (into % W)) + Math.abs(((k / W) | 0) - ((into / W) | 0)) < 12;
      const order =
        pieces.length < 2
          ? pieces
          : [...pieces].sort(
              (a, b) =>
                b.has(into) - a.has(into) ||
                (end
                  ? b.size - a.size
                  : way === "out"
                    ? middle(b) - middle(a)
                    : middle(a) - middle(b)),
            );
      const flags = order.flatMap((tree, i) =>
        (i
          ? ["label"]
          : end
            ? order.length > 1
              ? [end, "label"]
              : [end]
            : [isPort ? "port" : "label"]
        ).map((type) => [tree, type]),
      ); // (one piece has the end; when there are more, all have the name)
      for (const [i, [tree, type]] of flags.entries()) {
        // (what makes a place for a name worse, up to 12, is not in `measure`)
        const left = most - this.measure(n) + 3 * (flags.length - i - 1);
        if (left < -2) return false;
        if (
          (type === "port" &&
            tree.has(into) &&
            this.flag(n, new Map([...tree].filter(isNear)), type, way, left + 21)) ||
          this.flag(n, tree, type, way, left + 21)
        ) {
          continue;
        }
        n.isLost = true;
        if (this.measure(n) >= most) return false;
      }
      return true;
    }

    crossings(n) {
      let count = 0;
      for (const [k, bits] of n.tree) {
        if (
          (bits === LEVEL && this.ver[k] && this.ver[k] !== n.id) ||
          (bits === UPRIGHT && this.hor[k] && this.hor[k] !== n.id)
        ) {
          count++;
        }
      }
      return count;
    }

    // What a net costs as it is drawn: length, corners, branches, crossings, and what the names
    // stand for. (Without a name that it needs the drawing would be wrong: no better way of the
    // others is worth that)
    measure(n) {
      return (n.pieces - 1) * FARTHEST + (n.isLost ? 1e6 : 0) + this.costOf(n, n.tree);
    }
    costOf({ id }, tree) {
      const { hor, ver } = this;
      let cost = 0;
      for (const [k, bits] of tree) {
        cost += (bits & 1 ? STEP : 0) + (bits & 2 ? STEP : 0);
        if (bits === LEVEL) {
          if (ver[k] && ver[k] !== id) cost += CROSS;
        } else if (bits === UPRIGHT) {
          if (hor[k] && hor[k] !== id) cost += CROSS;
        } else cost += COSTS[bits];
      }
      return cost;
    }

    // Every net once, those with short ways first, and the names and pins when all wires are there;
    // then each net again, now that the others are there
    routeAll(turns = 3, budget = Infinity) {
      const { width: W } = this;
      const span = (n) => {
        let x0 = 1e9;
        let x1 = 0;
        let y0 = 1e9;
        let y1 = 0;
        for (const k of n.pins) {
          const x = k % W;
          const y = (k / W) | 0;
          x0 = Math.min(x0, x);
          x1 = Math.max(x1, x);
          y0 = Math.min(y0, y);
          y1 = Math.max(y1, y);
        }
        if (!n.isCut) {
          n.least = Math.max(n.least, x1 - x0 + y1 - y0 + (x1 > x0 && y1 > y0 ? BEND : 0));
        }
        return x1 - x0 + y1 - y0;
      };
      const order = this.nets
        .filter((n) => n.pins.length && !n.isFixed)
        .map((n) => [span(n), n])
        .sort((a, b) => a[0] - b[0] || a[1].pins.length - b[1].pins.length)
        .map(([, n]) => n);
      const fresh = order.filter((n) => !n.tree.size).map((n) => [n, this.connect(n)]);
      for (const [n, pieces] of fresh) this.name(n, pieces);
      const end = desk.steps + budget;
      for (let k = 0, better = true; k < turns && better; k++) {
        better = false;
        for (const n of order) {
          if (desk.steps < end && this.measure(n) > n.least && this.attempt([n])) better = true;
        }
      }
      if (this.isTight) this.rescue();
    }

    get isTight() {
      return this.nets.some((n) => n.isLost);
    }

    // These nets anew, in this order; back to what was if that is no better. (`least` is what a net
    // costs at least, on an empty sheet: so it is often clear before the end that this does not
    // help.)
    attempt(nets) {
      const key = nets.map((n) => n.id).join();
      if (this.tried.get(key) === this.changes) return false;
      const was = nets.map((n) => ({
        n,
        tree: n.tree,
        pieces: n.pieces,
        isLost: n.isLost,
        flags: n.flags,
      }));
      const costOf = () => nets.reduce((sum, n) => sum + this.measure(n), 0);
      const before = costOf();
      let left = before - nets.reduce((sum, n) => sum + n.least, 0);
      for (const n of nets) this.remove(n);
      for (const n of nets) {
        if (!this.route(n, left + n.least)) left = 0;
        else left -= this.measure(n) - n.least;
        if (left <= 0) break;
      }
      if (left > 0 && costOf() < before) {
        this.changes++;
        return true;
      }
      for (const n of nets) this.remove(n);
      for (const { n, tree, pieces, isLost, flags } of was) {
        Object.assign(n, { tree, pieces, isLost });
        this.addFlags(n, flags);
        for (const f of flags) this.put(f, true);
        this.mark(n, true);
      }
      this.tried.set(key, this.changes);
      return false;
    }

    // The nets that are where these wires and names of net n would be
    inWay(n, tree, flags) {
      const { width: W } = this;
      const there = new Set();
      const look = (k) => {
        for (const id of [this.hor[k], this.ver[k]]) {
          if (id && id !== n.id) there.add(this.nets[id - 1]);
        }
        if (this.busy[k] & CLOSED) {
          const x = k % W;
          for (const f of this.rows[(k / W) | 0] || []) {
            if (f.net !== n.net && x >= f.box[0] && x <= f.box[2]) there.add(this.netOf(f.net));
          }
        }
      };
      for (const k of tree.keys()) look(k);
      for (const f of flags) {
        if (f.box) {
          for (let y = f.box[1]; y <= f.box[3]; y++) {
            for (let x = f.box[0]; x <= f.box[2]; x++) look(y * W + x);
          }
        }
      }
      return [...there].filter((m) => !m.isFixed);
    }

    // A net that makes a detour goes first, and what is on its best way makes room
    untangle(budget = Infinity) {
      const end = desk.steps + budget;
      const all = this.nets.filter((n) => n.pins.length && !n.isFixed && n.tree.size);
      const best = new Map();
      const others = this.empty();
      for (const n of all) {
        if (desk.steps > end) return;
        const alone = others.nets[n.id - 1];
        others.route(alone);
        n.least = others.measure(alone);
        best.set(n, { tree: alone.tree, flags: alone.flags });
        others.remove(alone);
      }
      const excess = (n) => this.measure(n) - n.least;
      for (const n of all.filter((n) => excess(n) > 6).sort((a, b) => excess(b) - excess(a))) {
        const { tree, flags } = best.get(n);
        const list = this.inWay(n, tree, flags);
        for (const m of [
          ...list.slice(0, 5).map((m) => [n, m]),
          ...(list.length > 1 && list.length < 5 ? [[n, ...list]] : []),
        ]) {
          if (desk.steps > end || excess(n) <= 6) break;
          this.attempt(m);
        }
      }
    }

    // Where a name found no place, what is in its way makes room, and finds its own way again after
    // it
    rescue() {
      const {
        width: W,
        ctx: { ports, ends },
      } = this;
      const lost = this.nets.filter((n) => n.isLost);
      const others = lost.length && this.empty();
      for (const n of lost) {
        const own = n.flags;
        const end = ends && ends.get(n.net);
        const isDone = own.some((f) => f.type !== "label");
        const there = new Set();
        for (const tree of this.piecesOf(n)) {
          if (own.some((f) => tree.has(f.y * W + f.x))) continue;
          const alone = others.nets[n.id - 1];
          others.flag(
            alone,
            new Map(tree),
            isDone ? "label" : end || (ports.has(n.net) ? "port" : "label"),
            ports.get(n.net),
          );
          for (const m of this.inWay(n, alone.tree, alone.flags)) there.add(m);
          others.remove(alone);
        }
        this.attempt([n, ...there]);
      }
    }

    // The same parts without a wire
    empty() {
      return new Sheet(this.width, this.height, this.parts, this.ctx);
    }

    // The wires of a net that hang together, from its pins
    piecesOf(n) {
      const steps = [1, this.width, -1, -this.width];
      const pieces = [];
      for (const pin of uniq(n.pins)) {
        if (pieces.some((tree) => tree.has(pin))) continue;
        const tree = new Map([[pin, n.tree.get(pin) || 0]]);
        for (const [k, bits] of tree) {
          for (let d = 0; d < 4; d++) {
            if (bits & (1 << d) && !tree.has(k + steps[d])) {
              tree.set(k + steps[d], n.tree.get(k + steps[d]));
            }
          }
        }
        pieces.push(tree);
      }
      return pieces;
    }

    // What the drawing costs as a whole
    total() {
      let sum = 0;
      for (const n of this.nets) sum += this.measure(n);
      return sum;
    }

    // The size without the rows and columns of the grid where nothing is but wires that cross them,
    // and where the others go
    compact() {
      const { width: W, height: H, solid, rim, under } = this;
      const full = { x: new Uint8Array(W), y: new Uint8Array(H) };
      for (const n of this.nets) {
        for (const [k, bits] of n.tree) {
          if (bits !== LEVEL) full.x[k % W] = 1;
          if (bits !== UPRIGHT) full.y[(k / W) | 0] = 1;
        }
        for (const k of n.pins) {
          full.x[k % W] = 1;
          full.y[(k / W) | 0] = 1;
        }
      }
      const keep = (size, other, at, isFull) => {
        const map = new Int32Array(size);
        let next = 1;
        let last = 0;
        for (let i = 1; i < size - 1; i++) {
          let must = isFull[i];
          for (let j = 1; j < other - 1 && !must; j++) {
            must =
              solid[at(i, j)] ||
              rim[at(i, j)] ||
              under[at(i, j)] ||
              (last && i + 1 < size - 1 && solid[at(last, j)] && solid[at(i + 1, j)])
                ? 1
                : 0;
          }
          map[i] = must ? next++ : -1;
          if (must) last = i;
        }
        map[size - 1] = next;
        return map;
      };
      const mx = keep(W, H, (x, y) => y * W + x, full.x);
      const my = keep(H, W, (y, x) => y * W + x, full.y);
      return { mx, my, width: mx[W - 1] + 1, height: my[H - 1] + 1 };
    }

    shrink() {
      const W = this.width;
      const { mx, my, width, height } = this.compact();
      if (width === W && height === this.height) return false;
      for (const one of this.parts) {
        // (all lines through the box of a part stay: any point of it tells where it goes)
        const [dx, dy] = one.shape.boxes[0];
        one.x = mx[one.x + dx] - dx;
        one.y = my[one.y + dy] - dy;
      }
      for (const n of this.nets) {
        const tree = new Map();
        for (const [k, bits] of n.tree) {
          const x = mx[k % W];
          const y = my[(k / W) | 0];
          if (x > 0 && y > 0) tree.set(y * width + x, bits);
        }
        n.tree = tree;
        for (const f of n.flags) {
          f.x = mx[f.x];
          f.y = my[f.y];
          if (f.box) f.box = flagBox(f.type, f.wide, f.x, f.y, f.d);
        }
      }
      Object.assign(this, { width, height });
      this.tried.clear();
      this.fill();
      return true;
    }
  }

  // ------------------------------------------------------------ 4. a drawing

  // Parts in rows and columns. What crosses more than some wires is a name at each of its pins, and
  // the others find their ways again without it. Fewer wires hold the parts together then: so all
  // are arranged once more, and the better one of the two is taken. (All budgets are in steps of
  // the search: about ten million of them take a second.)
  const MOST_CROSSINGS = 4;
  function drawSheet(parts, ctx) {
    ctx = Object.assign(Object.create(ctx), { cut: new Set(ctx.cut) });
    const start = desk.steps;
    let best;
    for (let turn = 1; ; turn++) {
      const sheet = arranged(parts, ctx);
      const count = ctx.cut.size;
      const most = () =>
        sheet.nets
          .filter((n) => !n.isCut && sheet.crossings(n) > MOST_CROSSINGS)
          .sort((a, b) => sheet.crossings(b) - sheet.crossings(a));
      // (first: on a smaller sheet each search has less to look at)
      if (!sheet.isTight) sheet.shrink();
      finish(sheet, 6e5);
      let bad = most();
      if (!bad.length && !sheet.isDone) {
        finish(sheet, 1e6);
        bad = most();
      }
      for (; bad.length; bad = most()) {
        for (const n of bad.slice(0, Math.ceil(bad.length / 2))) {
          ctx.cut.add(n.net);
          n.isCut = true;
          sheet.route(n);
        }
        finish(sheet, 3e5);
      }
      if (!best || score(sheet) < score(best)) best = sheet;
      if (ctx.cut.size === count || (turn > 1 && !best.isTight) || desk.steps > start + 4e7) {
        return best;
      } // (more turns only where a name has no place)
    }
  }

  // That arrangement which has the best wires, in several lines if one is too long for the window.
  // (`tight` is where the columns stand without the empty room between them.) When a name finds no
  // place, once more with more room.
  function arranged(parts, ctx) {
    const groups = toGroups(parts, ctx);
    followSignals(parts, ctx);
    const rows = toRows(groups, ctx.isApart);
    const { found, bars } = arrange(groups, rows, ctx);
    const nets = new Set();
    for (const p of parts) {
      eachPin(p, (net) => {
        if (!ctx.isSupply(net)) nets.add(net);
      });
    }
    const widest = Math.max(4, ...[...nets].map((net) => flagWidth(net, ctx.ports.has(net), ctx)));
    const end = desk.steps + 2e6;
    let best;
    for (const one of parts.length > 60
      ? found.slice(0, 1)
      : found.filter((o) => o.value < found[0].value + 60).slice(0, 5)) {
      if (best && desk.steps > end) break;
      const sheet = lay([one.take()], bars, rows, ctx, 0, widest + 6);
      const cost = sheet.total() + one.taste;
      if (!best || cost < best.cost) best = { cost, sheet, one };
    }
    let lines = [best.one.take()];
    let at;
    const { like } = ctx;
    const wanted = like && !like.isBoard && like.lines;
    const scoreOf = (sheet, count) => (count === wanted ? KEPT : 1) * score(sheet);
    const { width, mx } = best.sheet.compact();
    const tight = new Map(
      best.sheet.parts.map(({ p, x, shape }) => [p, mx[x + shape.boxes[0][0]] - shape.boxes[0][0]]),
    );
    for (const count of [2, 3]) {
      if ((width > 110 * (count - 0.75) || count === wanted) && groups.length >= count) {
        const more = toLines(best.one.take(), rows, count, ctx, tight);
        const sheet = lay(more, bars, rows, ctx, 0, widest + 6, tight);
        if (scoreOf(sheet, count) < 0.95 * scoreOf(best.sheet, lines.length)) {
          best.sheet = sheet;
          lines = more;
          at = tight;
        }
      }
    }
    for (const air of [6, 2 * widest]) {
      if (best.sheet.isTight) {
        best.one.take();
        best.sheet = lay(lines, bars, rows, ctx, air, widest + 6, at);
      }
    }
    return best.sheet;
  }

  // What a sheet costs to read. It is fitted into a window of about 110 x 70: if it is much larger,
  // its text gets small
  const score = (sheet) => {
    const { width, height } = sheet.compact();
    return (
      sheet.total() +
      3 * Math.max(width, 1.7 * height) +
      600 * Math.max(0, width / 110 - 1.25, height / 70 - 1.25)
    );
  };

  // A long row of groups goes on in a second or third line, like a text: where few nets go across
  function toLines(groups, rows, count, ctx, at) {
    place(groups, rows, 4);
    for (const g of groups) for (const c of g.columns) c.x = at.get(c.parts[0]);
    const spans = new Map();
    const left = groups.map((g) => Math.min(...g.columns.map((c) => c.x - Math.max(...c.left))));
    const right = groups.map((g) => Math.max(...g.columns.map((c) => c.x + Math.max(...c.right))));
    groups.forEach((g, k) => {
      for (const p of g.parts) {
        eachPin(p, (net) => {
          if (!ctx.isApart(net) && !ctx.cut.has(net)) {
            spans.set(net, [(spans.get(net) || [k])[0], k]);
          }
        });
      }
    });
    const across = groups.map(
      (_, k) => [...spans.values()].filter(([first, last]) => first < k && last >= k).length,
    );
    const there = groups.map((g) =>
      ctx.like && !ctx.like.isBoard && ctx.like.lines === count
        ? wasAt(g.parts, ctx, "line")
        : undefined,
    );
    const moved = (k, line) => (there[k] === undefined ? 0 : 100 * Math.abs(there[k] - line));
    let best;
    const cut = (from, ends, wide, cost) => {
      const isLast = ends.length === count - 1;
      for (
        let to = isLast ? groups.length : from + 1;
        to <= groups.length - (isLast ? 0 : 1);
        to++
      ) {
        const w = Math.max(
          wide,
          Math.max(...right.slice(from, to)) - Math.min(...left.slice(from, to)),
        );
        const sum = there
          .slice(from, to)
          .reduce(
            (sum, _, k) => sum + moved(from + k, ends.length),
            cost + (isLast ? 0 : 50 * across[to]),
          );
        if (!isLast) cut(to, [...ends, to], w, sum);
        else if (!best || sum + 8 * w < best.cost) best = { cost: sum + 8 * w, ends };
      }
    };
    cut(0, [], 0, 0);
    return [0, ...best.ends].map((from, k) => groups.slice(from, best.ends[k]));
  }

  function finish(sheet, budget) {
    const end = desk.steps + budget;
    for (let k = 0; k < 3; k++) {
      sheet.untangle(end - desk.steps);
      sheet.routeAll(2, end - desk.steps);
      if (!sheet.shrink()) break;
    }
    sheet.isDone = desk.steps < end;
    sheet.rescue();
    return sheet;
  }

  // The groups of each line beside each other, the lines below each other, and the wires of all
  function lay(lines, bars, rows, ctx, air, margin, at) {
    const count = new Array(rows + 1).fill(0);
    const tops = [];
    const placed = [];
    for (const row of bars.values()) count[row]++;
    let y = 0;
    for (let r = 0; r <= rows; r++) {
      y += (r === 0 || r === rows ? 7 + count[r] : 8 + 2 * Math.min(5, count[r])) + (air >> 1);
      tops.push(y);
      y += 6;
    }
    const spanOf = (p) => tops[p.row + p.span - 1] + 6 - tops[p.row];
    for (const g of lines.flat()) {
      for (const p of g.parts) {
        if (p.dir === "x") {
          for (let more = p.height - 6 - spanOf(p), r = p.row + 1; more > 0 && r <= rows; r++) {
            tops[r] += more;
          }
        }
      }
    }
    let width = 0;
    let height = 0;
    for (const [line, groups] of lines.entries()) {
      place(groups, rows, 4 + air);
      const columns = groups.flatMap((g) => g.columns);
      if (at) {
        columns
          .map((c) => [c, at.get(c.parts[0])])
          .sort((a, b) => a[1] - b[1])
          .forEach(([c, x], k) => {
            c.x = x + (1 + air) * k;
          });
      }
      const left = Math.min(...columns.map((c) => c.x - Math.max(...c.left)));
      const right = Math.max(...columns.map((c) => c.x + Math.max(...c.right)));
      for (const c of columns) {
        for (const p of c.parts) {
          const turn = (p.turn = !!c.turn);
          const y =
            tops[p.row] +
            (p.dir === "x"
              ? (spanOf(p) - p.height) >> 1
              : p.dir === "v"
                ? 0
                : p.gate === undefined
                  ? 3
                  : p.flip
                    ? 1
                    : 5);
          placed.push({
            p,
            line,
            state: { flip: p.flip, turn },
            x: c.x - left + margin,
            y: height + y,
          });
        }
      }
      width = Math.max(width, right - left + 2 * margin);
      height += tops[rows] + 6 + (air >> 1);
    }
    const sheet = new Sheet(width, height, placed, ctx);
    for (const n of sheet.nets) n.isCut = ctx.cut.has(n.net);
    sheet.routeAll();
    return sheet;
  }

  // The names of the nets that have none yet, over one of their wires. The voltage is behind the
  // name, or there is only the voltage (`isBare`): between two devices in series, and where both do
  // not fit
  function nameNets(sheet) {
    const { width: W, height: H, ctx } = sheet;
    const names = [];
    const shown = new Set(sheet.flags.filter((f) => f.box).map((f) => f.net));
    const bodies = new Set(sheet.parts.filter(({ p }) => hasLead(p)).map(({ p }) => p.body));
    // (nothing else can be there, but a voltage)
    const edges = { 0: new Uint8Array(W), [H - 1]: new Uint8Array(W) };
    const isFree = (box) =>
      ctx.hasPoint && edges[box[1]]
        ? box[0] > 0 && box[2] < W - 1 && !edges[box[1]].subarray(box[0], box[2] + 1).includes(1)
        : sheet.isFree(box);
    // (its name stands at a body, or a bus has it: so it has to be found at the wire too)
    const isElsewhere = (n) => bodies.has(n.net) || ctx.bits.has(n.net);
    const along = (n, wide) => {
      // over a level wire; when there are voltages, or the name has to be there, also under it
      let best;
      for (const [k, bits] of n.tree) {
        if (!(bits & 1)) continue;
        const x = k % W;
        const y = (k / W) | 0;
        const first = x + (bits & 8 ? 1 : 0);
        let end = x;
        for (let m = k; n.tree.get(m) & 1; m++) end++;
        for (const side of ctx.hasPoint || ctx.bits.has(n.net) ? [-1, 1] : [-1]) {
          const score =
            Math.min(end - x, wide + 2) - 3 * Math.max(0, x + wide - end) - (side > 0 ? 2 : 0);
          const box = [first, y + side, x + wide, y + side]; // it may be longer than the wire
          if (
            end - x < 2 ||
            (best && score <= best.score) ||
            !isFree(box) ||
            (x + wide > end && !sheet.isFree([end + 1, y, x + wide, y])) ||
            (side > 0 && !sheet.isClear(box, n.id))
          ) {
            continue;
          }
          best = { score, x: x + (bits & 8 ? 0.6 : 0.2), y: y + (side < 0 ? -0.35 : 1.15), box };
        }
      }
      return best;
    };
    const beside = (n, wide) => {
      // an upright wire, near its middle
      const middle = n.pins.reduce((sum, k) => sum + ((k / W) | 0), 0) / n.pins.length;
      let best;
      for (const [k, bits] of n.tree) {
        const x = k % W;
        const y = (k / W) | 0;
        if (bits & LEVEL) continue;
        for (const isLeft of [false, true]) {
          const score = -Math.abs(y - middle) - (isLeft ? 0.5 : 0);
          const box = isLeft ? [x - wide, y, x - 1, y] : [x + 1, y, x + wide, y];
          if ((!best || score > best.score) && sheet.isFree(box) && sheet.isClear(box, n.id)) {
            best = {
              score,
              x: x + (isLeft ? -0.4 : 0.4),
              y: y + 0.35,
              anchor: isLeft ? "end" : "start",
              box,
            };
          }
        }
      }
      return best;
    };
    for (const n of [
      ...sheet.nets.filter(isElsewhere),
      ...sheet.nets.filter((n) => !isElsewhere(n)),
    ]) {
      if (shown.has(n.net) || n.pins.length < 2) continue;
      const isInSeries =
        n.pins.length === 2 && n.pins.every((k) => sheet.out[k] & 1 && sheet.out[k] > 0);
      const volts = voltWidth(n.net, ctx);
      const wide = Math.ceil((style.measure(n.net, 10) + volts + 4) / G);
      let place =
        ((!isInSeries || isElsewhere(n)) && along(n, wide)) || (isElsewhere(n) && beside(n, wide));
      const isBare = !place;
      if (isBare && volts) {
        place = beside(n, Math.ceil((volts + 2) / G)) || along(n, Math.ceil((volts + 2) / G));
      }
      if (!place) continue;
      if (edges[place.box[1]]) edges[place.box[1]].fill(1, place.box[0], place.box[2] + 1);
      sheet.block(place.box, 1);
      names.push({
        net: n.net,
        x: place.x * G,
        y: place.y * G,
        anchor: place.anchor || "start",
        isBare,
      });
    }
    return names;
  }

  // The body of a transistor, as it is drawn, and its pin
  function bodyOf(p, { pins, flip }, ctx) {
    const tie = tieOf(p);
    const source = pins["ab".indexOf(tie)];
    const [x, y] = tie
      ? source.slice(1, 3)
      : p.dir === "v"
        ? [flip ? -G : G, 3 * G]
        : [3 * G, flip ? -G : G];
    pins.push(["b", x, y, p.body]);
    // (a pin of the cell that only bodies are on, `VPB` of a standard cell, is one of its supplies)
    ctx.used ||= new Set(
      ctx.elements
        .flatMap((e) => e.pins.filter((_, k) => e.kind !== "mosfet" || k !== 3))
        .map((pin) => pin[1]),
    );
    return {
      net: p.body,
      tie,
      isSupply: ctx.isSupply(p.body) || (ctx.ports.has(p.body) && !ctx.used.has(p.body)),
      isBare: ctx.isBare(p.body),
    };
  }

  // The sheet as shapes, in px
  function toDrawing(sheet) {
    const { width: W } = sheet;
    const wires = [];
    const dots = [];
    const supplies = [];
    const ports = [];
    const labels = nameNets(sheet);
    for (const n of sheet.nets) {
      const runs = [];
      for (const [k, bits] of n.tree) {
        const x = k % W;
        const y = (k / W) | 0;
        for (const [bit, back, step] of [
          [1, 4, 1],
          [2, 8, W],
        ]) {
          // each straight run from its first node
          if (!(bits & bit) || bits & back) continue;
          let m = k;
          while (n.tree.get(m) & bit) m += step;
          runs.push([x, y, m % W, (m / W) | 0]);
        }
        if (ARMS[bits] + sheet.isPin[k] > 2) dots.push({ net: n.net, x: x * G, y: y * G });
      }
      if (runs.length) {
        wires.push({
          net: n.net,
          isBus: /[<[]\d+[:…]\d+[>\]]/.test(n.net),
          pieces: runs.map((run) => run.map((v) => v * G)),
          d: runs
            .map(([x, y, u, v]) => `M${x * G} ${y * G}` + (y === v ? `H${u * G}` : `V${v * G}`))
            .join(""),
        });
      }
    }
    for (const f of sheet.flags) {
      const [x, y] = [f.x * G, f.y * G];
      if (f.type === "port") {
        ports.push({
          net: f.net,
          x,
          y,
          side: f.d === 0 ? 1 : -1,
          way: f.way,
          width: pinWidth(f.net) * G,
          isOpen: (sheet.ctx.buses.get(f.net) || [f.net]).some((net) => sheet.ctx.open.has(net)),
        });
      } else if (f.type === "label") {
        labels.push({
          net: f.net,
          anchor: f.d & 1 ? "middle" : f.d ? "end" : "start",
          x: x + (f.d & 1 ? 0 : f.d ? -3 : 3),
          y: y + (f.d & 1 ? (f.d === 3 ? -6.5 : 13.5) : 3.5),
        });
      }
    }
    const parts = sheet.parts.map(({ p, line, x, y, shape, state }) => {
      for (const pin of shape.pins) {
        if (pin.rail) {
          supplies.push({
            ...pin.rail,
            net: pin.net,
            x: (x + pin.x) * G,
            y: (y + pin.y) * G,
            shift: pin.rail.shift * G,
          });
        }
      }
      const pinName = (q) =>
        p.dir === "x"
          ? q.pin
          : p.kind === "mosfet"
            ? q.isGate
              ? "g"
              : "channel"
            : p.gate === undefined
              ? "two"
              : p.e.pins[q.isGate ? 1 : q.pin === p.sourceAt ? 2 : 0][0];
      const [x0, y0, x1, y1] = [0, 1, 2, 3].map(
        (k) => Math[k < 2 ? "min" : "max"](...shape.boxes.map((b) => b[k])) * G,
      );
      const top = p.dir === "h" ? 8 : 4; // (the name of a level one is at the top)
      const one = {
        name: p.name,
        e: p.e,
        kind: p.kind,
        polarity: p.polarity,
        dir: p.dir,
        flip: !!state.flip,
        sourceAt: p.sourceAt,
        first: p.first,
        turn: state.turn,
        ...(line && { line }),
        ...(p.piece !== undefined && { piece: p.piece }),
        lines: p.lines,
        hasValue: !!p.value,
        x: x * G,
        y: y * G,
        hit: { x: x0 - 4, y: y0 - top, width: x1 - x0 + 8, height: y1 - y0 + top + 4 },
        pins: shape.pins.map((q) => [pinName(q), q.x * G, q.y * G, q.net, q.text]),
      };
      if (p.body !== undefined) one.body = bodyOf(p, one, sheet.ctx);
      return p.dir === "x"
        ? Object.assign(one, {
            width: p.width * G,
            height: p.height * G,
            rails: p.rails,
            count: p.e.count,
          })
        : one;
    });
    const { notes } = sheet.ctx;
    const height = (sheet.height + 1.5 * notes.length) * G;
    return {
      width: Math.max(W * G, ...notes.map((text) => style.measure(text, 10) + 20)),
      height,
      parts,
      wires,
      dots,
      labels,
      supplies,
      ports,
      notes: notes.map((text, k) => ({ text, x: 10, y: height - 15 * (notes.length - k) + 5 })),
    };
  }

  // ------------------------------------------------------------- 5. a board

  // A level with many parts is a board: each group of devices and each block is a small sheet of
  // its own. ELK puts these into layers along the signals and draws the wires between them. All
  // sizes that it gets are on the grid, so all that it returns is on the grid too. What no wire
  // joins is put beside each other here (`pack`): there can be thousands of it.
  const BOARD = {
    "elk.algorithm": "layered",
    "elk.direction": "RIGHT",
    "elk.edgeRouting": "ORTHOGONAL",
    "elk.padding": "[top=20,left=20,bottom=20,right=20]",
    "elk.spacing.nodeNode": "40",
    "elk.layered.spacing.nodeNodeBetweenLayers": "40",
    "elk.spacing.edgeNode": "20",
    "elk.layered.spacing.edgeNodeBetweenLayers": "20",
    "elk.spacing.edgeEdge": "10",
    "elk.layered.spacing.edgeEdgeBetweenLayers": "10",
  };
  const AS_THERE = Object.fromEntries(
    ["cycleBreaking", "layering", "crossingMinimization"].map((step) => [
      `elk.layered.${step}.strategy`,
      "INTERACTIVE",
    ]),
  ); // (each node has its place already)

  // A block with a stub of wire, a name, or a pin of the cell at each of its pins
  function drawBlock(p, ctx) {
    const { ends, ports } = ctx;
    const all = [...p.west, ...p.east];
    const isTwice = uniq(all.map((q) => q.net)).length < all.length;
    const room = (list) =>
      Math.max(
        1,
        ...list.map((q) => (ends.has(q.net) ? 1 : flagWidth(q.net, ports.has(q.net), ctx) + 1)),
      ) + (isTwice ? 3 : 0);
    const [l, r] = [p.west, p.east].map(room);
    const more = isTwice ? 3 : 1;
    p.flip = false;
    const sheet = new Sheet(
      p.width + l + r + 3,
      p.height + 2 * more + 3,
      [{ p, state: { flip: false, turn: false }, x: 1 + l, y: 1 + more }],
      ctx,
    );
    sheet.routeAll(0);
    if (!sheet.nets.some((n) => n.isLost)) return sheet;
    // The wires between its own pins leave no room: each pin for itself, straight out
    const straight = sheet.empty();
    for (const n of straight.nets) straight.name(n, straight.connect(n, Infinity, 0));
    return straight;
  }

  // A list in parts whose members are almost equally wide: `widths` of a member are those of its
  // texts, in px, in the same order for all
  function alike(list, widths) {
    let most = 30;
    let at;
    let middle;
    widths(list[0]).forEach((_, k) => {
      let low = Infinity;
      let high = 0;
      for (const one of list) {
        const wide = widths(one)[k];
        if (wide < low) low = wide;
        if (wide > high) high = wide;
      }
      if (high - low > most) {
        most = high - low;
        at = k;
        middle = (low + high) / 2;
      }
    });
    return at === undefined
      ? [list]
      : [false, true].flatMap((isMore) =>
          alike(
            list.filter((one) => widths(one)[at] > middle === isMore),
            widths,
          ),
        );
  }

  // What a drawing of a group depends on, beside the ways in which its nets end: how it is made
  // (`kind`), and the widths of its texts
  const byName = new Intl.Collator("en", { numeric: true }).compare;
  function looksOf({ parts }, ctx) {
    const at = new Map();
    const sizes = new Map();
    const number = (map, key) => {
      if (!map.has(key)) map.set(key, map.size);
      return map.get(key);
    };
    const pin = (net) => (net === undefined ? -1 : number(at, net));
    const side = (list) => list.map((q) => [q.pin, q.text, q.y, pin(q.net)]);
    const how = parts.map((p) =>
      p.dir === "x"
        ? [p.e.cell, p.width, p.height, side(p.west), side(p.east)]
        : [
            p.kind,
            p.e.kind,
            p.polarity,
            p.dir,
            p.sourceAt,
            p.first,
            !!p.e.isControlled,
            p.value,
            p.lines.map((text) => !!text),
            number(sizes, p.size),
            pin(p.a),
            pin(p.b),
            pin(p.gate),
            pin(p.body),
          ],
    );
    const nets = [...at.keys()];
    const texts = [...parts.flatMap((p) => (p.dir === "x" ? [] : p.lines)), ...nets];
    return {
      kind: JSON.stringify([
        how,
        nets.map((net) => [ctx.rail(net), ctx.isBare(net), ctx.named.has(net), ctx.buses.has(net)]),
      ]),
      nets,
      texts,
      widths: texts.map((text) => style.measure(text, 10)),
    };
  }

  // The drawing of one group for another one that is made alike
  function renamed({ g, nets, sheet: { width, height, parts, flags, nets: all } }, one) {
    const net = new Map(nets.map((net, k) => [net, one.nets[k]]));
    const own = new Map(g.parts.map((p, k) => [p, one.g.parts[k]]));
    return {
      width,
      height,
      ctx: { ends: one.ends },
      flags: flags.map((f) => ({ ...f, net: net.get(f.net) })),
      nets: all.map((n) => ({ ...n, net: net.get(n.net) })),
      parts: parts.map(({ p, x, y, state, shape: { pins, boxes } }) => ({
        p: own.get(p),
        x,
        y,
        state,
        shape: { boxes, pins: pins.map((q) => ({ ...q, net: net.get(q.net) })) },
      })),
    };
  }

  // What no wire joins stands in rows, so that all of it fills a window well: the parts of what ELK
  // `made`, and the pieces that no wire leads to (`loose`). The highest are first, and beside one
  // there can be several below each other. What there are many of, as the cells of an array, comes
  // last: each array in rows of its own, in the order of the names, and its first devices in even
  // columns. `about` a piece tells its `array`, its name, and where its first device is
  function pack(made, loose, about, there) {
    const GAP = 40;
    const EDGE = 20;
    const MANY = 10;
    const { find, join } = union();
    const nodeOf = (end) => end.slice(0, end.indexOf(" "));
    const all = new Map();
    const kinds = new Map();
    const partOf = (id) => {
      const root = find(id);
      if (!all.has(root)) all.set(root, { nodes: [], points: [] });
      return all.get(root);
    };
    for (const { sources, targets } of made.edges) join(nodeOf(sources[0]), nodeOf(targets[0]));
    for (const node of [...made.children, ...loose]) partOf(node.id).nodes.push(node);
    for (const { sources, sections = [] } of made.edges) {
      for (const { startPoint, bendPoints = [], endPoint } of sections) {
        partOf(nodeOf(sources[0])).points.push(startPoint, ...bendPoints, endPoint);
      }
    }
    const parts = [...all.values()].map(({ nodes, points }) => {
      const corners = [
        ...points,
        ...nodes,
        ...nodes.map((n) => ({ x: n.x + n.width, y: n.y + n.height })),
      ];
      const xs = corners.map((p) => p.x);
      const ys = corners.map((p) => p.y);
      const x = Math.min(...xs);
      const y = Math.min(...ys);
      const [first] = nodes;
      const { array, name, ...at } = about(first.id);
      const kind = nodes
        .map((n) => [n.id[0] === "n" && about(n.id).array, n.x - first.x, n.y - first.y])
        .join();
      if (!kinds.has(kind)) kinds.set(kind, []);
      const one = {
        nodes,
        points,
        x,
        y,
        width: Math.max(...xs) - x,
        height: Math.max(...ys) - y,
        array,
        kind,
        name,
        at: [first.x + at.x - x, first.y + at.y - y],
      };
      kinds.get(kind).push(one);
      return one;
    });
    const isMany = ({ kind }) => kinds.get(kind).length > MANY;
    for (const list of kinds.values()) {
      if (isMany(list[0])) {
        // (one of them can have the pins of the cell: so all get the same room at each side)
        const [left, top, right, low] = [
          (one) => one.at[0],
          (one) => one.at[1],
          (one) => one.width - one.at[0],
          (one) => one.height - one.at[1],
        ].map((side) => Math.max(...list.map(side)));
        for (const one of list) {
          one.x -= left - one.at[0];
          one.y -= top - one.at[1];
          one.width = left + right;
          one.height = top + low;
        }
      }
    }
    parts.sort(
      (a, b) =>
        isMany(a) - isMany(b) ||
        (isMany(a) ? 0 : b.height - a.height) ||
        a.array - b.array ||
        (a.kind < b.kind ? -1 : a.kind > b.kind ? 1 : byName(a.name, b.name)),
    );
    const put = (wide) => {
      let x = 0;
      let y = 0;
      let high = 0;
      let w = 0;
      let h = 0;
      let most = 0;
      let before; // (x, y and high: of the row; w and h: of the column that is begun)
      for (const one of parts) {
        const isNew = one.kind !== before && isMany(one);
        if (h && !isNew && h + GAP + one.height <= high && x + one.width <= wide) h += GAP;
        else {
          if (w) x += w + GAP;
          w = h = 0;
          if (x && (isNew || x + one.width > wide)) {
            x = 0;
            y += high + GAP;
            high = 0;
          }
        }
        one.to = [x, y + h];
        w = Math.max(w, one.width);
        h += one.height;
        high = Math.max(high, h);
        most = Math.max(most, x + w);
        before = one.kind;
      }
      return { width: most + 2 * EDGE, height: y + high + 2 * EDGE };
    };
    const bestOf = () => {
      const most = parts.reduce((sum, one) => sum + one.width + GAP, 0);
      let least = Infinity;
      let best;
      for (let wide = Math.max(...parts.map((one) => one.width)); ; wide *= 1.1) {
        const { width, height } = put(wide);
        const size = Math.max(width, 1.7 * height) + (width + height) / 100;
        if (size < least) {
          least = size;
          best = wide;
        }
        if (wide > most) return put(best);
      }
    };
    // What stands beside or below something in the other drawing does so here, whatever size it has
    // now. What is new stands at the end
    const asThere = () => {
      let w = 0;
      let h = 0;
      const stands = (one, box) => {
        one.there = box;
        w = Math.max(w, box[2]);
        h = Math.max(h, box[3]);
      };
      for (const one of parts) {
        const known = one.nodes
          .filter(({ id }) => there.has(id))
          .map(({ id, width, height }) =>
            (([x, y]) => [x, y, x + width, y + height])(there.get(id)),
          );
        if (known.length) {
          stands(
            one,
            [0, 1, 2, 3].map((k) => Math[k < 2 ? "min" : "max"](...known.map((box) => box[k]))),
          );
        }
      }
      for (const one of parts) {
        if (!one.there) {
          const [x, y] = w > 1.7 * h ? [0, h] : [w, 0];
          stands(one, [x, y, x + one.width, y + one.height]);
        }
      }
      // Those that overlap in x (k = 0) or in y (k = 1), each time all that do
      const slices = (list, k) => {
        const all = [];
        let end = -Infinity;
        for (const one of [...list].sort((a, b) => a.there[k] - b.there[k])) {
          if (one.there[k] >= end) all.push([]);
          all.at(-1).push(one);
          end = Math.max(end, one.there[k + 2]);
        }
        return all;
      };
      // No line goes between them, neither upright nor level: then it is the one that cuts off the
      // least of them, and not only a few. Each is on the side where its middle is. (All of them in
      // one row would be a sheet that nobody can read)
      const halves = (list) => {
        let least = Infinity;
        let best;
        for (const k of [0, 1]) {
          const all = list
            .map((one) => [(one.there[k] + one.there[k + 2]) / 2, one])
            .sort((a, b) => a[0] - b[0]);
          const step = Math.ceil(all.length / 40);
          for (let n = step; n < all.length; n += step) {
            const line = (all[n - 1][0] + all[n][0]) / 2;
            const lost =
              list.reduce(
                (sum, { there }) =>
                  sum + Math.max(0, Math.min(line - there[k], there[k + 2] - line)),
                0,
              ) / Math.min(n, all.length - n);
            if (lost < least) {
              least = lost;
              best = [k, [all.slice(0, n), all.slice(n)].map((half) => half.map(([, one]) => one))];
            }
          }
        }
        return best;
      };
      const stand = (list, at, way, isWhole) => {
        if (list.length === 1) {
          [list[0].to] = [at];
          return [list[0].width, list[0].height];
        }
        const found = slices(list, way);
        const [k, all] = found.length === 1 && isWhole ? halves(list) : [way, found];
        const size = [0, 0];
        for (const own of all) {
          const its = stand(
            own,
            k ? [at[0], at[1] + size[1]] : [at[0] + size[0], at[1]],
            1 - k,
            all.length === 1,
          );
          size[k] += its[k] + GAP;
          size[1 - k] = Math.max(size[1 - k], its[1 - k]);
        }
        size[k] -= GAP;
        return size;
      };
      const [width, height] = stand(parts, [0, 0], 1, false);
      return { width: width + 2 * EDGE, height: height + 2 * EDGE };
    };
    Object.assign(made, there ? asThere() : bestOf(), {
      children: parts.flatMap((one) => one.nodes),
    });
    for (const { nodes, points, x, y, to } of parts) {
      for (const one of [...nodes, ...points]) {
        one.x += to[0] + EDGE - x;
        one.y += to[1] + EDGE - y;
      }
    }
  }

  // Where the nodes of a board stand in the other drawing (`like`): id → [x, y], of those that are
  // there
  function placesThere(nodes, pieces, pins, { parts, ports }) {
    const there = new Map();
    for (const { id, width } of nodes) {
      const k = +id.slice(1);
      const isPin = id[0] === "p";
      const known = !isPin && pieces[k].sheet.parts.find(({ p }) => parts.has(p.name));
      if (known) {
        const { x, y } = parts.get(known.p.name);
        there.set(id, [x - (known.x - 1) * G, y - (known.y - 1) * G]);
      } else if (isPin && ports.has(pins[k].net)) {
        const [x, y] = ports.get(pins[k].net);
        there.set(id, [x - (pins[k].isEast ? 0 : width), y - G]);
      }
    }
    return there;
  }
  // ELK gets them too. What is new stands behind that which leads to it; if that is not known,
  // before what it leads to
  function giveThem(children, edges, there) {
    const at = new Map(there);
    const wide = new Map(children.map(({ id, width }) => [id, width]));
    const nodeOf = ([end]) => end.slice(0, end.indexOf(" "));
    const ends = edges.map(({ sources, targets }) => [nodeOf(sources), nodeOf(targets)]);
    for (
      let open = ends, size = 0;
      at.size > size;
      open = open.filter(([a, b]) => !at.has(a) || !at.has(b))
    ) {
      size = at.size;
      for (const [a, b] of open) {
        if (at.has(a) && !at.has(b)) at.set(b, [at.get(a)[0] + wide.get(a) + 40, at.get(a)[1]]);
      }
      if (at.size === size) {
        for (const [a, b] of open) {
          if (at.has(b) && !at.has(a)) at.set(a, [at.get(b)[0] - wide.get(a) - 40, at.get(b)[1]]);
        }
      }
    }
    for (const one of children) [one.x, one.y] = at.get(one.id) || [0, 0];
  }

  // Which nets of a board are wires, and which are names. What goes to many places is a name at
  // each of them. The wires of a large level are a forest: trees of some groups each, which can be
  // drawn without a crossing. The rest are names, or wires if they are near.
  // (One gate less, and all of that can come out in another way: then others stand together. So the
  // wires of the other version come first, and its names stay names where nothing is new. And no
  // wire joins what is in two pieces there: some of its ends have the name then.) `nets`: net →
  // group → …. `cut`: the names. `endsOf`: the groups that the wire of a net joins
  function wiresOf(groups, nets, isLarge, { cut: already, like }) {
    const cut = new Set(already);
    const { find, join } = union();
    const size = new Map();
    const wired = like ? like.wired : new Map();
    const isWire = (net) => wired.get(net) === true;
    const known = (g) => like.parts.get((g.parts.find((p) => like.parts.has(p.name)) || {}).name);
    const isName = (net, on) => wired.get(net) === false && [...on.keys()].every(known);
    const there = new Map(like && isLarge ? groups.map((g) => [g, (known(g) || {}).piece]) : []);
    // tree → the piece that it is in there; net → its ends that have the name
    const apart = new Map();
    const endsOf = (net) =>
      [...nets.get(net).keys()].filter((g) => !(apart.get(net) || []).includes(g));
    for (const [net, on] of [...nets].sort(
      (a, b) => isWire(b[0]) - isWire(a[0]) || a[1].size - b[1].size,
    )) {
      const its = [...on.keys()].map((g) => there.get(find(g)));
      const count = (piece) => its.filter((one) => one === piece).length;
      const [main] = its.filter((piece) => piece !== undefined).sort((a, b) => count(b) - count(a));
      apart.set(
        net,
        [...on.keys()].filter((_, k) => its[k] !== undefined && its[k] !== main),
      );
      const ends = endsOf(net);
      const trees = isLarge ? uniq(ends.map(find)) : [];
      const sum = trees.reduce((n, tree) => n + (size.get(tree) || 1), 0);
      if (
        on.size > (isLarge ? 4 : 9) ||
        (isLarge && (trees.length < ends.length || sum > 60)) ||
        isName(net, on) ||
        ends.length < 2
      ) {
        if (on.size > 1) cut.add(net);
        continue;
      }
      for (const tree of trees) join(tree, trees[0]);
      size.set(find(ends[0]), sum);
      there.set(find(ends[0]), main);
    }
    return { cut, endsOf, isWire };
  }

  async function drawBoard(parts, ctx, elk) {
    const groups = toGroups(parts, ctx);
    const isLarge = groups.length > 150;
    const { like } = ctx;
    followSignals(parts, ctx);
    const nets = new Map(); // net → group → what the group does with it
    for (const g of groups) {
      for (const p of g.parts) {
        eachPin(p, (net, q, pin) => {
          if (ctx.isApart(net)) return;
          if (!nets.has(net)) nets.set(net, new Map());
          const role = roleOf(q, pin);
          const on = nets.get(net);
          on.set(g, Math.max(on.get(g) ?? -1, role || 0));
        });
      }
    }
    const { cut, endsOf, isWire } = wiresOf(groups, nets, isLarge, ctx);
    // The one group at which the pin of the cell stands, when its net is not a wire: that which
    // drives an output, or reads an input, but the current of a mirror comes in where its gate and
    // its drain are together
    const home = new Map();
    const isInto =
      (net) =>
      ([{ parts }]) =>
        parts.some((p) => p.gate === net && (p.a === net || p.b === net));
    for (const net of ctx.ports.keys()) {
      const on = nets.get(net);
      const isOut = ctx.ports.get(net) === "out";
      if (on) {
        home.set(
          net,
          ((!isOut && [...on].find(isInto(net))) ||
            [...on].sort((a, b) => (isOut ? b[1] - a[1] : a[1] - b[1]))[0])[0],
        );
      }
    }
    for (const g of groups) {
      for (const p of g.parts) {
        eachPin(p, (net) => {
          if (ctx.named.has(net) && !home.has(net)) home.set(net, g);
        });
      }
    }

    const cells = new Map();
    for (const g of groups) {
      if (g.isBlock) cells.set(g.parts[0].e.cell, (cells.get(g.parts[0].e.cell) || 0) + 1);
    }
    const isAlone = (g) =>
      // it may have its pins in any order
      g.isBlock && cells.get(g.parts[0].e.cell) === 1 && !(like && like.parts.has(g.parts[0].name));
    // The pieces, each with its drawing. Cells that are equal but for their names look alike: there
    // is one drawing for them all
    const looks = new Map();
    const drawn = new Map();
    const pieceOf = (g) => {
      const ends = new Map();
      const ports = new Map();
      const mine = new Set();
      const own = new Map(); // net → at a block, on which side
      for (const p of g.parts) {
        eachPin(p, (net, q, pin) => {
          if (!ctx.isSupply(net)) own.set(net, pin.isEast || own.get(net));
        });
      }
      for (const net of own.keys()) {
        const on = nets.get(net);
        const isWire = on && on.size > 1 && !cut.has(net) && endsOf(net).includes(g);
        if (isWire) ends.set(net, (g.isBlock ? own.get(net) : on.get(g) > 0) ? "east" : "west");
        else {
          if (ctx.ports.has(net) && home.get(net) === g) ports.set(net, ctx.ports.get(net));
          if (on && on.size > 1) mine.add(net);
        }
      }
      if (!looks.has(g)) looks.set(g, looksOf(g, ctx));
      const look = looks.get(g);
      return {
        g,
        ends,
        ports,
        cut: mine,
        ...look,
        how: look.nets
          .map(
            (net) =>
              ends.get(net) ||
              (ports.has(net) ? "port " + ports.get(net) : mine.has(net) ? "name" : ""),
          )
          .join(),
      };
    };
    const piecesOf = () => {
      const pieces = groups.map(pieceOf);
      const kinds = new Map();
      for (const one of pieces) {
        if (!kinds.has(one.kind)) kinds.set(one.kind, []);
        kinds.get(one.kind).push(one);
      }
      let array = 0;
      for (const all of kinds.values()) {
        for (const list of alike(all, (one) => one.widths)) {
          const most = list[0].widths.map((_, k) =>
            list.reduce((wide, one) => Math.max(wide, one.widths[k]), 0),
          );
          array++;
          for (const one of list) {
            const { g, ends, ports, cut, texts, kind, how } = one;
            const key = [kind, how, most].join();
            if (!drawn.has(key)) {
              const own = Object.assign(Object.create(ctx), { ends, ports, cut });
              longest = new Map();
              texts.forEach((text, k) =>
                longest.set(text, Math.max(longest.get(text) || 0, most[k])),
              );
              try {
                drawn.set(key, {
                  ...one,
                  sheet: g.isBlock ? drawBlock(g.parts[0], own) : drawSheet(g.parts, own),
                });
              } finally {
                longest = new Map();
              }
            }
            Object.assign(one, { array, sheet: renamed(drawn.get(key), one) });
          }
        }
      }
      return pieces;
    };

    let sheet;
    for (let turn = 0, isFirst = !isLarge && groups.some(isAlone); ; turn++) {
      let pieces = piecesOf();
      for (;;) {
        // a wire that finds no way out of its piece is a name
        const lost = pieces.flatMap(({ sheet }) =>
          sheet.nets.filter((n) => n.isLost && sheet.ctx.ends.has(n.net)).map((n) => n.net),
        );
        if (!lost.length) break;
        for (const net of lost) cut.add(net);
        pieces = piecesOf();
      }
      const loose = []; // what no wire leads to
      const children = pieces.flatMap(({ g, ends: own, sheet }, k) => {
        const ends = sheet.flags.filter((f) => !f.box);
        const width = (sheet.width - 3) * G;
        const height = (sheet.height - 3) * G;
        if (!own.size) return (loose.push({ id: "n" + k, x: 0, y: 0, width, height }), []);
        return {
          id: "n" + k,
          width,
          height,
          layoutOptions: {
            "elk.portConstraints": isFirst && isAlone(g) ? "FIXED_SIDE" : "FIXED_POS",
            "elk.spacing.portPort": "20",
          },
          ports: ends.map((f) => ({
            id: `n${k} ${f.net}`,
            x: f.type === "west" ? 0 : width,
            y: (f.y - 1) * G,
            width: 0,
            height: 0,
            layoutOptions: { "elk.port.side": f.type.toUpperCase() },
          })),
        };
      });
      const at = new Map(groups.map((g, k) => [g, k]));
      const edges = [];
      const pins = [];
      for (const [net, on] of nets) {
        if (on.size < 2 || cut.has(net)) continue;
        const way = ctx.ports.get(net);
        const list = endsOf(net)
          .sort((a, b) => on.get(b) - on.get(a))
          .map((g) => `n${at.get(g)} ${net}`);
        if (ctx.ports.has(net)) {
          const wide = flagWidth(net, true, ctx);
          const isEast = way === "out" || (way !== "in" && Math.max(...on.values()) > 0);
          const id = "p" + pins.length;
          pins.push({ net, way, isEast, wide });
          children.push({
            id,
            width: wide * G,
            height: 2 * G,
            layoutOptions: { "elk.portConstraints": "FIXED_POS" },
            ports: [
              {
                id: id + " ",
                x: isEast ? 0 : wide * G,
                y: G,
                width: 0,
                height: 0,
                layoutOptions: { "elk.port.side": isEast ? "WEST" : "EAST" },
              },
            ],
          });
          if (isEast) list.push(id + " ");
          else list.unshift(id + " ");
        }
        for (const to of list.slice(1)) {
          edges.push({
            id: "e" + edges.length,
            net,
            sources: [list[0]],
            targets: [to],
            layoutOptions: { "elk.edge.thickness": "0" },
          });
        }
      }
      const there =
        like && like.isBoard ? placesThere([...children, ...loose], pieces, pins, like) : undefined;
      const fast = {
        "elk.layered.nodePlacement.strategy":
          edges.length > 100 ? "BRANDES_KOEPF" : "NETWORK_SIMPLEX",
        ...(isLarge && { "elk.layered.thoroughness": "2" }),
        ...(there && AS_THERE),
      };
      if (there) giveThem(children, edges, there);
      const made = children.length
        ? await elk.layout({
            id: "board",
            layoutOptions: { ...BOARD, ...fast },
            children,
            edges: edges.map(({ net, ...e }) => e),
          })
        : { width: 0, height: 0, children, edges };
      if (isFirst) {
        isFirst = false;
        for (const node of made.children) {
          const g = node.id[0] === "n" && groups[+node.id.slice(1)];
          if (!g || !isAlone(g)) continue;
          const p = g.parts[0];
          const y = new Map(node.ports.map((q) => [q.id.slice(node.id.length + 1), q.y]));
          for (const list of [p.west, p.east]) byHeight(list, (q) => y.get(q.net));
          spread(p);
          looks.delete(g);
        }
        turn--;
        continue;
      }
      pack(
        made,
        loose,
        (id) => {
          const { g, sheet, array } = pieces[+id.slice(1)];
          const { x, y } = sheet.parts.find(({ p }) => p === g.parts[0]);
          return { array, name: g.parts[0].name, x: (x - 1) * G, y: (y - 1) * G };
        },
        there,
      );
      sheet = merge(pieces, pins, made, edges, ctx, cut);
      // The longest wires, and those with the most crossings, are names; without them the others
      // get shorter
      const worth = (n) =>
        (sheet.crossings(n) > MOST_CROSSINGS * (isLarge ? 1 : 1.5) ? 1000 : 0) +
        (sheet.measure(n) - (n.pieces - 1) * FARTHEST) / (nets.get(n.net).size - 1);
      const bad =
        turn < (isLarge ? 1 : 6)
          ? sheet.nets
              .filter((n) => !n.isCut && n.isBetween && !isWire(n.net) && worth(n) > FARTHEST)
              .sort((a, b) => worth(b) - worth(a))
          : [];
      if (!bad.length) break;
      for (const n of isLarge ? bad : bad.slice(0, Math.ceil(bad.length / 2))) cut.add(n.net);
    }
    // For another version: which nets are wires, and which are names; and what the wires join
    sheet.wired = [...nets].filter(([, on]) => on.size > 1).map(([net]) => [net, !cut.has(net)]);
    const last = union();
    const number = new Map(groups.map((g, k) => [g, k]));
    for (const net of nets.keys()) {
      if (!cut.has(net)) endsOf(net).forEach((g, _, [first]) => last.join(g, first));
    }
    for (const g of groups) for (const p of g.parts) p.piece = number.get(last.find(g));
    if (sheet.width * sheet.height > SEARCHABLE) return sheet;
    if (!isLarge) return finish(sheet, 1.5e6);
    sheet.routeAll(1, 2e7);
    sheet.shrink();
    sheet.rescue();
    return sheet;
  }

  // The pieces at the places that ELK gave them, and its wires, as one sheet
  function merge(pieces, pins, made, edges, ctx, cut) {
    const parts = [];
    const flags = [];
    const trees = new Map();
    const least = new Map();
    const W = Math.round(made.width / G) + 1;
    const H = Math.round(made.height / G) + 1;
    const add = (net, k, bits) => {
      if (!trees.has(net)) trees.set(net, new Map());
      const tree = trees.get(net);
      tree.set(k, (tree.get(k) || 0) | bits);
    };
    const node = new Map(
      made.children.map((c) => [c.id, [Math.round(c.x / G), Math.round(c.y / G)]]),
    );
    pieces.forEach(({ sheet }, i) => {
      const [x, y] = node.get("n" + i);
      const dx = x - 1;
      const dy = y - 1;
      for (const one of sheet.parts) parts.push({ ...one, x: one.x + dx, y: one.y + dy });
      for (const f of sheet.flags) {
        if (f.box) {
          flags.push({
            ...f,
            x: f.x + dx,
            y: f.y + dy,
            box: flagBox(f.type, f.wide, f.x + dx, f.y + dy, f.d),
          });
        }
      }
      for (const n of sheet.nets) {
        least.set(n.net, n.least);
        for (const [k, bits] of n.tree) {
          add(n.net, (((k / sheet.width) | 0) + dy) * W + (k % sheet.width) + dx, bits);
        }
      }
    });
    pins.forEach(({ net, way, isEast, wide }, i) => {
      const [x, y] = node.get("p" + i);
      const d = isEast ? 0 : 2;
      const at = isEast ? x : x + wide;
      flags.push({
        net,
        type: "port",
        way,
        x: at,
        y: y + 1,
        d,
        wide,
        box: flagBox("port", wide, at, y + 1, d),
      });
    });
    const between = new Set(edges.map((e) => e.net));
    made.edges.forEach((e, i) => {
      for (const { startPoint, bendPoints = [], endPoint } of e.sections || []) {
        const points = [startPoint, ...bendPoints, endPoint].map((q) => [
          Math.round(q.x / G),
          Math.round(q.y / G),
        ]);
        const { net } = edges[i];
        for (let k = 1; k < points.length; k++) {
          let [x, y] = points[k - 1];
          const [u, v] = points[k];
          const d = u > x ? 0 : u < x ? 2 : v > y ? 1 : 3;
          for (; x !== u || y !== v; x += DX[d], y += DY[d]) {
            add(net, y * W + x, 1 << d);
            add(net, (y + DY[d]) * W + x + DX[d], 1 << (d ^ 2));
          }
        }
      }
    });
    const sheet = new Sheet(
      W,
      H,
      parts,
      Object.assign(Object.create(ctx), { cut, ends: undefined }),
    );
    for (const n of sheet.nets) {
      n.isCut = cut.has(n.net);
      n.isBetween = between.has(n.net);
      // (all of it is in one piece)
      if (!n.isCut && !n.isBetween && !ctx.named.has(n.net)) n.least = least.get(n.net);
    }
    for (const one of parts) {
      if (
        one.p.gate !== undefined &&
        ctx.ports.has(one.p.gate) &&
        ctx.ports.get(one.p.gate) !== "out"
      ) {
        const {
          p,
          shape: { pins },
        } = one;
        const pin = pins.find((q) => !q.isGate && q.net === p.gate);
        const n = sheet.netOf(p.gate);
        // (the current of a mirror comes in where its gate and its drain are together)
        if (pin && !n.into) n.into = { one, x: pin.x, y: pin.y };
      }
    }
    for (const f of flags) sheet.addFlags(sheet.netOf(f.net), [f]);
    for (const n of sheet.nets) {
      Object.assign(
        n,
        prune(trees.get(n.net) || new Map(), [...n.pins, ...n.flags.map((f) => f.y * W + f.x)], W),
      );
    }
    sheet.fill();
    const named = new Set(flags.map((f) => f.y * W + f.x));
    for (const n of sheet.nets) {
      n.isLost =
        n.pieces > 1 &&
        sheet.piecesOf(n).some((tree) => ![...tree.keys()].some((k) => named.has(k)));
    }
    return sheet;
  }

  // Of the wires of a net only the shortest ways between its ends: two wires of one net can meet
  // twice
  function prune(tree, ends, W) {
    const steps = [1, W, -1, -W];
    const from = new Map();
    const kept = new Map();
    let pieces = 0;
    for (const end of ends) {
      if (from.has(end)) continue;
      from.set(end, -1);
      pieces++;
      for (let now = [end]; now.length;) {
        const next = [];
        for (const k of now) {
          for (let d = 0; d < 4; d++) {
            if (tree.get(k) & (1 << d) && !from.has(k + steps[d])) {
              from.set(k + steps[d], d);
              next.push(k + steps[d]);
            }
          }
        }
        now = next;
      }
    }
    const add = (k, bit) => kept.set(k, (kept.get(k) || 0) | bit);
    for (const end of ends) {
      if (!kept.has(end)) kept.set(end, 0);
      for (let k = end, d = from.get(k); d >= 0; d = from.get(k)) {
        const before = k - steps[d];
        const isDone = kept.get(k) & (1 << (d ^ 2));
        add(k, 1 << (d ^ 2));
        add(before, 1 << d);
        if (isDone) break;
        k = before;
      }
    }
    return { tree: kept, pieces: Math.max(1, pieces) };
  }

  // ---------------------------------------------------------- 6. the check, and all of it

  // What a finished sheet says, read from its wires and names alone, against the netlist. A drawing
  // must
  // never lie: so each one is checked, and the nets that it would show wrong are named. (Known is
  // only a bit of a bus between two gates so close to each other that its name has no room:
  // `labels` are those of the drawing)
  function check(sheet, labels) {
    const { width: W } = sheet;
    const steps = [1, W, -1, -W];
    const wrong = new Set();
    const row = new Map();
    const column = new Map();
    const told = new Set(labels.map(({ net }) => net));
    const take = (map, k, net) => {
      const other = map.get(k);
      if (other !== undefined && other !== net) wrong.add(net).add(other);
      map.set(k, net);
    };
    const pins = new Map(sheet.nets.map((n) => [n.net, []]));
    const named = new Map(sheet.nets.map((n) => [n.net, new Set()]));
    for (const f of sheet.flags) if (f.box) named.get(f.net).add(f.y * W + f.x);
    for (const { x, y, shape } of sheet.parts) {
      for (const pin of shape.pins) {
        if (!pin.rail) {
          const k = (y + pin.y) * W + x + pin.x;
          pins.get(pin.net).push(k);
          take(row, k, pin.net);
          take(column, k, pin.net);
        }
      }
    }
    for (const n of sheet.nets) {
      for (const [k, bits] of n.tree) {
        // two nets have a node in common only where they cross
        if (bits !== UPRIGHT) take(row, k, n.net);
        if (bits !== LEVEL) take(column, k, n.net);
      }
      const seen = new Set();
      const names = named.get(n.net);
      let pieces = 0;
      let bare = 0; // those of the wires, and those of them without a name
      for (const pin of pins.get(n.net)) {
        if (seen.has(pin)) continue;
        const list = [pin];
        let isNamed = false;
        seen.add(pin);
        for (const k of list) {
          if (names.has(k)) isNamed = true;
          for (let d = 0; d < 4; d++) {
            if (n.tree.get(k) & (1 << d) && !seen.has(k + steps[d])) {
              seen.add(k + steps[d]);
              list.push(k + steps[d]);
            }
          }
        }
        pieces++;
        if (!isNamed) bare++;
      }
      if (
        (pieces > 1 && bare) ||
        (sheet.ctx.ports.has(n.net) && !names.size) ||
        (sheet.ctx.bits.has(n.net) && !names.size && !told.has(n.net))
      ) {
        wrong.add(n.net);
      }
    }
    return [...wrong];
  }

  const FEW = 60; // devices that a sheet can hold
  // elements of a board that is drawn twice, if that can be more like the other version
  const SOME = 300;
  const MOST = 10000; // elements of one drawing: so many take 10 s, and nobody can read them
  // `hasPoint`: with room for the voltages and currents of an operating point (`pointOf`). `like`:
  // another version of it, as `placesOf` tells it. But for `sheet`, the router's grid, the answer
  // is all data: it can come from another thread
  async function layout(level, elk, hasPoint = false, like = undefined) {
    if (!like || !like.parts.length) return drawLevel(level, elk, hasPoint);
    const one = await drawLevel(level, elk, hasPoint, likeOf(like));
    const isSmall = level.elements.length <= 20;
    if (
      !one ||
      !(isSmall || ((!one.isBoard || level.elements.length <= SOME) && movedIn(one, like)))
    ) {
      return one;
    }
    // (among few elements one can be all that holds two halves together. Where it is missing they
    // stand apart, and with it that is no good drawing: its wires are longer than those of both.
    // And where only a value is different, it can be more like the other one by itself)
    const alone = await drawLevel(level, elk, hasPoint);
    return (isSmall && one.cost > 1.5 * Math.max(alone.cost, like.cost)) ||
      movedIn(alone, like) < movedIn(one, like)
      ? alone
      : one;
  }
  // How much is not as it is there: pairs of parts that stand the other way round, and parts that
  // are turned
  function movedIn({ parts }, { parts: there }) {
    const was = new Map(there);
    const both = parts.filter(({ name }) => was.has(name)).map((p) => [p, was.get(p.name)]);
    return both.reduce(
      (sum, [p, a], k) =>
        sum +
        (p.flip !== a.flip || !!p.turn !== a.turn) +
        both
          .slice(k + 1)
          .filter(([q, b]) => (q.x - p.x) * (b.x - a.x) < 0 || (q.y - p.y) * (b.y - a.y) < 0)
          .length,
      0,
    );
  }
  async function drawLevel(level, elk, hasPoint, like) {
    if (level.elements.length > MOST || level.count > level.elements.length) return undefined;
    if (!level.elements.length) {
      // of a black box the netlist has only the pins: it is drawn as its symbol
      if (!level.cell) return undefined;
      level = {
        ...level,
        elements: [
          {
            name: level.cell,
            kind: "instance",
            cell: "no elements",
            pins: level.ports.map(([pin, , way]) => [pin, pin, way]),
          },
        ],
      };
    }
    const ctx = Object.assign(prepare(level, hasPoint), { like });
    ctx.isApart = (net) => ctx.isSupply(net) || ctx.named.has(net);
    const devices = ctx.elements.filter(isDevice);
    const others = ctx.elements.filter((e) => !isDevice(e));
    const parts = toParts(devices, ctx);
    const used = new Set(level.elements.flatMap((e) => e.pins.map((pin) => pin[1])));
    const open = level.ports.map((p) => p[0]).filter((net) => !used.has(net));
    if (open.length) {
      ctx.notes.push(
        `pins of the cell that are not connected here: ${open.slice(0, 8).join(", ")}${open.length > 8 ? ` and ${open.length - 8} more` : ""}`,
      );
    }
    orient(parts, others, ctx);
    for (const p of parts) {
      if (p.value && p.dir === "h" && p.gate !== undefined && p.lines.length > 2) {
        p.lines = [p.lines[0], p.lines.slice(1).join("  ")];
      }
    } // (beside the gate there is no room for a line more)
    parts.push(...toBlocks(others, parts, ctx));
    const ends = new Map();
    const all = new Map();
    for (const p of parts) {
      eachPin(p, (net, q, pin) => {
        all.set(net, (all.get(net) || 0) + 1);
        if (p.dir !== "x" && pin !== "g") ends.set(net, (ends.get(net) || 0) + 1);
      });
    }
    for (const [net, count] of all) {
      if (!ctx.isSupply(net) && count > 12) (ends.get(net) > 12 ? ctx.named : ctx.cut).add(net);
    }
    let sheet;
    let isBoard = false;
    if (devices.length <= FEW && others.length <= 12) sheet = drawSheet(parts, ctx);
    // (with many nets a board is slow, and no better. For devices alone it is only better where a
    // long row of them has few wires. But it has room for each name: a sheet can be too full for
    // one)
    if (
      !sheet ||
      sheet.isTight ||
      (like && like.isBoard) ||
      (sheet.nets.length < 250 &&
        (others.length > 1 || (sheet.width > 180 && score(sheet) > 1.6 * sheet.total())))
    ) {
      const board = await drawBoard(parts, ctx, elk);
      const asThere = like ? (like.isBoard ? 1 / KEPT : KEPT) : 1;
      if (
        !sheet ||
        (sheet.isTight && !board.isTight) ||
        score(board) < (others.length > 1 ? 0.95 : 0.9) * asThere * score(sheet)
      ) {
        [sheet, isBoard] = [board, true];
      } // (devices read better in rows)
    }
    const rails = new Map(
      [...ends.keys(), ...all.keys(), ...used]
        .map((net) => [net, ctx.rail(net)])
        .filter(([, type]) => type),
    ); // (the nets of a bus too)
    const drawing = toDrawing(sheet);
    return Object.assign(drawing, {
      isBoard,
      wired: sheet.wired,
      cost: sheet.total(),
      drawnAs: ctx.drawnAs,
      buses: ctx.buses,
      rails,
      voltage: hasPoint ? style.measure(VOLTS, 10) : 0,
      wrong: check(sheet, drawing.labels),
      sheet,
    });
  }

  return {
    MOST,
    layout,
    placesOf,
    onlyOf,
    symbolsOf,
    vector,
    pointOf,
    keyOf,
    suppliesOf,
    railsOf,
    supplyOf,
    currentsOf,
    marginOf,
    bulkOf,
    regionText,
    voltText,
    AT_TRANSISTORS,
    style,
    shortCount,
    kindOf,
    prepare,
    isDevice,
    toParts,
    toBlocks,
    orient,
    toGroups,
    toRows,
    arrange,
    followSignals,
    drawSheet,
    drawBoard,
    wiresOf,
    pack,
    toDrawing,
    check,
    Sheet,
    desk,
  };
})();
if (typeof module !== "undefined") module.exports = Schematic;
