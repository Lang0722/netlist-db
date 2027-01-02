// Writes the netlist of a schematic of the stand-in, as hspiceD does it, and reads one for a
// comparison: what it connects, and the values of its devices.
const { print } = require("./skill");

const LETTER = {
  nch: "m",
  pch: "m",
  pch_lvt: "m",
  nfet: "m",
  cap: "c",
  res: "r",
  ind: "l",
  vdc: "v",
  vpulse: "v",
  vsin: "v",
  vpwl: "v",
  idc: "i",
};
const SCALE = {
  a: 1e-18,
  f: 1e-15,
  p: 1e-12,
  n: 1e-9,
  u: 1e-6,
  m: 1e-3,
  "": 1,
  K: 1e3,
  k: 1e3,
  M: 1e6,
  G: 1e9,
};
// 4u is 4e-6, and pPar("wn")*2 is wn*2
function value(text) {
  const [, digits, scale] =
    /^([-+]?[\d.]+(?:e[-+]?\d+)?)([afpnumkKMG]?)( Ohms)?$/.exec(
      typeof text === "object" ? print(text) : String(text),
    ) || [];
  if (digits === undefined) {
    return `'${String(text)
      .replace(/pPar\("(\w+)"\)/g, "$1")
      .toLowerCase()}'`;
  }
  const x = Number((Number(digits) * SCALE[scale]).toPrecision(10));
  const power = x ? 3 * Math.floor(Math.log10(Math.abs(x)) / 3 + 1e-9) : 0;
  return `${Number((x / 10 ** power).toPrecision(8))}${power ? `e${power}` : ""}`;
}
// What the netlist has of a source: the fields of its form in their order, up to the last one that
// is filled in
const WAVES = {
  vpulse: ["PULSE", "v1", "v2", "td", "tr", "tf", "pw", "per"],
  vsin: ["SIN", "sinedc", "va", "freq", "td", "theta", "sinephase"],
};
function waveOf(cell, given) {
  const [word, ...fields] =
    cell === "vpwl"
      ? [
          "PWL",
          ...Array.from({ length: Number(given("tvpairs")) || 0 }, (_, k) => [
            `t${k + 1}`,
            `v${k + 1}`,
          ]).flat(),
        ]
      : WAVES[cell] || [];
  const all = fields.map((one) => given(one) || "");
  while (all.length && all[all.length - 1] === "") all.pop();
  return all.length ? [word, ...all.map(value)] : [];
}
const membersOf = (name) => {
  const [, base, a, b] = /^(.*)<(\d+):(\d+)>$/.exec(name) || [];
  return base === undefined
    ? [name]
    : Array.from(
        { length: Math.abs(a - b) + 1 },
        (_, k) => `${base}<${+a + k * Math.sign(b - a)}>`,
      );
};
const wordOf = (letter, name) =>
  name[0].toLowerCase() === letter && letter !== "m"
    ? name.toLowerCase()
    : letter + name.toLowerCase();

// The netlist of a cell and of all that is in it. `names`: what the others call a cell, if that is
// not its name; `vars`: the design variables, [[name, value]]; `isCell`: the design itself is
// written as a .subckt, too
function netlist(
  v,
  lib,
  cell,
  { date = "Mar  3 10:12:45 2025", names = {}, vars = [], isCell = false } = {},
) {
  const done = new Map();
  const lines = [];
  const say = (what) => [
    `** Library name: ${what.lib}`,
    `** Cell name: ${what.cell}`,
    "** View name: schematic",
  ];
  const write = (one, isTop) => {
    const cv = v.open(one.lib, one.cell, "schematic", "r");
    const own = [];
    for (const inst of cv.insts.filter(
      ({ purpose, cell: name }) => !purpose && !["gnd", "vdd"].includes(name),
    )) {
      const form = v.libraries[inst.lib][inst.cell].form;
      const given = (name) =>
        name in inst.values
          ? inst.values[name]
          : ((form || []).find((all) => all.name === name) || {}).value;
      const order = Object.keys(inst.master.what.pins);
      const all = membersOf(inst.name);
      const has = (name) => given(name) !== undefined && given(name) !== null && given(name) !== "";
      const set = (word, name) => (has(name) ? [`${word}=${value(given(name))}`] : []);
      const letter = LETTER[inst.cell] || "x";
      if (letter === "x" && !done.has(inst.cell)) {
        done.set(inst.cell, true);
        write({ lib: inst.lib, cell: inst.cell });
      }
      all.forEach((name, k) => {
        const nets = order.map((pin) => {
          const net = inst.terms.get(pin);
          if (!net) throw new Error(`${inst.name}.${pin} is open`);
          const bits = net.name.split(",").flatMap(membersOf);
          return (bits[k] || bits[0]).toLowerCase();
        });
        const mos = letter === "m" && ["D", "G", "S", "B"].map((pin) => nets[order.indexOf(pin)]);
        const rest =
          letter === "m"
            ? [
                ...mos,
                given("model"),
                ...set("l", "l"),
                ...set("w", "w"),
                ...(Number(given("fingers")) > 1 ? set("nf", "fingers") : []),
                ...set("m", "m"),
              ]
            : letter === "x"
              ? [
                  ...nets,
                  names[inst.cell] || inst.cell,
                  ...(form || []).flatMap(({ name }) => set(name, name)),
                ]
              : /[rcl]/.test(letter)
                ? [
                    ...nets,
                    value(given({ r: "r", c: "c", l: "l" }[letter])),
                    ...(Number(given("m")) > 1 ? set("m", "m") : []),
                  ]
                : [
                    ...nets,
                    ...set("DC", { v: "vdc", i: "idc" }[letter]),
                    ...waveOf(inst.cell, given),
                  ];
        own.push([wordOf(letter, name), ...rest].join(" "));
      });
    }
    const symbol = v.file(one.lib, one.cell, "symbol");
    const params = (v.libraries[one.lib][one.cell].form || [])
      .map(({ name, value: text }) => ` ${name}=${value(text)}`)
      .join("");
    const ports = Object.keys(
      symbol ? symbol.what.pins : v.file(one.lib, one.cell, "schematic").what.ports || {},
    ).map((name) => name.toLowerCase());
    if (isTop) lines.push(...say(one), ...own);
    else {
      lines.push(
        ...say(one),
        `.subckt ${names[one.cell] || one.cell} ${ports.join(" ")}${params}`,
        ...own,
        `.ends ${names[one.cell] || one.cell}`,
        "** End of subcircuit definition.",
        "",
      );
    }
    v.close(cv);
  };
  write({ lib, cell }, !isCell);
  return [
    `** Generated for: hspiceD`,
    `** Generated on: ${date}`,
    `** Design library name: ${lib}`,
    `** Design cell name: ${cell}`,
    "** Design view name: schematic",
    ".GLOBAL vdd! gnd!",
    ...(vars.length
      ? [`.PARAM ${vars.map(([name, text]) => `${name}=${value(text)}`).join(" ")}`]
      : []),
    "",
    ".TRAN 10e-12 20e-9 START=0.0",
    ".MODEL nch NMOS LEVEL=54",
    ".MODEL pch PMOS LEVEL=54",
    ".MODEL pch_lvt PMOS LEVEL=54",
    "",
    ...lines,
    ".END",
    "",
  ].join("\n");
}

// { cell or "": Map(name of a device: { of, nets, values }), ports }
function read(text) {
  const cells = { "": { ports: [], devices: new Map() } };
  let now = cells[""];
  for (const line of text.replace(/\n\+/g, " ").split("\n")) {
    if (/^\s*(\*|$)/.test(line)) continue;
    const [word, ...rest] = line
      .toLowerCase()
      .trim()
      .replace(/'[^']*'/g, (one) => one.replace(/\s/g, ""))
      .split(/\s+/);
    if (word === ".subckt") {
      now = cells[rest[0]] = {
        ports: rest.slice(1).filter((one) => !one.includes("=")),
        devices: new Map(),
      };
    } else if (word === ".ends") now = cells[""];
    else if (word[0] !== ".") {
      const plain = rest.filter((one) => !one.includes("="));
      const values = Object.fromEntries(
        rest.filter((one) => one.includes("=")).map((one) => one.split("=")),
      );
      const n = { m: 4, x: plain.length - 1 }[word[0]] || 2;
      const more = plain.slice(n);
      const net = (one) => (one === "0" ? "gnd!" : one);
      if (/[rcl]/.test(word[0]) && more.length) values[word[0]] = more.join(" ");
      if (/[vi]/.test(word[0])) values.wave = more.join(" ");
      now.devices.set(word, {
        of: /[mx]/.test(word[0]) ? more[0] : word[0],
        nets: plain.slice(0, n).map(net),
        values,
      });
    }
  }
  return cells;
}
const numbers = (text) =>
  String(text)
    .split(" ")
    .map((one) => (one !== "" && !isNaN(one) ? Number(Number(one).toPrecision(5)) : one))
    .join(" ");
// What is different: a list of words, empty when both are the same circuit. (Drain and source, or
// the ends of a capacitor, can change places)
function differences(a, b) {
  const found = [];
  const key = (pins) => pins.join(" ");
  const place = (device, k) =>
    (/^m/.test(device) && k === 2) || (/^[cr]/.test(device) && k === 1) ? 0 : k;
  for (const name of new Set([...Object.keys(a), ...Object.keys(b)])) {
    const [one, two] = [a[name], b[name]];
    if (!one || !two) {
      found.push(`${name} is in one of them only`);
      continue;
    }
    // the pins on each net; the ports and the global nets by their names
    const nets = ({ devices, ports }, all) => {
      const at = new Map(ports.map((port) => [port, [`port ${port}`]]));
      for (const [device, { of, nets: pins }] of devices) {
        pins.forEach((net, k) =>
          at.set(net, [
            ...(at.get(net) || (/!$/.test(net) ? [net] : [])),
            `${device}.${all[of] ? all[of].ports[k] : place(device, k)}`,
          ]),
        );
      }
      return new Set([...at.values()].map((pins) => key(pins.sort())));
    };
    const [m, n] = [nets(one, a), nets(two, b)];
    for (const pins of m) if (!n.has(pins)) found.push(`${name}: only in the first: ${pins}`);
    for (const pins of n) if (!m.has(pins)) found.push(`${name}: only in the second: ${pins}`);
    for (const [device, { of, values }] of one.devices) {
      const other = two.devices.get(device);
      if (!other) {
        found.push(`${name}: no ${device}`);
        continue;
      }
      if (of !== other.of) found.push(`${name}: ${device} is ${of} and ${other.of}`);
      for (const word of new Set([...Object.keys(values), ...Object.keys(other.values)])) {
        const [x, y] = [values[word], other.values[word]].map((given) =>
          given === undefined ? (word === "m" || word === "nf" ? "1" : "") : numbers(given),
        );
        if (x !== y) found.push(`${name}: ${device} ${word} is ${x} and ${y}`);
      }
    }
    for (const device of two.devices.keys()) {
      if (!one.devices.has(device)) found.push(`${name}: a new ${device}`);
    }
  }
  return found;
}

module.exports = { netlist, read, differences };
