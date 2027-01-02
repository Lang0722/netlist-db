// The sheet: a drawing that can be moved and enlarged, and in which parts, nets and marks are
// picked with the mouse.
//
// What is picked is `{ part }`, `{ net, isPin, isOpen }` or `{ check }`, with the names of the
// drawing, or undefined; `isPin`: it was its pin, and `isOpen` a pin that leads to what is not
// drawn. It has a `chip`, if it was what is said of it there (chips.js). The page gives the
// functions of `tell`: pick(what), more(what)
// for a click with Shift or Ctrl, or for a box, which has `{ parts }`, enter(what) after a double
// click, menu(what, x, y), hover(what, event), zoomed(k), aimed() when a box to zoom into begins or
// is over, there(what) for what is different outside of the window and is to be shown (edges.js),
// and selected(), which answers with what is selected (picked.js), with the names of the drawing.
// What a click or a key changes glides there (motion.js); what the mouse moves is there at once.
function Canvas(tell) {
  const sheet = $("sheet");
  const box = $("box");
  const LEAST = 0.02;
  const MOST = 8;
  const READABLE = 0.6; // of `view.k`
  const MARGIN = 30;
  const TOP = 20;
  // around the whole drawing; more at the top and at the bottom, for what lies there (`#top`,
  // `#foot`)
  const BOTTOM = 34;
  const COVERED = 60; // px at the bottom, with BOTTOM: the strip, and the line above it
  let drawing;
  let world;
  let runs;
  let size;
  let parts = new Map(); // `runs`: the wires by the place on the sheet; `parts`: by their names
  // `{ room, state, view }`: what the user had with more room, and the view that is there instead
  // of it
  let larger;
  let view = { x: 0, y: 0, k: 1 };
  let isMoved = false;
  let isAll = false;
  let isLarge = false;
  const roomOf = (width, height) => [
    Math.max(width - 2 * MARGIN, width / 2),
    Math.max(height - TOP - BOTTOM - 2 * MARGIN, height / 2),
  ]; // without the margins, which get smaller in a very low pane

  // All that is new until the next picture glides there from what this one shows. `way`: how the
  // two drawings belong together (Motion.glide)
  let left;
  let near; // `near`: what the mouse was on
  function leave(way) {
    if (!left) {
      left = world && Motion.isWanted() ? { ...Motion.seen(world, view), drawing, size } : {};
      if (left.world && Motion.isEach(drawing, way)) spread([seenIn(sheetSize(), view, AROUND)]);
      requestAnimationFrame(() => {
        const was = left;
        const now = { world, view, drawing, size };
        const rooms = () => passed(was.view, view); // (what it passes has to be there)
        left = undefined;
        if (!was.world || !world) return;
        if (
          was.world !== world &&
          Motion.isEach(was.drawing, was.way) &&
          Motion.isEach(drawing, was.way)
        ) {
          spread(rooms());
        } else if (pieces && drawing.parts.length <= Motion.most()) {
          (isFar ? sketches : pieces).show(rooms());
        }
        Motion.glide(sheet, was, now, was.way, () => {
          if (world === now.world) refill();
        });
      });
    }
    if (way) left.way = way;
  }

  // ------------------------------------------------------------- the view

  function apply() {
    if (!world) return;
    world.setAttribute("transform", `translate(${view.x},${view.y}) scale(${view.k})`);
    // (else the lines of a small drawing vanish)
    const thick = (2 ** (Math.max(0, Math.round(2 * Math.log2(0.5 / view.k))) / 2)).toFixed(2);
    if (world.style.getPropertyValue("--thick") !== thick) {
      world.style.setProperty("--thick", thick);
      stretch();
    }
    write(Chips.scaleFor(view.k));
    fill();
    // (with all that is seen, and at its place: so the browser has to work it out only once)
    if (!world.isConnected) sheet.append(world);
    pointOut();
    tell.zoomed(view.k);
  }
  const sheetSize = () => ({ width: sheet.clientWidth, height: sheet.clientHeight });
  const passed = (a, b) =>
    Array.from({ length: 9 }, (_, n) => {
      const [x, y, k] = ["x", "y", "k"].map((key) => a[key] + ((b[key] - a[key]) * n) / 8);
      return seenIn(sheetSize(), { x, y, k }, AROUND);
    });
  // What of the drawing a window of this size shows, and what is around that: a room, [x0, y0, x1,
  // y1]
  const seenIn = ({ width, height }, { x, y, k } = view, more = 0) => [
    -x / k - more,
    -y / k - more,
    (width - x) / k + more,
    (height - y) / k + more,
  ];
  const freeIn = (size) => {
    const [x0, y0, x1, y1] = seenIn(size);
    const low = size.height > 260 ? (COVERED + BOTTOM) / view.k : 0;
    return [x0, y0 + TOP / view.k, x1, Math.max(y0, y1 - low)];
  }; // the same without what the strip and the line about the selection cover
  const isIn = ([x0, y0, x1, y1], [a, b, c, d]) => x0 >= a && y0 >= b && x1 <= c && y1 <= d;
  const isPartlyIn = ([x0, y0, x1, y1], [a, b, c, d]) => x1 > a && y1 > b && x0 < c && y0 < d;
  const around = (rooms) =>
    rooms.reduce(
      ([a, b, c, d], [x, y, u, v]) => [
        Math.min(a, x, u),
        Math.min(b, y, v),
        Math.max(c, x, u),
        Math.max(d, y, v),
      ],
      [Infinity, Infinity, -Infinity, -Infinity],
    );

  // The view as the user left it, or else the whole drawing. When that would be too small to read,
  // a part of it: the selected part, or the upper left corner, or if that is empty the part that is
  // nearest to it (a designer can begin anywhere). `fit` asks for all of it.
  function look() {
    const w = sheet.clientWidth;
    const height = sheet.clientHeight - TOP - BOTTOM;
    const [wide, high] = roomOf(w, sheet.clientHeight);
    if (!world || !wide || !high || isMoved) return apply();
    let all = size;
    let k = kOf(size, wide, high);
    isLarge = k < 0.25;
    for (let n = 0, scale; n < 8 && scale !== Chips.scaleFor(k); n++) {
      scale = Chips.scaleFor(k);
      all = sizeAt(k);
      k = kOf(all, wide, high);
    } // (the smaller the view, the more room the chips take in it)
    if (isLarge && !isAll) {
      const k = 0.75;
      const corner = [size.x, size.y, size.x + (w - 20) / k, size.y + (height - 20) / k];
      const isEmpty =
        drawing.parts.length && !drawing.parts.some((p) => isPartlyIn(Symbols.roomOf(p), corner));
      const chosen = partsWith("selected");
      const first = isEmpty
        ? drawing.parts.reduce((a, b) => (b.x + b.y < a.x + a.y ? b : a))
        : size;
      view = {
        k,
        x: 20 - Math.max(size.x, first.x - 250) * k,
        y: TOP + 20 - Math.max(size.y, first.y - 120) * k,
      };
      if (chosen.length) bringIn(around(chosen.map(Symbols.roomOf)), chosen.length > 1);
    } else {
      view = {
        k,
        x: (w - all.width * k) / 2 - all.x * k,
        y: TOP + (height - all.height * k) / 2 - all.y * k,
      };
    }
    apply();
  }
  const kOf = ({ width, height }, wide, high) => Math.min(1.7, wide / width, high / height);
  // All of the drawing in a view `k`, with the chips at its edges
  function sizeAt(k) {
    const [x0, y0, x1, y1] = around([
      [size.x, size.y, size.x + size.width, size.y + size.height],
      ...chipRooms(Chips.scaleFor(k)),
    ]);
    return { x: x0, y: y0, width: x1 - x0, height: y1 - y0 };
  }

  // Moves a room of the drawing that is not wholly in the window to the middle. `isWhole`: all of
  // it has to be seen, so what is larger than the window gets smaller
  function bringIn([x0, y0, x1, y1], isWhole, seen) {
    const { width, height } = sheet.getBoundingClientRect();
    const [wide, high] = roomOf(width, height);
    if (isIn([x0, y0, x1, y1], seen || seenIn({ width, height }))) return;
    const k = isWhole
      ? Math.max(LEAST, Math.min(view.k, wide / (x1 - x0), high / (y1 - y0)))
      : view.k;
    view = { k, x: (width - (x0 + x1) * k) / 2, y: (height + TOP - BOTTOM - (y0 + y1) * k) / 2 };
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

  // Moves the window so many px over the drawing, but something of that stays in its middle. (Who
  // is farther away already can only come back)
  function slide(x, y) {
    const { width, height } = room;
    const go = (at, by, long, from, wide) =>
      Moves.within(at, -by, long / 4 - (from + wide) * view.k, 0.75 * long - from * view.k);
    const next = {
      k: view.k,
      x: go(view.x, x, width, size.x, size.width),
      y: go(view.y, y, height, size.y, size.height),
    };
    if (next.x === view.x && next.y === view.y) return;
    view = next;
    isMoved = true;
    apply();
  }

  // What is between two corners on the sheet gets as large as the window. false: nobody can have
  // meant that, it is too small
  function zoomInto([x, y], [u, v]) {
    const { width, height } = sheetSize();
    const [w, h] = [Math.abs(x - u), Math.abs(y - v)];
    const k = Math.min(MOST, view.k * Math.min(width / w, height / h));
    if (!world || w < 8 || h < 8) return false;
    leave();
    view = {
      k,
      x: width / 2 - (((x + u) / 2 - view.x) * k) / view.k,
      y: height / 2 - (((y + v) / 2 - view.y) * k) / view.k,
    };
    isMoved = true;
    apply();
    return true;
  }

  // The arrow keys move the window as long as one is held, and then softly to the end of the step
  // (moves.js)
  const WAYS = {
    ArrowLeft: ["x", -1],
    ArrowRight: ["x", 1],
    ArrowUp: ["y", -1],
    ArrowDown: ["y", 1],
  };
  let held = [];
  // the arrow keys that are down, the newest last; how it goes on each way, `{ x, y }`, as long as
  // it does
  let pushes;
  function push(key) {
    if (!world || held.includes(key)) return; // (the keyboard repeats it)
    const [axis, way] = WAYS[key];
    if (!pushes) {
      const isSoft = Motion.isWanted();
      pushes = { x: new Moves.Push(isSoft), y: new Moves.Push(isSoft) };
      requestAnimationFrame((now) => pushOn(now, 16));
      tell.hover();
    }
    held.push(key);
    pushes[axis].press(way);
  }
  // `key` is up again; without one: all are
  function release(key) {
    held = key ? held.filter((one) => one !== key) : [];
    if (pushes) {
      for (const axis of ["x", "y"]) {
        const last = held.filter((one) => WAYS[one][0] === axis).pop();
        pushes[axis].release(last ? WAYS[last][1] : 0);
      }
    }
  }
  function pushOn(now, ms) {
    const { x, y } = pushes;
    const { width, height } = room;
    const time = Math.min(ms, 100); // (after a halt it does not jump)
    Motion.end();
    if (world) slide(x.next(time) * width, y.next(time) * height);
    if (!world || (x.isOver && y.isOver)) [held, pushes] = [[], undefined];
    else requestAnimationFrame((next) => pushOn(next, next - now));
  }

  // ------------------------------------------------- the drawing, and what is lit

  const STEP = 200;
  const cellsOf = (x0, y0, x1, y1, f) => {
    for (let x = Math.floor(x0 / STEP); x <= Math.floor(x1 / STEP); x++) {
      for (let y = Math.floor(y0 / STEP); y <= Math.floor(y1 / STEP); y++) f(`${x} ${y}`);
    }
  };
  const runsOf = (wire) =>
    wire.pieces.map(([x, y, u, v]) => ({
      x0: Math.min(x, u),
      y0: Math.min(y, v),
      x1: Math.max(x, u),
      y1: Math.max(y, v),
      net: wire.net,
      slope: x === u || y === v ? 0 : (v - y) / (u - x),
    })); // (a designer can draw one that is slanted)
  function farFrom({ x0, y0, x1, y1, slope }, x, y) {
    if (!slope) return Math.hypot(Math.max(x0 - x, 0, x - x1), Math.max(y0 - y, 0, y - y1));
    const [w, h, from] = [x1 - x0, Math.abs(y1 - y0) * Math.sign(slope), slope > 0 ? y0 : y1];
    const t = Math.min(1, Math.max(0, ((x - x0) * w + (y - from) * h) / (w * w + h * h)));
    return Math.hypot(x - x0 - t * w, y - from - t * h);
  }

  // The net of the wire that is nearest to a point, not farther than `reach`
  function wireAt(x, y, reach) {
    let best;
    let least = reach;
    cellsOf(x - reach, y - reach, x + reach, y + reach, (key) => {
      for (const r of runs.get(key) || []) {
        const far = farFrom(r, x, y);
        if (far < least) [best, least] = [r.net, far];
      }
    });
    return best;
  }

  // Not everything of a drawing with many texts is there: near enough to read them all that is in
  // the window or around it (pieces.js), and from afar the lines of all (sketch.js)
  const MANY = 600;
  const AROUND = 300;
  const LEGIBLE = 4.5;
  // texts; px of the drawing; px of the screen, for a text of 10; a screen that is finer than this
  // shows no more to the eye
  const SHARP = 1.5;
  const textsOf = ({ kind, lines, pins, texts }) =>
    texts ? texts.length : lines.length + (kind === "block" ? pins.length : 0);
  let things;
  let pieces;
  // `things`: all that `draw` puts there, `{ group, make, rooms, part, nets, at, look }`; `pieces`:
  // undefined if all of it is there always
  let isFar;
  let nets;
  let nodes;
  // all nets that are drawn; and of what is made the nodes of each net, and the one of each part
  let symbols;
  // for each class that something has for a while, `{ nets, parts }`: what is made later gets it,
  // too
  let lit;

  const on = (net, node) => {
    if (nodes.has(net)) nodes.get(net).push(node);
    else nodes.set(net, [node]);
    for (const [cls, { nets }] of lit) if (nets.has(net)) node.classList.add(cls);
    return node;
  };
  function nodeOf(one) {
    if (one.node) return one.node;
    const { part } = one;
    const node = (one.node = one.make());
    if (part === undefined) return node;
    symbols.set(part, node);
    for (const [cls, { parts }] of lit) if (parts.has(part)) node.classList.add(cls);
    return node;
  }
  function put(group, rooms, make, { nets: own = [], ...more }) {
    const one = { group, rooms, make, nets: own, ...more };
    for (const net of own) nets.add(net);
    things.push(one);
    if (pieces && !one.isLarge) pieces.add(one);
    else group.append(nodeOf(one));
  }
  // What has to be there now
  function fill() {
    if (!pieces) return;
    const was = isFar;
    const room = seenIn(sheetSize(), view, AROUND);
    isFar = 10 * view.k * Math.min(devicePixelRatio, SHARP) < LEGIBLE;
    pieces.show(isFar ? [] : [room]);
    if (isFar) sketches ||= sketch();
    if (sketches) sketches.show(isFar ? [room] : []);
    if (was === isFar) return;
    near = null; // (what is under the mouse has to be found anew, also when that is nothing)
    light("over", []);
    shine();
  }
  // For a while all of these rooms has its nodes, or with none given all that there is, also from
  // afar: so each part can glide on its own. Then only that is there again what has to be
  function spread(rooms) {
    if (!pieces) return;
    if (sketches) sketches.show([]);
    for (const node of glow) node.remove();
    if (rooms) pieces.show(rooms);
    else pieces.showAll();
  }
  const refill = () => {
    isFar = undefined;
    fill();
  };

  const WIDE = 2000; // px of the drawing: so far the lines go together
  let sketches;
  let looks;
  // the lines of all, by such squares; those of the things that look alike; and the nodes with what
  // is lit
  let glow;
  function linesOf(one) {
    const work = () => Sketch.linesOf(nodeOf(one), one.at);
    const key = one.look && `${one.look} ${one.nets.length > 0}`;
    if (!key) return (one.lines ||= work());
    if (!looks.has(key)) looks.set(key, work());
    return looks.get(key);
  }
  const drawn = (group, all) => {
    const node = make("g", { class: "sketch" }, ...Sketch.pathsOf(all));
    group.prepend(node);
    return node;
  };
  function sketch() {
    const squares = new Map();
    const broken = brokenNow();
    const all = new Pieces(
      WIDE,
      (one) => {
        if (one.node) one.group.prepend(one.node);
        else {
          one.node = drawn(
            one.group,
            one.things.map((thing) => [
              linesOf(thing).filter((line) => !line.isGround),
              thing.at || [0, 0],
            ]),
          );
        }
      },
      ({ node }) => node.remove(),
    );
    for (const one of things) {
      // (the lines of that one are not whole: they come with what is lit)
      if (one.look === "text" || isLit("broken", one.part)) continue;
      const key = one.rooms[0]
        .slice(0, 2)
        .map((v) => Math.floor(v / WIDE))
        .join(" ");
      if (!squares.has(one.group)) squares.set(one.group, new Map());
      if (!squares.get(one.group).has(key)) squares.get(one.group).set(key, []);
      squares.get(one.group).get(key).push(one);
    }
    for (const [group, own] of squares) {
      for (const things of own.values()) {
        all.add({ group, things, rooms: [around(things.flatMap(({ rooms }) => rooms))] });
      }
    }
    return Object.assign(all, { broken });
  }
  // From afar the lines of what is lit lie over the others. They are made once after each event,
  // whatever it lights
  const isLit = (cls, part) => lit.has(cls) && lit.get(cls).parts.has(part);
  const brokenNow = () => [...(lit.has("broken") ? lit.get("broken").parts : [])].join("|");
  let isAsked = false;
  function shine() {
    isAsked = false;
    for (const node of glow) node.remove();
    glow = [];
    if (!isFar) return;
    const classes = [...lit].filter(([, { nets, parts }]) => nets.size || parts.size);
    const groups = new Map();
    if (classes.length) {
      for (const one of things) {
        const own = classes.filter(([, { parts }]) => parts.has(one.part)).map(([cls]) => cls);
        const ofNet = classes
          .filter(([, { nets }]) => one.nets.some((net) => nets.has(net)))
          .map(([cls]) => cls);
        // (what is different has a ground of its own)
        if (!ofNet.length && own.every((cls) => cls === "marked")) continue;
        const [x, y, u, v] = one.rooms[0];
        const place = one.at || [0, 0];
        for (const line of linesOf(one)) {
          if (!own.length && line.level === undefined) continue;
          const now = {
            ...line,
            key: undefined,
            classes: line.classes.map((cls, k) =>
              [cls, ...(k ? [] : own), ...(k === line.level ? ofNet : [])].join(" "),
            ),
            ...(line.isGround && { steps: `h${u - x}v${v - y}h${x - u}z` }),
          };
          if (!groups.has(one.group)) groups.set(one.group, []);
          groups.get(one.group).push([[now], line.isGround ? [x, y] : place]);
        }
      }
    }
    for (const [group, all] of groups) {
      const node = drawn(group, all);
      group.append(node);
      glow.push(node);
    }
  }

  // `was`: what `state()` said when this level was left, or undefined. It counts only for the same
  // style of drawing. `point`: the texts of an operating point. `way`: as in `leave`
  function show(next, was, point, way) {
    leave(way);
    drawing = next;
    world = larger = pieces = sketches = isFar = undefined;
    [runs, parts, nets, nodes, symbols, looks, lit, shown, things, glow, places, said] = [
      new Map(),
      new Map(),
      new Set(),
      new Map(),
      new Map(),
      new Map(),
      new Map(),
      {},
      [],
      [],
      [],
    ];
    sheet.replaceChildren();
    if (!drawing) {
      aim(false);
      return pointOut();
    }
    const { supplies, ports, labels } = drawing;
    const count = drawing.parts.reduce(
      (sum, p) => sum + textsOf(p),
      supplies.length + ports.length + labels.length,
    );
    if (count >= MANY) {
      pieces = new Pieces(
        400,
        (one) => one.group.append(nodeOf(one)),
        ({ node }) => node.remove(),
      );
    }
    ({ world } = (drawing.isCopied ? Copied : Symbols).draw(drawing, point, put, on));
    if (!pieces) sheet.append(world);
    size =
      drawing.box || (pieces ? Symbols.boxOf(drawing, Schematic.style.measure) : world.getBBox());
    for (const p of drawing.parts) parts.set(p.name, p);
    for (const wire of drawing.wires) {
      if (wire.net !== null) {
        for (const r of runsOf(wire)) {
          cellsOf(r.x0, r.y0, r.x1, r.y1, (key) => {
            if (!runs.has(key)) runs.set(key, []);
            runs.get(key).push(r);
          });
        }
      }
    }
    ({ view, isMoved, isAll } =
      was && was.style === styleOf(drawing) ? was : { view, isMoved: false, isAll: false });
  }
  // All of it, for a picture: a copy of the world, and the room that it takes
  function whole() {
    write(1);
    if (pieces) spread();
    const copy = world.cloneNode(true);
    const room = pieces ? sizeAt(1) : world.getBBox();
    stretch(copy, 1);
    if (pieces) refill();
    write(Chips.scaleFor(view.k));
    return { copy, room };
  }
  // (in a drawing that is copied, and in each copy, all stands somewhere else than in the own one)
  const styleOf = (one) => one && one.copy && one.copy.number;
  const state = () => ({ view, isMoved, isAll, style: styleOf(drawing) });
  // The same view of another version of the drawing: what is in the middle, or the part that is
  // selected, stays where it is. `nameIn` tells the name that a part has in that version
  function stateFor(next, nameIn) {
    const style = styleOf(next);
    if (!isMoved || !drawing || !next) return { ...state(), style };
    const x = (sheet.clientWidth / 2 - view.x) / view.k;
    const y = (sheet.clientHeight / 2 - view.y) / view.k;
    const far = (p) => Math.hypot(p.x - x, p.y - y);
    const chosen = partsWith("selected");
    const others = new Map(next.parts.map((p) => [p.name, p]));
    const same = drawing.parts
      .map((p) => [p, others.get(next.drawnAs.get(nameIn(p.name)) || nameIn(p.name))])
      .filter(([, other]) => other);
    const [p, other] =
      same.find(([one]) => chosen.includes(one)) ||
      same.reduce((a, b) => (a && far(a[0]) <= far(b[0]) ? a : b), undefined) ||
      [];
    return (
      p && {
        view: {
          k: view.k,
          x: view.x + (p.x - other.x) * view.k,
          y: view.y + (p.y - other.y) * view.k,
        },
        isMoved,
        isAll,
        style,
      }
    );
  }

  // All of these nets and parts have the class, and nothing else
  function light(cls, nets, parts = []) {
    const each = (f) => {
      const all = lit.get(cls);
      for (const net of all.nets) for (const node of nodes.get(net) || []) f(node);
      for (const part of all.parts) if (symbols.has(part)) f(symbols.get(part));
    };
    if (!lit) return; // (there was no drawing yet)
    if (lit.has(cls)) each((node) => node.classList.remove(cls));
    lit.set(cls, { nets: new Set(nets), parts: new Set(parts) });
    each((node) => node.classList.add(cls));
    if (cls === "broken" && sketches && sketches.broken !== brokenNow()) {
      sketches.show([]);
      sketches = undefined;
      fill();
    }
    if (isFar && !isAsked) queueMicrotask(() => isAsked && shine());
    isAsked ||= isFar;
  }
  // What classes of `light` need in the drawing, a `defs` (hues.js), in place of what was there.
  // From afar it gets larger, as the lines do
  function define(defs) {
    if (!world) return;
    for (const one of world.querySelectorAll("#bands")) one.remove();
    if (defs) world.prepend(defs);
    stretch();
  }
  const stretch = (all = world, by = world.style.getPropertyValue("--thick") || 1) => {
    for (const one of all.querySelectorAll("#bands > linearGradient")) {
      one.setAttribute("gradientTransform", `scale(${by})`);
    }
  };
  const partsWith = (cls) =>
    lit && lit.has(cls)
      ? [...lit.get(cls).parts].map((name) => parts.get(name)).filter(Boolean)
      : [];
  // `parts`: the names of those that are selected. `mates`: others that belong to them
  function select(parts = [], mates = []) {
    light("selected", [], parts);
    light(
      "mate",
      [],
      [...mates].filter(
        (
          (isPart) => (name) =>
            !isPart(name)
        )(Picked.among(parts)),
      ),
    );
  }

  const partsOf = (what) =>
    Picked.partsOf(what)
      .map((name) => parts.get(name))
      .filter(Boolean);
  const netsOf = (what) => Picked.netsOf(what).filter((net) => nets && nets.has(net));
  // Where a net is: the runs of its wire, and its pins, names and supplies
  function roomsOf(net) {
    const isIt = (one) => one.net === net;
    const spot = (x, y) => [x - 5, y - 5, x + 5, y + 5];
    const { wires, supplies, ports, labels } = drawing;
    return [
      wires.filter(isIt).flatMap((wire) => wire.pieces.map((run) => around([run]))),
      [
        ...drawing.parts.flatMap((p) =>
          p.pins.filter((pin) => pin[3] === net).map(([, x, y]) => spot(p.x + x, p.y + y)),
        ),
        ...[...supplies, ...ports, ...labels].filter(isIt).map(({ x, y }) => spot(x, y)),
      ],
    ];
  }
  // What a window of this size does not show of it (picked.js), as rooms: all its parts, if one of
  // them is not wholly there; or when it has no parts, the wire of each net of which nothing is
  // there (of a single one that is longer than the window its start), or the first of its pins
  // `seen`: the window
  function unseen(what, size, seen = seenIn(size)) {
    const own = partsOf(what);
    const all = [
      ...own.map(Symbols.roomOf),
      ...(own.length
        ? chipRooms(said && said.scale, ({ part }) => own.some(({ name }) => name === part))
        : []),
    ];
    const names = all.length ? [] : netsOf(what);
    if (all.length) return isIn(around(all), seen) ? [] : all;
    return names.flatMap((net) => {
      const [wire, spots] = roomsOf(net);
      const [[x, y] = []] = wire;
      const [x0, y0, x1, y1] = around(wire);
      if ([...wire, ...spots].some((room) => isPartlyIn(room, seen))) return [];
      // (a supply is not drawn at all where there are only blocks)
      if (!wire.length) return spots.slice(0, 1);
      return [
        names.length === 1 && (x1 - x0 > seen[2] - seen[0] || y1 - y0 > seen[3] - seen[1])
          ? [x, y, x, y]
          : [x0, y0, x1, y1],
      ];
    });
  }
  // Shows the place of it, large enough to read it if `isClose`
  function reveal(what, isClose) {
    if (!partsOf(what).length && !netsOf(what).length) return;
    leave();
    if (isClose && view.k < READABLE) zoomTo(0.9);
    const size = sheet.getBoundingClientRect();
    const seen = isClose ? freeIn(size) : undefined;
    const away = unseen(what, size, seen); // (what is clicked on stays below the pointer)
    if (away.length) bringIn(around(away), away.length > 1, seen);
  }

  // Where a mark can stand without covering a name
  function placeOf({ part, net }) {
    const p = part !== undefined && parts.get(part);
    if (p) {
      const f = p.flip ? -1 : 1;
      const [x, y] =
        p.width !== undefined
          ? [p.width, 0]
          : p.dir === "v"
            ? [p.kind === "mosfet" || p.kind === "bjt" ? -38 * f : -20, 13]
            : p.kind === "mosfet"
              ? [14, 34 * f]
              : [0, -13];
      return [p.x + x, p.y + y];
    }
    const wire = drawing.wires.find((w) => w.net === net);
    const name = drawing.labels.find((l) => l.net === net);
    if (wire) {
      const r = runsOf(wire).reduce((a, b) =>
        b.x1 - b.x0 + b.y1 - b.y0 > a.x1 - a.x0 + a.y1 - a.y0 ? b : a,
      );
      return [(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2];
    }
    return name && [name.x, name.y - 16];
  }

  // The marks that are there already stay as they are; a drawing that glides goes on, and the new
  // ones appear in it
  let shown = {}; // what the marks of this drawing were made from, by their group
  function isNew(id, all, way) {
    const now = JSON.stringify(all);
    if (!world || shown[id] === now) return false;
    shown[id] = now;
    if (left || !Motion.isMoving()) leave(way);
    for (const n of world.querySelectorAll(`#${id}`)) n.remove();
    return true;
  }

  // `checks`: `{ level, part, net, isBroken }`, those that matter most first
  function mark(checks) {
    if (!isNew("marks", checks)) return;
    light(
      "broken",
      [],
      checks.filter((check) => check.isBroken).map((check) => check.part),
    );
    const marks = make("g", { id: "marks" });
    const taken = new Set();
    checks.forEach((check, k) => {
      const place = taken.size < 1000 && placeOf(check);
      if (!place || taken.has(String(place))) return;
      taken.add(String(place));
      const badge = Symbols.badge(check.level);
      badge.setAttribute("transform", `translate(${place})`);
      Object.assign(badge.dataset, { check: k, on: check.part || check.net });
      marks.append(badge);
    });
    world.append(marks);
  }

  // What is different from another version of the netlist, as `Chips.of` tells it: a ground behind
  // each of these parts, and beside it what it was and what it is. That gets larger than the
  // drawing when one would not be able to read it
  // `{ marks, chips, spots, ground: what is on the sheet already, scale, places: where the chips
  // stand, by the scale }`
  let said;
  function compare(what, way) {
    if (!isNew("halos", what, way)) return;
    const all = what.marks.filter(({ part, room }) => room || parts.has(part));
    const halos = make("g", { id: "halos" });
    const roomFor = ({ part, room }) => room || Symbols.groundOf(parts.get(part));
    light(
      "marked",
      [],
      all.flatMap(({ part, is }) => (part === undefined || is === "added" ? [] : [part])),
    );
    for (const one of all) {
      const halo = Symbols.halo(undefined, one.is, roomFor(one));
      if (one.part !== undefined) halo.dataset.on = one.part;
      halos.append(halo);
    }
    world.prepend(halos);
    said = what.chips.length
      ? {
          ...what,
          ground: Chips.groundOf(
            (drawing.isCopied ? Copied : Symbols).roomsOf(drawing, Schematic.style.measure),
            all.map((one) => [one.part ?? one.left, roomFor(one)]),
          ),
          places: new Map(),
        }
      : undefined;
    for (const node of world.querySelectorAll("#chips")) node.remove();
    places = Edges.placesOf({ marks: all, chips: what.chips }, roomFor);
    look();
  }
  // What of it is outside of the window is told at the edges. Nothing is moved before somebody
  // clicks there
  const ON_TOP = ["point", "followed", "corner", "message", "note", "brief", "views"];
  let places = [];
  // where something is different; and what lies on the sheet already, in px of the window
  let taken = [];
  const signs = Edges.signsOf($("edges"), ({ what, room }) => {
    sheet.focus();
    if (what) return tell.there(what);
    leave();
    if (view.k < READABLE) zoomTo(0.9);
    bringIn(room);
  });
  const pointOut = () =>
    signs(places.length ? Edges.outside(places, seenIn(room)) : {}, room, taken);
  function clear() {
    const { left: x, top: y } = sheet.getBoundingClientRect();
    taken = ON_TOP.map((id) => $(id).getBoundingClientRect())
      .filter(({ width }) => width > 0)
      .map((r) => [r.left - x, r.top - y, r.right - x, r.bottom - y]);
    pointOut();
  }
  const others = new ResizeObserver(clear); // (they get another size with each thing that they say)
  for (const id of ON_TOP) others.observe($(id));
  function placesAt(scale) {
    const { places, chips, ground } = said;
    const [wide, high] = roomOf(sheet.clientWidth || size.width, sheet.clientHeight || size.height);
    const k = kOf(size, wide, high);
    const [x, y] = [size.x + size.width / 2, size.y + size.height / 2];
    if (!places.has(scale)) {
      places.set(
        scale,
        Chips.place(
          chips,
          ground,
          [x - wide / k / 2, y - high / k / 2, x + wide / k / 2, y + high / k / 2],
          scale,
          Schematic.style.measure,
        ),
      );
    } // (beside the drawing there can be room, too)
    return places.get(scale);
  }
  // The rooms that they take then, or those of them that are meant. (From afar they are only dots)
  const chipRooms = (scale, isIt = () => true) =>
    said && scale && !Chips.isAfar(scale)
      ? placesAt(scale)
          .filter(({ k }) => isIt(said.chips[k]))
          .map(({ own }) => own)
      : [];
  function write(scale) {
    if (!said || said.scale === scale) return;
    said.scale = scale;
    for (const node of world.querySelectorAll("#chips")) node.remove();
    world.append(Chips.draw(said, Chips.isAfar(scale) ? [] : placesAt(scale), scale));
  }

  // ------------------------------------------------------------ the mouse

  const spot = (e) => {
    const s = sheet.getBoundingClientRect();
    return [e.clientX - s.left, e.clientY - s.top];
  };
  function whatIs(node) {
    const { check, net, name, chip } = node.dataset;
    const one = chip !== undefined && said.chips[chip];
    if (one) {
      return {
        ...(one.part !== undefined
          ? { part: one.part }
          : one.net !== undefined && { net: one.net }),
        chip: one,
      };
    }
    return check !== undefined
      ? { check: +check }
      : net !== undefined
        ? { net, isPin: node.classList.contains("port"), isOpen: node.classList.contains("open") }
        : { part: name };
  }
  const byWire = (place, far) => {
    const net = wireAt(...place, Math.min(60, far / view.k));
    return net === undefined ? undefined : { net };
  }; // `far`: px of the screen
  // From afar nothing has a node. What lies above the rest counts first: pins and supplies, then
  // wires, then parts
  function fromAfar(place) {
    const all = pieces.at(...place);
    const sign = all.find(
      (one) => one.part === undefined && one.nets.length && one.look !== "text",
    );
    const below = all.find((one) => one.part !== undefined);
    return sign ? whatIs(nodeOf(sign)) : byWire(place, 1) || (below && { part: below.part });
  }
  function targetOf(e) {
    if (!world) return undefined;
    const [x, y] = spot(e);
    const place = [(x - view.x) / view.k, (y - view.y) / view.k];
    const node = e.target.closest("[data-chip], [data-check], [data-net], .part");
    return (node && whatIs(node)) || (isFar && fromAfar(place)) || byWire(place, 7);
  }

  // The parts that are wholly in a box between two corners on the sheet. (Not the texts beside
  // them: nobody draws a box around those)
  function partsIn(from, to) {
    const [[x0, y0], [x1, y1]] = [Math.min, Math.max].map((end) => [
      (end(from[0], to[0]) - view.x) / view.k,
      (end(from[1], to[1]) - view.y) / view.k,
    ]);
    const cornersOf = (p) =>
      p.width === undefined
        ? p.pins.map(([, x, y]) => [x, y])
        : [
            [0, 0],
            [p.width, p.height],
          ];
    return drawing.parts
      .filter((p) =>
        cornersOf(p).every(
          ([x, y]) => p.x + x >= x0 && p.x + x <= x1 && p.y + y >= y0 && p.y + y <= y1,
        ),
      )
      .map((p) => p.name);
  }

  // The box between two corners on the sheet, or none
  function frame([x, y] = [], [u, v] = []) {
    box.hidden = x === undefined;
    if (!box.hidden) {
      Object.assign(box.style, {
        left: `${Math.min(x, u)}px`,
        top: `${Math.min(y, v)}px`,
        width: `${Math.abs(x - u)}px`,
        height: `${Math.abs(y - v)}px`,
      });
    }
  }
  // The right button zooms into a box at any time. After `aim` the left one does it, too, once:
  // with a box that is drawn, or with a click on each of two corners
  let aimed; // `{ at: the first corner, on the sheet }` from then on
  function aim(is = true) {
    if (is === (aimed !== undefined) || (is && !world)) return;
    aimed = is ? {} : undefined;
    sheet.classList.toggle("is-aiming", is);
    sheet.classList.remove("is-near");
    light("near", []);
    near = undefined;
    frame();
    tell.hover();
    tell.aimed();
  }
  // No box, neither one that is being drawn nor one that is to be drawn. false: there was none
  function giveUp() {
    const is = aimed !== undefined || (drag !== undefined && drag.isBox && isDragged);
    if (!is) return false;
    drag = undefined; // (what the button does until it is up means nothing now)
    light("near", []);
    frame();
    aim(false);
    return true;
  }

  // it is picked beside what is selected already
  const isMore = (e) => e.shiftKey || e.ctrlKey || e.metaKey;
  let drag;
  let isDragged = false;
  // `isForBox`: the button was pressed for a corner of a box, so the click picks nothing
  let isForBox = false;
  sheet.addEventListener("mousedown", (e) => {
    isForBox = aimed !== undefined && e.button === 0;
    drag = {
      at: spot(e),
      view,
      button: e.button,
      x: e.clientX,
      y: e.clientY,
      isBox: e.button === 2 || (e.button === 0 && (isForBox || isMore(e))),
      isZoom: e.button === 2 || isForBox,
    };
    isDragged = false;
    tell.hover();
  });
  window.addEventListener("mousemove", (e) => {
    if (!drag || !e.buttons || !world) return;
    const [dx, dy] = [e.clientX - drag.x, e.clientY - drag.y];
    if (!isDragged && Math.hypot(dx, dy) < 4) return;
    if (!isDragged) Motion.end();
    isDragged = true;
    if (drag.isBox) {
      // what is in it is selected, or gets as large as the window
      frame(drag.at, spot(e));
      if (!drag.isZoom) light("near", [], partsIn(drag.at, spot(e)));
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
    if (!aimed || isDragged) frame();
    sheet.classList.remove("is-moving");
    if (!was || e.button !== was.button || !was.isBox) return;
    if (was.isZoom && isDragged) return void (zoomInto(was.at, spot(e)) && aim(false));
    if (e.button === 2) {
      aim(false);
      return tell.menu(targetOf(e), e.clientX, e.clientY);
    }
    if (was.isZoom) {
      // a click on a corner
      if (!aimed) return; // (another level has come meanwhile)
      if (!aimed.at) aimed.at = was.at;
      else if (zoomInto(aimed.at, was.at)) aim(false);
      return;
    }
    const parts = isDragged && world ? partsIn(was.at, spot(e)) : [];
    light("near", []);
    if (parts.length) tell.more({ parts });
  });
  sheet.addEventListener("click", (e) => {
    const what = targetOf(e);
    if (isDragged || isForBox) return;
    if (!isMore(e)) tell.pick(what);
    // (beside all: it was meant for something, so nothing gets lost)
    else if (what) tell.more(what);
  });
  sheet.addEventListener("dblclick", (e) => {
    const what = targetOf(e);
    if (what && !isDragged && !isForBox && !isMore(e)) tell.enter(what);
  });
  // (it comes before the button is up)
  sheet.addEventListener("contextmenu", (e) => e.preventDefault());
  // Up and down it zooms, to the side it moves the drawing (moves.js)
  const SAME = 150; // ms
  let isCtrl = false;
  // the key itself is held; the last turn: when it was, and whether it went to the side
  let turned = { at: -Infinity };
  for (const name of ["keydown", "keyup", "mousemove"]) {
    window.addEventListener(
      name,
      (e) => {
        isCtrl = e.ctrlKey;
      },
      true,
    );
  }
  sheet.addEventListener(
    "wheel",
    (e) => {
      const { by, x } = Moves.turn(
        e,
        isCtrl,
        e.timeStamp - turned.at < SAME ? turned.isAside : undefined,
      );
      e.preventDefault();
      turned = { at: e.timeStamp, isAside: x !== undefined };
      Motion.end();
      if (x === undefined) zoomTo(view.k * by, ...spot(e));
      else if (world) slide(x, 0);
    },
    { passive: false },
  );
  sheet.addEventListener("mousemove", (e) => {
    if (e.buttons) return;
    if (aimed) return aimed.at && frame(aimed.at, spot(e));
    const what = targetOf(e);
    const key = JSON.stringify(what);
    if (key === near) return;
    near = key;
    sheet.classList.toggle("is-near", what !== undefined);
    light("near", what && what.net !== undefined ? [what.net] : []);
    light("over", [], isFar && what && what.part !== undefined ? [what.part] : []);
    tell.hover(what, e);
  });
  sheet.addEventListener("mouseleave", () => {
    near = undefined;
    light("near", []);
    tell.hover();
  });
  // What is selected, and was seen, is seen as well when there is less room, as when the text opens
  // below the drawing. With as much room as before the view is as it was, if the user has not moved
  // it meanwhile
  let room = { width: 0, height: 0 };
  new ResizeObserver(() => {
    const s = sheet.getBoundingClientRect();
    const what = tell.selected();
    if (!s.width || !s.height) return; // (nothing is seen now)
    if (Motion.isMoving()) leave(); // (it goes on to the new middle)
    if (larger && larger.view !== view) larger = undefined;
    if (larger && s.width >= larger.room.width && s.height >= larger.room.height) {
      leave();
      [{ view, isMoved, isAll }, larger] = [larger.state, undefined];
    }
    const was = state();
    const isSeen = larger || !unseen(what, room).length;
    // (there is other room beside the drawing)
    if (said) Object.assign(said, { places: new Map(), scale: undefined });
    look();
    if (isMoved && isSeen && unseen(what, s).length) reveal(what);
    if (isMoved && view !== was.view) larger = { room, state: was, ...larger, view };
    room = { width: s.width, height: s.height };
    clear();
  }).observe(sheet);

  return {
    show,
    state,
    stateFor,
    look,
    fit,
    push,
    release,
    aim,
    giveUp,
    isAiming: () => aimed !== undefined,
    light,
    define,
    select,
    reveal,
    mark,
    compare,
    has: (net) => nets !== undefined && nets.has(net),
    hasPart: (name) => parts.has(name),
    zoom: (factor) => {
      leave();
      zoomTo(view.k * factor);
    },
    isPart: () => isLarge && !isAll,
    whole,
  };
}
