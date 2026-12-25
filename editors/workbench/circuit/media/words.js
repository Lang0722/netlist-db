// What the view says of devices, nets and values: in the words of a circuit designer, not of a netlist.
const Words = (() => {
const KINDS = {
  nmos: "NMOS transistor", pmos: "PMOS transistor", mosfet: "MOS transistor", npn: "NPN transistor", pnp: "PNP transistor", bjt: "bipolar transistor", jfet: "JFET",
  resistor: "resistor", capacitor: "capacitor", inductor: "inductor", diode: "diode", vsource: "voltage source", isource: "current source", port: "signal port",
  e: "voltage-controlled voltage source", g: "voltage-controlled current source", f: "current-controlled current source", h: "current-controlled voltage source",
  k: "coupled inductors", t: "transmission line", w: "transmission line", u: "transmission line", b: "buffer (IBIS)", s: "S-parameter element",
  instance: "block", block: "block", cell: "cell", net: "net", other: "element",
};
// In a list beside the name, where there is no room for more
const TAGS = {
  mosfet: "MOS", resistor: "RES", capacitor: "CAP", inductor: "IND", diode: "DIO", vsource: "VSRC", isource: "ISRC", e: "VCVS", g: "VCCS", f: "CCCS", h: "CCVS",
  t: "LINE", w: "LINE", u: "LINE", b: "IBIS", instance: "", block: "", other: "",
};
const isMos = (kind) => kind === "nmos" || kind === "pmos" || kind === "mosfet";
const MOS_PINS = { d: "Drain", g: "Gate", s: "Source", b: "Bulk" }, BIPOLAR_PINS = { c: "Collector", b: "Base", e: "Emitter", s: "Substrate" };
const ENDS = { 1: "Plus", 2: "Minus", n1: "Plus", n2: "Minus" }, CONTROLLED = { ...ENDS, n3: "Input plus", n4: "Input minus" };
const PINS = {
  nmos: MOS_PINS, pmos: MOS_PINS, mosfet: MOS_PINS, jfet: MOS_PINS, npn: BIPOLAR_PINS, pnp: BIPOLAR_PINS, bjt: BIPOLAR_PINS, diode: { p: "Anode", n: "Cathode" },
  vsource: ENDS, isource: ENDS, port: ENDS, e: CONTROLLED, g: CONTROLLED, f: ENDS, h: ENDS, t: { n1: "In", n2: "In reference", n3: "Out", n4: "Out reference" },
};
function pin(kind, name) {
  const words = PINS[kind] || {};
  return words[String(name).toLowerCase()] || (/^n?\d+$/.test(name) && kind !== "block" ? `Pin ${String(name).replace("n", "")}` : name);
}

// ------------------------------------------------------------------ values
const POWERS = { "-6": "a", "-5": "f", "-4": "p", "-3": "n", "-2": "µ", "-1": "m", 0: "", 1: "k", 2: "M", 3: "G", 4: "T" };
const digits = (x, n = 4) => String(+x.toPrecision(n));
function amount(x, unit = "") {
  if (typeof x !== "number") return String(x); // (a formula, as it is written)
  if (unit === "°") return `${digits(x)}°`;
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
const VOLTS = ["V", "Voltage"], AMPERES = ["A", "Current"];
const source = ([unit, words]) => [["dc", `DC ${words.toLowerCase()}`, (x) => amount(x, unit)], ["ac", "AC", (x) => amount(x, unit)], ["acphase", "AC phase", (x) => amount(x, "°")]];
const controlled = (gain, unit) => [["gain", gain, (x) => (unit ? amount(x, unit) : digits(x))], ["vol", "Formula", String], ["cur", "Formula", String]];
const OHM = (x) => amount(x, "Ω"), SECOND = (x) => amount(x, "s");
const PARAMS = {
  resistor: [["r", "Resistance", OHM], ...SIZE, ...TIMES], capacitor: [["c", "Capacitance", (x) => amount(x, "F")], ...SIZE, ...TIMES],
  inductor: [["l", "Inductance", (x) => amount(x, "H")], ...TIMES], vsource: source(VOLTS), isource: [...source(AMPERES), ...TIMES], port: [["port", "Number", digits], ["z0", "Impedance", OHM], ...source(VOLTS)],
  e: controlled("Gain", ""), g: controlled("Transconductance", "S"), f: controlled("Current gain", ""), h: controlled("Transresistance", "Ω"),
  k: [["coupling", "Coupling", digits]], t: [["z0", "Impedance", OHM], ["td", "Delay", SECOND]],
  diode: [["area", "Area", digits], ["pj", "Perimeter", digits], ...SIZE, ...TIMES], npn: [["area", "Area", digits], ...TIMES],
};
PARAMS.pnp = PARAMS.bjt = PARAMS.npn;

// What a source does over time: its arguments in the order of the netlist, `~` for the unit of the source, and
// the parameters that belong to it
const EDGES = [["Delay", "s"], ["Rise time", "s"], ["Fall time", "s"]];
const PULSE = ["Pulse", [["From", "~"], ["To", "~"], ...EDGES, ["Width", "s"], ["Period", "s"]]], SINE = [["Offset", "~"], ["Amplitude", "~"], ["Frequency", "Hz"], ["Delay", "s"], ["Damping", ""], ["Phase", "°"]];
const WAVES = {
  pulse: PULSE, pu: PULSE, sin: ["Sine", SINE], cos: ["Cosine", SINE], pat: ["Bit pattern", [["High", "~"], ["Low", "~"], ...EDGES, ["Time of a bit", "s"], ["Bits", ""]], [["r", "Repeats", digits], ["rb", "Repeats from bit", digits]]],
  lfsr: ["Random bits (LFSR)", [["Low", "~"], ["High", "~"], ...EDGES, ["Bits per second", ""], ["Seed", ""]]],
  exp: ["Exponential", [["From", "~"], ["To", "~"], ["Rise delay", "s"], ["Rise time constant", "s"], ["Fall delay", "s"], ["Fall time constant", "s"]]],
  sffm: ["Frequency modulation", [["Offset", "~"], ["Amplitude", "~"], ["Carrier frequency", "Hz"], ["Modulation index", ""], ["Signal frequency", "Hz"]]],
  am: ["Amplitude modulation", [["Amplitude", "~"], ["Offset", ""], ["Modulation frequency", "Hz"], ["Carrier frequency", "Hz"], ["Delay", "s"]]],
  pwl: ["Points (PWL)", undefined, [["r", "Repeats from", SECOND], ["td", "Delay", SECOND]]],
};
WAVES.pwlz = WAVES.pl = WAVES.pwl;
const unitOf = (kind) => (kind === "isource" ? AMPERES : VOLTS)[0];
function waveRows(kind, { wave, values: numbers, numbers: count }) {
  const name = wave.toLowerCase(), [words, places] = WAVES[name] || [name, []], unit = unitOf(kind), rows = [["Waveform", words, wave]];
  if (places) return [...rows, ...places.slice(0, numbers.length).map(([what, sign], k) => [what, amount(numbers[k], sign.replace("~", unit)), wave])];
  for (let k = 0; k + 1 < numbers.length; k += 2) {
    const [time, value] = name === "pl" ? [numbers[k + 1], numbers[k]] : [numbers[k], numbers[k + 1]];
    rows.push([`at ${amount(time, "s")}`, typeof value === "string" ? "not connected" : amount(value, unit), wave]);
  }
  return count > numbers.length ? [...rows, ["…", `${whole(count >> 1)} points`, wave]] : rows;
}

// One line about an element, for a list: `600 mV, sin 1 MHz`, `2 µm / 500 nm`, `gain 1000`
function brief(kind, element) {
  if (!/^([vi]source|port)$/.test(kind)) return values(kind, element).main.slice(0, 2).map(([words, text]) => (/^[\d.]+$/.test(text) ? `${words.toLowerCase()} ${text}` : text)).join(" / ");
  const { params = {}, wave, values: numbers = [], range } = element, unit = unitOf(kind), name = (wave || "").toLowerCase();
  const time = WAVES[name] && WAVES[name][1] === SINE ? numbers[2] && amount(numbers[2], "Hz") : range ? range.map((x) => amount(x, unit)).join(" … ") : "";
  return [params.z0 && OHM(params.z0), params.dc !== undefined && amount(params.dc, unit), name && `${name} ${time || ""}`.trim(), params.ac && `AC ${amount(params.ac, unit)}`].filter(Boolean).join(", ");
}

const FORMS = { poly: "polynomial", pwl: "table of points", laplace: "Laplace transform" };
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
  if (element.wave) main.push(...waveRows(kind, element), ...take((WAVES[element.wave.toLowerCase()] || [])[2] || []));
  const more = [...left.values()].map(([name, value]) => [name, typeof value === "number" ? amount(value) : value, name]);
  if (element.form && element.form !== "behavioral") main.push(["Form", FORMS[element.form] || element.form, element.form]);
  if ((element.controls || []).length) main.push(kind === "k" ? ["Inductors", element.controls.join(", "), "controls"] : ["Controlled by", element.controls.map((name) => `I(${name})`).join(", "), "controls"]);
  return PARAMS[kind] || isMos(kind) ? { main, more: [...layout, ...more] } : { main: [...main, ...more], more: [] };
}

// ------------------------------------------------------------------ counts
const whole = (n) => n.toLocaleString("en-US");
const some = (n, one, many = one + "s") => `${whole(n)} ${n === 1 ? one : many}`;
const short = (n) => (n >= 1e9 ? digits(n / 1e9, 3) + " G" : n >= 1e6 ? digits(n / 1e6, 3) + " M" : n >= 1e4 ? digits(n / 1e3, 3) + " k" : whole(n));
const start = (text) => text[0].toUpperCase() + text.slice(1);

const kind = (name) => KINDS[name] || KINDS.other, tag = (name) => TAGS[name] ?? name.toUpperCase();
return { kind, tag, pin, amount, number, values, brief, whole, some, short, start };
})();
if (typeof module !== "undefined") module.exports = Words;
