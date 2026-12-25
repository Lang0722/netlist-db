// Draws one level of a netlist, as schematic.js laid it out, and lets the user walk through the levels.
const api = typeof acquireVsCodeApi === "function" ? acquireVsCodeApi() : { postMessage() {}, setState() {} };
const elk = new ELK();
const sheet = document.getElementById("sheet");
const crumbs = document.getElementById("crumbs");
const note = document.getElementById("note");
const { shortCount } = Schematic;

// The texts get the room that they need in the font of this machine
const pen = document.createElement("canvas").getContext("2d"), widths = new Map();
Schematic.style.measure = (text, size) => {
  let sum = 0;
  for (const c of String(text)) {
    if (!widths.has(c)) {
      if (!widths.size) pen.font = `600 100px ${getComputedStyle(document.body).fontFamily}`;
      widths.set(c, pen.measureText(c).width / 100);
    }
    sum += widths.get(c);
  }
  return sum * size;
};

function make(tag, attributes = {}, ...children) {
  const node = document.createElementNS("http://www.w3.org/2000/svg", tag);
  for (const [name, value] of Object.entries(attributes)) node.setAttribute(name, value);
  node.append(...children);
  return node;
}
const line = (d, net, isBus) => make("path", { d, class: isBus ? "wire bus" : "wire", ...(net === undefined ? {} : { "data-net": net }) });
const label = (x, y, text, cls = "", anchor = "start") => make("text", { x, y, class: cls, "text-anchor": anchor }, text);

// ------------------------------------------------------------- the symbols

function supply({ x, y, net, up, shift, isGround, isShort, anchor }) {
  const g = make("g", { class: "supply", "data-net": net, transform: `translate(${x},${y})` });
  const s = up ? -1 : 1, at = (dx) => shift + dx, side = { start: 1, end: -1, middle: 0 }[anchor];
  if (isGround) {
    g.append(line(`M0 0H${shift}V${6 * s}M${at(-9)} ${6 * s}H${at(9)}M${at(-6)} ${10 * s}H${at(6)}M${at(-3)} ${14 * s}H${at(3)}`));
    if (!isShort) g.append(label(at(13 * side), up ? -8 : 15, net, "net", anchor));
  } else {
    g.append(line(`M0 0H${shift}V${8 * s}M${at(-11)} ${8 * s}H${at(11)}`), label(at(-10 * side), up ? -12 : 20, net, "net", anchor));
  }
  return g;
}

// A pin of the cell: it points where the signal goes
function port({ x, y, net, side, way, width }) {
  const g = make("g", { class: "port", "data-net": net, transform: `translate(${x},${y})` });
  const far = width * side, near = 8 * side; // both ends are pointed where the signal goes both ways
  const shape = way === "in" ? `M0 0L${near} -9H${far}V9H${near}Z` : way === "out" ? `M0 -9H${far - near}L${far} 0L${far - near} 9H0Z` : `M0 0L${near} -9H${far - near}L${far} 0L${far - near} 9H${near}Z`;
  g.append(make("path", { d: shape }), label((far + (way === "in" ? near : way === "out" ? -near : 0)) / 2, 4, net, "", "middle"));
  return g;
}

const triangle = (x, y, dx, dy) => { // its tip is at x, y, and it points along dx, dy
  const [bx, by] = [x - 7 * dx, y - 7 * dy];
  return make("path", { d: `M${x} ${y}L${bx - 3.5 * dy} ${by - 3.5 * dx}L${bx + 3.5 * dy} ${by + 3.5 * dx}Z`, class: "arrow" });
};

const texts = (g, p, x, y, step, anchor) => p.lines.forEach((text, k) => text && g.append(label(x, y + k * step, text, k ? "size" : "name", anchor)));

// A transistor: its gate is on the left, or `flip`ped on the right; one that lies has it above, or below
function transistor(g, p) {
  const isP = p.polarity === "p", f = p.flip ? -1 : 1;
  if (p.dir === "v") {
    const y = p.sourceAt === "a" ? 18 : 42;
    g.append(line(`M${-50 * f} 30H${(isP ? -27.7 : -19) * f}M${-19 * f} 16V44M${-13 * f} 13V47M${-13 * f} 18H0V0M${-13 * f} 42H0V60`));
    if (isP) g.append(make("circle", { cx: -23.5 * f, cy: 30, r: 4.2, class: "wire" }));
    g.append(isP ? triangle(-13 * f, y, -f, 0) : triangle(-1 * f, y, f, 0));
    texts(g, p, 8 * f, 27, 13, p.flip ? "end" : "start");
    return;
  }
  const s = p.flip ? 1 : -1, x = (p.sourceAt === "a") === !p.turn ? 18 : 42;
  g.append(line(`M30 ${50 * s}V${(isP ? 27.7 : 19) * s}M16 ${19 * s}H44M13 ${13 * s}H47M0 0H18V${13 * s}M60 0H42V${13 * s}`));
  if (isP) g.append(make("circle", { cx: 30, cy: 23.5 * s, r: 4.2, class: "wire" }));
  g.append(isP ? triangle(x, 13 * s, 0, s) : triangle(x, 1 * s, 0, -s));
  texts(g, p, 37, p.flip ? 33.5 : p.lines[2] ? -45.5 : -35.5, 10);
}

function bipolar(g, p) {
  const isP = p.polarity === "p", f = p.flip ? -1 : 1, s = p.sourceAt === "a" ? -1 : 1; // the emitter is above or below
  g.append(line(`M${-50 * f} 30H${-17 * f}M${-17 * f} 15V45M${-17 * f} ${30 - 7 * s}L0 ${30 - 20 * s}V${30 - 30 * s}M${-17 * f} ${30 + 7 * s}L0 ${30 + 20 * s}V${30 + 30 * s}`));
  const [dx, dy] = [0.79 * f, 0.61 * s];
  g.append(isP ? triangle(-15 * f, 30 + 8.5 * s, -dx, -dy) : triangle(-2 * f, 30 + 18.5 * s, dx, dy));
  texts(g, p, 8 * f, 27, 13, p.flip ? "end" : "start");
}

// The other devices, from (0, 0) to (60, 0); upright they are turned
const SHAPES = {
  resistor: "M0 0H12l3 -6 6 12 6 -12 6 12 6 -12 6 12 3 -6H60",
  capacitor: "M0 0H26M26 -10V10M34 -10V10M34 0H60",
  inductor: "M0 0H10a5 5 0 0 1 10 0a5 5 0 0 1 10 0a5 5 0 0 1 10 0a5 5 0 0 1 10 0H60",
  diode: "M0 0H22M22 -8V8L38 0ZM38 -8V8M38 0H60",
  isource: "M0 0H18M42 0H60M18 0a12 12 0 1 0 24 0a12 12 0 1 0 -24 0M24 0H36M31 -4L36 0L31 4",
  vsource: "M0 0H18M42 0H60M18 0a12 12 0 1 0 24 0a12 12 0 1 0 -24 0M22 0H28M25 -3V3M33 -3V3",
};
function twoTerminal(g, p) {
  const shape = line(SHAPES[p.kind] || "M0 0H18M42 0H60M18 0a12 12 0 1 0 24 0a12 12 0 1 0 -24 0");
  const isBack = (p.first === "a") === p.turn && p.dir === "h" || (p.first === "b" && p.dir === "v"); // its first pin is at the far end
  const turns = [p.dir === "v" ? "rotate(90)" : "", isBack ? "rotate(180,30,0)" : ""].filter(Boolean).join(" ");
  if (turns) shape.setAttribute("transform", turns);
  g.append(shape);
  if (p.dir === "v") texts(g, p, 14, 27, 13);
  else p.lines.forEach((text, k) => text && g.append(label(30, k ? 13 + 10 * k : -14, text, k ? "size" : "name", "middle")));
}

function block(g, { lines, width, height, rails, pins, count }) {
  if (count) g.append(make("rect", { x: 5, y: -5, width, height, rx: 3, class: "box back" }));
  g.append(make("rect", { width, height, rx: 3, class: "box" }));
  lines.forEach((text, k) => g.append(label(width / 2, [17, 30, 42][k], text, ["name", "cell", "size"][k], "middle")));
  for (const [pin, x, y] of pins) g.append(label(x ? x - 7 : 7, y + 4, pin, "pin", x ? "end" : "start"));
  rails.forEach((text, k) => g.append(label(width / 2, height - 6 - 11 * (rails.length - 1 - k), text, "rail", "middle")));
}

function symbol(p) {
  const g = make("g", { class: "part" + (p.kind === "mosfet" ? " mos" : p.kind === "block" ? " block" : ""), "data-name": p.name, transform: `translate(${p.x},${p.y})`, "data-pins": JSON.stringify(p.pins) });
  if (p.kind === "block") g.setAttribute("data-cell", p.e.cell || "");
  else g.append(make("rect", { ...p.hit, class: "hit" }));
  (p.kind === "mosfet" ? transistor : p.kind === "bjt" ? bipolar : p.kind === "block" ? block : twoTerminal)(g, p);
  return g;
}

const layout = (level) => Schematic.layout(level, elk);

// The last drawings, by all that they were made from: the way back up is immediate
const made = new Map();
async function drawingOf(level) {
  const key = JSON.stringify([level.path, level.ports, level.elements]);
  let one = made.get(key);
  if (!one) {
    one = await layout(structuredClone(level));
    if (one) delete one.sheet; // the router's grid
  }
  made.delete(key);
  made.set(key, one);
  if (made.size > 24) made.delete(made.keys().next().value);
  return one;
}

function draw(drawing) {
  const world = make("g", { id: "world" });
  const wires = make("g"), parts = make("g"), names = make("g");
  for (const w of drawing.wires) wires.append(line(w.d, w.net, w.isBus));
  for (const d of drawing.dots) wires.append(make("circle", { cx: d.x, cy: d.y, r: 2.8, class: "dot", "data-net": d.net }));
  for (const p of drawing.parts) parts.append(symbol(p));
  for (const s of drawing.supplies) names.append(supply(s));
  for (const p of drawing.ports) names.append(port(p));
  for (const l of drawing.labels) { const t = label(l.x, l.y, l.net, "net", l.anchor); t.setAttribute("data-net", l.net); names.append(t); }
  for (const { text, x, y } of drawing.notes) names.append(label(x, y, text, "size"));
  world.append(wires, parts, names);
  return world;
}

// --------------------------------------------------------- the interaction

let level, place, drawing, view = { x: 0, y: 0, k: 1 }, isMoved, isAll, isLarge, world, selected;
function apply() {
  if (!world) return;
  world.setAttribute("transform", `translate(${view.x},${view.y}) scale(${view.k})`);
  const thick = (2 ** (Math.max(0, Math.round(2 * Math.log2(0.5 / view.k))) / 2)).toFixed(2); // (else the lines of a small drawing vanish)
  if (world.style.getPropertyValue("--thick") !== thick) world.style.setProperty("--thick", thick);
}

// The view as the user left it, or else the whole drawing. When that would be too small to read, a part of it: the
// selected instance, or the upper left corner. F asks for all of it.
function look() {
  const w = sheet.clientWidth, h = sheet.clientHeight;
  if (!world || !w || isMoved) return apply();
  const box = world.getBBox(), k = Math.min(1.7, (w - 60) / box.width, (h - 60) / box.height);
  isLarge = k < 0.25;
  if (isLarge && !isAll) {
    const first = drawing.parts.reduce((a, b) => (b.x + b.y < a.x + a.y ? b : a)), part = sheet.querySelector(".selected");
    view = { k: 0.75, x: 20 - Math.max(box.x, first.x - 250) * 0.75, y: 20 - Math.max(box.y, first.y - 120) * 0.75 };
    apply();
    if (part) reveal(part);
  } else {
    view = { k, x: (w - box.width * k) / 2 - box.x * k, y: (h - box.height * k) / 2 - box.y * k };
    apply();
  }
}
const rest = () => (isLarge && !isAll ? "a large level: F shows all of it · " : "") + (note.dataset.rest || "");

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
  const part = name && sheet.querySelector(`.part[data-name="${CSS.escape((drawing && drawing.drawnAs.get(name)) || name)}"]`);
  if (part) part.classList.add("selected");
  if (part && !isClick) reveal(part);
  if (isClick) api.postMessage({ type: "select", name });
}

function light(net) {
  for (const n of sheet.querySelectorAll(".hot")) n.classList.remove("hot");
  if (net === undefined) return void (note.textContent = rest());
  const all = [...sheet.querySelectorAll("[data-net]")].filter((n) => n.dataset.net === net);
  for (const n of all) n.classList.add("hot");
  const pinsOf = (elements) => elements.flatMap((e) => e.pins.filter((p) => p[1] === net).map((p) => `${e.name}.${p[0]}`));
  let pins = pinsOf(level.elements);
  if (!pins.length) pins = pinsOf(drawing.parts.map((p) => p.e)); // a bus: the netlist has its bits only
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
    isMoved = isAll = isLarge = false;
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
  if (level.elements.reduce((sum, e) => sum + e.pins.length, 0) > 300) { // (this takes a while, and nothing moves meanwhile)
    note.textContent = `drawing ${level.count.toLocaleString("en-US")} elements …`;
    await new Promise((done) => setTimeout(done, 30));
    if (level !== next) return;
  }
  const start = performance.now();
  let fault; // (then the drawing of another level must not stay)
  const one = await drawingOf(level).catch((e) => void (fault = e));
  const took = performance.now() - start;
  if (level !== next) return;
  drawing = one;
  world = drawing && draw(drawing);
  sheet.replaceChildren(...(world ? [world] : []));
  note.dataset.rest = `${shortCount(level.mosfets)} MOSFETs in this instance · ${level.copies.toLocaleString("en-US")} ${level.copies === 1 ? "copy" : "copies"} in the ${level.top ? "file" : "chip"} · ` +
    (world && drawing.wrong.length ? `CAUTION: this drawing does not show all connections of ${drawing.wrong.slice(0, 5).join(", ")}: please read them in the netlist · ` : "") +
    (world ? `drawn in ${Math.round(took)} ms · E descend, B back, F fit`
      : fault ? `not drawn, by a fault of this program: ${fault.message}`
        : level.count ? `not drawn: ${level.count.toLocaleString("en-US")} elements at this level are too many` : "nothing to draw");
  look();
  note.textContent = rest();
  document.body.dataset.drawn = level.path || "top";
  document.body.dataset.took = took.toFixed(1);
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
window.addEventListener("resize", look);
window.addEventListener("keydown", (e) => {
  if (e.ctrlKey || e.metaKey || e.altKey) return;
  const key = e.key.toLowerCase();
  if (key === "e" && selected) descend(selected);
  if (key === "b" || key === "backspace") ascend();
  if (key === "f") {
    [isMoved, isAll] = [false, true];
    look();
    note.textContent = rest();
  }
});
window.addEventListener("message", ({ data }) => {
  if (data.type === "level") {
    api.setState(data.state); // for the next session
    show(data.level, data.deck);
  }
  if (data.type === "select") select(data.name);
});
api.postMessage({ type: "ready" });
