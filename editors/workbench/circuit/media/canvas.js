// The sheet: a drawing that can be moved and enlarged, and in which parts, nets and marks are picked with the mouse.
//
// What is picked is `{ part }`, `{ net, isPin, isOpen }` or `{ check }`, with the names of the drawing, or undefined; `isPin`: it
// was its pin, and `isOpen` a pin that leads to what is not drawn. The page gives the functions of `tell`: pick(what), more(what)
// for a click with Shift or Ctrl, or for a box, which has `{ parts }`, enter(what) after a double click, menu(what, x, y),
// hover(what, event), zoomed(k), and selected(), which answers with what is selected (picked.js), with the names of the drawing.
// What a click or a key changes glides there (motion.js); what the mouse moves is there at once.
function Canvas(tell) {
  const sheet = $("sheet"), box = $("box");
  const LEAST = 0.02, MOST = 8, READABLE = 0.6; // of `view.k`
  const MARGIN = 30, TOP = 20; // around the whole drawing; more at the top, for what lies there (`#only`, `#compared`)
  let drawing, world, nodes, runs, size, symbols = new Map(), parts = new Map(); // `runs`: the wires by the place on the sheet; `symbols`: the nodes of the `parts`, both by their names
  let larger; // `{ room, state, view }`: what the user had with more room, and the view that is there instead of it
  let view = { x: 0, y: 0, k: 1 }, isMoved = false, isAll = false, isLarge = false;
  const roomOf = (width, height) => [Math.max(width - 2 * MARGIN, width / 2), Math.max(height - TOP - 2 * MARGIN, height / 2)]; // without the margins, which get smaller in a very low pane

  // All that is new until the next picture glides there from what this one shows. `way`: how the two drawings belong together
  // (Motion.glide)
  let left;
  function leave(way) {
    if (!left) {
      left = world && Motion.isWanted() ? { ...Motion.seen(world, view), drawing, size } : {};
      requestAnimationFrame(() => {
        const was = left;
        left = undefined;
        if (was.world && world) Motion.glide(sheet, was, { world, view, drawing, size }, was.way);
      });
    }
    if (way) left.way = way;
  }

  // ------------------------------------------------------------- the view

  function apply() {
    if (!world) return;
    world.setAttribute("transform", `translate(${view.x},${view.y}) scale(${view.k})`);
    const thick = (2 ** (Math.max(0, Math.round(2 * Math.log2(0.5 / view.k))) / 2)).toFixed(2); // (else the lines of a small drawing vanish)
    if (world.style.getPropertyValue("--thick") !== thick) world.style.setProperty("--thick", thick);
    showTexts();
    tell.zoomed(view.k);
  }

  // A browser lays out all texts anew with each step of the zoom, and with thousands of them this takes longer than all else. So a
  // drawing with many has only those that can be read and are in the window, or near it
  const MANY = 600, PIECE = 400, AROUND = 300, LEGIBLE = 4.5; // texts; px of the drawing; px of the screen
  let texts, there = new Set(), middles; // the nodes with texts, by the pieces of the drawing; those that are there; and the middle of each node
  function sortTexts(places) {
    [texts, there, middles] = [undefined, new Set(), undefined];
    if (places.length * 2.5 < MANY || world.getElementsByTagName("text").length < MANY) return;
    [texts, middles] = [new Map(), new Map()];
    for (const [node, x, y] of places) {
      const key = `${Math.floor(x / PIECE)} ${Math.floor(y / PIECE)}`;
      if (!texts.has(key)) texts.set(key, []);
      texts.get(key).push(node);
      middles.set(node, [x, y]);
      node.classList.add("bare");
    }
  }
  function showTexts() {
    if (!texts) return;
    const next = new Set(), pieceAt = (v) => Math.floor(v / PIECE);
    if (10 * view.k * devicePixelRatio >= LEGIBLE) {
      const [x0, y0] = [-view.x / view.k - AROUND, -view.y / view.k - AROUND], [x1, y1] = [(sheet.clientWidth - view.x) / view.k + AROUND, (sheet.clientHeight - view.y) / view.k + AROUND];
      for (let x = pieceAt(x0); x <= pieceAt(x1); x++) for (let y = pieceAt(y0); y <= pieceAt(y1); y++) if (texts.has(`${x} ${y}`)) next.add(`${x} ${y}`);
    }
    for (const key of there) if (!next.has(key)) for (const node of texts.get(key)) node.classList.add("bare");
    for (const key of next) if (!there.has(key)) for (const node of texts.get(key)) node.classList.remove("bare");
    there = next;
  }
  // Where a node is on the screen, also when its text is not there
  function rectOf(node) {
    const away = texts && !node.classList.contains("part") && node.closest(".bare");
    if (!away) return node.getBoundingClientRect();
    const [x, y] = middles.get(away), s = sheet.getBoundingClientRect(), [left, top] = [s.left + view.x + (x - 20) * view.k, s.top + view.y + (y - 10) * view.k];
    return { left, top, right: left + 40 * view.k, bottom: top + 20 * view.k };
  }

  // The view as the user left it, or else the whole drawing. When that would be too small to read, a part of it:
  // the selected part, or the upper left corner. `fit` asks for all of it.
  function look() {
    const w = sheet.clientWidth, height = sheet.clientHeight - TOP, [wide, high] = roomOf(w, sheet.clientHeight);
    if (!world || !wide || !high || isMoved) return apply();
    const k = Math.min(1.7, wide / size.width, high / size.height);
    isLarge = k < 0.25;
    if (isLarge && !isAll) {
      const first = drawing.parts.reduce((a, b) => (b.x + b.y < a.x + a.y ? b : a), size), chosen = [...sheet.querySelectorAll(".selected")];
      view = { k: 0.75, x: 20 - Math.max(size.x, first.x - 250) * 0.75, y: TOP + 20 - Math.max(size.y, first.y - 120) * 0.75 };
      apply();
      if (chosen.length) bringIn(frameOf(chosen), chosen.length > 1);
    } else {
      view = { k, x: (w - size.width * k) / 2 - size.x * k, y: TOP + (height - size.height * k) / 2 - size.y * k };
      apply();
    }
  }

  // What holds all of these, on the screen
  function frameOf(all) {
    const rects = all.map(rectOf), end = (side, best) => rects.reduce((most, r) => best(most, r[side]), rects[0][side]);
    return { left: end("left", Math.min), right: end("right", Math.max), top: end("top", Math.min), bottom: end("bottom", Math.max) };
  }
  // Moves what is out of the window, a rectangle on the screen, to the middle. `isWhole`: all of it has to be seen, so what is
  // larger than the window gets smaller
  function bringIn(r, isWhole) {
    const s = sheet.getBoundingClientRect(), [wide, high] = roomOf(s.width, s.height);
    if (r.left >= s.left && r.right <= s.right && r.top >= s.top && r.bottom <= s.bottom) return;
    const k = isWhole ? Math.max(LEAST, view.k * Math.min(1, wide / (r.right - r.left), high / (r.bottom - r.top))) : view.k;
    const x = ((r.left + r.right) / 2 - s.left - view.x) / view.k, y = ((r.top + r.bottom) / 2 - s.top - view.y) / view.k;
    view = { k, x: s.width / 2 - x * k, y: (s.height + TOP) / 2 - y * k };
    isMoved = true;
    apply();
  }

  function zoomTo(k, x = sheet.clientWidth / 2, y = sheet.clientHeight / 2) {
    k = Math.min(MOST, Math.max(LEAST, k));
    view = { k, x: x - ((x - view.x) * k) / view.k, y: y - ((y - view.y) * k) / view.k };
    isMoved = true;
    apply();
  }

  function fit() {
    leave();
    [isMoved, isAll] = [false, true];
    look();
  }

  // ------------------------------------------------- the drawing, and what is lit

  const STEP = 200;
  const cellsOf = (x0, y0, x1, y1, f) => {
    for (let x = Math.floor(x0 / STEP); x <= Math.floor(x1 / STEP); x++) for (let y = Math.floor(y0 / STEP); y <= Math.floor(y1 / STEP); y++) f(`${x} ${y}`);
  };
  const runsOf = (wire) => (wire.pieces || [...wire.d.matchAll(/M([-\d.]+) ([-\d.]+)([HV])([-\d.]+)/g)].map(([, x, y, way, to]) => (way === "H" ? [+x, +y, +to, +y] : [+x, +y, +x, +to])))
    .map(([x, y, u, v]) => ({ x0: Math.min(x, u), y0: Math.min(y, v), x1: Math.max(x, u), y1: Math.max(y, v), net: wire.net, slope: x === u || y === v ? 0 : (v - y) / (u - x) })); // (a designer can draw one that is slanted)
  function farFrom({ x0, y0, x1, y1, slope }, x, y) {
    if (!slope) return Math.hypot(Math.max(x0 - x, 0, x - x1), Math.max(y0 - y, 0, y - y1));
    const [w, h, from] = [x1 - x0, Math.abs(y1 - y0) * Math.sign(slope), slope > 0 ? y0 : y1], t = Math.min(1, Math.max(0, ((x - x0) * w + (y - from) * h) / (w * w + h * h)));
    return Math.hypot(x - x0 - t * w, y - from - t * h);
  }

  // The net of the wire that is nearest to a point, not farther than `reach`
  function wireAt(x, y, reach) {
    let best, least = reach;
    cellsOf(x - reach, y - reach, x + reach, y + reach, (key) => {
      for (const r of runs.get(key) || []) {
        const far = farFrom(r, x, y);
        if (far < least) [best, least] = [r.net, far];
      }
    });
    return best;
  }

  // `was`: what `state()` said when this level was left, or undefined. It counts only for the same style of drawing. `point`: the texts of an operating point. `way`: as in
  // `leave`
  function show(next, was, point, way) {
    leave(way);
    drawing = next;
    world = larger = undefined;
    [nodes, runs, shown, symbols, parts, texts] = [new Map(), new Map(), {}, new Map(), new Map(), undefined];
    sheet.replaceChildren();
    if (!drawing) return;
    const made = (drawing.isCopied ? Copied : Symbols).draw(drawing, point);
    ({ world, nodes } = made);
    sortTexts(made.places);
    sheet.append(world);
    for (const node of world.querySelectorAll(".part")) symbols.set(node.dataset.name, node);
    for (const p of drawing.parts) parts.set(p.name, p);
    size = drawing.box || (texts ? Symbols.boxOf(drawing, Schematic.style.measure) : world.getBBox());
    for (const wire of drawing.wires) if (wire.net !== null) for (const r of runsOf(wire)) cellsOf(r.x0, r.y0, r.x1, r.y1, (key) => { if (!runs.has(key)) runs.set(key, []); runs.get(key).push(r); });
    ({ view, isMoved, isAll } = was && was.style === styleOf(drawing) ? was : { view, isMoved: false, isAll: false });
  }
  // (in a drawing that is copied, and in each copy, all stands somewhere else than in the own one)
  const styleOf = (one) => one && one.copy && one.copy.number, state = () => ({ view, isMoved, isAll, style: styleOf(drawing) });
  // The same view of another version of the drawing: what is in the middle, or the part that is selected, stays where it is.
  // `nameIn` tells the name that a part has in that version
  function stateFor(next, nameIn) {
    const style = styleOf(next);
    if (!isMoved || !drawing || !next) return { ...state(), style };
    const x = (sheet.clientWidth / 2 - view.x) / view.k, y = (sheet.clientHeight / 2 - view.y) / view.k, far = (p) => Math.hypot(p.x - x, p.y - y), part = sheet.querySelector(".selected");
    const others = new Map(next.parts.map((p) => [p.name, p])), same = drawing.parts.map((p) => [p, others.get(next.drawnAs.get(nameIn(p.name)) || nameIn(p.name))]).filter(([, other]) => other);
    const [p, other] = same.find(([one]) => part && one.name === part.dataset.name) || same.reduce((a, b) => (a && far(a[0]) <= far(b[0]) ? a : b), undefined) || [];
    return p && { view: { k: view.k, x: view.x + (p.x - other.x) * view.k, y: view.y + (p.y - other.y) * view.k }, isMoved, isAll, style };
  }

  function light(cls, nets, parts = []) {
    for (const n of sheet.querySelectorAll("." + cls)) n.classList.remove(cls);
    for (const net of nets) for (const n of (nodes && nodes.get(net)) || []) n.classList.add(cls);
    for (const part of parts) if (symbols.has(part)) symbols.get(part).classList.add(cls);
  }
  // `parts`: the names of those that are selected. `mates`: others that belong to them
  function select(parts = [], mates = []) {
    for (const n of sheet.querySelectorAll(".selected, .mate")) n.classList.remove("selected", "mate");
    for (const name of parts) if (symbols.has(name)) symbols.get(name).classList.add("selected");
    for (const name of mates) if (symbols.has(name) && !symbols.get(name).classList.contains("selected")) symbols.get(name).classList.add("mate");
  }

  const partsOf = (what) => Picked.partsOf(what).filter((name) => symbols.has(name)).map((name) => symbols.get(name)), netsOf = (what) => Picked.netsOf(what).filter((net) => nodes && nodes.has(net));
  // What is not seen of it (picked.js) in the frame `s` on the screen: all its parts, if one of them is not wholly there; or
  // when it has no parts the first piece of each net of which nothing is there
  function unseen(what, s) {
    const parts = partsOf(what), isIn = (r) => r.left >= s.left && r.right <= s.right && r.top >= s.top && r.bottom <= s.bottom, isSeen = (n) => { const r = rectOf(n); return r.right > s.left && r.left < s.right && r.bottom > s.top && r.top < s.bottom; };
    return parts.length ? (isIn(frameOf(parts)) ? [] : parts) : netsOf(what).filter((net) => !nodes.get(net).some(isSeen)).map((net) => nodes.get(net)[0]);
  }
  // Shows the place of it, large enough to read it if `isClose`
  function reveal(what, isClose) {
    if (!partsOf(what).length && !netsOf(what).length) return;
    leave();
    if (isClose && view.k < READABLE) zoomTo(0.9);
    const s = sheet.getBoundingClientRect(), away = unseen(what, s), r = away.length > 0 && frameOf(away), isLong = r && !partsOf(what).length && (r.right - r.left > s.width || r.bottom - r.top > s.height);
    if (r) bringIn(isLong && away.length === 1 ? { left: r.left, right: r.left, top: r.top, bottom: r.top } : r, away.length > 1); // (of a long wire its start)
  }

  // Where a mark can stand without covering a name
  function placeOf({ part, net }) {
    const p = part !== undefined && parts.get(part);
    if (p) {
      const f = p.flip ? -1 : 1;
      const [x, y] = p.width !== undefined ? [p.width, 0] : p.dir === "v" ? [p.kind === "mosfet" || p.kind === "bjt" ? -38 * f : -20, 13] : p.kind === "mosfet" ? [14, 34 * f] : [0, -13];
      return [p.x + x, p.y + y];
    }
    const wire = drawing.wires.find((w) => w.net === net), name = drawing.labels.find((l) => l.net === net);
    if (wire) {
      const r = runsOf(wire).reduce((a, b) => (b.x1 - b.x0 + b.y1 - b.y0 > a.x1 - a.x0 + a.y1 - a.y0 ? b : a));
      return [(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2];
    }
    return name && [name.x, name.y - 16];
  }

  // The marks that are there already stay as they are; a drawing that glides goes on, and the new ones appear in it
  let shown = {}; // what the marks of this drawing were made from, by their group
  function isNew(id, all, way) {
    const now = JSON.stringify(all);
    if (!world || shown[id] === now) return false;
    shown[id] = now;
    if (left || !Motion.isMoving()) leave(way);
    for (const n of sheet.querySelectorAll(`#${id}`)) n.remove();
    return true;
  }

  // `checks`: `{ level, part, net, isBroken }`, those that matter most first
  function mark(checks) {
    if (!isNew("marks", checks)) return;
    for (const n of sheet.querySelectorAll(".broken")) n.classList.remove("broken");
    const marks = make("g", { id: "marks" }), taken = new Set();
    checks.forEach((check, k) => {
      const place = taken.size < 1000 && placeOf(check), part = check.isBroken && symbols.get(check.part);
      if (part) part.classList.add("broken");
      if (!place || taken.has(String(place))) return;
      taken.add(String(place));
      const badge = Symbols.badge(check.level);
      badge.setAttribute("transform", `translate(${place})`);
      Object.assign(badge.dataset, { check: k, on: check.part || check.net });
      marks.append(badge);
    });
    world.append(marks);
  }

  // `parts`: `{ part, is }`, those that are different from another version of the netlist
  function compare(changed, way) {
    if (!isNew("halos", changed, way)) return;
    for (const n of sheet.querySelectorAll(".marked")) n.classList.remove("marked");
    const halos = make("g", { id: "halos" }), done = new Set();
    for (const { part, is } of changed) {
      const p = !done.has(part) && parts.get(part);
      if (p) {
        const halo = Symbols.halo(p, is);
        halo.dataset.on = part;
        halos.append(halo);
        symbols.get(part).classList.add("marked");
      }
      done.add(part);
    }
    world.prepend(halos);
  }

  // ------------------------------------------------------------ the mouse

  const spot = (e) => { const s = sheet.getBoundingClientRect(); return [e.clientX - s.left, e.clientY - s.top]; };
  function targetOf(e) {
    if (!world) return undefined;
    const node = e.target.closest("[data-check], [data-net], .part"), of = node && node.dataset;
    if (node && of.check !== undefined) return { check: +of.check };
    if (node && of.net !== undefined) return { net: of.net, isPin: node.classList.contains("port"), isOpen: node.classList.contains("open") };
    if (node) return { part: of.name };
    const [x, y] = spot(e), net = wireAt((x - view.x) / view.k, (y - view.y) / view.k, Math.min(60, 7 / view.k));
    return net === undefined ? undefined : { net };
  }

  // The parts that are wholly in a box between two corners on the sheet. (Not the texts beside them: nobody draws a box around
  // those)
  function partsIn(from, to) {
    const [[x0, y0], [x1, y1]] = [Math.min, Math.max].map((end) => [(end(from[0], to[0]) - view.x) / view.k, (end(from[1], to[1]) - view.y) / view.k]);
    const cornersOf = (p) => (p.width === undefined ? p.pins.map(([, x, y]) => [x, y]) : [[0, 0], [p.width, p.height]]);
    return drawing.parts.filter((p) => cornersOf(p).every(([x, y]) => p.x + x >= x0 && p.x + x <= x1 && p.y + y >= y0 && p.y + y <= y1)).map((p) => p.name);
  }

  const isMore = (e) => e.shiftKey || e.ctrlKey || e.metaKey; // it is picked beside what is selected already
  let drag, isDragged = false;
  sheet.addEventListener("mousedown", (e) => {
    drag = { at: spot(e), view, button: e.button, x: e.clientX, y: e.clientY, isBox: e.button === 2 || (e.button === 0 && isMore(e)) };
    isDragged = false;
    tell.hover();
  });
  window.addEventListener("mousemove", (e) => {
    if (!drag || !e.buttons || !world) return;
    const [dx, dy] = [e.clientX - drag.x, e.clientY - drag.y];
    if (!isDragged && Math.hypot(dx, dy) < 4) return;
    if (!isDragged) Motion.end();
    isDragged = true;
    if (drag.isBox) { // what is in it is selected, or with the right button gets as large as the window
      const [x, y] = spot(e);
      box.hidden = false;
      Object.assign(box.style, { left: `${Math.min(x, drag.at[0])}px`, top: `${Math.min(y, drag.at[1])}px`, width: `${Math.abs(dx)}px`, height: `${Math.abs(dy)}px` });
      if (drag.button !== 2) light("near", [], partsIn(drag.at, [x, y]));
      return;
    }
    sheet.classList.add("is-moving");
    view = { ...drag.view, x: drag.view.x + dx, y: drag.view.y + dy };
    isMoved = true;
    apply();
  });
  window.addEventListener("mouseup", (e) => {
    const was = drag;
    drag = undefined;
    box.hidden = true;
    sheet.classList.remove("is-moving");
    if (!was || e.button !== was.button || !was.isBox) return;
    if (e.button !== 2) {
      const parts = isDragged && world ? partsIn(was.at, spot(e)) : [];
      light("near", []);
      return void (parts.length && tell.more({ parts }));
    }
    if (!isDragged) return tell.menu(targetOf(e), e.clientX, e.clientY);
    const [x, y] = spot(e), [w, height] = [Math.abs(x - was.at[0]), Math.abs(y - was.at[1])];
    if (!world || w < 8 || height < 8) return;
    const k = Math.min(MOST, view.k * Math.min(sheet.clientWidth / w, sheet.clientHeight / height)), [cx, cy] = [(x + was.at[0]) / 2, (y + was.at[1]) / 2];
    leave();
    view = { k, x: sheet.clientWidth / 2 - ((cx - view.x) * k) / view.k, y: sheet.clientHeight / 2 - ((cy - view.y) * k) / view.k };
    isMoved = true;
    apply();
  });
  sheet.addEventListener("click", (e) => {
    const what = targetOf(e);
    if (isDragged) return;
    if (!isMore(e)) tell.pick(what);
    else if (what) tell.more(what); // (beside all: it was meant for something, so nothing gets lost)
  });
  sheet.addEventListener("dblclick", (e) => { const what = targetOf(e); if (what && !isDragged && !isMore(e)) tell.enter(what); });
  sheet.addEventListener("contextmenu", (e) => e.preventDefault()); // (it comes before the button is up)
  sheet.addEventListener("wheel", (e) => {
    e.preventDefault();
    Motion.end();
    zoomTo(view.k * Math.exp(-e.deltaY * (e.ctrlKey ? 0.01 : 0.0015)), ...spot(e));
  }, { passive: false });
  let near; // what the mouse was on
  sheet.addEventListener("mousemove", (e) => {
    if (e.buttons) return;
    const what = targetOf(e), key = JSON.stringify(what);
    if (key === near) return;
    near = key;
    sheet.classList.toggle("is-near", what !== undefined);
    light("near", what && what.net !== undefined ? [what.net] : []);
    tell.hover(what, e);
  });
  sheet.addEventListener("mouseleave", () => {
    near = undefined;
    light("near", []);
    tell.hover();
  });
  // What is selected, and was seen, is seen as well when there is less room, as when the text opens below the drawing. With as much room as
  // before the view is as it was, if the user has not moved it meanwhile
  let room = { width: 0, height: 0 };
  new ResizeObserver(() => {
    const s = sheet.getBoundingClientRect(), what = tell.selected();
    if (!s.width || !s.height) return; // (nothing is seen now)
    if (Motion.isMoving()) leave(); // (it goes on to the new middle)
    if (larger && larger.view !== view) larger = undefined;
    if (larger && s.width >= larger.room.width && s.height >= larger.room.height) {
      leave();
      [{ view, isMoved, isAll }, larger] = [larger.state, undefined];
    }
    const was = state(), isSeen = larger || !unseen(what, { left: s.left, top: s.top, right: s.left + room.width, bottom: s.top + room.height }).length;
    look();
    if (isMoved && isSeen && unseen(what, s).length) reveal(what);
    if (isMoved && view !== was.view) larger = { room, state: was, ...larger, view };
    room = { width: s.width, height: s.height };
  }).observe(sheet);

  return { show, state, stateFor, look, fit, light, select, reveal, mark, compare, has: (net) => nodes !== undefined && nodes.has(net), hasPart: (name) => symbols.has(name), zoom: (factor) => { leave(); zoomTo(view.k * factor); }, isPart: () => isLarge && !isAll, world: () => world, drawing: () => drawing };
}
