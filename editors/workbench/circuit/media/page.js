// The page around the drawing: buttons, the path, find, the panel, the hints, and the way through the levels.
//
// The plugin (extension.js) sends what is open: { type: "level" | "start" | "reading" | "failed" | "select" | "do" |
// "answer" }. The page asks it for a level (`go`), and the engine for all else (`ask`).
const api = acquireVsCodeApi();
const elk = new ELK();
const at = { group: [] }; // what is open: deck, level, drawing, selection, group, net, checks, followed
let look = { side: 300, isSide: true, isText: false }; // as the user likes it; the plugin keeps it

document.head.append(h("style", {}, Symbols.css));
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

const questions = new Map();
let asked = 0;
const ask = (...question) => new Promise((done) => {
  questions.set(++asked, done);
  api.postMessage({ type: "ask", id: asked, question });
});
const join = (above, name) => (above ? `${above}.${name}` : name);
const lower = (text) => text.toLowerCase();

// ----------------------------------------------------------- nets by their full names

// The full name of a net of the open level, which is the same in each level where the net is: `xtop.xpll.vctl`
let fullNames = new Map(), busesOf = new Map(); // of the nets here; the buses in the drawing that hold a net
function readNames() {
  const { level, drawing } = at, own = level.top ? level.path.slice(level.top.length + 1) : level.path;
  const above = new Map(level.ports.map(([pin, net]) => [lower(pin), net && net !== "?" ? net : ""])), globals = new Set((level.globals || []).map(lower));
  fullNames = new Map();
  const add = (net) => { if (!fullNames.has(net)) fullNames.set(net, above.get(lower(net)) || (globals.has(lower(net)) && !above.has(lower(net)) ? net : join(own, net))); };
  for (const [pin] of level.ports) add(pin);
  for (const e of level.elements) for (const [, net] of e.pins || []) add(net);
  busesOf = new Map();
  for (const [bus, nets] of (drawing && drawing.buses) || []) for (const net of nets) busesOf.set(net, [...(busesOf.get(net) || []), bus]);
}
const bitsOf = (net) => (at.drawing && at.drawing.buses.get(net)) || [net];
const nameOf = (net) => fullNames.get(net) || net;
const keyOf = (net) => `${at.level.top || ""}\t${lower(nameOf(net))}`;

// The names in the drawing of the net that is followed
function followedHere() {
  if (!at.followed) return [];
  const all = [...fullNames.keys()].filter((net) => at.followed.keys.has(keyOf(net)));
  return [...new Set(all.flatMap((net) => [net, ...(busesOf.get(net) || [])]))];
}
function follow(net) {
  at.followed = net === undefined ? undefined : { name: net, keys: new Set(bitsOf(net).map(keyOf)), path: at.level.path };
  showFollowed();
}
function showFollowed() {
  const here = followedHere();
  canvas.light("hot", here);
  $("followed").hidden = !at.followed;
  if (!at.followed) return;
  $("followed").replaceChildren(icon("net"), h("span", {}, "Following ", h("b", {}, at.followed.name)), ...(here.length ? [] : [h("span.away", {}, "it is not in this level"), h("button.link", { onclick: () => go(at.followed.path, { net: at.followed.name }) }, "Show it")]),
    h("button.plain", { title: "Stop following (Esc)", "aria-label": "Stop following", onclick: () => { if (at.selection && at.selection.net !== undefined) pick(); follow(); } }, icon("close")));
}

// ------------------------------------------------------------------------ picking

const partOf = (name) => (at.drawing && at.drawing.drawnAs.get(name)) || name;

// Selects `{ part }`, `{ net }` or nothing; `isClose`: it is shown large enough to read it
function pick(what, isClose) {
  if (what && what.check !== undefined) {
    const check = marks[what.check];
    if (!check) return;
    what = check.element ? { part: check.element } : { net: check.net };
  }
  at.selection = what;
  at.net = undefined;
  at.group = [];
  if (what && what.part !== undefined) {
    const drawn = partOf(what.part);
    at.group = at.drawing ? at.level.elements.map((e) => e.name).filter((name) => partOf(name) === drawn) : [];
    canvas.select(drawn);
  } else canvas.select();
  if (what && what.net !== undefined) {
    follow(what.net);
    const { level } = at;
    if (bitsOf(what.net).length === 1) ask("net", level.path, what.net, 60).then((answer) => {
      if (at.level !== level || at.selection !== what) return;
      at.net = { ...answer, asked: what.net };
      panel.update(at);
    });
  }
  if (what && (isClose || what.net === undefined)) canvas.reveal(what.part !== undefined ? { part: partOf(what.part) } : { net: followedHere().find((net) => canvas.has(net)) }, isClose);
  panel.update(at);
  hint();
}
const canvas = Canvas({
  pick(what) {
    if (!what && !at.selection) follow(); // the first click beside all clears the selection, the second one the net
    if (!what && at.selection && at.selection.net !== undefined) follow();
    if (what && !isShown("properties") && (look.isSide || what.check !== undefined)) openSide("properties"); // a click asks what it is
    pick(what);
    if (what && what.part !== undefined) tellText();
  },
  enter(what) {
    if (what.part !== undefined) goIn(what.part);
    else if (what.isPin) goUp(what.net);
  },
  menu: (what, x, y) => showMenu(what, x, y),
  hover: (what, e) => showTip(what, e),
  zoomed: (k) => { const n = $("zoom"); if (n) n.textContent = `${Math.round(k * 100)} %`; },
});
const tellText = () => { if (look.isText && at.selection && at.selection.part !== undefined) api.postMessage({ type: "text", name: at.selection.part }); };
const panel = Panel({
  go: (path, what) => go(path, what, true), pick: (what) => { pick(what, true); tellText(); }, copy: (text, words) => copy(text, words), nameOf,
  text: (line, file) => { setLook({ isText: true }); api.postMessage({ type: "text", line, file }); }, uses: (definition) => ask("uses", definition, 60), close: () => setLook({ isSide: false }),
});

// ----------------------------------------------------------------- the levels

const trail = { list: [], k: -1 }; // the levels that were open, for Back and Forward: { path, was, selection }
let coming; // what was asked for: { path, what, isClose, step }
let marks = []; // the checks of the open level

function go(path, what, isClose, step) {
  if (at.level && lower(path) === lower(at.level.path)) {
    if (what) pick(what, isClose);
    if (what) tellText();
    return;
  }
  coming = { path, what, isClose, step };
  api.postMessage({ type: "go", path });
}
function goIn(name) {
  const e = at.level.elements.find((one) => one.name === name);
  if (!e || Schematic.kindOf(e) !== "block") return;
  if (e.cell) go(join(at.level.path, name));
  else say(`The netlist does not have the cell ${e.model || "of this block"}, so there is nothing to go into.`);
}
const isTop = () => !at.level || !at.level.path || at.level.path === at.level.top;
function goUp(net) { // with a net: to the net that this pin of the cell is connected to
  if (isTop()) return;
  const path = at.level.path.slice(0, Math.max(0, at.level.path.lastIndexOf("."))), above = net !== undefined && ask("children", path);
  if (!above) return go(path);
  const name = at.level.path.slice(path ? path.length + 1 : 0), pin = lower(net);
  above.then((level) => {
    const block = (level.elements || []).find((e) => lower(e.name) === lower(name)), one = block && block.pins.find((p) => lower(p[0]) === pin);
    go(path, one && { net: one[1] });
  });
}
function step(by) {
  const to = trail.list[trail.k + by];
  if (to) go(to.path, to.selection, false, by);
}

// The last drawings, by all that they were made from: the way back is immediate
const made = new Map();
async function drawingOf(level) {
  const key = JSON.stringify([level.path, level.ports, level.elements]);
  let one = made.get(key);
  if (!one) {
    one = await Schematic.layout(structuredClone(level), elk);
    if (one) delete one.sheet; // the router's grid
  }
  made.delete(key);
  made.set(key, one);
  if (made.size > 24) made.delete(made.keys().next().value);
  return one;
}

async function showLevel({ level, deck, file, version, state }) {
  api.setState(state); // for the next session
  const isOther = file !== at.file, isAgain = !isOther && at.level && at.level.path === level.path, left = at.level, was = canvas.state();
  const want = coming && lower(coming.path) === lower(level.path) ? coming : undefined;
  coming = undefined;
  if (isOther) {
    Object.assign(at, { followed: undefined, checks: undefined, selection: undefined });
    [trail.list, trail.k] = [[], -1];
    panel.reset();
  }
  let next = { what: at.selection, was }; // the netlist was read again: all stays
  if (!isAgain) {
    if (trail.k >= 0) trail.list[trail.k] = { ...trail.list[trail.k], was, selection: at.selection };
    if (want && want.step) trail.k += want.step;
    else trail.list.splice(++trail.k, Infinity, { path: level.path });
    next = want && want.step ? { what: trail.list[trail.k].selection, was: trail.list[trail.k].was } : { what: want && want.what, isClose: want && want.isClose };
    const inside = level.path ? level.path + "." : "";
    if (!next.what && left && !isOther && left.path !== level.path && left.path.startsWith(inside)) next.what = { part: left.path.slice(inside.length).split(".")[0] }; // the block that was left
  }
  Object.assign(at, { level, deck, file, drawing: undefined, selection: undefined, net: undefined, group: [] });
  document.body.classList.remove("is-empty");
  $("start").replaceChildren();
  showCrumbs();
  if (level.elements.reduce((sum, e) => sum + (e.pins || []).length, 0) > 300) { // (this takes a while, and nothing moves meanwhile)
    say(`Drawing ${Words.whole(level.count)} elements …`);
    await new Promise((done) => setTimeout(done, 30));
    if (at.level !== level) return;
  }
  const start = performance.now();
  let fault; // (then the drawing of another level must not stay)
  const drawing = await drawingOf(level).catch((e) => void (fault = e)), took = performance.now() - start;
  if (at.level !== level) return;
  at.drawing = drawing;
  canvas.show(drawing, next.was);
  readNames();
  showMessage(fault);
  canvas.look();
  const has = next.what && (next.what.part === undefined ? fullNames.has(next.what.net) || bitsOf(next.what.net).length > 1 : level.elements.some((e) => e.name === next.what.part));
  const kept = at.followed;
  pick(has ? next.what : undefined, next.isClose);
  if (kept && !(has && next.what.net !== undefined)) at.followed = kept;
  showFollowed();
  showMarks();
  if (!isAgain && look.isText) api.postMessage({ type: "text", name: at.selection && at.selection.part });
  if (at.version !== version) { // (it was read, or read again)
    at.version = version;
    ask("checks").then((checks) => {
      if (at.version !== version || checks.error) return;
      at.checks = checks;
      showMarks();
      showBar();
      panel.update(at);
    });
  }
  showBar();
  document.body.dataset.drawn = level.path || "top";
  document.body.dataset.took = took.toFixed(1);
}

function showMarks() {
  marks = at.checks ? at.checks.rows.filter((c) => c.definition === at.level.definition && c.level !== "note") : [];
  canvas.mark(marks.map((c) => ({ level: c.level, part: c.element && partOf(c.element), net: c.net && followable(c.net), isBroken: c.kind === "no_cell" || c.kind === "pin_count" })));
}
const followable = (net) => (canvas.has(net) ? net : (busesOf.get(net) || [])[0] || net);

function showMessage(fault) {
  const { level, drawing } = at, lines = [];
  if (fault) lines.push(h("p", {}, `This level is not drawn, by a fault of this program: ${fault.message}`));
  else if (!drawing && level.count) lines.push(h("p", {}, `This level has ${Words.whole(level.count)} elements: too many to draw.`), h("p", {}, "Find a block, a device or a net by its name, or choose a block on the left."));
  else if (!drawing) lines.push(h("p", {}, "There is nothing to draw in this netlist."));
  else if (drawing.wrong.length) lines.push(h("p.warning", {}, icon("warning"), ` This drawing does not show all connections of ${drawing.wrong.slice(0, 5).join(", ")}. Please read them in the netlist.`));
  $("message").hidden = !lines.length;
  $("message").className = drawing ? "is-small" : "";
  $("message").replaceChildren(...lines);
}

function showCrumbs() {
  const { level, deck } = at, names = level.path ? level.path.split(".") : [], path = (k) => names.slice(0, k).join(".");
  const crumb = (text, k, title) => h("button", { onclick: () => go(path(k)), title, "aria-current": k === names.length ? "page" : undefined }, text);
  $("crumbs").replaceChildren(crumb(deck, 0, "The top level"), ...names.flatMap((name, k) => [h("span.arrow", {}, "›"), crumb(name, k + 1, path(k + 1))]),
    h("span.facts", {}, level.path && level.path !== level.top && h("span", {}, "cell ", h("b", {}, level.cell)), h("span", {}, Words.some(level.mosfets, "transistor")), level.path && level.path !== level.top && level.copies > 1 && h("span", {}, `used ${Words.short(level.copies)} times`)));
}

// ------------------------------------------------------------------ the buttons

const COMMANDS = {
  open: () => openFiles($("do-open")), back: () => step(-1), forward: () => step(1), up: () => goUp(), find: () => { $("find").focus(); $("find").select(); },
  zoomIn: () => canvas.zoom(1.3), zoomOut: () => canvas.zoom(1 / 1.3), fit: () => { canvas.fit(); hint(); }, into: () => at.selection && at.selection.part !== undefined && goIn(at.selection.part),
  checks: () => (isShown("checks") ? setLook({ isSide: false }) : openSide("checks")), properties: () => (isShown("properties") ? setLook({ isSide: false }) : openSide("properties")),
  text: () => { setLook({ isText: !look.isText }); api.postMessage(look.isText ? { type: "text", name: at.selection && at.selection.part } : { type: "noText" }); },
  picture: () => savePicture("png"), pictureSvg: () => savePicture("svg"), copyPicture: () => copyPicture(), help: () => showHelp(),
};
const isShown = (tab) => look.isSide && panel.tab() === tab;
function openSide(tab) {
  setLook({ isSide: true });
  panel.show(tab);
  showBar();
}
function setLook(more) {
  look = { ...look, ...more };
  api.postMessage({ type: "look", look });
  showLook();
}
function showLook() {
  document.body.style.setProperty("--side", `${look.side}px`);
  document.body.classList.toggle("no-side", !look.isSide);
  showBar();
}

function makeBar() {
  const button = (id, picture, words, title, key) => h("button.tool", { id: `do-${id}`, title: key ? `${title} (${key})` : title, "aria-label": title, onclick: (e) => (id === "pictures" ? showPictures(e.currentTarget) : COMMANDS[id]()) }, icon(picture), words && h("span.word", {}, words));
  const gap = () => h("span.gap");
  $("bar").replaceChildren(button("open", "open", "Open", "Open a netlist"), gap(),
    button("back", "back", "", "Back to the level before", "Alt+Left"), button("forward", "forward", "", "Forward again", "Alt+Right"), button("up", "up", "Up", "Go up one level", "B"), gap(),
    h("div.field", {}, icon("find"), h("input", { id: "find", type: "search", placeholder: "Find a block, device or net", spellcheck: "false", autocomplete: "off", role: "combobox", "aria-controls": "found", "aria-expanded": "false", oninput: findSoon, onkeydown: findKey, onfocus: findSoon })), h("span.space"),
    button("zoomOut", "minus", "", "Smaller", "−"), h("button.tool", { id: "zoom", title: "Show it at its natural size", onclick: () => canvas.zoom(1 / canvas.state().view.k) }, "100 %"), button("zoomIn", "plus", "", "Larger", "+"), button("fit", "fit", "Fit", "Show the whole drawing", "F"), gap(),
    button("checks", "checks", "Checks", "What looks like a mistake in this netlist"), button("text", "text", "Netlist", "Show or hide the text of the netlist"), button("pictures", "picture", "Picture", "Save or copy a picture of the drawing"), button("properties", "panel", "", "Show or hide the panel on the right", "Q"), button("help", "help", "", "Help: what the symbols and the keys mean", "?"));
}
function showBar() {
  if (!$("do-back")) return;
  const set = (id, is) => ($(`do-${id}`).disabled = !is), press = (id, is) => $(`do-${id}`).setAttribute("aria-pressed", String(is));
  set("back", trail.k > 0);
  set("forward", trail.k + 1 < trail.list.length);
  set("up", !isTop());
  for (const id of ["zoomIn", "zoomOut", "fit", "pictures"]) set(id, at.drawing);
  press("text", look.isText);
  press("properties", isShown("properties"));
  press("checks", isShown("checks"));
  const { checks } = at, n = checks ? checks.errors + checks.warnings : 0, old = $("do-checks").querySelector(".count");
  if (old) old.remove();
  if (checks) $("do-checks").append(h(`span.count.${checks.errors ? "error" : checks.warnings ? "warning" : "ok"}`, {}, n ? Words.short(n) : "✓"));
}

// -------------------------------------------------------------------------- find

let findTimer, found = [], choice = 0, findText = "";
const findSoon = () => { clearTimeout(findTimer); findTimer = setTimeout(findNow, 90); };
async function findNow() {
  const text = $("find").value.trim();
  findText = text;
  if (!at.level) return closeFound();
  if (!text) return showFound([], "A block, a device or a net · a part of the name is enough · * and ? stand for any letters · a path from another tool is fine too: X1.X2.M3, /I1/I2/M3, v(x1.out)");
  const answer = await ask("find", text.replace(/\t/g, " "), 50, at.level.path);
  if (text !== $("find").value.trim() || document.activeElement !== $("find")) return;
  const rows = answer.rows || [];
  showFound(rows, !rows.length ? `Nothing has the name ${text}.` : answer.total > rows.length ? `The first ${rows.length} of ${Words.whole(answer.total)}. Type more of the name, or a path like X1.X2.M3.` : "Enter: go there", text);
}
function showFound(rows, hint, text = "") {
  found = rows;
  choice = 0;
  const box = $("find").parentNode.getBoundingClientRect(), words = (r) => (r.kind === "cell" ? `cell, ${Words.some(r.copies, "instance")}` : r.kind === "net" ? "net" : r.of || Words.kind(r.kind));
  const place = (r) => (r.kind === "cell" ? "" : [`in ${r.path || "the top level"}`, r.cell && r.path !== r.cell && h("small", {}, ` ${r.cell}${r.copies > 1 ? ` ×${Words.short(r.copies)}` : ""}`)]);
  $("found").replaceChildren(...found.map((r, k) => h("button.row", { role: "option", "aria-selected": String(k === choice), title: join(r.kind === "cell" ? "" : r.path, r.name), onmousedown: (e) => e.preventDefault(), onclick: () => take(k), onmouseenter: () => choose(k) },
    icon(r.kind === "net" ? "net" : r.kind === "cell" || r.kind === "block" ? "cell" : "device"), h("span.what", {}, marked(r.name, text)), h("span.kind", {}, words(r)), h("span.where", {}, h("bdi", {}, place(r))))),
    h("p.hint", {}, hint));
  $("found").style.width = `${Math.max(box.width, Math.min(620, window.innerWidth - 20))}px`;
  putAt($("found"), box.left, box.bottom + 4);
  $("find").setAttribute("aria-expanded", "true");
}
// The part of a name that was looked for, in bold
function marked(name, text) {
  const last = lower(text.replace(/\)$/, "").split(/[./(]/).pop()), k = last && !/[*?]/.test(last) ? lower(name).indexOf(last) : -1;
  return k < 0 ? [name] : [name.slice(0, k), h("b", {}, name.slice(k, k + last.length)), name.slice(k + last.length)];
}
function choose(k) {
  const rows = $("found").querySelectorAll(".row");
  if (!rows.length) return;
  choice = (k + rows.length) % rows.length;
  rows.forEach((r, n) => r.setAttribute("aria-selected", String(n === choice)));
  rows[choice].scrollIntoView({ block: "nearest" });
}
function take(k) {
  const r = found[k];
  if (!r) return;
  closeFound();
  $("sheet").focus();
  go(r.path, r.kind === "cell" ? undefined : r.kind === "net" ? { net: r.name } : { part: r.name }, true);
  if (r.kind !== "cell" && look.isSide) panel.show("properties");
}
function closeFound() {
  $("found").hidden = true;
  $("find").setAttribute("aria-expanded", "false");
}
async function findKey(e) {
  if (e.key === "ArrowDown") choose(choice + 1);
  else if (e.key === "ArrowUp") choose(choice - 1);
  else if (e.key === "Enter") {
    clearTimeout(findTimer);
    if ($("find").value.trim() !== findText || $("found").hidden) await findNow();
    take(choice);
  } else if (e.key === "Escape") {
    closeFound();
    $("sheet").focus();
  } else return;
  e.preventDefault();
  e.stopPropagation();
}

// ------------------------------------------------------------ hints, tips and menus

function say(text) {
  $("note").textContent = text;
}
function hint() {
  const { selection, level } = at;
  if (!level) return say("");
  if (selection && selection.net !== undefined) return say("The net stays lit in every level that you open · click a connection on the right to go there · Esc: stop following");
  const e = selection && level.elements.find((one) => one.name === selection.part);
  if (e && e.cell && Schematic.kindOf(e) === "block") return say(`Double-click or E: go into ${e.name} · right click: more`);
  if (e) return say("Click one of its connections to follow the net · right click: more");
  say(canvas.isPart() ? "This is a part of a large drawing · F: show all of it · drag to move, wheel to zoom" : "Click a device or a wire to see what it is · double-click a block to go in · drag to move, wheel to zoom");
}

let tipTimer;
function showTip(what, e) {
  clearTimeout(tipTimer);
  $("tip").hidden = true;
  if (!what || !at.level) return;
  const [x, y] = [e.clientX, e.clientY];
  tipTimer = setTimeout(() => {
    const lines = tipOf(what);
    if (!lines) return;
    $("tip").replaceChildren(...lines);
    putAt($("tip"), x + 14, y + 18);
  }, 350);
}
function tipOf(what) {
  if (what.check !== undefined) { const c = marks[what.check]; return c && [h("b", {}, c.title), h("p", {}, c.more)]; }
  if (what.net !== undefined) {
    const n = bitsOf(what.net).length, pins = at.drawing.parts.reduce((sum, p) => sum + p.e.pins.filter(([, net]) => net === what.net).length, 0);
    return [h("b", {}, what.net), h("p", {}, n > 1 ? `bus of ${n} nets` : `net, ${Words.some(pins, "connection")} here`), h("p.hint", {}, what.isPin && !isTop() ? "Click: follow it · double-click: go up to the net above" : "Click: follow it through all levels")];
  }
  const p = at.drawing.parts.find((one) => one.name === what.part);
  if (!p) return undefined;
  const e = p.e, raw = at.level.elements.find((one) => one.name === p.name) || e, kind = Schematic.kindOf(raw), { main } = Words.values(kind, raw);
  if (kind === "block") return [h("b", {}, e.name), h("p", {}, e.cell ? `cell ${e.cell}, ${Words.some(e.mosfets || 0, "transistor")}` : `the netlist does not have its cell ${e.model || ""}`), e.cell && at.level.elements.length > 0 && h("p.hint", {}, "Double-click: go in")].filter(Boolean);
  const more = at.level.elements.filter((one) => partOf(one.name) === p.name).length - 1;
  return [h("b", {}, p.name), h("p", {}, Words.start(Words.kind(kind)), raw.model || raw.cell ? ` · ${raw.model || raw.cell}` : ""), ...main.slice(0, 9).map(([words, text]) => h("p.value", {}, h("span", {}, words), text)), main.length > 9 && h("p.hint", {}, "… Click: all of its values"),
    h("p.pins", {}, raw.pins.map(([pin, net]) => `${Words.pin(kind, pin)} ${net}`).join(" · ")), more > 0 && h("p", {}, `drawn together with ${Words.some(more, "equal device")}`)].filter(Boolean);
}

function openMenu(items, x, y) {
  $("menu").replaceChildren(...items.filter(Boolean).map((item) => (item === "-" ? h("hr") : typeof item === "string" ? h("p.hint", {}, item) : h("button", { role: "menuitem", disabled: !item[1], onclick: () => { closeMenu(); item[1](); } }, h("span", {}, item[0]), item[2] && h("kbd", {}, item[2])))));
  putAt($("menu"), x, y);
  const first = $("menu").querySelector("button:not(:disabled)");
  if (first) first.focus();
}
const closeMenu = () => ($("menu").hidden = true);
function showMenu(what, x, y) {
  if (!at.level) return;
  $("tip").hidden = true;
  if (what) pick(what);
  const { selection } = at, sheet = [["Show the whole drawing", COMMANDS.fit, "F"], ["Go up one level", !isTop() && COMMANDS.up, "B"], "-", ["Copy the picture", at.drawing && COMMANDS.copyPicture], ["Save the picture …", at.drawing && COMMANDS.picture]];
  if (!what || !selection) return openMenu(sheet, x, y);
  if (selection.net !== undefined) {
    const full = nameOf(selection.net), isBus = bitsOf(selection.net).length > 1, pin = !isTop() && at.level.ports.find(([name]) => name === selection.net);
    return openMenu([["Show where it goes", () => openSide("properties")], pin && ["Go up to the net above", () => goUp(selection.net)], "-", ["Copy its name", () => copy(selection.net)], !isBus && ["Copy its full name", () => copy(full), "Ctrl+C"], !isBus && [`Copy as v(${full.length > 28 ? "…" + full.slice(-26) : full})`, () => copy(`v(${full})`)], "-", ["Stop following it", () => { pick(); follow(); }, "Esc"]], x, y);
  }
  const e = at.level.elements.find((one) => one.name === selection.part), isBlock = e && Schematic.kindOf(e) === "block", path = join(at.level.path, selection.part);
  openMenu([isBlock && ["Go in", e.cell && COMMANDS.into, "E"], ["Properties", () => openSide("properties"), "Q"], ["Show in the netlist", () => { setLook({ isText: true }); api.postMessage({ type: "text", name: selection.part }); }], "-", ["Copy its path", () => copy(path), "Ctrl+C"], ["Copy its name", () => copy(selection.part)], e && e.cell && isBlock && ["Copy the name of its cell", () => copy(e.cell)], "-", ...sheet.slice(0, 2)], x, y);
}
const below = (button) => { const r = button.getBoundingClientRect(); return [r.left, r.bottom + 4]; };
function openFiles(button) {
  const browse = () => api.postMessage({ type: "open" }), { recent = [], here = [], folder } = files;
  const list = (title, all) => (all.length ? ["-", title, ...all.slice(0, 9).map((f) => [[f.name, h("small", {}, f.place)], () => api.postMessage({ type: "open", path: f.path })])] : []);
  const other = recent.filter((f) => f.path !== at.file);
  if (!other.length && !here.length) return browse();
  openMenu([["Open a netlist …", browse], ...list("Opened before", other), ...list(`In the folder ${folder}`, here.filter((f) => f.path !== at.file))], ...below(button));
}
const showPictures = (button) => openMenu([["Copy the picture", COMMANDS.copyPicture], ["Save as PNG …", COMMANDS.picture], ["Save as SVG, for documents …", COMMANDS.pictureSvg]], ...below(button));

function copy(text, words) {
  api.postMessage({ type: "copy", text });
  say(words || `Copied: ${text}`);
}

// --------------------------------------------------------------------- a picture

// The drawing as a file: dark on white, as a document needs it, with the net that is followed
function pictureOf() {
  const { level, deck } = at, world = canvas.world().cloneNode(true), b = canvas.world().getBBox(), title = [level.path && level.path !== level.top ? `${level.cell} · ${level.path}` : level.path || "top level", deck].join(" · ");
  for (const n of world.querySelectorAll("#marks, .hit")) n.remove();
  for (const n of world.querySelectorAll(".selected, .near")) n.classList.remove("selected", "near");
  world.setAttribute("transform", `translate(${20 - b.x},${44 - b.y})`);
  world.removeAttribute("style");
  const width = Math.ceil(Math.max(b.width + 40, Schematic.style.measure(title, 13) + 40)), height = Math.ceil(b.height + 64), font = getComputedStyle(document.body).fontFamily;
  const svg = make("svg", { xmlns: "http://www.w3.org/2000/svg", width, height, viewBox: `0 0 ${width} ${height}` }, make("style", {}, `svg { ${Symbols.print} font-family: ${font}; } ${Symbols.css}`),
    make("rect", { width, height, fill: "#ffffff" }), make("text", { x: 20, y: 24, style: "font-size: 13px; font-weight: 600" }, title), world);
  return { text: new XMLSerializer().serializeToString(svg), width, height, name: `${(level.cell || deck).replace(/[^\w.-]+/g, "_")}` };
}
async function pixels() {
  const { text, width, height, name } = pictureOf(), scale = Math.min(2, 12000 / width, 12000 / height, Math.sqrt(8e7 / (width * height)));
  const image = new Image(), sheet = document.createElement("canvas");
  await new Promise((done, fail) => { Object.assign(image, { onload: done, onerror: () => fail(new Error("the picture was not made")) }).src = "data:image/svg+xml;charset=utf-8," + encodeURIComponent(text); });
  [sheet.width, sheet.height] = [Math.round(width * scale), Math.round(height * scale)];
  sheet.getContext("2d").drawImage(image, 0, 0, sheet.width, sheet.height);
  return { sheet, name };
}
async function savePicture(type) {
  if (!at.drawing) return;
  if (type === "svg") { const { text, name } = pictureOf(); return api.postMessage({ type: "save", name: `${name}.svg`, text }); }
  const { sheet, name } = await pixels();
  api.postMessage({ type: "save", name: `${name}.png`, data: sheet.toDataURL("image/png").split(",")[1] });
}
async function copyPicture() {
  if (!at.drawing) return;
  const { sheet } = await pixels();
  try {
    await navigator.clipboard.write([new ClipboardItem({ "image/png": new Promise((done) => sheet.toBlob(done, "image/png")) })]);
    say("The picture is copied: paste it into a document or a mail.");
  } catch (e) {
    say(`The picture was not copied (${e.message}). Save it as a file instead.`);
  }
}

// ----------------------------------------------------------------- start and help

let files = {}; // for the menu of the button "Open", too: { recent, here, folder }
function showStart(message) {
  files = message;
  if (at.level || message.isOpening) return;
  const { recent, here, folder, fault } = message, list = (title, all) => all.length > 0 && h("section", {}, h("h3", {}, title), all.map((f) => h("button.file", { onclick: () => api.postMessage({ type: "open", path: f.path }), title: f.path }, icon("file"), h("span", {}, h("b", {}, f.name), h("small", {}, f.place)))));
  document.body.classList.add("is-empty");
  $("start").replaceChildren(h("div", {}, h("h1", {}, "See a netlist as a schematic"), h("p", {}, "Open an HSPICE, SPICE or CDL netlist. From Virtuoso: File → Export → CDL in its main window, or the simulator hspiceD in ADE."),
    fault && h("p.fault", {}, icon("error"), fault),
    h("p.choices", {}, h("button.big", { id: "start-open", onclick: () => api.postMessage({ type: "open" }) }, icon("open"), "Open a netlist …"), h("button.big.second", { id: "start-example", onclick: () => api.postMessage({ type: "example" }) }, icon("play"), "Try the example")),
    list(`Netlists in the folder ${folder}`, here), list("Opened before", recent),
    h("p.hint", {}, "Then: click a device or a wire to see what it is, double-click a block to go in, and look at Checks for what may be a mistake.")));
}
function showReading({ name }) {
  if (at.level) return say(`Reading ${name} …`);
  document.body.classList.add("is-empty");
  $("start").replaceChildren(h("div.reading", {}, h("span.wheel"), h("p", {}, `Reading ${name} …`)));
}

function showHelp() {
  if (!$("help").hidden) return closeHelp();
  const symbols = [["nmos", "NMOS transistor"], ["pmos", "PMOS transistor: a circle at the gate"], ["resistor", "Resistor"], ["capacitor", "Capacitor"], ["diode", "Diode"], ["inductor", "Inductor"], ["vsource", "Voltage source"], ["isource", "Current source"], ["e", "Controlled source: E, F, G, H"], ["block", "A block: a cell with a circuit inside"], ["supply", "Power supply"], ["ground", "Ground"], ["pin", "A pin of this cell; it points where the signal goes"], ["bus", "A thick wire: a bus, several nets"]];
  const keys = (rows) => h("dl", {}, rows.map(([key, words]) => [h("dt", {}, key.split(" / ").map((k, n) => [n ? " or " : "", h("kbd", {}, k)])), h("dd", {}, words)]));
  $("help").replaceChildren(h("div.sheet", {}, h("button.plain.close", { "aria-label": "Close", title: "Close (Esc)", onclick: closeHelp }, icon("close")), h("h2", {}, "How to read and use this drawing"), h("div.columns", {},
    h("section", {}, h("h3", {}, "Symbols"), h("div.symbols", {}, symbols.map(([kind, words]) => [h("span", {}, Symbols.sample(kind)), h("span", {}, words)])),
      h("p.hint", {}, "A netlist has no places, so the program chooses them: it is not the drawing in Virtuoso, but each connection is the one in the netlist. Nets with the same name are connected, also without a wire. Equal devices in parallel are one symbol with ×4.")),
    h("section", {}, h("h3", {}, "Mouse"), keys([["Click", "Show what it is; a net stays lit in all levels"], ["Double-click", "A block: go in. A pin of the cell: go up"], ["Right click", "All that can be done with it"], ["Drag", "Move the drawing"], ["Wheel", "Zoom"], ["Right drag", "Zoom into a box"]]),
      h("h3", {}, "Keys"), keys([["E", "Go into the selected block"], ["B / Ctrl+E", "Go up one level"], ["Alt+Left / Alt+Right", "Back, forward"], ["Ctrl+F", "Find by name or path"], ["Ctrl+C", "Copy the path of what is selected"], ["F", "Show the whole drawing"], ["+ / −", "Zoom"], ["Q", "Properties"], ["Esc", "Clear the selection, then the net"]])),
    h("section", {}, h("h3", {}, "Good to know"), h("p", {}, h("b", {}, "Find "), "takes paths as other tools write them: X1.X2.M3, /I1/I2/M3 or v(x1.out)."), h("p", {}, h("b", {}, "Checks "), "lists what may be a mistake. A red or yellow mark in the drawing is one of them."), h("p", {}, h("b", {}, "Netlist "), "shows the text of the netlist below the drawing. Change a value there and save the file: the drawing follows."), h("p", {}, h("b", {}, "Picture "), "makes a picture for a report or a mail.")))));
  $("help").hidden = false;
  $("help").querySelector("button").focus();
}
function closeHelp() {
  $("help").hidden = true;
  $("sheet").focus();
}

// ----------------------------------------------------------------- keys and messages

window.addEventListener("keydown", (e) => {
  const isField = e.target.closest && e.target.closest("input");
  if (e.key === "Escape") {
    if (!$("menu").hidden) return closeMenu();
    if (!$("help").hidden) return closeHelp();
    if (at.selection && at.selection.net === undefined) pick();
    else { pick(); follow(); }
    return;
  }
  if (!$("menu").hidden && (e.key === "ArrowDown" || e.key === "ArrowUp")) {
    const all = [...$("menu").querySelectorAll("button:not(:disabled)")], k = all.indexOf(document.activeElement);
    all[(k + (e.key === "ArrowDown" ? 1 : -1) + all.length) % all.length].focus();
    return e.preventDefault();
  }
  if (isField || e.ctrlKey || e.metaKey || e.altKey || !at.level) return;
  if (e.key === "ContextMenu" || (e.shiftKey && e.key === "F10")) {
    const node = document.querySelector("#sheet .selected") || $("sheet"), r = node.getBoundingClientRect();
    showMenu(at.selection, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
    return e.preventDefault();
  }
  const command = { e: "into", b: "up", backspace: "up", f: "fit", q: "properties", "+": "zoomIn", "=": "zoomIn", "-": "zoomOut", "?": "help" }[lower(e.key)];
  if (command) {
    COMMANDS[command]();
    e.preventDefault();
  }
});
// Ctrl+C copies the path of what is selected in the drawing, if no text is selected. VS Code takes the key for itself and
// sends the command `copy`; that does nothing without a text, unless `beforecopy` says that there is something to copy.
const isCopied = () => at.selection !== undefined && !String(getSelection()) && document.activeElement !== $("find"); // (the target of the event can be the field that had the keyboard before)
window.addEventListener("beforecopy", (e) => { if (isCopied()) e.preventDefault(); });
window.addEventListener("copy", (e) => {
  if (!isCopied()) return;
  const text = at.selection.part !== undefined ? join(at.level.path, at.selection.part) : nameOf(at.selection.net);
  e.clipboardData.setData("text/plain", text);
  e.preventDefault();
  say(`Copied: ${text}`);
});
window.addEventListener("mousedown", (e) => {
  if (!e.target.closest("#menu, #do-pictures, #do-open")) closeMenu();
  if (!e.target.closest("#found, .field")) closeFound();
  if (e.target === $("help")) closeHelp();
});
window.addEventListener("blur", () => { closeMenu(); $("tip").hidden = true; });
// The plugin wants to know whether the keyboard is here. When VS Code takes it and gives it back at once, it goes to the
// page, and not to what had it in the page (the find box)
let hadKeys, lostKeys = 0;
const tellKeys = () => api.postMessage({ type: "keys", has: document.hasFocus() });
window.addEventListener("focusin", (e) => (hadKeys = e.target));
window.addEventListener("blur", () => { lostKeys = performance.now(); tellKeys(); });
window.addEventListener("focus", () => {
  if (performance.now() - lostKeys < 500 && document.activeElement === document.body && hadKeys && hadKeys.isConnected) hadKeys.focus();
  tellKeys();
});
// The panel gets wider or narrower
$("grip").addEventListener("mousedown", (e) => {
  const [x, side] = [e.clientX, look.side], move = (m) => { look.side = Math.round(Math.min(window.innerWidth * 0.6, Math.max(220, side + x - m.clientX))); showLook(); };
  window.addEventListener("mousemove", move);
  window.addEventListener("mouseup", () => { window.removeEventListener("mousemove", move); setLook({}); }, { once: true });
  e.preventDefault();
});

const TAKE = {
  level: showLevel, start: showStart, reading: showReading,
  look: (m) => { look = { ...look, ...m.look }; showLook(); },
  answer: (m) => { const done = questions.get(m.id); questions.delete(m.id); if (done) done(m.answer); },
  select: (m) => at.level && pick({ part: m.name }), // the cursor in the text is on it
  do: (m) => (at.level || m.command === "help") && COMMANDS[m.command](),
  say: (m) => say(m.text),
};
window.addEventListener("message", ({ data }) => TAKE[data.type] && TAKE[data.type](data));
makeBar();
showLook();
tellKeys();
api.postMessage({ type: "ready" });
