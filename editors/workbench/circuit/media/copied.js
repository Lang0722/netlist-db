// The schematic as the designer has drawn it in Virtuoso. drawn.js tells what is in it, and what of
// it is what in the netlist. Here that becomes a drawing like those of schematic.js, so the page
// selects, follows, marks and moves in it as in any other. But the symbols are those of Virtuoso,
// with their figures and their texts, and all stands where the designer has put it. What only the
// netlist has is `isAdded`: its place is not from the designer, its wires are dashed, and if
// Virtuoso has no symbol like it, it looks as in the other drawings (`isOwn`).
const Copied = (() => {
  const UNIT = 160;
  // px of the drawing for one unit of the schematic: a step of its grid is 10 px then, as in the
  // other drawings; the lines of a text, in its size
  const STEP = 1.25;
  const SMALL = 16;
  const HIGH = 600;
  const NEXT = HIGH / 2;
  // px: a closed figure that is not larger is filled, as an arrow; the texts of a larger symbol are
  // things of their own, in groups of this size; a larger text can be read from afar
  const LARGE = 20;

  // How a symbol is turned: first that, then it goes to its place. Here y goes up
  const TURN = {
    R0: (x, y) => [x, y],
    R90: (x, y) => [-y, x],
    R180: (x, y) => [-x, -y],
    R270: (x, y) => [y, -x],
    MX: (x, y) => [x, -y],
    MY: (x, y) => [-x, y],
    MXR90: (x, y) => [y, x],
    MYR90: (x, y) => [-y, -x],
  };
  const round = (x) => Math.round(x * 100) / 100 + 0;
  const sidesOf = (points) => {
    const [xs, ys] = [0, 1].map((k) => points.map((point) => point[k]));
    return [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)];
  };

  // ------------------------------------------------------------------ figures and texts

  const lineOf = (points) =>
    points.reduce((d, [x, y], k) => {
      const [u, v] = points[k - 1] || [];
      return (
        d +
        (!k
          ? `M${x} ${y}`
          : x === u && y === v
            ? ""
            : y === v
              ? `H${x}`
              : x === u
                ? `V${y}`
                : `L${x} ${y}`)
      );
    }, "");
  const cornersOf = ([[x0, y0], [x1, y1]]) => [
    [x0, y0],
    [x1, y0],
    [x1, y1],
    [x0, y1],
  ];
  // (its angles go against the clock from the right, in a circle or in an ellipse)
  function arcOf([[x0, y0], [x1, y1]], start, stop, point, isMirrored) {
    const [cx, cy, rx, ry] = [
      (x0 + x1) / 2,
      (y0 + y1) / 2,
      Math.abs(x1 - x0) / 2,
      Math.abs(y1 - y0) / 2,
    ];
    const onIt = (angle) => {
      const far = 1 / Math.hypot(Math.cos(angle) / rx, Math.sin(angle) / ry);
      return point([cx + far * Math.cos(angle), cy + far * Math.sin(angle)]);
    };
    const [[a, b], [c, d]] = [onIt(start), onIt(stop)];
    const [u, v] = [point([cx + rx, cy]), point([cx, cy + ry])];
    const [mx, my] = point([cx, cy]);
    const wide = ((((stop - start) / Math.PI) % 2) + 2) % 2;
    return `M${a} ${b}A${round(Math.max(Math.abs(u[0] - mx), Math.abs(v[0] - mx)))} ${round(Math.max(Math.abs(u[1] - my), Math.abs(v[1] - my)))} 0 ${wide > 1 ? 1 : 0} ${isMirrored ? 1 : 0} ${c} ${d}`;
  }
  function ellipseOf(box, point) {
    const [x0, y0, x1, y1] = sidesOf(box.map(point));
    const [rx, ry] = [round((x1 - x0) / 2), round((y1 - y0) / 2)];
    return `M${x0} ${round(y0 + ry)}a${rx} ${ry} 0 1 0 ${round(2 * rx)} 0a${rx} ${ry} 0 1 0 ${round(-2 * rx)} 0Z`;
  }
  // What is drawn with lines, as few paths: `{ d, class, width }`. `point`: where a point of it is
  // in the drawing. `isMirrored`: left and right are not as they were
  const COLOURS = {
    wire: " of-wire",
    pin: " of-pin",
    annotate: " of-text",
    text: " of-text",
    border: " of-text",
  };
  function figuresOf(shapes, point, isMirrored) {
    const all = new Map();
    const add = (cls, d, width) => {
      const key = `${cls} ${width || ""}`;
      if (all.has(key)) all.get(key).d += d;
      else all.set(key, { d, class: cls, width });
    };
    const closed = (points, d, colour) => {
      const [x0, y0, x1, y1] = sidesOf(points);
      const isSmall = Math.max(x1 - x0, y1 - y0) <= SMALL;
      add((isSmall ? "arrow" : "box") + colour, d);
    };
    for (const [layer, , type, what, ...more] of shapes) {
      const colour = COLOURS[layer] || "";
      if (type === "line" || type === "path" || type === "polygon") {
        const points = what.map(point);
        const [[x, y]] = points;
        const [u, v] = points[points.length - 1];
        const isClosed =
          type === "polygon" || (type === "line" && points.length > 3 && x === u && y === v);
        const width = type === "path" ? round(more[0] * UNIT) : 0;
        if (isClosed) closed(points, `${lineOf(points)}Z`, colour);
        else if (points.length > 1) {
          add(`wire${colour}`, lineOf(points), width > 1.5 ? width : undefined);
        }
      } else if (type === "rect") {
        const points = cornersOf(what).map(point);
        closed(points, `${lineOf(points)}Z`, colour);
      } else if (type === "ellipse" || type === "donut") {
        add(`wire${colour}`, ellipseOf(what, point));
      } else if (type === "arc" && what[0][0] !== what[1][0] && what[0][1] !== what[1][1]) {
        add(`wire${colour}`, arcOf(what, ...more, point, isMirrored));
      }
    }
    // (first what lies behind)
    return [...all.values()].sort((a, b) => b.class.startsWith("box") - a.class.startsWith("box"));
  }

  // How a text lies. Virtuoso turns it with its symbol, but it always reads from the left to the
  // right, or upwards: one that would stand on its head changes sides instead. `row`: what of it is
  // at its place
  function laid({ at, justify, orient, height }, point, turn = TURN.R0) {
    const own = TURN[orient] || TURN.R0;
    const way = turn(...own(1, 0));
    const over = turn(...own(0, 1));
    const isUp = way[0] === 0;
    const isBack = way[0] + way[1] < 0;
    const isUnder = isUp ? over[0] > 0 : over[1] < 0;
    const [, high, side] = /^(lower|center|upper)(Left|Center|Right)$/.exec(justify) || [
      "",
      "lower",
      "Left",
    ];
    const size = round((height || 0.0625) * UNIT);
    const [x, y] = point(at);
    return {
      x,
      y,
      size,
      isUp,
      anchor: side === "Center" ? "middle" : (side === "Left") !== isBack ? "start" : "end",
      row: high === "center" ? high : (high === "lower") !== isUnder ? "lower" : "upper",
    };
  }
  // Where its first line stands, from its place
  const shiftOf = ({ size, row }, count) =>
    row === "lower"
      ? -0.2 * size - (count - 1) * STEP * size
      : row === "center"
        ? 0.35 * size - ((count - 1) * STEP * size) / 2
        : 0.8 * size;
  function words(text, one, cls) {
    const { x, y, size, anchor, isUp } = one;
    const lines = String(text)
      .split("\n")
      .map((line) => line.replace(/^ | {2,}/g, (all) => "\u00a0".repeat(all.length)));
    const shift = round(shiftOf(one, lines.length));
    const [left, base] = isUp ? [0, shift] : [x, round(y + shift)];
    const node = make(
      "text",
      {
        x: left,
        y: base,
        ...(isUp && { transform: `translate(${x},${y}) rotate(-90)` }),
        class: cls,
        "text-anchor": anchor === "start" ? undefined : anchor,
        style: size === 10 ? undefined : `font-size: ${size}px`,
      },
      lines[0],
    );
    lines
      .slice(1)
      .forEach(
        (line, k) =>
          line &&
          node.append(make("tspan", { x: left, y: round(base + (k + 1) * STEP * size) }, line)),
      );
    return node;
  }
  // The room of a text: [x0, y0, x1, y1]
  function roomOf(text, one, measure) {
    const { x, y, size, anchor, isUp } = one;
    const lines = String(text).split("\n");
    const wide = Math.max(...lines.map((line) => measure(line, size)));
    const top = shiftOf(one, lines.length) - 0.8 * size;
    const high = ((lines.length - 1) * STEP + 1) * size;
    const from = anchor === "start" ? 0 : anchor === "end" ? -wide : -wide / 2;
    return isUp
      ? [x + top, y - from - wide, x + top + high, y - from]
      : [x + from, y + top, x + from + wide, y + top + high];
  }

  // --------------------------------------------------------------------- the symbols

  // A symbol of the schematic, turned: with its upper left corner at 0, 0. `x`, `y`: where that is
  // from the place of its device
  function lookOf({ box, body, shapes, pins, texts }, orient, scale) {
    const turn = TURN[orient] || TURN.R0;
    const all = (points) =>
      points.map(([x, y]) => {
        const [a, b] = turn(x, y);
        return [round(a * scale), round(-b * scale)];
      });
    const [x, y, right, bottom] = sidesOf(all(cornersOf(body || box)));
    const point = (one) => {
      const [[a, b]] = all([one]);
      return [round(a - x), round(b - y)];
    };
    const isMirrored = /^M/.test(orient);
    const figures = figuresOf(shapes, point, isMirrored);
    const own = {
      x,
      y,
      width: round(right - x),
      height: round(bottom - y),
      figures,
      texts: texts.map((one) => ({ ...one, ...laid(one, point, turn) })),
      pins: pins.map(([name, first]) => {
        const [a, b, c, d] = first ? sidesOf(first.map(point)) : [0, 0, 0, 0];
        return [name, round((a + c) / 2), round((b + d) / 2)];
      }),
    };
    if (!figures.length) own.figures = [{ d: `M0 0H${own.width}V${own.height}H0Z`, class: "box" }];
    own.valueAt = freeIn(
      own,
      shapes.flatMap(([, , type, what]) => {
        const isOpen = type === "line" || type === "path";
        const all = (isOpen || type === "polygon" ? what : cornersOf(what)).map(point);
        return all.map((one, k) => sidesOf([one, all[k + 1] || (isOpen ? one : all[0])]));
      }),
    );
    return own;
  }
  // Where there is room for what the operating point says of it: below its last text, above its
  // first one, or below all of it. Neither a line of the symbol nor another text should be there.
  // `lines`: the room of each
  const VALUE = "supply 250uA";
  const TEXT = "w=1.25u"; // (the texts of its devices are not known here, and are about so long)
  function freeIn({ width, height, texts }, lines) {
    const { measure } = Schematic.style;
    const own = texts
      .filter((one) => !one.isUp && (one.is === "name" || one.is === "value"))
      .sort((a, b) => a.y - b.y);
    const rooms = [...lines, ...texts.map((one) => roomOf(one.text || TEXT, one, measure))];
    const beyond = (one, k) => one && { ...one, y: round(one.y + k * STEP * one.size) };
    const isFree = (one) => {
      const [x, y, u, v] = roomOf(VALUE, one, measure);
      return !rooms.some(([a, b, c, d]) => a < u - 1 && c > x + 1 && b < v - 1 && d > y + 1);
    };
    const all = [
      beyond(own[own.length - 1], 1),
      beyond(own[0], -1),
      { x: width / 2, y: height + 3, size: 10, anchor: "middle", row: "upper", isUp: false },
    ].filter(Boolean);
    return all.find(isFree) || all[0];
  }
  // A device of which Virtuoso has no symbol: only its room and its name are known
  const unknownOf = ({ box, cell }) => {
    const [[x0, y0], [x1, y1]] = box;
    const at = [(x0 + x1) / 2, (y0 + y1) / 2];
    return {
      box,
      body: box,
      pins: [],
      shapes: [["device", "drawing", "rect", box]],
      texts: [
        { is: "name", at, justify: "lowerCenter" },
        { is: "text", text: cell, at, justify: "upperCenter" },
      ],
    };
  };

  // ---------------------------------------------------------------------- the drawing

  // `copy`: what drawn.js gives. `level`: the level of the netlist that it is, with all of its
  // elements
  function drawingOf(copy, level) {
    const { symbols, buses, differences } = copy;
    const scale = UNIT / copy.unit;
    const at = ([x, y]) => [round(x * scale), round(-y * scale)];
    const looks = new Map();
    const elements = new Map(level.elements.map((e) => [e.name, e]));
    const drawnAs = new Map();
    const look = (symbol, orient) => {
      const key = `${symbol} ${orient}`;
      if (!looks.has(key)) looks.set(key, { ...lookOf(symbols[symbol], orient, scale), key });
      return looks.get(key);
    };
    const placed = (own, [x, y]) => ({
      look: own,
      x: round(x + own.x),
      y: round(y + own.y),
      width: own.width,
      height: own.height,
    });

    const parts = [];
    const supplies = [];
    const marks = [];
    const wrong = [];
    const byNumber = copy.parts.map((one) => {
      if (one.own) {
        // (its name as in the schematic, and room for what it has at the operating point, if that
        // stands below it)
        const [x, y] = at(one.at);
        const { hit, dir, lines } = one.own;
        const p = {
          ...one.own,
          x,
          y,
          hit: level.volts && dir === "h" ? { ...hit, height: hit.height + 12 } : hit,
          label: one.label,
          lines: [one.label, ...lines.slice(1)],
          texts: [],
          isOwn: true,
          isAdded: true,
        };
        parts.push(p);
        return p;
      }
      const own =
        one.symbol === undefined
          ? lookOf(unknownOf(one), "R0", scale)
          : look(one.symbol, one.orient);
      const place = placed(own, one.symbol === undefined ? [0, 0] : at(one.at));
      let k = 0;
      const said = own.texts.map((text) => {
        const what =
          text.is === "value"
            ? one.values[k++]
            : text.is === "name"
              ? one.label
              : text.is === "term"
                ? ""
                : text.text;
        return {
          ...text,
          text: what || "",
          net: text.is === "pin" || text.is === "term" ? one.nets[text.pin] : null,
        };
      });
      const [first] = one.is === "part" ? one.elements : [];
      const element = first !== undefined && elements.get(first);
      const all = { ...place, label: one.label, texts: said };
      if (element) {
        const several = one.elements.length;
        const e =
          several > 1
            ? {
                ...element,
                name: one.label,
                mosfets: (element.mosfets || 0) * several,
                pins: own.pins.map(([pin], n) => [
                  pin,
                  one.nets[n] ?? "",
                  (element.pins[n] || [])[2],
                ]),
              }
            : element;
        one.elements.slice(1).forEach((name) => drawnAs.set(name, first));
        parts.push(
          Object.assign(all, {
            name: first,
            e,
            kind: Schematic.isDevice(element) ? element.kind : "block",
            polarity: element.polarity,
            count: several > 1 ? several : undefined,
            isAdded: !!one.isAdded,
            hit: { x: -3, y: -3, width: own.width + 6, height: own.height + 6 },
            pins: own.pins.map(([pin, x, y], n) => [pin, x, y, one.nets[n], pin]),
          }),
        );
      } else if (one.is === "supply" && one.nets.some((net) => net !== null)) {
        supplies.push(Object.assign(all, { net: one.nets.find((net) => net !== null) }));
      } else {
        marks.push(
          Object.assign(all, {
            isApart: one.is === "apart",
            isIgnored: !!one.isIgnored,
            gone: one.gone,
            hit: { x: -3, y: -3, width: own.width + 6, height: own.height + 6 },
          }),
        );
      }
      return all;
    });
    for (const { part, at: pin, net, here } of differences.wrong) {
      const one = byNumber[part];
      const [, x, y] = one.look.pins[pin];
      wrong.push({
        net,
        here,
        x: round(one.x + x),
        y: round(one.y + y),
        isLeft: x < one.width / 2,
      });
    }

    const open = (copy.open || []).map(({ at: place, net, isLeft }) => {
      const [x, y] = at(place);
      return { net, x, y, isLeft };
    });

    // ---- the wires: all of a net are one, and one that nobody knows has no name
    const wires = new Map();
    for (const [points, net, isWide, isAdded] of copy.wires) {
      const key = `${isWide} ${isAdded} ${net}`;
      const all = points.map(at);
      const d = lineOf(all);
      if (!wires.has(key)) {
        wires.set(key, { net, isBus: !!isWide, ...(isAdded && { isAdded }), d: "", pieces: [] });
      }
      const one = wires.get(key);
      if (!/[HVL]/.test(d)) continue;
      one.d += d;
      all.slice(1).forEach(([u, v], k) => {
        const [x, y] = all[k];
        if (x !== u || y !== v) one.pieces.push([x, y, u, v]);
      });
    }
    const dots = copy.dots.map(([box, net]) => {
      const [a, b, c, d] = sidesOf(box.map(at));
      return { net, x: round((a + c) / 2), y: round((b + d) / 2) };
    });
    const labels = copy.labels.map(([text, place, justify, orient, height, net]) => ({
      text,
      net,
      ...laid({ at: place, justify, orient, height }, at),
    }));

    // ---- the pins of the cell. Their names are texts beside them
    const isText = ([, , type]) => type === "label" || type === "textDisplay";
    const sayings = copy.notes
      .filter(([shape]) => isText(shape))
      .map(([[, , , text, place, justify, orient, height], net]) => ({
        text,
        net,
        ...laid({ at: place, justify, orient, height }, at),
      }));
    const ports = copy.ports.flatMap(({ name, net, figures, boxes }) =>
      (figures.length
        ? figures.map(([symbol, place, orient]) => placed(look(symbol, orient), at(place)))
        : boxes.map((box) => {
            const [x, y, right, bottom] = sidesOf(box.map(at));
            const [width, height] = [right - x, bottom - y];
            return {
              x,
              y,
              width,
              height,
              look: {
                figures: [{ d: `M0 0H${width}V${height}H0Z`, class: "arrow" }],
                texts: [],
                pins: [],
              },
            };
          })
      ).map((place) => ({ ...place, name, net })),
    );
    for (const one of sayings) {
      const own =
        one.net === null ? [] : ports.filter((port) => port.name === one.text && !port.says);
      const far = (port) =>
        Math.hypot(port.x + port.width / 2 - one.x, port.y + port.height / 2 - one.y);
      const near = own.length && own.reduce((a, b) => (far(b) < far(a) ? b : a));
      if (near) near.says = { ...one, x: round(one.x - near.x), y: round(one.y - near.y) };
      one.isPort = !!near;
    }
    for (const port of ports) {
      port.says ||= {
        text: port.name,
        x: port.width / 2,
        y: -2,
        size: 10,
        anchor: "middle",
        row: "lower",
        isUp: false,
      };
    }

    const rails = Schematic.railsOf(level);
    for (const [name, nets] of Object.entries(buses)) {
      const [one, ...more] = new Set(nets.map((net) => rails.get(net) || ""));
      if (one && !more.length) rails.set(name, one);
    }
    const drawing = {
      isCopied: true,
      copy,
      parts,
      supplies,
      ports,
      marks,
      wrongs: wrong,
      open,
      wires: [...wires.values()].filter(({ d }) => d),
      dots,
      labels,
      notes: sayings.filter(({ isPort }) => !isPort),
      figures: figuresOf(
        copy.notes.filter(([shape]) => !isText(shape)).map(([shape]) => shape),
        at,
        false,
      ),
      drawnAs,
      buses: new Map(Object.entries(buses)),
      rails,
      voltage: 0,
      wrong: [],
    };
    drawing.box = boxOf(drawing, Schematic.style.measure);
    return drawing;
  }

  // Where all stands that is in it, as in symbols.js. A frame around all of it is not counted: one
  // looks at what is in it
  const around = (rooms) => {
    let [x0, y0, x1, y1] = [Infinity, Infinity, -Infinity, -Infinity];
    for (const [x, y, u, v] of rooms) {
      x0 = Math.min(x0, x, u);
      y0 = Math.min(y0, y, v);
      x1 = Math.max(x1, x, u);
      y1 = Math.max(y1, y, v);
    }
    return [x0, y0, x1, y1];
  };
  function roomsOf({ parts, supplies, ports, marks, wires, labels, notes, open }, measure) {
    const things = [];
    const symbol = (one, all) => {
      if (one.isOwn) return void things.push(Symbols.roomOf(one));
      things.push([one.x, one.y, one.x + one.width, one.y + one.height]);
      for (const text of all) {
        if (text.text) {
          const [x, y, u, v] = roomOf(text.text, text, measure);
          things.push([x + one.x, y + one.y, u + one.x, v + one.y]);
        }
      }
    };
    for (const one of [...parts, ...supplies]) symbol(one, one.texts);
    for (const one of ports) symbol(one, [one.says]);
    for (const one of labels) things.push(roomOf(one.text, one, measure));
    for (const one of open) things.push(roomOf(one.net, besideIt(one), measure));
    const pieces = wires.flatMap((one) => one.pieces);
    const [x0, y0, x1, y1] = around([...things, ...pieces]);
    const isAround = (one) =>
      x0 <= x1 && one.x <= x0 && one.y <= y0 && one.x + one.width >= x1 && one.y + one.height >= y1;
    for (const one of marks) if (!isAround(one)) symbol(one, one.texts);
    for (const one of notes) things.push(roomOf(one.text, one, measure));
    return { things, wires: pieces };
  }
  function boxOf(drawing, measure) {
    const { things, wires } = roomsOf(drawing, measure);
    const figures = drawing.figures.flatMap(({ d }) =>
      [...d.matchAll(/([ML])([-\d.]+) ([-\d.]+)/g)].map(([, , x, y]) => [+x, +y, +x, +y]),
    );
    let [x0, y0, x1, y1] = around([...things, ...wires, ...figures]);
    if (x0 > x1) [x0, y0, x1, y1] = [0, 0, 0, 0];
    return { x: x0 - 8, y: y0 - 8, width: x1 - x0 + 16, height: y1 - y0 + 16 };
  }

  // The name of a net beside a pin that has a ring
  const besideIt = ({ x, y, isLeft }) => ({
    x: isLeft ? x - 8 : x + 8,
    y,
    size: 10,
    anchor: isLeft ? "end" : "start",
    row: "center",
    isUp: false,
  });

  // the classes of the texts of a symbol
  const SAYS = { name: "name", value: "size", text: "cell", pin: "pin" };
  const isNet = (net) => net !== null && net !== undefined;
  // The same as `draw` in symbols.js
  const atOnce = (group, rooms, make) => group.append(make());
  function draw(drawing, point, put = atOnce, on = (net, node) => node) {
    const lights = (net, node) => (isNet(net) ? on(net, node) : node);
    const onNet = (net, node) => {
      if (isNet(net)) node.setAttribute("data-net", net);
      return lights(net, node);
    };
    const near = ({ x, y }) => [[x - 15, y - 15, x + 15, y + 15]];
    const roomFor = ({ x, y, width, height }) => [[x, y, x + width, y + height]];
    const of = (one, look, ...nets) => ({ nets: nets.filter(isNet), at: [one.x, one.y], look });
    // (one that Virtuoso did not know has a look of its own)
    const lookFor = (cls, { look }) => look.key && `${cls} ${look.key}`;
    const voltOf = (net) => (point && point.volts.get(net)) || "";
    const [back, parts, wires, names] = Array.from({ length: 4 }, () => make("g"));
    const path = ({ d, class: cls, width }) =>
      make("path", { d, class: cls, style: width ? `stroke-width: ${width}px` : undefined });
    const withVolt = (node, net) => {
      const volt = voltOf(net);
      if (volt) node.append(make("tspan", { class: "volt" }, `\u00a0${volt}`));
      return node;
    };
    const write = (text) => {
      const node = words(text.text, text, text.class || SAYS[text.is] || "size");
      return text.net === undefined ? node : lights(text.net, node);
    };
    function symbol(one, cls, attributes, texts) {
      const g = make("g", { class: cls, transform: `translate(${one.x},${one.y})`, ...attributes });
      const { look, width, height } = one;
      const isHigh = Math.max(width, height) > HIGH;
      const groups = new Map();
      g.append(make("rect", { width, height, class: "hit" }), ...look.figures.map(path));
      if (look.pins.length) {
        g.append(
          make("path", {
            d: look.pins.map(([, x, y]) => `M${x - 2} ${y - 2}h4v4h-4Z`).join(""),
            class: "pins",
          }),
        );
      }
      for (const text of texts) {
        if (!text.text) continue;
        if (!isHigh) {
          g.append(write(text));
          continue;
        }
        const key = [text.x, text.y].map((v) => Math.floor(v / NEXT)).join(" ");
        groups.set(key, [...(groups.get(key) || []), text]);
      }
      for (const [key, all] of groups) {
        const [x, y] = key.split(" ").map((k) => k * NEXT);
        put(
          g,
          roomFor({ x: one.x + x, y: one.y + y, width: NEXT, height: NEXT }),
          () => make("g", {}, ...all.map(write)),
          { look: "text" },
        );
      }
      return g;
    }

    for (const one of drawing.figures) back.append(path(one));
    for (const one of drawing.notes) {
      put(
        back,
        [roomOf(one.text, one, Schematic.style.measure)],
        () => words(one.text, one, "note"),
        { look: "text", isLarge: one.size > LARGE },
      );
    }
    for (const one of drawing.marks) {
      put(
        back,
        roomFor(one),
        () => {
          const node = symbol(one, one.isApart ? "apart" : "mark", {}, one.texts);
          if (one.isApart) {
            node.append(
              make(
                "title",
                {},
                `${one.label} is in the schematic, but not in this netlist${one.isIgnored ? ": the netlister leaves it out" : ""}`,
              ),
            );
          }
          return node;
        },
        of(one, lookFor(one.isApart ? "apart" : "mark", one)),
      );
    }
    for (const p of drawing.parts) {
      const value = point && point.values.get(p.name);
      if (p.isOwn) {
        Symbols.putPart(parts, p, value, put, lights);
        continue;
      }
      const texts = value
        ? [...p.texts, { ...p.look.valueAt, text: value, class: "value", net: undefined }]
        : p.texts;
      const cls = p.kind === "block" ? "part block" : "part";
      put(
        parts,
        roomFor(p),
        () =>
          symbol(
            p,
            cls,
            { "data-name": p.name, ...(p.kind === "block" && { "data-cell": p.e.cell || "" }) },
            texts,
          ),
        {
          part: p.name,
          ...of(p, lookFor(cls, p), ...texts.filter(({ text }) => text).map(({ net }) => net)),
        },
      );
    }
    for (const w of drawing.wires) {
      put(
        wires,
        w.pieces,
        () =>
          onNet(
            w.net,
            make("path", {
              d: w.d,
              class: `wire${w.isBus ? " bus" : ""}${w.isAdded ? " added" : ""}`,
            }),
          ),
        { nets: [w.net].filter(isNet) },
      );
    }
    for (const d of drawing.dots) {
      put(
        wires,
        near(d),
        () => onNet(d.net, make("circle", { cx: d.x, cy: d.y, r: 2.8, class: "dot" })),
        of(d, "dot", d.net),
      );
    }
    const beside = (volt, one) => ({
      is: "volt",
      text: volt,
      class: "volt",
      x: one.width + 3,
      y: one.height / 2,
      size: 10,
      anchor: "start",
      row: "center",
      isUp: false,
    });
    for (const s of drawing.supplies) {
      put(
        names,
        roomFor(s),
        () => {
          const volt = voltOf(s.net);
          return onNet(
            s.net,
            symbol(
              s,
              "supply",
              {},
              volt && volt !== "0V" ? [...s.texts, beside(volt, s)] : s.texts,
            ),
          );
        },
        of(s, lookFor("supply", s), s.net),
      );
    }
    for (const p of drawing.ports) {
      put(
        names,
        roomFor(p),
        () => {
          const node = symbol(p, "port", {}, []);
          node.append(withVolt(words(p.says.text, p.says, "name"), p.net));
          return onNet(p.net, node);
        },
        of(p, lookFor("port", p), p.net),
      );
    }
    for (const l of drawing.labels) {
      put(names, near(l), () => onNet(l.net, withVolt(words(l.text, l, "net"), l.net)), {
        ...of(l, "text", l.net),
        isLarge: l.size > LARGE,
      });
    }
    if (point) {
      for (const one of voltsOf(drawing)) {
        if (voltOf(one.net)) {
          put(
            names,
            near(one),
            () => onNet(one.net, words(voltOf(one.net), one, "net volt")),
            of(one, "text", one.net),
          );
        }
      }
    }
    // where the netlist has another net than the schematic at a pin: the one of the netlist, as
    // that is what is simulated. And the pins of what was added for which there was no room for a
    // wire
    const ringed = ({ net, x, y, isLeft }, cls, title) =>
      put(
        names,
        near({ x, y }),
        () =>
          onNet(
            net,
            make(
              "g",
              { class: cls, transform: `translate(${x},${y})` },
              make("circle", { r: 5, class: "ring" }),
              words(net, besideIt({ x: 0, y: 0, isLeft }), "net"),
              make("title", {}, title),
            ),
          ),
        of({ x, y }, cls, net),
      );
    for (const one of drawing.wrongs) {
      ringed(
        one,
        "other",
        `In the netlist this pin is on ${one.net}. In the schematic it is on ${one.here}`,
      );
    }
    for (const one of drawing.open) ringed(one, "end", `This pin is on ${one.net}`);
    return { world: make("g", { id: "world", class: "copied" }, back, parts, wires, names), parts };
  }
  // Where the voltage of a net stands that has no name in the schematic: where Virtuoso shows it at
  // a pin, or at the longest piece of its wire
  function voltsOf({ parts, wires, labels, ports, supplies, buses }) {
    const done = new Set(
      [...labels, ...ports, ...supplies].flatMap(({ net }) => [net, ...(buses.get(net) || [])]),
    );
    const all = [];
    const add = (net, one) => {
      if (net === null || net === "" || done.has(net) || buses.has(net)) return;
      done.add(net);
      all.push({ ...one, net });
    };
    for (const p of parts) {
      for (const text of p.texts) {
        if (text.is === "term") {
          add(text.net, {
            x: p.x + text.x,
            y: p.y + text.y,
            size: text.size,
            anchor: text.anchor,
            row: text.row,
            isUp: text.isUp,
          });
        }
      }
    }
    for (const { net, pieces } of wires) {
      const far = ([x, y, u, v]) => Math.hypot(u - x, v - y);
      const [x, y, u, v] = pieces.reduce((a, b) => (far(b) > far(a) ? b : a));
      const isUp = x === u;
      add(
        net,
        isUp
          ? { x: x + 3, y: (y + v) / 2, size: 10, anchor: "start", row: "center", isUp: false }
          : {
              x: (x + u) / 2,
              y: (y + v) / 2 - 1,
              size: 10,
              anchor: "middle",
              row: "lower",
              isUp: false,
            },
      );
    }
    return all;
  }

  // Two versions of a level are both drawn so, each with what only it has (drawn.js): then all
  // stays where it is when one looks at the other one. But that is for what a designer has changed.
  // `change`: what is different, as the engine tells it
  const MANY = 40;
  const isFor = (change) =>
    !change || change.rows.filter(({ is }) => is === "new" || is === "gone").length <= MANY;
  // What drawn.js has to know of it: the elements that the other version does not have, or has with
  // another name
  const rowsOf = (change) =>
    change
      ? change.rows
          .filter((row) => row.is !== "changed" || row.was)
          .map(({ element, was, is }) => ({ element, was, is }))
      : [];

  // What is not the same in the schematic and in the netlist. When two versions are compared, the
  // schematic can have what is the other one of them: the person sees that already, and only the
  // rest is told. `isOther`: there was something of that. `change`: as in `isFor`; `isBefore`: the
  // older one is in front
  function differencesOf({ differences, parts = [] }, change, isBefore) {
    if (!change) return { ...differences, isOther: false };
    const low = (name) => String(name).toLowerCase();
    const { missing, wrong, values } = differences;
    const all = { missing, extra: differences.extra, wrong, values };
    // (one name can be another device in each of them)
    const own = new Map(
      change.rows
        .filter((row) => row.is !== (isBefore ? "new" : "gone"))
        .map((row) => [low((isBefore && row.was) || row.element), row]),
    );
    const of = (name) => own.get(low(name)) || {};
    const left = {
      missing: missing.filter((name) => of(name).is !== (isBefore ? "gone" : "new")),
      extra: parts
        .filter((one) => one.is === "apart" && !one.isIgnored && !one.gone)
        .map(({ label }) => label),
      wrong: wrong.filter(({ name, pin }) => !(of(name).pins || []).some(([one]) => one === pin)),
      values: values.filter(({ name }) => !(of(name).values || of(name).of)),
    };
    return {
      ...left,
      isOther: Object.keys(left).some((key) => left[key].length < all[key].length),
    };
  }
  // What one has to know of a copy, and of its differences to the netlist, what matters most first:
  // `[in a few words, in full]`, or
  // `[in a few words, [[each of them, the element that it is about]], what else there is to say]`.
  // `copy`: what drawn.js gives, with what copying.js knows besides
  function doubtsOf(copy, change, isBefore) {
    const { some } = Words;
    const all = [];
    const { isNewer, isEdited, isCurrent, fault, parts = [] } = copy;
    const { missing, extra, wrong, values } = differencesOf(copy, change, isBefore);
    const drawn = new Set(parts.map(({ name }) => name));
    if (wrong.length) {
      all.push([
        `${some(wrong.length, "pin")} on another net`,
        wrong.map(({ name, pin, net, here }) => [
          `${name}, pin ${pin}: on ${net} in the netlist, on ${here} in the schematic`,
          name,
        ]),
      ]);
    }
    if (missing.length) {
      all.push([
        `${some(missing.length, "element")} only in the netlist`,
        missing.map((name) => [name, name]),
        ...(missing.some((name) => !drawn.has(name))
          ? [`At most ${MANY} of them get a place in this drawing.`]
          : []),
      ]);
    }
    if (extra.length) {
      all.push([
        `${some(extra.length, "element")} only in the schematic`,
        `${Words.names(extra, 12)} ${extra.length > 1 ? "are" : "is"} dim in the drawing.`,
      ]);
    }
    if (values.length) {
      all.push([
        `${some(values.length, "value")} not as in the schematic`,
        values.map(({ name, field, here, now }) => [
          `${name}: ${field} is ${now} in the netlist, and is drawn so. In the schematic it is ${here}`,
          name,
        ]),
      ]);
    }
    if (all.length && isNewer) {
      all.push([
        "The schematic is newer",
        "It was saved after this netlist was written: that can be why. Write the netlist again, so that both are the same. What was changed only in the netlist is not in the new one: update the schematic first.",
      ]);
    }
    if (!isCurrent && !isEdited) {
      all.push([
        "It was not checked",
        "It was changed in Virtuoso after the last “Check and Save”, so a wire can be on another net than it says.",
      ]);
    }
    if (fault) {
      all.push([
        "It can be another one by now",
        `Virtuoso was asked whether it is still the same. ${fault[0]}.`,
      ]);
    }
    return all;
  }

  // What is not in the other drawings (symbols.js), which have the same names for the rest
  const css = `
.copied text { font-size: 10px; }
.copied .cell, .copied .size, .copied .pin { opacity: 0.85; }
.copied .part .pins, .copied .apart .pins { fill: var(--pin); opacity: 0.45; }
.copied .supply .pins, .copied .port .pins, .copied .mark .pins { fill: none; }
.copied .supply text:not(.volt), .copied .supply .arrow { fill: var(--supply); }
.copied .supply .box { stroke: var(--supply); }
.copied .port path:not(.pins) { stroke: var(--pin); fill: none; }
.copied .port .arrow { fill: var(--pin); fill-opacity: 0.25; }
.copied .port text:not(.volt) { font-size: 10px; font-weight: 600; }
.copied .of-wire { stroke: var(--wire); }
.copied .of-pin { stroke: var(--pin); }
.copied .of-text { stroke: var(--text); stroke-opacity: 0.6; }
.copied .box.of-text, .copied .mark .box { fill: none; }
.copied .arrow.of-text { fill: var(--text); fill-opacity: 0.6; }
.copied .note { opacity: 0.85; }
.copied .mark { opacity: 0.7; }
.copied .mark .wire, .copied .mark .box { stroke: var(--text); stroke-opacity: 0.6; }
.copied .apart { opacity: 0.45; }
.copied .apart .wire, .copied .apart .box { stroke: var(--text); stroke-dasharray: 4 3; }
.copied .other .ring { fill: none; stroke: #e2a400; stroke-width: calc(2px * var(--thick, 1)); }
.copied .other .net { fill: #e2a400; font-weight: 600; }
.copied .end .ring { fill: none; stroke: var(--wire); stroke-width: calc(1.2px * var(--thick, 1)); }
.copied .wire.added { stroke-dasharray: 4 3; }
.copied .hot.other .ring, .copied .hot.end .ring { stroke: var(--lit); }
.copied .hot.port path:not(.pins) { stroke: var(--lit); }
.copied .hot.port text:not(.volt), .copied .hot.supply text:not(.volt) { fill: var(--lit); }
.copied .near.port path:not(.pins) { stroke: var(--lit); }
`;

  return { drawingOf, draw, roomsOf, MANY, isFor, rowsOf, differencesOf, doubtsOf, css };
})();
