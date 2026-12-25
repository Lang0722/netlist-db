// What the view says of devices, nets and values: in the words of a circuit designer, not of a netlist.
const Words = (() => {
const KINDS = {
  nmos: "NMOS transistor", pmos: "PMOS transistor", mosfet: "MOS transistor", npn: "NPN transistor", pnp: "PNP transistor", bjt: "bipolar transistor", jfet: "JFET",
  resistor: "resistor", capacitor: "capacitor", inductor: "inductor", diode: "diode", vsource: "voltage source", isource: "current source", port: "signal port",
  e: "voltage-controlled voltage source", g: "voltage-controlled current source", f: "current-controlled current source", h: "current-controlled voltage source",
  k: "coupled inductors", t: "transmission line", w: "transmission line", u: "transmission line", b: "buffer (IBIS)", s: "S-parameter element", p: "signal port",
  instance: "block", block: "block", cell: "cell", net: "net", other: "element",
};
const isMos = (kind) => kind === "nmos" || kind === "pmos" || kind === "mosfet";
const isBipolar = (kind) => kind === "npn" || kind === "pnp" || kind === "bjt";
const PINS = {
  mos: { d: "Drain", g: "Gate", s: "Source", b: "Bulk" }, bipolar: { c: "Collector", b: "Base", e: "Emitter", s: "Substrate" },
};
function pin(kind, name) {
  const words = isMos(kind) || kind === "jfet" ? PINS.mos : isBipolar(kind) ? PINS.bipolar : {};
  return words[String(name).toLowerCase()] || (/^n?\d+$/.test(name) && kind !== "block" ? `Pin ${String(name).replace("n", "")}` : name);
}

// ------------------------------------------------------------------ values
const POWERS = { "-6": "a", "-5": "f", "-4": "p", "-3": "n", "-2": "µ", "-1": "m", 0: "", 1: "k", 2: "M", 3: "G", 4: "T" };
const digits = (x, n = 4) => String(+x.toPrecision(n));
function amount(x, unit = "") {
  if (typeof x !== "number") return String(x); // (a formula, as it is written)
  if (x === 0 || !Number.isFinite(x)) return `${x}${unit && " " + unit}`;
  const power = Math.floor(Math.log10(Math.abs(x)) / 3 + 1e-9), word = POWERS[power];
  return word === undefined ? `${x.toExponential(3)} ${unit}`.trim() : `${digits(x / 1000 ** power)} ${word}${unit}`.trim();
}
const area = (x) => (typeof x === "number" ? `${digits(x * 1e12)} µm²` : String(x));

// `400n`, as it stands in the netlist, as a number; undefined for a formula
const UNITS = { "": 1, a: 1e-18, f: 1e-15, p: 1e-12, n: 1e-9, u: 1e-6, m: 1e-3, k: 1e3, x: 1e6, meg: 1e6, g: 1e9, t: 1e12 };
function number(text) {
  if (typeof text === "number") return text;
  const m = /^([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)(meg|[afpnumkxgt]?)[a-z]*$/i.exec(String(text).trim());
  return m ? +m[1] * UNITS[m[2].toLowerCase()] : undefined;
}

// The parameters that a designer looks for, by the kind of the device: [name, words, how to write it]. All others
// come after them, with the names that the netlist has.
const length = (x) => amount(x, "m"), SIZE = [["w", "Width", length], ["l", "Length", length], ["wr", "Width", length], ["lr", "Length", length]];
const TIMES = [["nf", "Fingers", digits], ["m", "In parallel (m)", digits], ["multi", "In parallel", digits], ["mult", "In parallel", digits]];
const MOS = [...SIZE, ...TIMES];
const LAYOUT = [["ad", "Drain area", area], ["as", "Source area", area], ["pd", "Drain perimeter", length], ["ps", "Source perimeter", length],
  ["nrd", "Drain squares", digits], ["nrs", "Source squares", digits], ["sa", "Gate to active edge (a)", length], ["sb", "Gate to active edge (b)", length], ["sd", "Between fingers", length]];
const PARAMS = {
  resistor: [["r", "Resistance", (x) => amount(x, "Ω")], ...SIZE, ...TIMES], capacitor: [["c", "Capacitance", (x) => amount(x, "F")], ...SIZE, ...TIMES],
  inductor: [["l", "Inductance", (x) => amount(x, "H")], ...TIMES], vsource: [["dc", "DC voltage", (x) => amount(x, "V")]], isource: [["dc", "DC current", (x) => amount(x, "A")], ...TIMES],
  diode: [["area", "Area", digits], ["pj", "Perimeter", digits], ...SIZE, ...TIMES], npn: [["area", "Area", digits], ...TIMES],
};
PARAMS.pnp = PARAMS.bjt = PARAMS.npn;

// The values of an element: `{main: [[words, text, name]], more: [...]}`
function values(kind, element) {
  const written = { ...element.params, ...element.given, ...element.passed }, left = new Map(Object.entries(written).map(([name, value]) => [name.toLowerCase(), [name, value]]));
  const take = (list) => list.flatMap(([name, words, write]) => {
    const one = left.get(name);
    if (!one) return [];
    left.delete(name);
    const x = number(one[1]);
    return [[words, x === undefined ? String(one[1]) : write(x), one[0]]];
  });
  const main = take(isMos(kind) ? MOS : PARAMS[kind] || []), layout = isMos(kind) ? take(LAYOUT) : [];
  const more = [...left.values()].map(([name, value]) => [name, typeof value === "number" ? amount(value) : value, name]);
  return PARAMS[kind] || isMos(kind) ? { main, more: [...layout, ...more] } : { main: [...main, ...more], more: [] };
}

// ------------------------------------------------------------------ counts
const whole = (n) => n.toLocaleString("en-US");
const some = (n, one, many = one + "s") => `${whole(n)} ${n === 1 ? one : many}`;
const short = (n) => (n >= 1e9 ? digits(n / 1e9, 3) + " G" : n >= 1e6 ? digits(n / 1e6, 3) + " M" : n >= 1e4 ? digits(n / 1e3, 3) + " k" : whole(n));
const start = (text) => text[0].toUpperCase() + text.slice(1);

const kind = (name) => KINDS[name] || KINDS.other;
return { kind, pin, amount, number, values, whole, some, short, start, isMos, isBipolar };
})();
if (typeof module !== "undefined") module.exports = Words;
