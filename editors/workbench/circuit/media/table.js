// The table below the drawing: the devices of the open level, or of all levels below it too, with their sizes.

// What is asked of the devices: `nch l<40n m>=2 net=vout`, and of a simulation `id>10u region=linear`
const Devices = (() => {
const COLUMNS = [ // [key, title, words of the title, is it a number]
  ["name", "Name", "The name of the device"], ["cell", "In", "The cell that holds it"], ["type", "Type", "What it is"], ["model", "Model", "Its model, or its cell of the process"],
  ["w", "W", "Width", true], ["l", "L", "Length", true], ["nf", "Fingers", "Fingers (nf)", true], ["nfin", "Fins", "Fins (nfin)", true], ["m", "m", "How many are in parallel", true], ["width", "W × m", "The width of all in parallel", true],
  ["value", "Value", "Resistance, capacitance, voltage …", true],
  // (these are of the operating point. There a PMOS has negative values: here they are without the sign, so that they can be compared)
  ["region", "Region", "How it works in the simulation"], ["id", "Current", "Its current in the simulation, without the sign: of a transistor Id or Ic", true], ["vgs", "Vgs", "Gate to source, in the simulation", true], ["vov", "Vov", "Overdrive, Vgs − Vth", true],
  ["vds", "Vds", "Drain to source, in the simulation", true], ["margin", "Margin", "Vds − Vdsat: below zero it is not in saturation", true], ["gm", "gm", "Transconductance", true], ["gmid", "gm/Id", "How much gm there is for the current", true],
  ["nets", "Nets", "What it is connected to"],
];
const REGIONS = { sat: "saturation", lin: "linear", cut: "off", sub: "subthreshold" };
const MAIN = { resistor: "r", capacitor: "c", inductor: "l", vsource: "dc", isource: "dc", e: "gain", g: "gain", f: "gain", h: "gain", k: "coupling" }, UNIT = { resistor: "Ω", capacitor: "F", inductor: "H", vsource: "V", isource: "A" };

// `element` as the engine tells it, in `place`: { path, cell, copies }
function rowOf(element, place) {
  const values = Object.fromEntries(Object.entries(Words.valuesOf(element)).map(([name, value]) => [name.toLowerCase(), value]));
  const kind = Schematic.kindOf(element), isPassive = kind === "inductor" || kind === "capacitor", first = (...names) => names.map((name) => values[name]).find((x) => x !== undefined);
  const written = { w: first("w", "wr", "wf"), l: isPassive && element.kind === kind ? undefined : first("l", "lr", "lf"), nf: first("nf", "nr", "ng", "fingers"), nfin: values.nfin, value: values[MAIN[kind]] };
  const times = ["m", "multi", "mult"].map((name) => values[name]).filter((x) => x !== undefined), product = times.reduce((n, x) => n * (Words.number(x) ?? NaN), 1);
  const row = { ...place, name: element.name, kind, type: Words.kind(kind), model: element.model || element.cell || "", pins: element.pins, nets: element.pins.map(([, net]) => net).join(" "), values, element, texts: {} };
  for (const [key, x] of Object.entries(written)) {
    row[key] = x === undefined ? undefined : Words.number(x);
    if (x !== undefined) row.texts[key] = row[key] === undefined ? String(x) : key === "w" || key === "l" ? Words.amount(row[key], "m") : key === "value" ? Words.amount(row[key], UNIT[kind]) : String(+row[key].toPrecision(6));
  }
  row.m = times.length && !Number.isNaN(product) ? product : times.length ? undefined : 1;
  row.texts.m = row.m === undefined ? times.join(" × ") : String(+row.m.toPrecision(6));
  if (row.w !== undefined && row.m !== undefined) [row.width, row.texts.width] = [row.w * row.m, Words.amount(row.w * row.m, "m")];
  if (element.op) setPoint(row, element.op);
  if (!row.texts.value && (element.wave || /^([vi]source|port|[efgh])$/.test(kind))) row.texts.value = Words.brief(kind, element);
  return row;
}
// `op`: the operating point, as the engine tells it
function setPoint(row, op) {
  const { vgs, vds, vth, vdsat, gm, region = "" } = op, size = (x) => (x === undefined ? undefined : Math.abs(x)), id = size(op.id ?? op.ic ?? op.i), isOff = /^cut/.test(region);
  row.region = REGIONS[region.slice(0, 3)] || region;
  Object.assign(row, { id, vgs: size(vgs), vds: size(vds), vth: size(vth), vdsat: size(vdsat), gm, gds: op.gds, vov: vgs === undefined || vth === undefined ? undefined : (row.kind === "pmos" ? -1 : 1) * (vgs - vth), margin: isOff ? undefined : Schematic.marginOf(op), gmid: gm > 0 && id > 1e-12 ? gm / id : undefined });
  for (const [write, ...keys] of [[Words.volts, "vgs", "vds", "vov", "margin"], [Words.amperes, "id"], [(x) => Words.amount(x, "S"), "gm"], [(x) => String(+x.toPrecision(3)), "gmid"]]) for (const key of keys) if (row[key] !== undefined) row.texts[key] = write(row[key]);
}
const textOf = (row, key) => (key in row.texts ? row.texts[key] : typeof row[key] === "string" ? row[key] : "");

// A name with `*` and `?` for any letters
const isLike = (text) => (/[*?]/.test(text) ? new RegExp(`^${text.replace(/[.+^${}()|[\]\\]/g, "\\$&").replace(/\*/g, ".*").replace(/\?/g, ".")}$`, "i") : undefined);
const TEXTS = { name: (r) => [r.name], model: (r) => [r.model], cell: (r) => [r.cell], in: (r) => [r.cell], type: (r) => [r.type, r.kind], region: (r) => [r.region || ""], net: (r) => r.pins.map((pin) => pin[1]), path: (r) => [r.path] };
const NUMBERS = { "w/l": (r) => (r.w !== undefined && r.l ? r.w / r.l : undefined), wl: (r) => (r.w !== undefined && r.l !== undefined ? r.w * r.l * (r.m || 1) : undefined), width: (r) => r.width, value: (r) => r.value, w: (r) => r.w, l: (r) => r.l, m: (r) => r.m, nf: (r) => r.nf };
const AT_POINT = { id: "id", current: "id", vgs: "vgs", vds: "vds", vth: "vth", vdsat: "vdsat", vov: "vov", margin: "margin", gm: "gm", gds: "gds", "gm/id": "gmid", gmid: "gmid" }; // numbers as well, if there is a simulation

// The test of a row for a text, `{ test }`, or `{ fault }`. All words must hold; one without a sign is a part of the name,
// the model, the type or the cell
function filterOf(text, rows) {
  const tests = [];
  for (const word of text.trim().replace(/\s*(<=|>=|!=|<|>|=)\s*/g, "$1").split(/\s+/)) {
    if (!word) continue;
    const sign = /^([^<>=!]*)(<=|>=|!=|<|>|=)(.*)$/.exec(word);
    if (!sign) {
      const like = isLike(word), part = word.toLowerCase();
      tests.push((r) => [r.name, r.model, r.type, r.cell, r.region || ""].some((one) => (like ? like.test(one) : one.toLowerCase().includes(part))));
      continue;
    }
    const [, name, is, given] = sign, key = name.toLowerCase();
    if (!given) continue; // (it is being typed)
    const isPin = !(key in TEXTS) && !(key in NUMBERS) && rows.some((r) => r.pins.some(([pin]) => pin.toLowerCase() === key)), number = Words.number(given);
    if (key in TEXTS || isPin) {
      if (is !== "=" && is !== "!=") return { fault: `${name} is a text: only = and != can be used with it` };
      const like = isLike(given), part = given.toLowerCase(), all = TEXTS[key] || ((r) => r.pins.filter(([pin]) => pin.toLowerCase() === key).map((pin) => pin[1]));
      const has = (r) => all(r).some((one) => (like ? like.test(one) : one.toLowerCase() === part));
      tests.push(is === "=" ? has : (r) => !has(r));
      continue;
    }
    const isAtPoint = key in AT_POINT && rows.some((r) => r.element.op), get = NUMBERS[key] || (isAtPoint ? (r) => r[AT_POINT[key]] : (r) => Words.number(r.values[key] ?? ""));
    if (!isAtPoint && key in AT_POINT && !rows.some((r) => key in r.values)) return { fault: `${name} needs the operating point of a simulation` };
    if (!isAtPoint && !(key in NUMBERS) && !rows.some((r) => key in r.values)) return { fault: `No device here has a value ${name || "of this name"}` };
    if (number === undefined) return { fault: `${given} is not a number` };
    const near = Math.abs(number) * 1e-6, holds = { "<": (x) => x < number - near, ">": (x) => x > number + near, "<=": (x) => x <= number + near, ">=": (x) => x >= number - near, "=": (x) => Math.abs(x - number) <= near, "!=": (x) => Math.abs(x - number) > near }[is];
    tests.push((r) => { const x = get(r); return x !== undefined && holds(x); });
  }
  return { test: (r) => tests.every((one) => one(r)) };
}

const names = new Intl.Collator("en", { numeric: true, sensitivity: "base" });
function sorted(rows, { key, isDown }) {
  if (!key) return rows;
  const by = (a, b) => (typeof a[key] === "number" || typeof b[key] === "number" ? (a[key] ?? Infinity) - (b[key] ?? Infinity) : names.compare(textOf(a, key), textOf(b, key)));
  const has = rows.filter((r) => textOf(r, key) !== ""), none = rows.filter((r) => textOf(r, key) === "");
  return [...has.sort(isDown ? (a, b) => by(b, a) : by), ...none]; // (what has no such value is at the end)
}

// For a spreadsheet: the numbers as they are, and all other values too. (Those of the operating point as the simulator has them)
function sheetOf(rows, sign = "\t") {
  const others = [...new Set(rows.flatMap((r) => Object.keys(r.values)))].filter((name) => !["w", "l", "nf", "nfin", "m"].includes(name)), pins = Math.max(0, ...rows.map((r) => r.pins.length));
  const safe = (x) => { const text = x === undefined ? "" : String(x); return sign === "," && /[",\n]/.test(text) ? `"${text.replace(/"/g, '""')}"` : text; };
  const points = [...new Set(rows.flatMap((r) => Object.keys(r.element.op || {})))];
  const lines = [["name", "block", "cell", "copies of the cell", "type", "model", "w", "l", "nf", "nfin", "m", ...others, ...points.map((name) => `simulated ${name}`), ...Array.from({ length: pins }, (_, k) => `net ${k + 1}`)]];
  for (const r of rows) lines.push([r.name, r.path, r.cell, r.copies, r.kind, r.model, r.w ?? r.texts.w, r.l ?? r.texts.l, r.nf ?? r.texts.nf, r.nfin ?? r.texts.nfin, r.m ?? r.texts.m, ...others.map((name) => Words.number(r.values[name] ?? "") ?? r.values[name]), ...points.map((name) => (r.element.op || {})[name]), ...r.pins.map((pin) => pin[1])]);
  return lines.map((cells) => cells.map(safe).join(sign)).join("\n");
}
return { COLUMNS, rowOf, textOf, filterOf, sorted, sheetOf };
})();

// `at` is what is open, as in the panel. The page gives the functions of `tell`: ask(...question), go(path, what), more(what) for
// one more or one less, say(text), copy(text, words), save(name, text), close(), resize(height).
function Table(tell) {
  const HIGH = 24, MOST = 50000, box = $("table"); // px of a row; devices of one table
  let at, root, isDeep = false, filter = "", order = { key: "", isDown: false }; // `root`: the level that the table is of
  let all = [], rows = [], total = 0, fault, columns = [], asked, current = -1, chosen = new Set(); // `chosen`: the names of those that are selected in the open level

  const field = h("input", { type: "search", id: "table-filter", placeholder: "Filter, for example:  nch  l<40n  m>=2  net=vout", spellcheck: "false", autocomplete: "off", "aria-label": "Filter", oninput: () => { filter = field.value; choose(); }, onkeydown: fieldKey });
  const scopes = h("span.choices"), count = h("span.hint", { role: "status" }), head = h("div.table-head", { role: "row" }), lines = h("div.table-lines"), body = h("div.table-body", { tabindex: "0", role: "grid", "aria-label": "Devices", onscroll: draw, onkeydown: bodyKey }, lines);
  const button = (picture, title, onclick) => h("button.plain", { title, "aria-label": title, onclick }, icon(picture));
  box.replaceChildren(h("div.table-grip", { title: "Drag to make the table higher or lower", onmousedown: resize }), h("div.table-bar", {}, h("b", {}, "Devices"), scopes, h("div.field", {}, icon("find"), field), count, h("span.space"),
    button("part", "Select all of these in the drawing", select), button("copy", "Copy the table, to paste it into a spreadsheet", () => tell.copy(Devices.sheetOf(rows), "The table is copied: paste it into a spreadsheet")), button("save", "Save the table as a CSV file", () => tell.save(`${(root.cell || at.deck).replace(/[^\w.-]+/g, "_")}_devices.csv`, Devices.sheetOf(rows, ","))),
    button("close", "Close the table", () => tell.close())), h("div.table-frame", {}, head, body));

  // The rows of the level `root`, and of all that is below it
  async function read() {
    const place = JSON.stringify([at.file, root.path, isDeep]), key = `${at.version} ${at.result ? at.result.id : ""} ${place}`, isAgain = asked !== undefined && asked.endsWith(` ${place}`);
    if (asked === key) return;
    asked = key;
    const { level } = at;
    if (!isDeep && level.count === level.elements.length) return take([{ path: level.path, cell: level.cell, copies: 1, devices: level.elements.filter((e) => Schematic.kindOf(e) !== "block") }], 0, isAgain);
    count.textContent = "Reading …";
    const answer = await tell.ask("devices", root.path, MOST);
    if (asked !== key) return;
    if (answer.error && root.path !== at.level.path) return open(); // (the netlist does not have the block any more)
    const { cells = [] } = answer;
    if (isDeep) take(cells, answer.total, isAgain);
    else take(cells.filter(({ path }) => path === level.path).map((one) => ({ ...one, copies: 1 })), level.count - level.blocks, isAgain); // (the page has no elements of a very large level)
  }
  function take(cells, inAll, isAgain) { // `inAll`: how many devices there are, if these can be a part of them
    const top = body.scrollTop;
    all = cells.flatMap(({ path, cell, copies, devices }) => devices.map((e) => Devices.rowOf(e, { path, cell: cell || "top level", copies })));
    total = inAll;
    choose();
    if (isAgain) body.scrollTop = top;
  }
  function open() { // the table is of the open level
    root = { file: at.file, path: at.level.path, cell: at.level.cell };
    read();
  }
  function choose() {
    const found = Devices.filterOf(filter, all);
    fault = found.fault;
    rows = Devices.sorted(fault ? [] : all.filter(found.test), order);
    columns = Devices.COLUMNS.filter(([key]) => (key === "cell" ? isDeep : rows.some((r) => Devices.textOf(r, key) !== "" && (key !== "m" || r.m !== 1) && (key !== "width" || r.m !== 1))));
    const sizes = columns.map(([key, title]) => {
      const longest = rows.slice(0, 3000).reduce((most, r) => Math.max(most, Devices.textOf(r, key).length > 40 ? 280 : Schematic.style.measure(Devices.textOf(r, key), 13)), Schematic.style.measure(title, 13) + 16);
      return `${key === "nets" ? "minmax(120px, 1fr)" : Math.ceil(Math.min(300, longest) + 20) + "px"}`;
    });
    box.style.setProperty("--columns", sizes.join(" "));
    head.replaceChildren(...columns.map(([key, title, words, isNumber]) => h(`button.${isNumber ? "is-number" : "is-text"}`, { role: "columnheader", title: `${words}. Click: sort`, onclick: () => sortBy(key), "aria-sort": order.key !== key ? undefined : order.isDown ? "descending" : "ascending" }, title, order.key === key && h("span", {}, order.isDown ? " ▾" : " ▴"))));
    scopes.replaceChildren(...[["This level", false], ["All levels below too", true]].map(([words, is]) => h("button.choice", { "aria-pressed": String(isDeep === is), onclick: () => { isDeep = is; open(); } }, words)));
    const n = rows.length;
    count.textContent = fault || `${n === all.length ? Words.some(n, "device") : `${Words.whole(n)} of ${Words.some(all.length, "device")}`}${isDeep ? `, each cell once${at.result ? ", as its first instance is" : ""}` : ""}${total > all.length ? `. The table has the first ${Words.whole(all.length)} of ${Words.whole(total)}${isDeep ? ": open a block to see its own" : ""}` : ""}`;
    count.classList.toggle("is-fault", fault !== undefined);
    lines.style.height = `${n * HIGH}px`;
    body.scrollTop = 0;
    find();
    draw();
  }
  function sortBy(key) { // up, down, and as in the netlist
    order = order.key !== key ? { key, isDown: false } : !order.isDown ? { key, isDown: true } : { key: "", isDown: false };
    choose();
  }

  // Only the rows in the window are there
  function draw() {
    const from = Math.max(0, Math.floor(body.scrollTop / HIGH) - 8), to = Math.min(rows.length, from + Math.ceil(body.clientHeight / HIGH) + 16);
    lines.replaceChildren(...rows.slice(from, to).map((r, n) => {
      const k = from + n, node = h("div.table-row", { role: "row", "aria-selected": String(k === current || isChosen(r)), onclick: (e) => ((e.ctrlKey || e.metaKey || e.shiftKey) && isHere(r) ? tell.more({ part: r.name }) : go(k)), title: `Show ${r.path ? r.path + "." : ""}${r.name}${isDeep && r.copies > 1 ? `. Its cell is ${Words.whole(r.copies)} times in here` : ""}${isHere(r) ? ". Ctrl+click: select it too" : ""}` },
        columns.map(([key, , , isNumber]) => h(`span.${isNumber ? "is-number" : "is-text"}`, { role: "gridcell" }, Devices.textOf(r, key), key === "cell" && r.copies > 1 && h("small", {}, ` ×${Words.short(r.copies)}`))));
      node.style.top = `${k * HIGH}px`;
      return node;
    }));
  }
  function go(k) {
    const r = rows[k];
    if (!r) return;
    current = k;
    draw();
    tell.go(r.path, { part: r.name });
  }
  const isHere = (r) => r.path === at.level.path, isChosen = (r) => isHere(r) && chosen.has(r.name);
  // The rows of what is selected in the drawing
  function find() {
    chosen = new Set(Picked.isGroup(at.selection) ? at.group : Picked.partsOf(at.selection));
    if (rows[current] && isChosen(rows[current])) return;
    current = chosen.size ? rows.findIndex(isChosen) : -1;
    if (current >= 0) show(current);
  }
  function select() {
    const names = rows.filter(isHere).map((r) => r.name);
    if (names.length) tell.go(at.level.path, Picked.of(names));
    else tell.say(rows.length ? "None of these is in the open level: open the block that has them." : "The table is empty.");
  }
  function show(k) {
    const top = k * HIGH, height = body.clientHeight;
    if (top < body.scrollTop) body.scrollTop = top;
    else if (top + HIGH > body.scrollTop + height) body.scrollTop = top + HIGH - height;
  }
  function bodyKey(e) {
    const by = { ArrowDown: 1, ArrowUp: -1, PageDown: 10, PageUp: -10 }[e.key];
    if (by === undefined) return;
    const k = Math.min(rows.length - 1, Math.max(0, current + by));
    show(k);
    go(k);
    e.preventDefault();
    e.stopPropagation();
  }
  function fieldKey(e) {
    if (e.key === "Escape" && field.value) [field.value, filter] = ["", ""], choose();
    else if (e.key === "ArrowDown" || e.key === "Enter") body.focus(), go(0);
    else return;
    e.preventDefault();
    e.stopPropagation();
  }
  function resize(e) {
    const [y, height] = [e.clientY, box.offsetHeight], move = (m) => { box.style.height = `${Math.max(110, Math.min(window.innerHeight * 0.75, height + y - m.clientY))}px`; draw(); };
    window.addEventListener("mousemove", move);
    window.addEventListener("mouseup", () => { window.removeEventListener("mousemove", move); tell.resize(box.offsetHeight); }, { once: true });
    e.preventDefault();
  }

  // What is open now. The levels below the one that the table is of leave it as it is: its rows lead there
  function update(next) {
    at = next;
    if (box.hidden || !at.level) return;
    const { path } = at.level, isInside = isDeep && root && root.file === at.file && (path === root.path || !root.path || path.startsWith(root.path + "."));
    if (isInside) read();
    else open();
    const was = [current, ...chosen].join("\n");
    find();
    if (was !== [current, ...chosen].join("\n")) draw();
  }
  return {
    update,
    show(next, height, more = {}) { // `more`: { isDeep, filter }
      box.style.height = `${height}px`;
      box.hidden = false;
      if (more.isDeep !== undefined && more.isDeep !== isDeep) [isDeep, root] = [more.isDeep, undefined];
      if (more.filter !== undefined) field.value = filter = more.filter;
      asked = undefined;
      update(next);
    },
    hide() { box.hidden = true; }, isShown: () => !box.hidden, focus: () => field.focus(),
  };
}
if (typeof module !== "undefined") module.exports = Devices;
