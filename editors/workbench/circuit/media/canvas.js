// Draws one level of a netlist: blocks, transistor stages, and the wires
// between them. A prototype: static CMOS stages get the usual drawing (PMOS above,
// NMOS below, supplies as symbols); what does not fit is joined by net labels.
const api = typeof acquireVsCodeApi === "function" ? acquireVsCodeApi() : { postMessage() {}, setState() {} };
const elk = new ELK();
const sheet = document.getElementById("sheet");
const crumbs = document.getElementById("crumbs");
const note = document.getElementById("note");

const TX = 48, TH = 56, TIE = 11; // a transistor: the place of its channel, its height; the pitch of gate ties
const isGround = (net) => /^(0|[ad]?v?gnd\w*!?|\w*vss\w*!?)$/i.test(net);
const isPower = (net) => /^(\w*v(dd|cc)\w*!?|vpwr\w*)$/i.test(net);
const isSupply = (net) => isGround(net) || isPower(net);
const textWidth = (text, size = 11) => String(text).length * size * 0.6;
const uniq = (list) => [...new Set(list)];

function make(tag, attributes = {}, ...children) {
  const node = document.createElementNS("http://www.w3.org/2000/svg", tag);
  for (const [name, value] of Object.entries(attributes)) node.setAttribute(name, value);
  node.append(...children);
  return node;
}
const line = (d, net) => make("path", { d, class: "wire", ...(net === undefined ? {} : { "data-net": net }) });
const label = (x, y, text, cls = "", anchor = "start") => make("text", { x, y, class: cls, "text-anchor": anchor }, text);

const engineering = (x) => {
  if (!x) return "0";
  const power = Math.floor(Math.log10(Math.abs(x)) / 3 + 1e-9);
  const unit = { "-5": "f", "-4": "p", "-3": "n", "-2": "u", "-1": "m", 0: "", 1: "k", 2: "M", 3: "G" }[power];
  return unit === undefined ? x.toPrecision(3) : +(x / 1000 ** power).toPrecision(3) + unit;
};
const valueOf = (element, name) => {
  for (const [key, value] of Object.entries(element.params || {})) if (key.toLowerCase() === name) return value;
};
const shortCount = (n) => (n >= 1e6 ? (n / 1e6).toFixed(1) + "M" : n >= 1e4 ? Math.round(n / 1e3) + "k" : n.toLocaleString("en-US"));

// ------------------------------------------------------------- the symbols

function supply(x, y, net, up) {
  const g = make("g", { class: "supply", "data-net": net, transform: `translate(${x},${y})` });
  const s = up ? -1 : 1;
  if (isGround(net)) {
    g.append(line(`M0 0V${6 * s}M-9 ${6 * s}H9M-6 ${10 * s}H6M-3 ${14 * s}H3`));
    if (!/^(0|v?gnd|vss)!?$/i.test(net)) g.append(label(12, 12 * s, net, "net"));
  } else {
    g.append(line(`M0 0V${8 * s}M-11 ${8 * s}H11`), label(0, up ? -13 : 20, net, "net", "middle"));
  }
  return g;
}

function sizeOf(device) {
  const [w, l, m, nf] = ["w", "l", "m", "nf"].map((name) => valueOf(device, name));
  return w && l ? `${engineering(w)}/${engineering(l)}${nf > 1 ? " nf" + nf : ""}${m > 1 ? " ×" + m : ""}` : "";
}

function transistor(device) {
  const p = device.polarity === "p";
  const g = make("g", { class: "part mos", "data-name": device.name });
  g.append(make("rect", { x: 0, y: 2, width: 56 + textWidth(device.label || device.name) + 4, height: TH - 4, class: "hit" }));
  g.append(line(p ? "M0 28H21M30 14V42" : "M0 28H30M30 14V42"));
  if (p) g.append(make("circle", { cx: 25.5, cy: 28, r: 4.2, class: "wire" }));
  g.append(line(`M36 11V45M36 16H${TX}V0M36 40H${TX}V${TH}`));
  g.append(make("path", { d: p ? "M46 16l-7 -3.4v6.8z" : "M47 40l-7 -3.4v6.8z", class: "arrow" }));
  g.append(label(56, 25, device.label || device.name, "name"), label(56, 38, sizeOf(device), "size"));
  return g;
}

function twoTerminal(element) {
  const g = make("g", { class: "part", "data-name": element.name });
  g.append(make("rect", { x: 0, y: 0, width: 64, height: 24, class: "hit" }));
  const shape = {
    resistor: "M0 12H12l3 -6 6 12 6 -12 6 12 6 -12 6 12 3 -6H64",
    capacitor: "M0 12H28M28 3V21M36 3V21M36 12H64",
    inductor: "M0 12H10a5 5 0 0 1 11 0a5 5 0 0 1 11 0a5 5 0 0 1 11 0a5 5 0 0 1 11 0H64",
    diode: "M0 12H24M24 4V20L38 12ZM38 4V20M38 12H64",
  }[element.kind] || "M0 12H20M44 12H64M20 12a12 12 0 1 0 24 0a12 12 0 1 0 -24 0";
  const value = ["r", "c", "l", "dc"].map((name) => valueOf(element, name)).find((v) => v !== undefined);
  g.append(line(shape), label(32, -5, element.name, "name", "middle"));
  if (value) g.append(label(32, 34, engineering(value), "size", "middle"));
  return g;
}

function block(element, sides, width, height) {
  const g = make("g", { class: "part block", "data-name": element.first || element.name, "data-cell": element.cell || "" });
  if (element.count) g.append(make("rect", { x: 5, y: -5, width, height, rx: 3, class: "box back" }));
  g.append(make("rect", { width, height, rx: 3, class: "box" }));
  g.append(label(width / 2, 17, element.name, "name", "middle"));
  g.append(label(width / 2, 30, (element.cell || element.model || element.kind) + (element.count ? " ×" + element.count : ""), "cell", "middle"));
  if (element.mosfets) g.append(label(width / 2, 42, shortCount(element.mosfets) + " MOS", "size", "middle"));
  for (const p of sides.west) g.append(label(7, p.y + 4, p.pin, "pin"));
  for (const p of sides.east) g.append(label(width - 7, p.y + 4, p.pin, "pin", "end"));
  const rails = sides.rails.map(([pin, net]) => (pin.toLowerCase() === net.toLowerCase() ? pin : `${pin}=${net}`)).join(" ");
  if (rails) g.append(label(width / 2, height - 7, rails, "rail", "middle"));
  return g;
}

// ------------------------------------------------- the transistor stages

// Transistors joined by their channels (not over a supply)
function channelGroups(devices) {
  const root = new Map();
  const find = (x) => { while (root.get(x) !== x) x = root.get(x); return x; };
  const add = (x) => { if (!root.has(x)) root.set(x, x); };
  devices.forEach((d, k) => {
    add(k);
    for (const net of [d.d, d.s]) if (!isSupply(net)) { add("n " + net); root.set(find(k), find("n " + net)); }
  });
  const groups = new Map();
  devices.forEach((d, k) => { const r = find(k); if (!groups.has(r)) groups.set(r, []); groups.get(r).push(d); });
  return [...groups.values()];
}

// How far each net is from the rail over the channels of `devices`
function ranks(devices, isRail) {
  const rank = new Map();
  for (const d of devices) for (const net of [d.d, d.s]) if (isRail(net)) rank.set(net, 0);
  for (let more = true; more; ) {
    more = false;
    for (const d of devices) for (const [a, b] of [[d.d, d.s], [d.s, d.d]]) {
      if (rank.has(a) && !isSupply(b) && !(rank.get(b) <= rank.get(a) + 1)) { rank.set(b, rank.get(a) + 1); more = true; }
    }
  }
  return rank;
}

const drawnAs = new Map(); // an element that is drawn as part of another one → that one

// Equal transistors in parallel are drawn as one: `×4`
function fingers(devices) {
  const same = new Map();
  for (const d of devices) {
    const key = [[d.d, d.s].sort().join(" "), d.g, d.pins[3] && d.pins[3][1], d.polarity, d.model || d.cell, ...["w", "l", "nf"].map((name) => valueOf(d, name))].join("\t");
    if (!same.has(key)) same.set(key, []);
    same.get(key).push(d);
  }
  return [...same.values()].map((g) => {
    if (g.length === 1) return g[0];
    for (const d of g) drawnAs.set(d.name, g[0].name);
    return { ...g[0], label: `${g[0].name} +${g.length - 1}`, params: { ...g[0].params, m: g.reduce((sum, d) => sum + (valueOf(d, "m") || 1), 0) } };
  });
}

function stage(all, usedOutside) {
  const devices = fingers(all);
  const N = devices.filter((d) => d.polarity !== "p"), P = devices.filter((d) => d.polarity === "p");
  const onN = new Set(N.flatMap((d) => [d.d, d.s])), onP = new Set(P.flatMap((d) => [d.d, d.s]));
  const joint = (net) => !isSupply(net) && onN.has(net) && onP.has(net);
  for (const [list, isRail] of [[N, isGround], [P, isPower]]) {
    const rank = ranks(list, isRail);
    for (const d of list) {
      const a = rank.get(d.s) ?? 1e9, b = rank.get(d.d) ?? 1e9;
      // `near`: the channel end towards the rail
      const swap = b < a || (a === b && joint(d.s) && !joint(d.d));
      [d.near, d.far] = swap ? [d.d, d.s] : [d.s, d.d];
      const r = Math.min(a, b);
      d.rank = r > 1e8 ? 0 : r;
    }
  }
  const high = P.length ? Math.max(...P.map((d) => d.rank)) + 1 : 0;
  const deep = N.length ? Math.max(...N.map((d) => d.rank)) + 1 : 0;
  const rows = high + deep;
  for (const d of P) d.row = d.rank;
  for (const d of N) d.row = rows - 1 - d.rank;

  // Columns: the longest chain goes straight, and a branch goes to the first
  // column where its way to the net is free
  const taken = new Set();
  let cols = 0;
  const isFree = (col, from, to) => {
    for (let r = Math.min(from, to); r <= Math.max(from, to); r++) if (taken.has(r + " " + col)) return false;
    return true;
  };
  const gateCol = new Map();
  const place = (d, col, from) => {
    while (!isFree(col, d.row, from)) col++;
    taken.add(d.row + " " + col);
    d.col = col;
    cols = Math.max(cols, col + 1);
    if (d.polarity !== "p" && !gateCol.has(d.g)) gateCol.set(d.g, col);
  };
  const walk = (list, net, col, from) => {
    const next = list.filter((d) => d.col === undefined && d.far === net)
      .sort((a, b) => b.rank - a.rank || (gateCol.get(a.g) ?? 99) - (gateCol.get(b.g) ?? 99));
    for (const d of next) {
      if (d.col !== undefined) continue;
      const start = from ?? (d.polarity === "p" ? high - 1 : high);
      place(d, col, start);
      if (!isSupply(d.near)) walk(list, d.near, d.col, d.row + (d.polarity === "p" ? -1 : 1));
    }
  };
  for (const list of [N, P]) {
    const depth = (net) => Math.max(...list.filter((d) => d.far === net).map((d) => d.rank));
    for (const net of uniq(list.map((d) => d.far)).sort((a, b) => joint(b) - joint(a) || depth(b) - depth(a))) walk(list, net, 0);
  }

  // The ends of the channels, and the space between two rows where each net
  // gets its bar: that of most of its ends
  const ends = new Map();
  const rails = [];
  for (const d of devices) for (const far of [false, true]) {
    const net = far ? d.far : d.near, upper = (d.polarity === "p") !== far; // a PMOS has its rail above
    const e = { d, net, upper, col: d.col, gap: upper ? d.row : d.row + 1 };
    if (isSupply(net)) { rails.push(e); continue; }
    if (!ends.has(net)) ends.set(net, []);
    ends.get(net).push(e);
  }
  const bars = new Map(); // by the space
  for (const [net, list] of ends) {
    const votes = new Map();
    for (const e of list) votes.set(e.gap, (votes.get(e.gap) || 0) + 1);
    const gap = joint(net) ? high : [...votes].sort((a, b) => b[1] - a[1])[0][0];
    for (const e of list) {
      e.wired = e.gap === gap || isFree(e.col, Math.min(e.gap, gap), Math.max(e.gap, gap) - 1);
      e.above = e.gap < gap || (e.gap === gap && !e.upper); // it comes down to the bar
    }
    if (!bars.has(gap)) bars.set(gap, []);
    bars.get(gap).push({ net, gap, ends: list, outside: usedOutside(net, all) });
  }
  // In one space, the bar of an end that comes from above is above the bar of
  // the end that comes from below in the same column. Where that has no order,
  // an end gets the name of its net.
  for (const list of bars.values()) {
    const order = [];
    const left = [...list];
    const blocks = (q, one) => q !== one && q.ends.some((e) => e.wired && e.above && one.ends.some((f) => f.wired && !f.above && f.col === e.col));
    while (left.length) {
      let k = left.findIndex((one) => !left.some((q) => blocks(q, one)));
      if (k < 0) {
        k = 0;
        for (const f of left[0].ends) if (f.wired && !f.above && left.some((q) => q !== left[0] && q.ends.some((e) => e.wired && e.above && e.col === f.col))) f.wired = false;
      }
      order.push(...left.splice(k, 1));
    }
    order.forEach((one, k) => (one.track = k));
  }

  // Places
  const gated = (d) => d.g === d.far || d.g === d.near ? "diode" : isSupply(d.g) ? "rail" : d.col > 0 || ends.has(d.g) ? "name" : "wire";
  const ties = new Map();
  for (const d of devices) if (gated(d) === "wire") { if (!ties.has(d.g)) ties.set(d.g, []); ties.get(d.g).push(d); }
  const manyTies = [...ties.values()].filter((list) => list.length > 1).length;
  const xOf = [];
  for (let c = 0, x = 14 + TIE * Math.max(1, manyTies); c < cols; c++) {
    const named = Math.max(0, ...devices.filter((d) => d.col === c && gated(d) === "name").map((d) => textWidth(d.g, 10) + 12));
    xOf.push((x += c || named ? named : 0));
    x += 56 + Math.max(...devices.filter((d) => d.col === c).map((d) => Math.max(textWidth(d.label || d.name), textWidth(sizeOf(d), 10)))) + 16;
    if (c === cols - 1) xOf.push(x);
  }
  const left = xOf[0], width = xOf[cols];
  const yOf = [];
  let y0 = 30;
  for (let r = 0; r <= rows; r++) {
    const tracks = (bars.get(r) || []).length;
    const room = r === 0 || r === rows ? 0 : 36;
    const tall = Math.max(room, tracks ? 20 + tracks * 9 : 0);
    for (const one of bars.get(r) || []) one.y = y0 + tall / 2 + (one.track - (tracks - 1) / 2) * 9;
    y0 += tall;
    if (r < rows) { yOf.push(y0); y0 += TH; }
  }
  const height = y0 + 24;
  const place2 = (e) => ({ x: xOf[e.col] + TX, y: yOf[e.d.row] + (e.upper ? 0 : TH) });

  const g = make("g", { class: "stage" });
  const ports = [];
  const dot = (x, y, net) => g.append(make("circle", { cx: x, cy: y, r: 2.6, class: "dot", "data-net": net }));
  for (const e of rails) { const { x, y } = place2(e); g.append(supply(x, y, e.net, e.upper)); }
  for (const one of [...bars.values()].flat()) {
    const { net, y } = one;
    const xs = [];
    for (const e of one.ends) {
      const from = place2(e);
      if (e.wired) { g.append(line(`M${from.x} ${from.y}V${y}`, net)); xs.push(from.x); }
      else g.append(line(`M${from.x} ${from.y}v${e.upper ? -6 : 6}`, net), label(from.x + 4, from.y + (e.upper ? -3 : 9), net, "net"));
    }
    const named = one.ends.some((e) => !e.wired) || devices.some((d) => d.g === net && gated(d) === "name");
    if (!xs.length) { one.outside = false; continue; }
    const [low, up] = [Math.min(...xs), Math.max(...xs)];
    if ((one.outside ? width : up) > low) g.append(line(`M${low} ${y}H${one.outside ? width : up}`, net));
    for (const x of uniq(xs)) {
      const ways = xs.filter((o) => o === x).length + (x > low) + (x < up || one.outside);
      if (ways > 2) dot(x, y, net);
    }
    if (one.outside) ports.push({ net, side: "EAST", x: width, y });
    else if (named) g.append(label(up + 5, y - 3, net, "net"));
  }

  // The gates: a diode ties to its drain, the first column goes to the left
  // edge, the others get the name of their net
  for (const d of devices) {
    const x = xOf[d.col], y = yOf[d.row], how = gated(d);
    const t = transistor(d);
    t.setAttribute("transform", `translate(${x},${y})`);
    g.append(t);
    if (how === "diode") {
      const isUpper = (d.polarity === "p") !== (d.g === d.far), over = isUpper ? y - 5 : y + TH + 5;
      g.append(line(`M${x} ${y + 28}V${over}H${x + TX}`, d.g));
      dot(x + TX, over, d.g);
    } else if (how === "rail") g.append(supply(x, y + 28, d.g, isPower(d.g)));
    else if (how === "name") g.append(line(`M${x} ${y + 28}h-6`, d.g), label(x - 8, y + 32, d.g, "net", "end"));
  }
  const rowsOf = new Map([...ties].map(([net, list]) => [net, list.map((d) => yOf[d.row] + 28)]));
  let track = 0;
  for (const [net, ys] of rowsOf) {
    const [low, up] = [Math.min(...ys), Math.max(...ys)];
    const x = up > low ? left - TIE * (1 + track++) : left;
    for (const y of ys) if (x < left) g.append(line(`M${x} ${y}H${left}`, net));
    if (up > low) g.append(line(`M${x} ${low}V${up}`, net));
    // It leaves at the middle, or at one of its gates where another net is there
    const middle = (low + up) / 2;
    const others = [...rowsOf].filter(([other]) => other !== net).flatMap(([, list]) => list);
    const clear = (y) => others.every((o) => Math.abs(o - y) > 5) && ports.every((p) => p.side !== "WEST" || Math.abs(p.y - y) > 5);
    const y = clear(middle) ? middle : ys.find(clear) ?? ys[0];
    g.append(line(`M0 ${y}H${x}`, net));
    if (up > low) dot(x, y, net);
    ports.push({ net, side: "WEST", x: 0, y });
  }
  return { g, width, height, ports };
}

// ----------------------------------------------------------- one level

// `XPAD<0:199>`: what differs only in one number, as one
function vector(texts) {
  const all = uniq(texts);
  if (all.length === 1) return all[0];
  const parts = all.map((t) => /^(.*?)(\d+)(\D*)$/.exec(t));
  if (parts.every((p) => p && p[1] === parts[0][1] && p[3] === parts[0][3])) {
    const numbers = parts.map((p) => +p[2]);
    const tail = parts[0][3].replace(/^>/, "");
    return parts[0][1].replace(/<$/, "") + `<${Math.min(...numbers)}:${Math.max(...numbers)}>` + tail;
  }
  return `${all[0]} … ${all[all.length - 1]}`;
}

function arrays(elements) {
  const groups = new Map();
  for (const e of elements) {
    const m = e.cell && /^(.*?)\d+$/.exec(e.name);
    const key = m ? m[1] + "\t" + e.cell : e.name;
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push(e);
  }
  return [...groups.values()].flatMap((g) => {
    if (g.length < (g[0].pins.every(([, net]) => isSupply(net)) ? 3 : 10)) return g;
    for (const e of g) drawnAs.set(e.name, g[0].name);
    return [{
      ...g[0], name: vector(g.map((e) => e.name)), first: g[0].name, count: g.length, mosfets: g[0].mosfets * g.length,
      pins: g[0].pins.map(([pin, , way], k) => [pin, vector(g.map((e) => e.pins[k][1])), way]),
    }];
  });
}

// `d[0]` ... `d[31]` on the nets `x[0]` ... `x[31]` are one pin, `d[0:31]`
function buses(pins) {
  const groups = new Map();
  for (const one of pins) {
    const [p, n] = [one[0], one[1]].map((t) => /^(.*)[[<](\d+)[\]>]$/.exec(t));
    const key = p && n ? [p[1], n[1], one[2]].join("\t") : one[0] + "\t";
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push({ one, p, n });
  }
  const range = (stem, list) => `${stem}[${Math.min(...list)}:${Math.max(...list)}]`;
  return [...groups.values()].map((g) => g.length === 1 ? g[0].one
    : [range(g[0].p[1], g.map((x) => +x.p[2])), range(g[0].n[1], g.map((x) => +x.n[2])), g[0].one[2]]);
}

// In a PDK a transistor is often an X line that calls a subckt: with four pins
// and such a name it is drawn as what it is
function asTransistor(e) {
  const name = e.cell || e.model || "";
  if (e.kind !== "instance" || e.pins.length !== 4 || !/(^|_)[np](fet|mos|ch)/i.test(name)) return e;
  return { ...e, kind: "mosfet", polarity: /(^|_)p(fet|mos|ch)/i.test(name) ? "p" : "n" };
}

// Without its model card, as in a CDL export, the name of a model tells the
// polarity (`pmos_rvt`, `lvtpfet`, `P_18`), else the net of the bulk
function polarityOf(device) {
  const name = device.model || "", bulk = (device.pins[3] || [])[1];
  const word = /([np])(?=mos|ch|fet)|(?:mos|fet)_?([np])$/i.exec(name);
  if (word) return (word[1] || word[2]).toLowerCase();
  if (isPower(bulk) || isGround(bulk)) return isPower(bulk) ? "p" : "n";
  return /^p/i.test(name) ? "p" : "n";
}

const MOST = 20000; // parts of one drawing: so many take 10 s, and nobody can read them

async function layout(level) {
  drawnAs.clear();
  const elements = arrays(level.elements.map(asTransistor)).map((e) => (e.cell ? { ...e, pins: buses(e.pins) } : e));
  if (elements.length > MOST || level.count > level.elements.length) return undefined;
  for (const e of elements) if (e.kind === "mosfet" && !e.polarity) e.polarity = polarityOf(e);
  const users = new Map(); // net → the elements and ports on it
  const use = (net, by) => { if (!users.has(net)) users.set(net, new Set()); users.get(net).add(by); };
  for (const e of elements) for (const [, net] of e.pins) use(net, e);
  for (const [name] of level.ports) use(name, name);

  const nodes = [];
  const add = (id, g, width, height, ports, options = {}) => nodes.push({ id, g, width, height, ports, options });
  const mos = elements.filter((e) => e.kind === "mosfet").map((e) => {
    const [d, g, s] = e.pins.map((p) => p[1]);
    return Object.assign(e, { d, g, s });
  });
  channelGroups(mos).forEach((group, k) => {
    const outside = (net) => [...users.get(net)].some((u) => !group.includes(u));
    const s = stage(group, outside);
    add("stage" + k, s.g, s.width, s.height, s.ports);
  });
  const driven = new Set(nodes.flatMap((n) => n.ports.filter((p) => p.side === "EAST").map((p) => p.net)));
  for (const e of elements) if (e.cell) for (const [, net, way] of e.pins) if (way === "out") driven.add(net);

  for (const e of elements) {
    if (e.kind === "mosfet") continue;
    if (!e.cell && e.pins.length === 2) {
      const g = twoTerminal(e);
      let [a, b] = e.pins.map((p) => p[1]);
      if (driven.has(b) && !driven.has(a)) [a, b] = [b, a];
      const ports = [];
      if (isSupply(a)) g.append(supply(0, 12, a, isPower(a))); else ports.push({ net: a, side: "WEST", x: 0, y: 12 });
      if (isSupply(b)) g.append(supply(64, 12, b, isPower(b))); else ports.push({ net: b, side: "EAST", x: 64, y: 12, weak: true });
      add(e.name, g, 64, 24, ports);
      continue;
    }
    const sides = { west: [], east: [], rails: [] };
    for (const [pin, net, way] of e.pins) {
      if (way === "supply" || isSupply(net)) sides.rails.push([pin, net]);
      else if (way === "out") sides.east.push({ pin, net });
      else sides.west.push({ pin, net });
    }
    const rails = sides.rails.map(([p, n]) => (p.toLowerCase() === n.toLowerCase() ? p : `${p}=${n}`)).join(" ");
    const longest = (list) => Math.max(0, ...list.map((p) => textWidth(p.pin)));
    const width = Math.max(96, textWidth(e.name) + 24, textWidth(e.cell || "", 10) + (e.count ? 50 : 24), textWidth(rails, 9) + 14, longest(sides.west) + longest(sides.east) + 34);
    const height = 54 + Math.max(sides.west.length, sides.east.length) * 18 + (rails ? 16 : 4);
    for (const list of [sides.west, sides.east]) list.forEach((p, k) => (p.y = 60 + k * 18));
    add(e.name, block(e, sides, width, height), width, height, [
      ...sides.west.map((p) => ({ net: p.net, side: "WEST", x: 0, y: p.y })),
      ...sides.east.map((p) => ({ net: p.net, side: "EAST", x: width, y: p.y })),
    ], {});
  }
  for (const [name, , way] of level.ports) {
    if (way === "supply" || isSupply(name)) continue;
    const on = elements.flatMap((e) => e.pins.map((pin, k) => [e, k, pin[1]])).filter((one) => one[2] === name);
    if (on.length && on.every(([e, k]) => e.kind === "mosfet" && k === 3)) continue;
    const isOut = way === "out" || (way === "" && driven.has(name));
    const width = textWidth(name, 12) + 22;
    const g = make("g", { class: "port", "data-net": name });
    g.append(make("path", { d: `M0 0H${width - 9}L${width} 10L${width - 9} 20H0Z` }), label(8, 14, name));
    add("port " + name, g, width, 20, [{ net: name, side: isOut ? "WEST" : "EAST", x: isOut ? 0 : width, y: 10 }], { "elk.layered.layering.layerConstraint": isOut ? "LAST" : "FIRST" });
  }

  // The wires: from what drives a net to what reads it. A net with many pins
  // gets its name at each pin instead.
  const byNet = new Map();
  for (const n of nodes) n.ports.forEach((p, k) => {
    p.id = n.id + " #" + k;
    if (!byNet.has(p.net)) byNet.set(p.net, []);
    byNet.get(p.net).push(p);
  });
  const edges = [];
  for (const [net, list] of byNet) {
    if (list.length > 9) { for (const p of list) p.stub = true; continue; }
    const from = list.filter((p) => p.side === "EAST").sort((a, b) => !!a.weak - !!b.weak);
    const to = list.filter((p) => p.side === "WEST");
    if (!from.length || list.length < 2) { for (const p of list) p.stub = true; continue; }
    const wire = (a, b) => edges.push({ id: "e" + edges.length, net, sources: [a.id], targets: [b.id] });
    if (to.length) { for (const t of to) wire(from[0], t); for (const f of from.slice(1)) wire(f, to[0]); }
    else for (const f of from.slice(1)) wire(from[0], f);
  }
  for (const n of nodes) {
    const room = (side) => Math.max(0, ...n.ports.filter((p) => p.stub && p.side === side).map((p) => textWidth(p.net, 10) + 18));
    n.shift = n.id.startsWith("port ") ? 0 : room("WEST");
    n.full = n.width + n.shift + (n.id.startsWith("port ") ? 0 : room("EAST"));
  }
  const graph = await elk.layout({
    id: "root",
    layoutOptions: {
      "elk.algorithm": "layered", "elk.direction": "RIGHT", "elk.edgeRouting": "ORTHOGONAL",
      "elk.spacing.nodeNode": "34", "elk.layered.spacing.nodeNodeBetweenLayers": "64", "elk.spacing.edgeNode": "20",
      "elk.layered.spacing.edgeNodeBetweenLayers": "20", "elk.spacing.edgeEdge": "12", "elk.layered.spacing.edgeEdgeBetweenLayers": "12",
      "elk.layered.nodePlacement.strategy": "BRANDES_KOEPF", "elk.layered.nodePlacement.favorStraightEdges": "true", "elk.layered.thoroughness": "20",
      "elk.spacing.componentComponent": "40", "elk.aspectRatio": "1.6",
    },
    children: nodes.map((n) => ({ id: n.id, width: n.full, height: n.height, layoutOptions: { "elk.portConstraints": "FIXED_POS", ...n.options },
      ports: n.ports.filter((p) => !p.stub).map((p) => ({ id: p.id, x: p.side === "WEST" ? 0 : n.full, y: p.y, width: 0, height: 0, layoutOptions: { "elk.port.side": p.side } })) })),
    edges: edges.map(({ id, sources, targets }) => ({ id, sources, targets })),
  });
  return { graph, nodes, edges };
}

function draw({ graph, nodes, edges }) {
  const world = make("g", { id: "world" });
  const wires = make("g"), parts = make("g"), names = make("g");
  const named = new Set();
  graph.edges.forEach((e, k) => {
    const net = edges[k].net;
    for (const s of e.sections || []) {
      const points = [s.startPoint, ...(s.bendPoints || []), s.endPoint];
      wires.append(line("M" + points.map((p) => `${p.x} ${p.y}`).join("L"), net));
      if (!named.has(net) && Math.abs(points[1].x - points[0].x) > 12) {
        named.add(net);
        if (!nodes.some((n) => n.id === "port " + net)) names.append(label(Math.min(points[0].x, points[1].x) + 5, points[0].y - 5, net, "net"));
      }
    }
    for (const p of e.junctionPoints || []) wires.append(make("circle", { cx: p.x, cy: p.y, r: 2.8, class: "dot", "data-net": net }));
  });
  graph.children.forEach((c, k) => {
    const n = nodes[k];
    n.g.setAttribute("transform", `translate(${c.x + n.shift},${c.y})`);
    parts.append(n.g);
    for (const p of n.ports) if (!n.id.startsWith("port ")) {
      const s = p.side === "EAST" ? 1 : -1, x = c.x + n.shift + p.x, y = c.y + p.y;
      if (!p.stub) { // over the room of the other pins
        const edge = c.x + (s > 0 ? n.full : 0);
        if (Math.abs(edge - x) > 0.5) wires.append(line(`M${x} ${y}H${edge}`, p.net));
        continue;
      }
      names.append(line(`M${x} ${y}h${10 * s}`, p.net), label(x + 13 * s, y + 4, p.net, "net", s > 0 ? "start" : "end"));
    }
  });
  world.append(wires, parts, names);
  return world;
}

// --------------------------------------------------------- the interaction

let level, place, view = { x: 0, y: 0, k: 1 }, isMoved, world, selected;
const apply = () => world && world.setAttribute("transform", `translate(${view.x},${view.y}) scale(${view.k})`);

function fit() {
  if (!world) return;
  const box = world.getBBox(), w = sheet.clientWidth, h = sheet.clientHeight;
  view.k = Math.min(1.7, (w - 60) / box.width, (h - 60) / box.height);
  view.x = (w - box.width * view.k) / 2 - box.x * view.k;
  view.y = (h - box.height * view.k) / 2 - box.y * view.k;
  isMoved = false;
  apply();
}

// Moves a part that is out of the window to its middle
function reveal(part) {
  const [p, s] = [part, sheet].map((n) => n.getBoundingClientRect());
  if (p.left >= s.left && p.right <= s.right && p.top >= s.top && p.bottom <= s.bottom) return;
  view.x += (s.left + s.right - p.left - p.right) / 2;
  view.y += (s.top + s.bottom - p.top - p.bottom) / 2;
  apply();
}

function select(name, isClick) {
  for (const n of sheet.querySelectorAll(".selected")) n.classList.remove("selected");
  selected = name;
  const part = name && sheet.querySelector(`.part[data-name="${CSS.escape(drawnAs.get(name) || name)}"]`);
  if (part) part.classList.add("selected");
  if (part && !isClick) reveal(part);
  if (isClick) api.postMessage({ type: "select", name });
}

function light(net) {
  for (const n of sheet.querySelectorAll(".hot")) n.classList.remove("hot");
  if (net === undefined) return void (note.textContent = note.dataset.rest || "");
  const all = [...sheet.querySelectorAll("[data-net]")].filter((n) => n.dataset.net === net);
  for (const n of all) n.classList.add("hot");
  const pins = level.elements.flatMap((e) => e.pins.filter((p) => p[1] === net).map((p) => `${e.name}.${p[0]}`));
  note.textContent = `net ${net}: ${pins.slice(0, 8).join("  ")}${pins.length > 8 ? `  and ${pins.length - 8} more` : ""}`;
}

const descend = (name) => {
  const element = level.elements.find((e) => e.name === name);
  if (element && element.cell) api.postMessage({ type: "go", path: level.path ? `${level.path}.${name}` : name });
};
const ascend = () => level.path && level.path !== level.top && api.postMessage({ type: "go", path: level.path.slice(0, Math.max(0, level.path.lastIndexOf("."))) });

async function show(next, deck) {
  const was = level;
  level = next;
  if (place !== deck + "\t" + level.path) { // (else the netlist was read again)
    isMoved = false;
    const inside = level.path ? level.path + "." : "";
    const isUp = was && place.startsWith(deck + "\t" + inside);
    selected = isUp ? was.path.slice(inside.length).split(".")[0] : undefined; // the instance that was left
    place = deck + "\t" + level.path;
  }
  const names = level.path ? level.path.split(".") : [];
  crumbs.replaceChildren(...[deck, ...names].flatMap((name, k) => {
    const b = document.createElement("button");
    b.textContent = name;
    b.onclick = () => api.postMessage({ type: "go", path: names.slice(0, k).join(".") });
    const arrow = document.createElement("span");
    arrow.textContent = "›";
    return k ? [arrow, b] : [b];
  }));
  const cell = document.createElement("em");
  cell.textContent = level.path && level.path === level.top ? "" : level.cell || "top level";
  crumbs.append(cell);
  const start = performance.now();
  const drawing = await layout(structuredClone(level));
  const took = performance.now() - start;
  if (level !== next) return;
  world = drawing && draw(drawing);
  sheet.replaceChildren(...(world ? [world] : []));
  note.dataset.rest = `${shortCount(level.mosfets)} MOSFETs in this instance · ${level.copies.toLocaleString("en-US")} ${level.copies === 1 ? "copy" : "copies"} in the ${level.top ? "file" : "chip"} · ` +
    (world ? `drawn in ${Math.round(took)} ms · E descend, B back, F fit` : `not drawn: ${level.count.toLocaleString("en-US")} elements at this level are too many`);
  note.textContent = note.dataset.rest;
  document.body.dataset.drawn = level.path || "top";
  document.body.dataset.took = took.toFixed(1);
  if (isMoved) apply();
  else fit();
  select(selected);
}

sheet.addEventListener("mouseover", (e) => { const n = e.target.closest("[data-net]"); light(n ? n.dataset.net : undefined); });
sheet.addEventListener("click", (e) => { const p = e.target.closest(".part"); select(p && p.dataset.name, true); });
sheet.addEventListener("dblclick", (e) => { const p = e.target.closest(".block"); if (p) descend(p.dataset.name); });
sheet.addEventListener("wheel", (e) => {
  e.preventDefault();
  const k = Math.min(8, Math.max(0.02, view.k * Math.exp(-e.deltaY * 0.0015)));
  view.x = e.offsetX - ((e.offsetX - view.x) * k) / view.k;
  view.y = e.offsetY - ((e.offsetY - view.y) * k) / view.k;
  view.k = k;
  isMoved = true;
  apply();
}, { passive: false });
let drag;
sheet.addEventListener("mousedown", (e) => (drag = { x: e.clientX - view.x, y: e.clientY - view.y }));
window.addEventListener("mousemove", (e) => { if (drag && e.buttons) { view.x = e.clientX - drag.x; view.y = e.clientY - drag.y; isMoved = true; apply(); } });
window.addEventListener("mouseup", () => (drag = undefined));
window.addEventListener("resize", fit);
window.addEventListener("keydown", (e) => {
  if (e.ctrlKey || e.metaKey || e.altKey) return;
  const key = e.key.toLowerCase();
  if (key === "e" && selected) descend(selected);
  if (key === "b" || key === "backspace") ascend();
  if (key === "f") fit();
});
window.addEventListener("message", ({ data }) => {
  if (data.type === "level") {
    api.setState(data.state); // for the next session
    show(data.level, data.deck);
  }
  if (data.type === "select") select(data.name);
});
api.postMessage({ type: "ready" });
