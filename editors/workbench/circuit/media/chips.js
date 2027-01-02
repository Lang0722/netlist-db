// What is different in the circuit, said in the drawing itself: beside a symbol its old and its new
// value, `W 50 → 60 µm`, a ring at a pin that is on another net, and at a block how much is
// different inside of it. Such a chip stands where it covers as little as possible, and it is as
// large as it has to be to be read, however small the drawing is. From afar only a dot is left of
// it. Where it would cover a name it stands aside, and a line leads to the symbol.
const Chips = (() => {
  const SIZE = 11;
  const STEP = 14;
  const SIDE = 6;
  const HEAD = 11.5;
  // px: of its text, of its lines, beside them, to the foot of the first one; and from what it is
  // about
  const NEAR = 3;
  const MOST = 300;
  const LINES = 4;
  const PINS = 12;
  const LONG = 32;
  // chips in a drawing; lines in one; pins of a block that have their own; letters of a value;
  // blocks of one cell that say what is in them
  const ALIKE = 3;
  const TEXT = 420; // px² that a name in the drawing takes
  const READ = 0.9;
  // the smallest view in which the drawing itself can be read; so much larger than the drawing a
  // chip gets
  const LARGEST = 4.1;
  const low = (text) => String(text).toLowerCase();

  // So much larger than the drawing all that is said has to be in a view `k`, in steps
  const scaleFor = (k) => 2 ** (Math.max(0, Math.round(2 * Math.log2(READ / k))) / 2);
  const isAfar = (scale) => scale > LARGEST;

  // ------------------------------------------------------------------- what they say

  // A line is `[[a class, a text], …]`. `is`: the value that the drawing has now, `was` and `will`:
  // the one of the other version
  const cut = (text) => (text.length > LONG ? `${text.slice(0, LONG - 1)}…` : text);
  function lineOf([what, was, now], isBefore) {
    const name = what && ["what", what];
    const values =
      !was || !now
        ? [
            ["is", cut(now || was)],
            ["what", now ? "is new" : "is gone"],
          ]
        : isBefore
          ? [
              ["is", cut(was)],
              ["what", "→"],
              ["will", cut(now)],
            ]
          : [
              ["was", cut(was)],
              ["what", "→"],
              ["is", cut(now)],
            ];
    return [name, ...values].filter(Boolean);
  }
  // Of a symbol that stands for `size` elements. Those of which the same is to be said are told
  // together
  function linesOf(rows, size, isBefore) {
    const groups = new Map();
    for (const row of rows) {
      const lines =
        row.is === "changed"
          ? Words.steps(row).map((one) => lineOf(one, isBefore))
          : [[["is", row.is]]];
      const key = JSON.stringify(lines);
      groups.set(key, {
        lines,
        names: [...(groups.has(key) ? groups.get(key).names : []), row.element],
      });
    }
    return [...groups.values()].flatMap(({ lines, names }) =>
      lines.map((line, k) =>
        k || names.length >= size ? line : [["who", `${Words.names(names)}:`], ...line],
      ),
    );
  }
  const few = (lines) =>
    lines.length > LINES
      ? [
          ...lines.slice(0, LINES - 1),
          [["what", `and ${Words.whole(lines.length - LINES + 1)} more`]],
        ]
      : lines;

  // The pin of a symbol that is on this net: its place. (A drawing has no names for the two ends of
  // a channel, nor for those of a resistor)
  const ENDS = { Gate: "g", Bulk: "b" };
  function spotOf(p, { kind }, pin, net, buses) {
    const name = low(p.kind === "mosfet" ? ENDS[Words.pin(kind, pin)] || "channel" : pin);
    const isIt = ([own]) => low(own) === name;
    const on = p.pins.filter(([, , , own]) => own === net || (buses.get(own) || []).includes(net));
    const one = on.find(isIt) || (p.kind === "block" ? p.pins.find(isIt) : on[0]);
    return one && [p.x + one[1], p.y + one[2]];
  }
  // Where a net can be pointed at, and how many pins it has. Not a supply: that is everywhere
  function anchorsOf({ parts, wires, labels, ports, rails, buses }) {
    const all = new Map();
    const add = (net, place) => {
      for (const one of [net, ...(buses.get(net) || [])]) {
        if (one && !all.has(one) && !(rails && rails.has(one))) all.set(one, { place, count: 0 });
      }
    };
    for (const { net, pieces } of wires) {
      const far = ([x, y, u, v]) => Math.hypot(u - x, v - y);
      const [x, y, u, v] = pieces.reduce((a, b) => (far(b) > far(a) ? b : a));
      add(net, [(x + u) / 2, (y + v) / 2]);
    }
    for (const { net, x, y } of [...labels, ...ports]) add(net, [x, y]);
    for (const { pins } of parts) {
      for (const [, , , net] of pins) if (all.has(net)) all.get(net).count++;
    }
    return all;
  }

  // What is to be said in a drawing. `change`: what is different in its cell (src/view/changes.h).
  // `inside`: how much is different in each cell, with all below it. `isBefore`: it is the older
  // version that is drawn. The answer: `{ marks: [{ part, is }], chips, spots: [{ part, at }] }`. A
  // chip is
  // `{ is, lines, room, part | net, elements, … }`: it stands beside this room, `isBlock`: that of
  // a block; `side`: it is at a pin that leads there; `at`: a line leads to this place in any case.
  // In a schematic that is copied from Virtuoso what is gone can still stand there (copied.js).
  // Then a mark and a chip have the name of that symbol as `left`, and the mark has its `room`. And
  // what is only in the netlist is marked there in any case: "added"
  function of(drawing, change, inside = {}, isBefore = false) {
    const { drawnAs, buses } = drawing;
    const parts = new Map(drawing.parts.map((p) => [p.name, p]));
    const stands = new Map();
    const here = new Map();
    const gone = [];
    const marks = [];
    const chips = [];
    const spots = [];
    const left = new Map(
      (drawing.marks || []).flatMap((one) =>
        (one.gone || []).map((name) => [low(name), { one, rows: [] }]),
      ),
    );
    for (const [name, as] of drawnAs) stands.set(as, (stands.get(as) || new Set([as])).add(name));
    for (const row of change ? change.rows : []) {
      if (Words.isSmall(row)) continue;
      const name = (isBefore && row.was) || row.element;
      const part = drawnAs.get(name) || name;
      if (row.is === "gone" && !isBefore) {
        (left.has(low(row.element)) ? left.get(low(row.element)).rows : gone).push(row);
      } else if (parts.has(part) && !(row.is === "new" && isBefore)) {
        here.set(part, [...(here.get(part) || []), row]);
      }
    }
    const told = new Map();
    for (const [name, p] of parts) {
      const rows = here.get(name) || [];
      const isBlock = p.kind === "block";
      const many = (isBlock && inside[p.e.cell]) || 0;
      const elements = rows.map(({ element }) => element);
      const is = !rows.length
        ? "inside"
        : rows.every((row) => row.is === rows[0].is)
          ? rows[0].is
          : "changed";
      if (!rows.length && p.isAdded) marks.push({ part: name, is: "added" });
      if (!rows.length && !many) continue;
      if (rows.length || !p.isAdded) marks.push({ part: name, is });
      const atPins = new Set();
      for (const row of rows) {
        for (const [pin, was, now] of row.pins || []) {
          const at = spotOf(p, row, pin, isBefore ? was : now, buses);
          if (!at) continue;
          spots.push({ part: name, at });
          if (!isBlock || atPins.size >= PINS) continue;
          atPins.add(pin);
          chips.push({
            is: "changed",
            part: name,
            elements: [row.element],
            lines: [lineOf(["", was, now], isBefore)],
            room: [at[0] - 7, at[1] - 7, at[0] + 7, at[1] + 7],
            side: at[0] - p.x > p.width / 2 ? 1 : -1,
          });
        }
      }
      const lines = few(
        linesOf(
          rows.map((row) => ({
            ...row,
            pins: (row.pins || []).filter(([pin]) => !atPins.has(pin)),
          })),
          (stands.get(name) || [0]).size || 1,
          isBefore,
        ),
      );
      const said = told.get(p.e.cell) || 0;
      if (many && said < ALIKE) {
        lines.push([
          ["is", Words.some(many, "change")],
          ["what", "inside"],
        ]);
        told.set(p.e.cell, said + 1);
      }
      if (lines.length) {
        chips.push({
          is,
          part: name,
          elements,
          lines,
          room: Symbols.groundOf(p),
          isBlock,
          isInside: !rows.length,
        });
      }
    }

    for (const one of new Set(
      [...left.values()].filter(({ rows }) => rows.length).map(({ one }) => one),
    )) {
      const room = Symbols.groundOf(one);
      const rows = one.gone.flatMap((name) => left.get(low(name)).rows);
      marks.push({ left: one.label, is: "gone", room });
      chips.push({
        is: "gone",
        left: one.label,
        elements: rows.map(({ element }) => element),
        lines: linesOf(rows, one.gone.length, false),
        room,
      });
    }

    // what is gone has no symbol any more: it is told at a net where it was
    const anchors = gone.length ? anchorsOf(drawing) : undefined;
    const nowOf = new Map(
      ((change || {}).nets || [])
        .filter(([, was, now]) => was && now)
        .map(([, was, now]) => [low(was), now]),
    );
    const groups = new Map();
    const nowhere = [];
    for (const row of gone) {
      const nets = [
        ...new Set((row.on || []).map(([, net]) => nowOf.get(low(net)) || net).filter(Boolean)),
      ];
      const key = JSON.stringify([[...nets].sort(), row.about]);
      groups.set(key, { nets, rows: [...(groups.has(key) ? groups.get(key).rows : []), row] });
    }
    for (const { nets, rows } of groups.values()) {
      const [net] = nets
        .filter((one) => anchors.has(one))
        .sort((a, b) => anchors.get(a).count - anchors.get(b).count);
      const elements = rows.map(({ element }) => element);
      if (net === undefined) {
        nowhere.push(...elements);
        continue;
      }
      const at = anchors.get(net).place;
      chips.push({
        is: "gone",
        net,
        elements,
        lines: [
          [
            ["is", Words.names(elements, 3)],
            ["what", `${elements.length > 1 ? "are" : "is"} gone`],
          ],
          ...[Words.about(rows[0]), `on ${Words.names(nets, 3)}`]
            .filter(Boolean)
            .map((text) => [["what", cut(text)]]),
        ],
        room: [at[0] - 2, at[1] - 2, at[0] + 2, at[1] + 2],
        at,
      });
    }
    if (nowhere.length) {
      chips.push({
        is: "gone",
        elements: nowhere,
        lines: [
          [
            ["is", Words.names(nowhere, 4)],
            ["what", `${nowhere.length > 1 ? "are" : "is"} gone`],
          ],
        ],
      });
    }
    return { marks, chips: chips.slice(0, MOST), spots };
  }

  // ----------------------------------------------------------------- where they stand

  const covered = ([a, b, c, d], [x0, y0, x1, y1]) =>
    Math.max(0, Math.min(c, x1) - Math.max(a, x0)) * Math.max(0, Math.min(d, y1) - Math.max(b, y0));
  const between = (v, from, to) => Math.min(to, Math.max(from, v));
  const along = ([x, y], [u, v]) => {
    const most = Math.ceil(Math.hypot(u - x, v - y) / 6);
    return Array.from({ length: Math.max(0, most - 1) }, (_, n) => [
      x + ((u - x) * (n + 1)) / most,
      y + ((v - y) * (n + 1)) / most,
    ]);
  }; // (places on a line)
  // What is on the sheet already, in squares: `[a room, how bad it is to cover it]`
  class Ground {
    constructor() {
      Object.assign(this, { squares: new Map(), turn: 0 });
    }
    each([x0, y0, x1, y1], act) {
      for (let x = Math.floor(x0 / 120); x <= Math.floor(x1 / 120); x++) {
        for (let y = Math.floor(y0 / 120); y <= Math.floor(y1 / 120); y++) act(`${x} ${y}`);
      }
    }
    // `least`: it is as bad to cover only an edge of it as so many px²; `whose`: the symbol that it
    // belongs to
    add(room, weight, least = 0, whose) {
      const one = { room, weight, least, whose, turn: 0 };
      this.each(room, (key) => {
        if (this.squares.has(key)) this.squares.get(key).push(one);
        else this.squares.set(key, [one]);
      });
    }
    // (a chip of this symbol `own` can be as near to that as it likes)
    costOf(room, own) {
      const turn = ++this.turn;
      let sum = 0;
      this.each(room, (key) => {
        for (const one of this.squares.get(key) || []) {
          const area =
            one.turn === turn || (own !== undefined && one.whose === own)
              ? 0
              : covered(one.room, room);
          one.turn = turn;
          if (area > 0) sum += one.weight * Math.max(one.least, area);
        }
      });
      return sum;
    }
    // What a line with these places runs across
    crossedBy(places, own) {
      const turn = ++this.turn;
      let sum = 0;
      for (const [x, y] of places) {
        for (const one of this.squares.get(`${Math.floor(x / 120)} ${Math.floor(y / 120)}`) || []) {
          const {
            room: [x0, y0, x1, y1],
          } = one;
          if (
            one.turn === turn ||
            (own !== undefined && one.whose === own) ||
            x < x0 ||
            x > x1 ||
            y < y0 ||
            y > y1
          ) {
            continue;
          }
          one.turn = turn;
          sum += one.weight;
        }
      }
      return sum;
    }
  }
  // The rooms of a drawing (`roomsOf` of Symbols and Copied). `marked`: the grounds of the symbols
  // that are different, `[a part, its room]`. (What only touches one of them would seem to be said
  // of it.) A wire can run on behind a chip, but one has to see where it turns
  function groundOf({ things, wires }, marked = []) {
    const ground = new Ground();
    for (const room of things) ground.add(room, 1, TEXT);
    for (const [x, y, u, v] of wires) {
      ground.add(
        [Math.min(x, u) - 2, Math.min(y, v) - 2, Math.max(x, u) + 2, Math.max(y, v) + 2],
        0.25,
      );
      for (const [a, b] of [
        [x, y],
        [u, v],
      ]) {
        ground.add([a - 3, b - 3, a + 3, b + 3], 0.1, 600);
      }
    }
    for (const [part, [x, y, u, v]] of marked) {
      ground.add([x - 5, y - 5, u + 5, v + 5], 2, TEXT, part);
    }
    return ground;
  }

  // The places beside a room for a chip of this size, its upper left corners: what looks best comes
  // first
  function placesAt({ room, isBlock, side }, [w, h], gap, [left0, top0]) {
    // (it is nowhere: in the corner)
    if (!room) return [0, 1, 2, 3].map((k) => [left0 + k * (w + gap), top0]);
    const [x0, y0, x1, y1] = room;
    const [cx, cy] = [(x0 + x1 - w) / 2, (y0 + y1 - h) / 2];
    const [right, left, above, below] = [x1 + gap, x0 - gap - w, y0 - gap - h, y1 + gap];
    if (side) {
      const x = side > 0 ? x1 : x0 - w;
      return [
        [x, above + gap],
        [x, below - gap],
        [x + side * gap, cy],
        [x, above - h],
        [x, below + h],
      ];
    }
    const sides = [
      [right, cy],
      [left, cy],
    ];
    const ends = [
      [cx, above],
      [cx, below],
    ];
    return [
      ...(isBlock ? [...ends, ...sides] : [...sides, ...ends]),
      [right, y0],
      [right, y1 - h],
      [left, y0],
      [left, y1 - h],
      [x1 - w, above],
      [x0, above],
      [x1 - w, below],
      [x0, below],
      [right, above],
      [right, below],
      [left, above],
      [left, below],
    ];
  }
  // Places around it that are `far` away from it: a line leads from there to it
  const placesAround = ([x0, y0, x1, y1], [w, h], far) => {
    const [a, b, c, d] = [x0 - far - w, y0 - far - h, x1 + far, y1 + far];
    const at = (k) => [a + ((c - a) * k) / 6, b + ((d - b) * k) / 6];
    return [0, 1, 2, 3, 4, 5, 6].flatMap((k) => {
      const [x, y] = at(k);
      return [
        [x, b],
        [x, d],
        ...(k % 6
          ? [
              [a, y],
              [c, y],
            ]
          : []),
      ];
    });
  };

  const sizeOf = (lines, measure) => [
    Math.ceil(
      Math.max(
        ...lines.map((line) =>
          line.reduce((sum, [, text], k) => sum + measure((k ? "\u00a0" : "") + text, SIZE), 0),
        ),
      ) +
        2 * SIDE,
    ),
    lines.length * STEP + 3,
  ];
  const FREE = 0.35;
  // so much may be covered, in texts; how far a chip goes away from what it is about
  const RINGS = [14, 30, 50, 75, 105, 140, 180, 230];
  // Each chip gets its place, one after the other: `[{ k: its number, x, y, size: [width, height],
  // lines, own: its room, line: the one that leads from it to what it is about, if it has one,
  // [from, to] }, …]`. `room`: what the window shows; a chip can leave it, but that makes the
  // drawing smaller. One that stands aside has the name of its symbol, too. One that could only
  // stand on another one is left out
  function place(chips, ground, room, scale, measure) {
    const all = [];
    const taken = new Ground();
    chips.forEach((one, k) => {
      const {
        left,
        part = left,
        lines: [first, ...others],
      } = one;
      const rim = 2 * scale;
      let lines = one.lines;
      let size = sizeOf(lines, measure);
      let [w, h] = size.map((v) => v * scale);
      let best;
      let least = Infinity;
      const weigh = ([x, y], more, isAway) => {
        const own = [x, y, x + w, y + h];
        if (more >= least || taken.costOf([x - rim, y - rim, x + w + rim, y + h + rim])) return;
        const end =
          one.at ||
          (isAway && [
            between(x + w / 2, one.room[0], one.room[2]),
            between(y + h / 2, one.room[1], one.room[3]),
          ]);
        const line = end && [[between(end[0], x, x + w), between(end[1], y, y + h)], end];
        const places = line ? along(...line) : [];
        const cost =
          ground.costOf(own, part) / (TEXT * scale * scale) +
          1.5 * (1 - covered(own, room) / (w * h)) +
          0.3 * ground.crossedBy(places, part) +
          taken.crossedBy(places) +
          more;
        if (cost < least) [best, least] = [{ k, x, y, size, lines, own, line, places }, cost];
      };
      placesAt(one, [w, h], NEAR * scale, room).forEach((at, n) => weigh(at, 0.02 * n));
      if (one.room && least > FREE) {
        if (part !== undefined && first[0][0] !== "who") {
          lines = [[["of", `${part}:`], ...first], ...others];
        }
        size = sizeOf(lines, measure);
        [w, h] = size.map((v) => v * scale);
        for (const far of RINGS) {
          for (const at of placesAround(one.room, [w, h], far * scale)) {
            weigh(at, 0.3 + far / 150, true);
          }
        }
      }
      if (!best) return;
      const { places, ...own } = best;
      all.push(own);
      taken.add(own.own, 1);
      for (const [x, y] of places) taken.add([x - 3, y - 3, x + 3, y + 3], 1);
    });
    return all;
  }

  // ------------------------------------------------------------------- how they look

  const round = (v) => Math.round(v * 10) / 10 + 0;
  // All of them, as they look in a view that needs this scale. `placed`: where each of them stands
  // then
  function draw({ chips, spots }, placed, scale) {
    const group = make("g", { id: "chips" });
    const nameOf = (k) => ({ "data-chip": k, "data-on": chips[k].part ?? chips[k].net ?? "" });
    if (isAfar(scale)) {
      chips.forEach(({ is, room, side }, k) => {
        if (room && !side) {
          group.append(
            make("circle", {
              cx: round((room[0] + room[2]) / 2),
              cy: round((room[1] + room[3]) / 2),
              r: round(5 * scale),
              class: `chip ${is} dot`,
              ...nameOf(k),
            }),
          );
        }
      });
      return group;
    }
    for (const {
      part,
      at: [x, y],
    } of spots) {
      group.append(
        make("circle", {
          cx: round(x),
          cy: round(y),
          r: round(5 + 1.5 * Math.sqrt(scale)),
          class: "spot",
          "data-on": part,
        }),
      );
    }
    for (const {
      k,
      x,
      y,
      size: [w, h],
      lines,
      line,
    } of placed) {
      const { is, isInside } = chips[k];
      const node = make("g", {
        class: `chip ${is}`,
        transform: `translate(${round(x)},${round(y)})`,
        ...nameOf(k),
      });
      if (line) {
        const [[a, b], [u, v]] = line;
        node.append(
          make("path", {
            d: `M${round(a - x)} ${round(b - y)}L${round(u - x)} ${round(v - y)}`,
            class: "leads",
          }),
          make("circle", { cx: round(u - x), cy: round(v - y), r: 3, class: "end" }),
        );
      }
      node.append(
        make(
          "g",
          { transform: `scale(${round(scale * 100) / 100})` },
          make("rect", {
            width: w,
            height: h,
            rx: 4,
            class: isInside ? "ground dashed" : "ground",
          }),
          ...lines.map((line, n) =>
            make(
              "text",
              { x: SIDE, y: HEAD + 1.5 + n * STEP, class: "line" },
              ...line.flatMap(([cls, text], m) => [
                m ? "\u00a0" : "",
                make("tspan", { class: cls }, text),
              ]),
            ),
          ),
        ),
      );
      group.append(node);
    }
    return group;
  }

  const css = `
.chip { cursor: pointer; color: #e2a400; }
.chip.new { color: #2ea043; }
.chip.gone { color: #e5484d; }
.chip .ground { fill: var(--sheet); stroke: currentColor; stroke-width: 1.2px; }
.chip .dashed { stroke-dasharray: 4 3; }
.chip .line { font-size: ${SIZE}px; fill: var(--text); }
.chip .what, .chip .who { opacity: 0.75; }
.chip .was { opacity: 0.75; text-decoration: line-through; }
.chip .is, .chip .of { font-weight: 700; }
.chip .leads { fill: none; stroke: currentColor; stroke-width: calc(1.2px * var(--thick, 1)); stroke-dasharray: 3 3; }
.chip .end, .chip.dot { fill: currentColor; }
.spot { fill: none; stroke: #e2a400; stroke-width: calc(2px * var(--thick, 1)); pointer-events: none; }
.halo.inside { color: #e2a400; fill-opacity: 0.07; stroke-dasharray: 6 4; }
`;

  return { of, groundOf, place, placesAt, sizeOf, draw, scaleFor, isAfar, css };
})();
