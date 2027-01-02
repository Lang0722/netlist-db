// Draws what schematic.js laid out: the symbols, the wires and the names, as SVG.
const Symbols = (() => {
  const line = (d, isBus) => make("path", { d, class: isBus ? "wire bus" : "wire" });
  const label = (x, y, text, cls, anchor = "start") =>
    make("text", { x, y, class: cls, "text-anchor": anchor }, text);
  // The name of a net, and its voltage; `name` is empty where only that has room
  function named(x, y, name, volt, anchor) {
    const node = label(x, y, name, "net", anchor);
    if (volt) node.append(make("tspan", { class: "volt" }, (name && "\u00a0") + volt));
    return node;
  }

  function supply({ x, y, net, up, shift, isGround, isShort, anchor }, volt) {
    const g = make("g", { class: "supply", "data-net": net, transform: `translate(${x},${y})` });
    const s = up ? -1 : 1;
    const at = (dx) => shift + dx;
    const side = { start: 1, end: -1, middle: 0 }[anchor];
    if (isGround) {
      g.append(
        line(
          `M0 0H${shift}V${6 * s}M${at(-9)} ${6 * s}H${at(9)}M${at(-6)} ${10 * s}H${at(6)}M${at(-3)} ${14 * s}H${at(3)}`,
        ),
      );
      if (!isShort) {
        g.append(named(at(13 * side), up ? -8 : 15, net, volt === "0V" ? "" : volt, anchor));
      }
    } else {
      g.append(
        line(`M0 0H${shift}V${8 * s}M${at(-11)} ${8 * s}H${at(11)}`),
        named(at(-10 * side), up ? -12 : 20, net, volt, anchor),
      );
    }
    return g;
  }

  // A pin of the cell: it points where the signal goes. `isOpen`: it is none, but leads to elements
  // that are not drawn
  function port({ x, y, net, side, way, width, isOpen }, volt) {
    const g = make("g", {
      class: isOpen ? "port open" : "port",
      "data-net": net,
      transform: `translate(${x},${y})`,
    });
    const far = width * side;
    const near = 8 * side; // both ends are pointed where the signal goes both ways
    const shape =
      way === "in"
        ? `M0 0L${near} -9H${far}V9H${near}Z`
        : way === "out"
          ? `M0 -9H${far - near}L${far} 0L${far - near} 9H0Z`
          : `M0 0L${near} -9H${far - near}L${far} 0L${far - near} 9H${near}Z`;
    g.append(
      make("path", { d: shape }),
      label((far + (way === "in" ? near : way === "out" ? -near : 0)) / 2, 4, net, "", "middle"),
    );
    if (volt) g.append(label(far + 5 * side, 3.5, volt, "volt", side > 0 ? "start" : "end"));
    return g;
  }

  const triangle = (x, y, dx, dy) => {
    // its tip is at x, y, and it points along dx, dy
    const [bx, by] = [x - 7 * dx, y - 7 * dy];
    return make("path", {
      d: `M${x} ${y}L${bx - 3.5 * dy} ${by - 3.5 * dx}L${bx + 3.5 * dy} ${by + 3.5 * dx}Z`,
      class: "arrow",
    });
  };

  // The lines beside a device: its name, its size, and `value`, what it has at the operating point
  const linesOf = ({ lines, value }) => (value ? [...lines, value] : lines);
  const classOf = (p, k) => (k === 0 ? "name" : k === p.lines.length ? "value" : "size");
  const texts = (g, p, x, y, step, anchor) =>
    linesOf(p).forEach(
      (text, k) => text && g.append(label(x, y + k * step, text, classOf(p, k), anchor)),
    );
  const beside = (g, p, x, anchor) =>
    p.hasValue && p.lines.length > 2
      ? texts(g, p, x, 17, 12, anchor)
      : texts(g, p, x, 27, 13, anchor); // of an upright one

  // The lead of its body and the name of the net there, or the sign of ground. They light up with
  // the net
  function bodyLead({ body, dir, flip }, on) {
    const f = flip ? -1 : 1;
    const { net, isSupply, isBare } = body;
    const lies = dir === "h";
    const s = -f; // (one that lies has its body below, or above)
    const g = make("g", { class: isSupply ? "body feed" : "body" });
    const at = (x, y) => (lies ? `${30 + y} ${-s * x}` : `${f * x} ${30 + y}`);
    const bar = (x, half) => `M${at(x, -half)}L${at(x, half)}`;
    g.append(line(`M${at(-13, 0)}L${at(isBare ? 8.5 : 10, 0)}`));
    if (isBare) {
      g.append(make("path", { d: bar(9, 5) + bar(12, 3) + bar(15, 1), class: "wire sign" }));
    } else if (net) {
      g.append(
        lies
          ? label(30, s < 0 ? 19.5 : -13, net, "net", "middle")
          : label(13 * f, 33.5, net, "net", flip ? "end" : "start"),
      );
    }
    if (!net) return g;
    g.setAttribute("data-net", net);
    return on(net, g);
  }

  // A transistor: its gate is on the left, or `flip`ped on the right; one that lies has it above,
  // or below. Its body is opposite to the gate: tied to the source or the drain (`tie`: to which
  // end), or with a lead of its own
  function transistor(g, p, on) {
    const isP = p.polarity === "p";
    const f = p.flip ? -1 : 1;
    const { tie } = p.body || {};
    if (p.dir === "v") {
      const y = p.sourceAt === "a" ? 18 : 42;
      g.append(
        line(
          `M${-50 * f} 30H${(isP ? -27.7 : -19) * f}M${-19 * f} 16V44M${-13 * f} 13V47M${-13 * f} 18H0V0M${-13 * f} 42H0V60`,
        ),
      );
      if (isP) g.append(make("circle", { cx: -23.5 * f, cy: 30, r: 4.2, class: "wire" }));
      g.append(isP ? triangle(-13 * f, y, -f, 0) : triangle(-1 * f, y, f, 0));
      if (tie) g.append(line(`M${-13 * f} 30H0V${tie === "a" ? 18 : 42}`));
      if (tie !== "") return beside(g, p, 8 * f, p.flip ? "end" : "start");
      g.append(bodyLead(p, on));
      const isFull = p.hasValue || p.lines.length > 2;
      // (the name of its net is between them)
      const at = (k) => (k === 0 ? 20.5 : isFull ? 34 + 10.5 * k : 46);
      linesOf(p).forEach(
        (text, k) =>
          text && g.append(label(8 * f, at(k), text, classOf(p, k), p.flip ? "end" : "start")),
      );
      return;
    }
    const s = p.flip ? 1 : -1;
    const x = (p.sourceAt === "a") === !p.turn ? 18 : 42;
    g.append(
      line(
        `M30 ${50 * s}V${(isP ? 27.7 : 19) * s}M16 ${19 * s}H44M13 ${13 * s}H47M0 0H18V${13 * s}M60 0H42V${13 * s}`,
      ),
    );
    if (isP) g.append(make("circle", { cx: 30, cy: 23.5 * s, r: 4.2, class: "wire" }));
    g.append(isP ? triangle(x, 13 * s, 0, s) : triangle(x, 1 * s, 0, -s));
    if (tie) g.append(line(`M30 ${13 * s}V0H${(tie === "a") === !p.turn ? 18 : 42}`));
    else if (tie === "") g.append(bodyLead(p, on));
    const rows = p.lines.length + (p.hasValue ? 1 : 0);
    if (p.hasValue && rows > 2) texts(g, p, 37, p.flip ? 33 : -45.5, p.flip ? 10.5 : 11);
    else texts(g, p, 37, p.flip ? 33.5 : rows > 2 && p.lines[2] ? -45.5 : -35.5, 10);
  }

  function bipolar(g, p) {
    const isP = p.polarity === "p";
    const f = p.flip ? -1 : 1;
    const s = p.sourceAt === "a" ? -1 : 1; // the emitter is above or below
    g.append(
      line(
        `M${-50 * f} 30H${-17 * f}M${-17 * f} 15V45M${-17 * f} ${30 - 7 * s}L0 ${30 - 20 * s}V${30 - 30 * s}M${-17 * f} ${30 + 7 * s}L0 ${30 + 20 * s}V${30 + 30 * s}`,
      ),
    );
    const [dx, dy] = [0.79 * f, 0.61 * s];
    g.append(
      isP ? triangle(-15 * f, 30 + 8.5 * s, -dx, -dy) : triangle(-2 * f, 30 + 18.5 * s, dx, dy),
    );
    beside(g, p, 8 * f, p.flip ? "end" : "start");
  }

  // A source that a voltage controls: the wire of that one comes from the side
  function controlled(g, p) {
    const f = p.flip ? -1 : 1;
    const s = p.sourceAt === "a" ? -1 : 1; // the minus is above or below
    g.append(
      line(
        `M${-50 * f} 30H${-12 * f}M0 0V18L12 30L0 42L-12 30L0 18M0 42V60` +
          (p.kind === "g"
            ? `M0 ${30 - 7 * s}V${30 + 7 * s}M-4 ${30 + 2 * s}L0 ${30 + 7 * s}L4 ${30 + 2 * s}`
            : `M-3 ${30 - 5 * s}H3M0 ${27 - 5 * s}V${33 - 5 * s}M-3 ${30 + 5 * s}H3`),
      ),
    );
    beside(g, p, 17 * f, p.flip ? "end" : "start");
  }

  // The other devices, from (0, 0) to (60, 0); upright they are turned
  const SHAPES = {
    resistor: "M0 0H12l3 -6 6 12 6 -12 6 12 6 -12 6 12 3 -6H60",
    capacitor: "M0 0H26M26 -10V10M34 -10V10M34 0H60",
    inductor: "M0 0H10a5 5 0 0 1 10 0a5 5 0 0 1 10 0a5 5 0 0 1 10 0a5 5 0 0 1 10 0H60",
    diode: "M0 0H22M22 -8V8L38 0ZM38 -8V8M38 0H60",
  };
  const SLIM = /^(resistor|capacitor|inductor|diode)$/;
  const CIRCLE = "M0 0H18M42 0H60M18 0a12 12 0 1 0 24 0a12 12 0 1 0 -24 0";
  const DIAMOND = "M0 0H18L30 -12L42 0L30 12L18 0M42 0H60";
  function sourceShape({ kind, dir }) {
    const inside = /^(isource|[fg])$/.test(kind)
      ? "M24 0H36M31 -4L36 0L31 4"
      : /^(vsource|port|[eh])$/.test(kind)
        ? "M22 0H28M25 -3V3" + (dir === "v" ? "M35 -3V3" : "M32 0H38")
        : ""; // (the minus does not turn)
    return (/^[efgh]$/.test(kind) ? DIAMOND : CIRCLE) + inside;
  }
  function twoTerminal(g, p) {
    const shape = line(SHAPES[p.kind] || sourceShape(p));
    const isBack =
      // its first pin is at the far end
      ((p.first === "a") === p.turn && p.dir === "h") || (p.first === "b" && p.dir === "v");
    const turns = [p.dir === "v" ? "rotate(90)" : "", isBack ? "rotate(180,30,0)" : ""]
      .filter(Boolean)
      .join(" ");
    if (turns) shape.setAttribute("transform", turns);
    g.append(shape);
    if (p.dir === "v") beside(g, p, SLIM.test(p.kind) ? 14 : 17);
    else {
      linesOf(p).forEach(
        (text, k) =>
          text && g.append(label(30, k ? 13 + 10 * k : -14, text, classOf(p, k), "middle")),
      );
    }
  }

  // The nets of the supplies that a block has at its foot, `VDD=vddio VSS`: for each row `[a word,
  // its net]`
  const railsOf = ({ e, rails }) =>
    rails.map((text) =>
      text
        .split("  ")
        .map((one) => [
          one,
          (e.pins.find(([name], at) => ((e.texts || {})[at] ?? name) === one.split("=")[0]) ||
            [])[1],
        ]),
    );

  // `put` and `on` as in `draw`. The texts of a very high block are things of their own, in groups
  // of those that are neighbours
  const HIGH = 600;
  const NEXT = HIGH / 2;
  function block(g, p, on, put) {
    const { lines, width, height, pins, count, value } = p;
    const groups = new Map();
    const write = (x, y, make) => {
      const key = height > HIGH ? `${x} ${Math.floor(y / NEXT)}` : "";
      if (!groups.has(key)) groups.set(key, []);
      groups.get(key).push(make);
    };
    if (count) g.append(make("rect", { x: 5, y: -5, width, height, rx: 3, class: "box back" }));
    g.append(make("rect", { width, height, rx: 3, class: "box" }));
    lines.forEach((text, k) =>
      write(width / 2, 0, () =>
        label(width / 2, [17, 30, 42][k], text, ["name", "cell", "size"][k], "middle"),
      ),
    );
    if (value) {
      write(width / 2, 0, () =>
        label(width / 2, [17, 30, 42, 53][lines.length], value, "value", "middle"),
      );
    }
    for (const [pin, x, y, net, text] of pins) {
      write(x, y, () =>
        on(net, label(x ? x - 7 : 7, y + 4, text || pin, "pin", x ? "end" : "start")),
      );
    }
    railsOf(p).forEach((words, k) =>
      write(width / 2, height - 1, () => {
        const row = label(
          width / 2,
          height - 6 - 11 * (p.rails.length - 1 - k),
          "",
          "rail",
          "middle",
        );
        words.forEach(([text, net], n) => {
          const word = make("tspan", {}, text);
          row.append(n ? "\u00a0\u00a0" : "", net === undefined ? word : on(net, word));
        });
        return row;
      }),
    );
    for (const [key, all] of groups) {
      if (!key) {
        g.append(...all.map((one) => one()));
        continue;
      }
      const [x, k] = key.split(" ").map(Number);
      put(
        g,
        [[p.x + x, p.y + k * NEXT, p.x + x, p.y + (k + 1) * NEXT]],
        () => make("g", {}, ...all.map((one) => one())),
        { look: "text" },
      );
    }
  }

  const DRAW = { mosfet: transistor, bjt: bipolar, block };
  function symbol(p, on, put) {
    const g = make("g", {
      class: "part" + (p.kind === "mosfet" ? " mos" : p.kind === "block" ? " block" : ""),
      "data-name": p.name,
      transform: `translate(${p.x},${p.y})`,
      "data-pins": JSON.stringify(p.pins),
    });
    if (p.kind === "block") g.setAttribute("data-cell", p.e.cell || "");
    else g.append(make("rect", { ...p.hit, class: "hit" }));
    (p.e.isControlled ? controlled : DRAW[p.kind] || twoTerminal)(g, p, on, put);
    return g;
  }

  // The nets that a symbol itself shows: at the pins of a block, or at the lead of a body
  const netsOf = (p) =>
    (p.kind === "block"
      ? [
          ...p.pins.map(([, , , net]) => net),
          ...railsOf(p)
            .flat()
            .map(([, net]) => net),
        ]
      : p.body && p.body.tie === ""
        ? [p.body.net]
        : []
    ).filter((net) => net);

  // Two parts of which this is the same differ only in their texts, and in the room that these take
  const lookOf = ({
    kind,
    polarity,
    dir,
    flip,
    sourceAt,
    first,
    turn,
    e,
    width,
    height,
    count,
    body,
  }) =>
    [
      "part",
      kind,
      polarity,
      dir,
      flip,
      sourceAt,
      first,
      turn,
      e.isControlled,
      width,
      height,
      Boolean(count),
      body && [body.tie, body.net === "", body.isSupply, body.isBare],
    ].join();
  // Where a part stands: [x0, y0, x1, y1]
  const roomOf = ({ kind, x, y, width, height, hit }) =>
    kind === "block"
      ? [x, y, x + width, y + height]
      : [x + hit.x, y + hit.y, x + hit.x + hit.width, y + hit.y + hit.height];

  // One part of a drawing. `value`: what stands at it for an operating point. (copied.js has some
  // that are drawn so, too)
  const putPart = (group, p, value, put, on) =>
    put(group, [roomOf(p)], () => symbol({ ...p, value }, on, put), {
      part: p.name,
      nets: netsOf(p),
      at: [p.x, p.y],
      look: lookOf(p),
    });

  // A drawing: the group with all of it, and in that the one of the parts. `point`: the texts of an
  // operating point (Schematic.pointOf). `on(net, node)`: this node lights up with the net; it is
  // given back. `put(group, rooms, make, whose)`: a thing that stands in these rooms, each [x, y,
  // u, v], two of its corners. `whose`: `{ part, nets }`, what it shows; `at`, its place; and
  // `look`: two things with the same have the same lines there, "text" has none. The page makes
  // those of a large drawing when one comes there (canvas.js), or only their lines (sketch.js)
  const atOnce = (group, rooms, make) => group.append(make());
  function draw(drawing, point, put = atOnce, on = (net, node) => node) {
    const onNet = (net, node) => {
      node.setAttribute("data-net", net);
      return on(net, node);
    };
    const near = ({ x, y }, far) => [[x - far, y - far, x + far, y + far]];
    const voltOf = (net) => (point && point.volts.get(net)) || "";
    const [parts, wires, names] = [make("g"), make("g"), make("g")];
    for (const w of drawing.wires) {
      put(wires, w.pieces, () => onNet(w.net, line(w.d, w.isBus)), { nets: [w.net] });
    }
    for (const d of drawing.dots) {
      put(
        wires,
        near(d, 3),
        () => onNet(d.net, make("circle", { cx: d.x, cy: d.y, r: 2.8, class: "dot" })),
        { nets: [d.net], at: [d.x, d.y], look: "dot" },
      );
    }
    for (const p of drawing.parts) putPart(parts, p, point && point.values.get(p.name), put, on);
    for (const s of drawing.supplies) {
      put(
        names,
        [[s.x + s.shift - 11, s.y, s.x + s.shift + 11, s.y + (s.up ? -14 : 14)]],
        () => on(s.net, supply(s, voltOf(s.net))),
        { nets: [s.net], at: [s.x, s.y], look: ["supply", s.isGround, s.up, s.shift].join() },
      );
    }
    for (const p of drawing.ports) {
      put(
        names,
        [[p.x, p.y - 9, p.x + p.width * p.side, p.y + 9]],
        () => on(p.net, port(p, voltOf(p.net))),
        { nets: [p.net] },
      );
    }
    for (const l of drawing.labels) {
      put(
        names,
        near(l, 15),
        () => onNet(l.net, named(l.x, l.y, l.isBare ? "" : l.net, voltOf(l.net), l.anchor)),
        { nets: [l.net], look: "text" },
      );
    }
    for (const { text, x, y } of drawing.notes) {
      put(names, near({ x, y }, 15), () => label(x, y, text, "size"), { look: "text" });
    }
    return { world: make("g", { id: "world" }, parts, wires, names), parts };
  }

  // Where all stands that a drawing has, for a place without a browser that measures it: `things`,
  // each [x0, y0, x1, y1], and the pieces of the `wires`. `measure(text, size)`: the width of a
  // text
  function roomsOf({ parts, supplies, ports, labels, notes, wires, voltage }, measure) {
    const things = [];
    const add = (x, y, u, v) =>
      things.push([Math.min(x, u), Math.min(y, v), Math.max(x, u), Math.max(y, v)]);
    const text = (x, y, words, size, anchor, more = 0) => {
      const w = measure(words, size) + more;
      const from = anchor === "end" ? x - w : anchor === "middle" ? x - w / 2 : x;
      add(from, y - size, from + w, y + 3);
    };
    for (const { kind, x, y, width, height, hit, count } of parts) {
      if (kind === "block") add(x, y - (count ? 5 : 0), x + width + (count ? 5 : 0), y + height);
      else add(x + hit.x, y + hit.y, x + hit.x + hit.width, y + hit.y + hit.height);
    }
    for (const s of supplies) {
      add(s.x + s.shift - 11, s.y, s.x + s.shift + 11, s.y + (s.up ? -9 : 9));
      text(s.x + s.shift, s.y + (s.up ? -12 : 20), s.net, 10, s.anchor, voltage);
    }
    for (const p of ports) add(p.x, p.y - 10, p.x + (p.width + voltage) * p.side, p.y + 10);
    for (const l of labels) text(l.x, l.y, l.isBare ? "" : l.net, 10, l.anchor, voltage);
    for (const n of notes) text(n.x, n.y, n.text, 10);
    return { things, wires: wires.flatMap(({ pieces }) => pieces) };
  }
  // The room that all of it takes together
  function boxOf(drawing, measure) {
    const { things, wires } = roomsOf(drawing, measure);
    const box = { x0: Infinity, y0: Infinity, x1: -Infinity, y1: -Infinity };
    const add = (x, y) => {
      box.x0 = Math.min(box.x0, x);
      box.x1 = Math.max(box.x1, x);
      box.y0 = Math.min(box.y0, y);
      box.y1 = Math.max(box.y1, y);
    };
    for (const all of [things, wires]) {
      for (const [x, y, u, v] of all) {
        add(x, y);
        add(u, v);
      }
    }
    return {
      x: box.x0 - 8,
      y: box.y0 - 8,
      width: box.x1 - box.x0 + 16,
      height: box.y1 - box.y0 + 16,
    };
  }

  // A mark at a place that looks like a mistake
  function badge(level) {
    const shape = level === "error" ? "M0 -8.5a8.5 8.5 0 1 0 .01 0Z" : "M0 -9L9.5 8H-9.5Z";
    return make(
      "g",
      { class: `badge ${level}` },
      make("path", { d: shape }),
      make("path", {
        d: level === "error" ? "M-3 -3L3 3M3 -3L-3 3" : "M0 -3.5V2M0 4.9V5.1",
        class: "sign",
      }),
    );
  }

  // What lies behind a part that is different from another version of the netlist: `changed`, `new`
  // or `gone`; or that only the netlist has, in a schematic that is copied from Virtuoso: `added`.
  // And the room that this takes: a bit more than the part
  const groundOf = (p) => {
    const far = p.kind === "block" ? 6 : 3;
    const [x0, y0, x1, y1] = roomOf(p);
    return [x0 - far, y0 - far, x1 + far, y1 + far];
  };
  function halo(p, is, [x, y, u, v] = groundOf(p)) {
    return make("rect", { x, y, width: u - x, height: v - y, rx: 6, class: `halo ${is}` });
  }

  // One symbol for the help and the panel: `nmos`, `resistor`, `block`, `supply` ...
  function sample(kind) {
    const none = {
      lines: [],
      pins: [],
      rails: [],
      x: 0,
      y: 0,
      hit: {},
      e: { pins: [] },
      name: "",
      dir: "v",
      sourceAt: "b",
      first: "a",
    };
    const svg = (box, node) => make("svg", { viewBox: box, class: "sample" }, node);
    const draws = {
      nmos: () =>
        svg("-54 -2 66 64", symbol({ ...none, kind: "mosfet", polarity: "n", body: { tie: "" } })),
      pmos: () =>
        svg(
          "-54 -2 66 64",
          symbol({ ...none, kind: "mosfet", polarity: "p", sourceAt: "a", body: { tie: "" } }),
        ),
      tied: () =>
        svg("-54 -2 66 64", symbol({ ...none, kind: "mosfet", polarity: "n", body: { tie: "b" } })),
      npn: () => svg("-54 -2 66 64", symbol({ ...none, kind: "bjt", polarity: "n" })),
      pnp: () =>
        svg("-54 -2 66 64", symbol({ ...none, kind: "bjt", polarity: "p", sourceAt: "a" })),
      block: () =>
        svg(
          "-3 -3 66 46",
          symbol({ ...none, kind: "block", width: 60, height: 40 }, (_, node) => node),
        ),
      supply: () =>
        svg("-15 -14 30 20", supply({ x: 0, y: 5, net: "", up: true, shift: 0, anchor: "middle" })),
      ground: () =>
        svg(
          "-13 -3 26 20",
          supply({ x: 0, y: 0, net: "", shift: 0, isGround: true, isShort: true, anchor: "start" }),
        ),
      pin: () =>
        svg("-37 -11 42 22", port({ x: 0, y: 0, net: "", side: -1, way: "in", width: 32 })),
      open: () =>
        svg(
          "-37 -11 42 22",
          port({ x: 0, y: 0, net: "", side: -1, way: "in", width: 32, isOpen: true }),
        ),
      bus: () => svg("0 -6 40 12", line("M3 0H37", true)),
    };
    return draws[kind]
      ? draws[kind]()
      : svg("-2 -16 64 32", symbol({ ...none, kind, dir: "h", turn: false }));
  }

  // The look of the drawing, for the page and for a picture of it. The page gives the colours
  // (page.css).
  const css = `
text { fill: var(--text); font-size: 11px; }
.wire { fill: none; stroke: var(--wire); stroke-width: calc(1.4px * var(--thick, 1)); stroke-linecap: square; }
.bus { stroke-width: calc(2.8px * var(--thick, 1)); }
.part .wire, .sample .wire:not(.bus) { stroke: var(--device); }
.arrow { fill: var(--device); }
.dot { fill: var(--wire); }
.box { fill: var(--box); stroke: var(--device); stroke-width: calc(1.3px * var(--thick, 1)); }
.back { opacity: 0.55; }
.hit { fill: transparent; }
.name { font-weight: 600; }
.cell, .size, .pin, .rail { opacity: 0.8; }
.cell, .size, .net { font-size: 10px; }
.rail { font-size: 9px; }
text.volt, tspan.volt, text.value { font-size: 10px; fill: var(--volt); }
.net { fill: var(--wire); }
.rail, .supply .net, .feed .net { fill: var(--supply); }
.supply .net .volt { fill: var(--volt); }
.supply .wire, .sample .supply .wire, .feed .wire.sign { stroke: var(--supply); }
.port path { fill: none; stroke: var(--pin); stroke-width: calc(1.4px * var(--thick, 1)); }
.port text:not(.volt) { font-size: 12px; font-weight: 600; }
.port.open path { stroke: var(--wire); stroke-dasharray: 4 3; }
.port.open text:not(.volt) { fill: var(--wire); font-weight: 400; }
.near.wire, .near .wire, .near.dot { stroke: var(--lit); }
.near.dot, .near.net, .near .net, .near.pin, tspan.near { fill: var(--lit); }
.near.port path { stroke: var(--lit); }
.hot.wire, .hot .wire, .hot.dot { stroke: var(--lit); stroke-width: calc(3px * var(--thick, 1)); }
.hot.bus { stroke-width: calc(4.4px * var(--thick, 1)); }
.hot.dot, .hot.net, .hot .net, .hot.pin, tspan.hot { fill: var(--lit); opacity: 1; font-weight: 600; }
.hot.port path { stroke: var(--lit); stroke-width: calc(2.6px * var(--thick, 1)); }
.halo { fill: currentColor; fill-opacity: 0.2; stroke: currentColor; stroke-width: calc(1.4px * var(--thick, 1)); }
.halo.changed { color: #e2a400; }
.halo.new { color: #2ea043; }
.halo.gone { color: #e5484d; }
.halo.added { color: #e2a400; fill-opacity: 0; stroke-dasharray: 1.5 4; stroke-linecap: round; }
.sample { overflow: visible; }
`;
  const print =
    "--sheet: #fff; --text: #111; --wire: #1552a8; --device: #1d7a3a; --supply: #a85a00; --pin: #b3261e; --box: #f6f8f6; --lit: #e07b00; --volt: #7a1fa2;";

  return { draw, putPart, roomOf, groundOf, roomsOf, boxOf, badge, halo, sample, css, print };
})();
