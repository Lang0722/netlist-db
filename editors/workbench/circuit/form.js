// The form of a device in Virtuoso (its CDF parameters) and the values of a netlist: which field
// holds a value, whether it has the old one or the new one, and how the new one is written there.
const Words = require("./media/words");

// `4u`, `1K Ohms`, `900m`. Here M is a million and m a thousandth, which is not so in a netlist
const SCALE = { a: -18, f: -15, p: -12, n: -9, u: -6, m: -3, "": 0, k: 3, K: 3, M: 6, G: 9, T: 12 };
const UNIT = /^(A|V|F|H|Hz|Ohms?|S|s|C|m|M|W|%)?$/;
const FIELD = /^\s*([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)([afpnumkKMGT]?)(\s*)([A-Za-z%]*)\s*$/;
function inForm(value) {
  if (typeof value === "number") return value;
  const [, digits, scale, , unit] = FIELD.exec(String(value ?? "")) || [];
  return digits === undefined || !UNIT.test(unit)
    ? undefined
    : Number((Number(digits) * 10 ** SCALE[scale]).toPrecision(12));
}
const near = (a, b) => Math.abs(a - b) <= 1e-5 * Math.max(Math.abs(a), Math.abs(b));
// A formula without what only the netlist or only the form has around it: 'wn*2' is pPar("wn")*2
const formula = (text) =>
  String(text ?? "")
    .toLowerCase()
    .replace(/\b(?:[ip]par|atpar|dotpar|var)\(\s*"?(\w+)"?\s*\)/g, "$1")
    .replace(/['"\s{}]/g, "");
// Does a field hold a value of the netlist?
function isSame(held, value) {
  const a = inForm(held);
  const b = Words.number(value);
  return a !== undefined && b !== undefined
    ? near(a, b)
    : a === undefined && b === undefined && formula(held) === formula(value);
}

// A value of the netlist, in the way that the old one is written. `own`: the parameters of the cell
// around it
function written(value, old, own = []) {
  const x = Words.number(value);
  if (x === undefined) {
    return String(value)
      .replace(/^'(.*)'$/, "$1")
      .replace(/[A-Za-z_]\w*(?!\w*\s*\()/g, (word, at, all) =>
        own.includes(word.toLowerCase()) && !/[\d.]$/.test(all.slice(0, at))
          ? `pPar("${word}")`
          : word,
      );
  }
  const [, digits = "", scale = "", space = "", unit = ""] = FIELD.exec(String(old ?? "")) || [];
  const short = (y) => String(Number(y.toPrecision(6)));
  const end = space + unit;
  if (x === 0) return `0${end}`;
  if (/e/.test(digits) || (digits && !scale && Math.abs(x) >= 1e-3 && Math.abs(x) < 1e4)) {
    return short(x) + end;
  }
  const power = Math.max(
    -18,
    Math.min(12, 3 * Math.floor(Math.log10(Math.abs(Number(x.toPrecision(6)))) / 3 + 1e-9)),
  );
  return `${short(x / 10 ** power)}${
    power === 3 && scale === "k"
      ? "k"
      : Object.keys(SCALE)
          .filter((one) => one !== "k")
          .find((one) => SCALE[one] === power)
  }${end}`;
}

// What the fields for a value of the netlist are called, best first. (A kit can say it itself)
const MANY = ["m", "simM", "multi", "mult", "mf"];
const FINGERS = ["fingers", "nf", "ng", "numFingers", "nfin"];
const USUAL = {
  w: ["w", "wtot", "totalW", "totalWidth", "fw", "Wfg", "wf", "fingerWidth", "fingerW"],
  l: ["l", "lr", "length"],
  m: MANY,
  multi: MANY,
  mult: MANY,
  nf: FINGERS,
  ng: FINGERS,
  r: ["r", "resistance", "resValue"],
  c: ["c", "capacitance", "capValue"],
  dc: ["vdc", "idc", "dc"],
  ac: ["acm", "mag"],
  acphase: ["acp", "phase"],
  gain: ["egain", "ggain", "fgain", "hgain", "gain"],
  area: ["area"],
};
// One device, or one finger: that is what a form without a field for it means
const isOne = (name, value) =>
  [MANY, FINGERS].includes(USUAL[name.toLowerCase()]) && Words.number(value) === 1;
// A source over time: its arguments in the order of the netlist, with the names of their fields
const LEVELS = ["v1 i1 val0", "v2 i2 val1"];
const WAVES = {
  pulse: [...LEVELS, "td delay", "tr rise", "tf fall", "pw width", "per period"],
  sin: ["vo io sinedc", "va ia ampl", "freq", "td delay", "theta damp", "sinephase"],
  exp: [...LEVELS, "td1", "tau1", "td2", "tau2"],
};
// `PULSE 0 1 …` as { kind, values: [[name, its fields, value]] }; no `values` when it is one that
// has no fields of its own
function waveOf(text) {
  const [word = "", ...given] = String(text || "")
    .trim()
    .split(/\s+/);
  const kind = word.toLowerCase();
  const names = WAVES[kind];
  if (kind === "pwl" && given.length % 2 === 0 && !given.some((one) => one.includes("="))) {
    return {
      kind,
      values: [
        ["points", ["tvpairs"], String(given.length / 2)],
        ...given.map((value, k) => {
          const n = (k >> 1) + 1;
          return [
            `${k % 2 ? "value" : "time"} ${n}`,
            k % 2 ? [`v${n}`, `i${n}`] : [`t${n}`],
            value,
          ];
        }),
      ],
    };
  }
  return {
    kind,
    values:
      names && given.length <= names.length
        ? names.map((all, k) => [all.split(" ")[0], all.split(" "), given[k] ?? ""])
        : undefined,
  };
}

const wordOf = (one) => (one && one.word !== undefined ? one.word : one);
class Form {
  // As CwbForm of virtuoso.il tells it
  constructor([params, [mapping, order] = []] = []) {
    this.params = (params || []).map(([name, value, type, isLocked]) => ({
      name,
      value: wordOf(value),
      type: wordOf(type) || "string",
      isLocked: !!isLocked,
    }));
    // (pairs of a name in the netlist and one in the form. Which of them comes first is told in
    // both ways)
    const words = (mapping || []).filter((one) => one !== null).map((one) => String(wordOf(one)));
    this.pairs = words.flatMap((one, k) =>
      k % 2
        ? [
            [words[k - 1].toLowerCase(), one],
            [one.toLowerCase(), words[k - 1]],
          ]
        : [],
    );
    this.order = (order || []).filter(Boolean).map((one) => String(wordOf(one)));
  }
  places(name, usual = USUAL[name.toLowerCase()] || []) {
    const key = name.toLowerCase();
    const all = [
      ...this.pairs.filter(([one]) => one === key).map(([, other]) => other),
      name,
      ...usual,
    ];
    return [
      ...new Set(
        all.flatMap((one) => [
          ...this.params.filter((other) => other.name === one),
          ...this.params.filter((other) => other.name.toLowerCase() === one.toLowerCase()),
        ]),
      ),
    ];
  }
  // A value of the netlist as this field takes it; undefined when it does not
  write({ type, value: old }, value, own) {
    const x = Words.number(value);
    if (type === "int") return Number.isInteger(x) ? x : undefined;
    if (type === "float") return x === undefined ? undefined : { float: x };
    return type === "boolean" ? undefined : value === "" ? "" : written(value, old, own);
  }
  // What has to be done for one value. `fingers`: their number before and now, as a form can have
  // the width of one of them. With "other" it can say, too, how the field would get the value all
  // the same
  change(name, was, now, { own, usual, fingers: [before, after] = [1, 1] } = {}) {
    const places = this.places(name, usual);
    const isWidth = name.toLowerCase() === "w";
    const part = (value, n) => {
      const x = Words.number(value);
      return x === undefined ? value : x / n;
    };
    let isLocked = false;
    for (const place of places) {
      const has = (value, n) =>
        isSame(place.value, value)
          ? "all"
          : isWidth && n > 1 && isSame(place.value, part(value, n))
            ? "one"
            : "";
      const [old, fresh] = [has(was, before), has(now, after)];
      if (old && fresh) {
        return { state: "hand", why: "it is not clear if its form has the width of one finger" };
      }
      if (fresh) return { state: "is" };
      if (!old) continue;
      if (place.isLocked) {
        isLocked = true;
        continue;
      }
      const to = this.write(place, old === "one" ? part(now, after) : now, own);
      return to === undefined
        ? { state: "hand", why: "its form does not take this value" }
        : { state: "do", place, to };
    }
    if (isLocked) return { state: "hand", why: "its form does not let this be changed" };
    const [open] = places.filter((one) => !one.isLocked);
    // (the netlist did not say it before)
    const to = open && was === "" ? this.write(open, now, own) : undefined;
    if (to !== undefined) return { state: "do", place: open, to };
    if (!places.length) return { state: "hand", why: `its form has no field for ${name}` };
    const [place] = places;
    const isClear = !place.isLocked && !(isWidth && (before > 1 || after > 1));
    // (is it the width of one finger, or of all? Somebody has changed it, so nothing tells)
    const over = isClear ? this.write(place, now, own) : undefined;
    return {
      state: "other",
      here: String(place.value ?? ""),
      ...(over !== undefined && { place, to: over }),
    };
  }
  // Where a value of a new device goes: { place, to: what the field gets }, or { why } it has to be
  // set by hand. `old`: the value that the device has whose form this is, which tells the field
  put(name, value, { old, usual, own } = {}) {
    const places = this.places(name, usual);
    const open = places.filter((one) => !one.isLocked);
    const place = (old !== undefined && open.find((one) => isSame(one.value, old))) || open[0];
    const to = place && this.write(place, value, own);
    if (to !== undefined) return { place, to };
    return {
      why: place
        ? "its form does not take this value"
        : places.length
          ? "its form does not let this be changed"
          : `its form has no field for ${name}`,
    };
  }
}
// A change of a field for CwbChange: (name old new)
const pair = ({ name, type, value }, to) => [
  name,
  type === "float" && typeof value === "number" ? { float: value } : value,
  to,
];

module.exports = { USUAL, Form, pair, inForm, isOne, isSame, written, waveOf };
