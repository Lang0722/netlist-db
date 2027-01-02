// The drawing of a schematic, as CwbRead of virtuoso.il gives it in whole units of the database,
// and the changes of its wires: a pin leaves its net, a pin gets another net, a device goes or
// comes. Each change is made here first. What the drawing connects after it is worked out again and
// compared with what it should connect, so only what is proven goes to Virtuoso.
//
// Pins are connected by name, as a designer does it for a far net: a short wire with the name of
// the net on it.

const { bare, isMade, isGlobal } = require("./names");

class Refusal extends Error {} // (the reason, for the designer: this has to be drawn by hand)
const refuse = (why) => {
  throw new Refusal(why);
};

const middle = ([[x1, y1], [x2, y2]]) => [(x1 + x2) / 2, (y1 + y2) / 2];
const isAt = (a, b) => a[0] === b[0] && a[1] === b[1];
const isIn = ([x, y], [[x1, y1], [x2, y2]]) => x >= x1 && x <= x2 && y >= y1 && y <= y2;
const meet = ([[a1, b1], [a2, b2]], [[c1, d1], [c2, d2]]) =>
  a1 < c2 && c1 < a2 && b1 < d2 && d1 < b2; // (more than their edges)
const boxOf = (points) => [
  [Math.min(...points.map(([x]) => x)), Math.min(...points.map(([, y]) => y))],
  [Math.max(...points.map(([x]) => x)), Math.max(...points.map(([, y]) => y))],
];
const wider = ([[x1, y1], [x2, y2]], by) => [
  [x1 - by, y1 - by],
  [x2 + by, y2 + by],
];
const isOn = ([x, y], [x1, y1], [x2, y2]) =>
  (x - x1) * (y2 - y1) === (y - y1) * (x2 - x1) &&
  x >= Math.min(x1, x2) &&
  x <= Math.max(x1, x2) &&
  y >= Math.min(y1, y2) &&
  y <= Math.max(y1, y2);
const far = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1]);
// How far along a wire a point of it is; undefined when it is not on it
function along(points, at) {
  for (let k = 1, s = 0; k < points.length; s += far(points[k - 1], points[k]), k++) {
    if (isOn(at, points[k - 1], points[k])) return s + far(points[k - 1], at);
  }
  return undefined;
}
const lengthOf = (points) => points.slice(1).reduce((s, one, k) => s + far(points[k], one), 0);
// The point of a wire that is nearest to a place, as the way along it
function nearest(points, [x, y]) {
  let best = [Infinity, 0];
  let s = 0;
  points.slice(1).forEach((b, k) => {
    const a = points[k];
    const length = far(a, b);
    const t = length
      ? Math.max(
          0,
          Math.min(1, ((x - a[0]) * (b[0] - a[0]) + (y - a[1]) * (b[1] - a[1])) / length ** 2),
        )
      : 0;
    const d = far([x, y], [a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])]);
    if (d < best[0]) best = [d, s + t * length];
    s += length;
  });
  return best;
}
// The part of a wire between two places along it
function piece(points, from, to) {
  const found = [];
  points.slice(1).reduce((s, b, k) => {
    const a = points[k];
    const length = far(a, b);
    const at = (t) => [a[0] + ((b[0] - a[0]) * t) / length, a[1] + ((b[1] - a[1]) * t) / length];
    const [t1, t2] = [Math.max(from - s, 0), Math.min(to - s, length)];
    if (t2 > t1) {
      if (!found.length) found.push(at(t1));
      found.push(at(t2));
    }
    return s + length;
  }, 0);
  return found.map(([x, y]) => [Math.round(x), Math.round(y)]);
}

// Things by the squares in which they stand, so that those near a place are found without a look at
// all of them
class Squares {
  constructor(size) {
    Object.assign(this, { size, all: new Map(), wide: [] });
  }
  over(box) {
    const [[x0, y0], [x1, y1]] = box.map((at) => at.map((one) => Math.floor(one / this.size)));
    const keys = [];
    for (let x = x0; x <= x1; x++) {
      for (let y = y0; y <= y1; y++) keys.push((x + 2 ** 20) * 2 ** 21 + y);
    }
    return keys;
  }
  isWide([[x0, y0], [x1, y1]]) {
    return ((x1 - x0) / this.size + 1) * ((y1 - y0) / this.size + 1) > 2000;
  }
  add(box, one) {
    const thing = { ...one, box };
    if (this.isWide(box)) return void this.wide.push(thing);
    for (const key of this.over(box)) {
      if (this.all.has(key)) this.all.get(key).push(thing);
      else this.all.set(key, [thing]);
    }
  }
  // (more than their edges, also of one that is only a line)
  at(box) {
    const isHere = (one) => meet(box, wider(one.box, 1));
    return [
      ...new Set([
        ...this.wide,
        ...(this.isWide(box)
          ? [...this.all.values()].flat()
          : this.over(box).flatMap((key) => this.all.get(key) || [])),
      ]),
    ].filter(isHere);
  }
}

// Places around one, in steps of two of the grid: the nearest first, best in the same row
const AROUND = 60;
const SIDE = 2 * AROUND + 1;
let tries;
const allTries = () =>
  (tries ||= Array.from({ length: SIDE ** 2 }, (_, k) => [
    Math.floor(k / SIDE) - AROUND,
    (k % SIDE) - AROUND,
  ])
    .map(([x, y]) => [Math.abs(x) + 2 * Math.abs(y) + (x < 0 ? 0.5 : 0), x, y])
    .sort((a, b) => a[0] - b[0]));

class Sheet {
  // As CwbRead has written it. `isFixed`: nobody changes it
  constructor({ unit = 160, parts, wires, labels, dots, ports, isFixed }) {
    this.step = Math.max(1, Math.round(unit / 16)); // (the grid of wires)
    this.parts = (parts || []).map(
      ([name, lib, cell, view, at, orient, count, box, body, pins, action]) =>
        partOf(
          {
            name,
            lib,
            cell,
            view,
            at,
            orient,
            count,
            box,
            body: body || box,
            isIgnored: action === "ignore",
          },
          pins,
        ),
    );
    this.ports = (ports || []).map(([name, net, count, ...boxes]) =>
      pinOf({ name, net, count, boxes, isPort: true }),
    );
    this.wires = (wires || []).map(([points, net, isWide]) => ({ points, net, isWide: !!isWide }));
    this.dots = (dots || []).map((box) => ({ box, at: middle(box) }));
    this.labels = (labels || []).map(([text, at, justify, orient, height, k]) => ({
      text,
      at,
      justify,
      orient,
      height,
      wire: this.wires[k] || this.under(text, at),
    }));
    this.steps = [];
    this.known = undefined;
    // the nets of which this file does not see why they are connected as Virtuoso says
    this.unclear = isFixed ? new Set() : this.faults();
  }
  // The wire of a label that does not say it
  under(text, at) {
    const near = this.wires
      .filter(({ net }) => net === text)
      .map((wire) => [nearest(wire.points, at)[0], wire])
      .sort((a, b) => a[0] - b[0])[0];
    return near && near[0] < 4 * this.step ? near[1] : undefined;
  }
  pins() {
    return [...this.parts.flatMap((part) => part.pins), ...this.ports];
  }
  part(name) {
    return this.parts.find((one) => one.name === name);
  }

  // ------------------------------------------------------------------- what is connected
  // A wire that ends on another one or on a pin is connected with it, and so are pins that lie on
  // one another. Wires that only cross are connected at a dot. Then equal names are one net
  read() {
    if (this.known) return this.known;
    const { wires } = this;
    const pins = this.pins();
    const links = new Map([...wires, ...pins].map((one) => [one, []]));
    const link = (a, b, at) => {
      links.get(a).push({ to: b, at });
      links.get(b).push({ to: a, at });
    };
    // points that can touch a wire, by their row and their column
    const rows = new Map();
    const columns = new Map();
    const add = (point) => {
      for (const [map, key] of [
        [rows, point.at[1]],
        [columns, point.at[0]],
      ]) {
        if (map.has(key)) map.get(key).push(point);
        else map.set(key, [point]);
      }
    };
    const ends = wires.flatMap((wire) =>
      [wire.points[0], wire.points[wire.points.length - 1]].map((at) => ({ at, wire })),
    );
    const centres = pins.flatMap((pin) => pin.boxes.map((box) => ({ at: middle(box), pin })));
    for (const point of [
      ...ends,
      ...centres,
      ...this.dots.map((dot) => ({ at: dot.at, dot, over: [] })),
    ]) {
      add(point);
    }
    const all = [...rows.values()].flat();
    for (const wire of wires) {
      for (let k = 1; k < wire.points.length; k++) {
        const [a, b] = [wire.points[k - 1], wire.points[k]];
        const near =
          a[1] === b[1] ? rows.get(a[1]) || [] : a[0] === b[0] ? columns.get(a[0]) || [] : all;
        for (const point of near) {
          if (point.wire !== wire && isOn(point.at, a, b)) {
            if (point.dot) {
              if (!point.over.includes(wire)) point.over.push(wire);
            } else link(wire, point.wire || point.pin, point.at);
          }
        }
      }
    }
    for (const { dot, over, at } of all) {
      if (dot) over.slice(1).forEach((wire) => link(wire, over[0], at));
    }
    // (a wire can end at the edge of a pin; pins can lie on one another)
    const cells = new Map();
    const size = 4 * this.step;
    const key = (x, y) => `${Math.floor(x / size)} ${Math.floor(y / size)}`;
    for (const point of [...ends, ...centres]) {
      const at = key(...point.at);
      if (cells.has(at)) cells.get(at).push(point);
      else cells.set(at, [point]);
    }
    for (const pin of pins) {
      for (const box of pin.boxes) {
        for (let x = Math.floor(box[0][0] / size); x <= Math.floor(box[1][0] / size); x++) {
          for (let y = Math.floor(box[0][1] / size); y <= Math.floor(box[1][1] / size); y++) {
            for (const point of cells.get(`${x} ${y}`) || []) {
              if (
                point.pin !== pin &&
                isIn(point.at, box) &&
                !(
                  point.wire &&
                  links.get(pin).some(({ to, at }) => to === point.wire && isAt(at, point.at))
                )
              ) {
                link(pin, point.wire || point.pin, point.at);
              }
            }
          }
        }
      }
    }
    // groups of what touches
    const groups = [];
    const of = new Map();
    const names = new Map();
    for (const one of links.keys()) {
      if (of.has(one)) continue;
      const group = { wires: [], pins: [], names: new Set() };
      const next = [one];
      of.set(one, group);
      while (next.length) {
        const now = next.pop();
        group[now.points ? "wires" : "pins"].push(now);
        for (const { to } of links.get(now)) {
          if (!of.has(to)) {
            of.set(to, group);
            next.push(to);
          }
        }
      }
      for (const pin of group.pins) if (pin.isPort || isGlobal(pin.name)) group.names.add(pin.name);
      groups.push(group);
    }
    for (const { text, wire } of this.labels) if (wire) of.get(wire).names.add(text);
    for (const group of groups) {
      for (const name of group.names) names.set(name, [...(names.get(name) || []), group]);
    }
    return (this.known = { links, groups, of, names });
  }
  // The nets that are not as they should be: `net` of a pin and of a wire is what it should be
  // connected with
  faults() {
    const { groups } = this.read();
    const wrong = new Set();
    const at = new Map();
    for (const group of groups) {
      const nets = new Set(
        [...group.pins, ...group.wires]
          .map(({ net }) => net)
          .filter((net) => net !== null && net !== undefined),
      );
      const all = new Set([...nets, ...group.names]);
      if (all.size > 1) for (const net of all) wrong.add(net);
      for (const net of nets) at.set(net, [...(at.get(net) || []), group]);
      if (nets.size && group.pins.some(({ net }) => net === null)) {
        for (const net of nets) wrong.add(net);
      }
    }
    for (const [net, all] of at) {
      if (all.length > 1 && !all.every(({ names }) => names.has(net))) wrong.add(net);
    }
    return wrong;
  }

  // ------------------------------------------------------------------- steps
  // What a step makes and another one of the same change takes away again needs no step
  did(...step) {
    this.steps.push(step);
    this.known = undefined;
    return step;
  }
  undid(one) {
    this.known = undefined;
    if (one.step) this.steps = this.steps.filter((step) => step !== one.step);
    return !!one.step;
  }
  draw(points, net) {
    const wire = { points, net, isWide: false, step: this.did("wire", points) };
    this.wires.push(wire);
    return wire;
  }
  write(text, wire, { at, justify, orient, height = 0.0625 }) {
    const label = {
      text,
      at,
      justify,
      orient,
      height,
      wire,
      step: this.did("label", text, at, justify, orient, height, wire.points),
    };
    this.labels.push(label);
    return label;
  }
  erase(label) {
    this.labels = this.labels.filter((one) => one !== label);
    if (!this.undid(label)) this.did("unlabel", label.text, label.at);
  }
  cut(wire) {
    if (wire.isWide) refuse("it is a wire of a bus");
    for (const label of this.labels.filter((one) => one.wire === wire)) this.erase(label);
    this.wires = this.wires.filter((one) => one !== wire);
    if (!this.undid(wire)) this.did("cut", wire.points);
  }
  // Do something, or nothing of it: when it fails, or when it would connect something else than it
  // should
  attempt(nets, run) {
    const before = {
      parts: this.parts,
      wires: this.wires,
      labels: this.labels,
      dots: this.dots,
      steps: this.steps,
      known: this.known,
    };
    const pins = new Map(this.pins().map((pin) => [pin, pin.net]));
    const wires = new Map(this.wires.map((wire) => [wire, wire.net]));
    for (const name of ["parts", "wires", "labels", "dots", "steps"]) this[name] = [...this[name]];
    try {
      const strange = nets.filter((net) => this.unclear.has(net))[0];
      if (strange) refuse(`it is not clear from the drawing what is connected with ${strange}`);
      run();
      this.mend(nets);
      const wrong = [...this.faults()].filter((net) => !this.unclear.has(net))[0];
      if (wrong) refuse(`the wires of ${wrong} are in the way`);
    } catch (e) {
      Object.assign(this, before);
      for (const [pin, net] of pins) pin.net = net;
      for (const [wire, net] of wires) wire.net = net;
      throw e;
    }
  }
  // Can it be done? Nothing of it stays, and a Refusal says why not
  probe(run) {
    const done = {};
    try {
      this.attempt([], () => {
        run();
        throw done;
      });
    } catch (e) {
      if (e !== done) throw e;
    }
  }

  // ------------------------------------------------------------------- a pin leaves its net
  // The wires from the pin to the next place where something else is connected go. What stays of
  // the net is named by mend()
  free(pin, isGoing) {
    const { links } = this.read();
    const here = links.get(pin);
    const on = here.find(({ to }) => !to.points);
    if (on && !isGoing) {
      refuse(
        `it lies directly on ${on.to.isPort ? `the pin ${on.to.name}` : `a pin of ${on.to.part.name}`}`,
      );
    }
    const places = [];
    for (const wire of new Set(here.filter(({ to }) => to.points).map(({ to }) => to))) {
      if (this.wires.includes(wire)) {
        this.trim(
          wire,
          here.filter(({ to }) => to === wire).map(({ at }) => at),
          new Set([pin]),
          places,
        );
      }
    }
    // a dot stays where three ends meet
    for (const dot of this.dots.filter(({ at }) => places.some((one) => isAt(one, at)))) {
      if (this.arms(dot.at) < 3) {
        this.dots = this.dots.filter((one) => one !== dot);
        this.did("undot", dot.box);
      }
    }
  }
  // Takes the parts of a wire away that lead from these places to the next contact. `not`: what
  // does not count as one
  trim(wire, from, not, places) {
    const { links } = this.read();
    const { points } = wire;
    const whole = lengthOf(points);
    const starts = from.map((at) => along(points, at) ?? nearest(points, at)[1]);
    const last = Math.max(...starts);
    const first = Math.min(...starts);
    const contacts = links
      .get(wire)
      .filter(({ to }) => !not.has(to))
      .map(({ to, at }) => ({ to, at, s: along(points, at) ?? nearest(points, at)[1] }));
    const up = Math.min(...contacts.map(({ s }) => s).filter((s) => s > last));
    const down = Math.max(...contacts.map(({ s }) => s).filter((s) => s < first));
    const labels = this.labels
      .filter((one) => one.wire === wire)
      .map((label) => [nearest(points, label.at)[1], label]);
    const next = [];
    const kept = [
      [up, whole],
      [0, down],
    ].filter(([a, b]) => Number.isFinite(a) && Number.isFinite(b) && b > a);
    for (const s of [up, down]) {
      if (!Number.isFinite(s)) continue;
      const there = contacts.filter(
        (one, k) =>
          one.s === s && contacts.findIndex((other) => other.s === s && other.to === one.to) === k,
      );
      const [{ at, to }] = there;
      places.push(at);
      // a corner: only the end of one other wire is there. The way goes on along it
      if (
        (s === 0 || s === whole) &&
        there.length === 1 &&
        to.points &&
        !to.isWide &&
        (isAt(at, to.points[0]) || isAt(at, to.points[to.points.length - 1]))
      ) {
        next.push([to, at]);
      }
    }
    this.cut(wire);
    for (const [a, b] of kept) {
      const rest = this.draw(piece(points, a, b), wire.net);
      for (const [s, { text, ...how }] of labels) if (s >= a && s <= b) this.write(text, rest, how);
    }
    for (const [to, at] of next) {
      if (this.wires.includes(to)) this.trim(to, [at], new Set([...not, wire]), places);
    }
  }
  arms(at) {
    let n = this.pins().filter(({ boxes }) => boxes.some((box) => isAt(middle(box), at))).length;
    for (const { points } of this.wires) {
      if (along(points, at) !== undefined) {
        n += isAt(points[0], at) || isAt(points[points.length - 1], at) ? 1 : 2;
      }
    }
    return n;
  }

  // ------------------------------------------------------------------- a pin gets a net
  // A short wire outwards with the name of the net. The way that is taken is the one that touches
  // nothing and covers least
  stub(pin, net) {
    if (pin.count > 1) refuse("it is a pin of a bus");
    const { step } = this;
    const room = step * Math.min(12, Math.max(4, Math.ceil(0.6 * net.length + 0.8)));
    const lengths = [...new Set([room, 4 * step, 3 * step, 6 * step, 2 * step, 8 * step])];
    const found = [];
    pin.boxes.forEach((box) => {
      const at = middle(box);
      if (at.some((one) => one % step)) return; // (not on the grid)
      // (the wire, its name, and some room around them)
      const near = this.near([at, at], step * (18 + net.length));
      this.sides(pin, at).forEach((side, k) =>
        lengths.forEach((length, j) => {
          const cost = this.cost(pin, at, side, length, net, near);
          if (cost < Infinity) found.push([cost + 6 * k + j, at, side, length]);
        }),
      );
    });
    const [best] = found.sort((a, b) => a[0] - b[0]);
    if (!best) {
      refuse(`there is no room for a wire at ${pin.isPort ? pin.name : `${pin.part.name}`}`);
    }
    const [, at, side, length] = best;
    const wire = this.draw([at, [at[0] + side[0] * length, at[1] + side[1] * length]], net);
    this.write(net, wire, this.beside(at, side));
    return wire;
  }
  // Where a pin looks to, best first: to the edge of the symbol on which it is, and where fewer
  // other pins are
  sides(pin, [x, y]) {
    if (pin.isPort) {
      return [
        [1, 0],
        [-1, 0],
        [0, 1],
        [0, -1],
      ];
    }
    const {
      body: [[x1, y1], [x2, y2]],
      pins,
    } = pin.part;
    const all = pins.flatMap(({ boxes }) => boxes.map(middle));
    return [
      [[1, 0], x2 - x, all.filter(([a]) => a >= x2).length],
      [[-1, 0], x - x1, all.filter(([a]) => a <= x1).length],
      [[0, 1], y2 - y, all.filter(([, b]) => b >= y2).length],
      [[0, -1], y - y1, all.filter(([, b]) => b <= y1).length],
    ]
      .sort((a, b) => Math.max(a[1], 0) - Math.max(b[1], 0) || a[2] - b[2])
      .map(([side]) => side);
  }
  // How the name of a short wire is written beside it
  beside([x, y], [dx, dy]) {
    const a = Math.round(0.4 * this.step);
    const b = Math.round(0.7 * this.step);
    return dx
      ? { at: [x + dx * a, y + b], justify: dx > 0 ? "lowerLeft" : "lowerRight", orient: "R0" }
      : { at: [x - b, y + dy * a], justify: dy > 0 ? "lowerLeft" : "lowerRight", orient: "R90" };
  }
  // The box that a text covers
  covers(text, { at: [x, y], justify, orient }) {
    const length = 0.6 * this.step * text.length;
    const height = this.step;
    const [a, b] = /Right/.test(justify) ? [-length, 0] : [0, length];
    return /90|270/.test(orient)
      ? [
          [x - height, y + a],
          [x, y + b],
        ]
      : [
          [x + a, y],
          [x + b, y + height],
        ];
  }
  // What of the drawing is not farther than that from a box. (The lists of parts, wires and labels
  // only grow, or other ones take their place)
  near(box, far) {
    const { parts, wires, labels } = this;
    const lists = [parts, wires, labels];
    if (!this.map || lists.some((one, k) => one !== this.map.lists[k])) {
      this.map = { lists, done: [0, 0, 0], squares: new Squares(32 * this.step) };
      for (const pin of this.ports) for (const one of pin.boxes) this.map.squares.add(one, { pin });
    }
    const { done, squares } = this.map;
    const [hasParts, hasWires, hasLabels] = done;
    for (const part of parts.slice(hasParts)) {
      squares.add(boxOf([...part.box, ...part.body]), { part });
      for (const pin of part.pins) for (const one of pin.boxes) squares.add(one, { pin });
    }
    for (const wire of wires.slice(hasWires)) {
      wire.points.slice(1).forEach((b, k) => squares.add(boxOf([wire.points[k], b]), { wire }));
    }
    for (const label of labels.slice(hasLabels)) {
      squares.add(this.covers(label.text, label), { label });
    }
    this.map.done = lists.map(({ length }) => length);
    const found = squares.at(wider(box, far));
    const all = (kind) => [...new Set(found.map((one) => one[kind]).filter(Boolean))];
    return { wires: all("wire"), pins: all("pin"), parts: all("part"), labels: all("label") };
  }
  cost(pin, at, [dx, dy], length, net, { wires, pins, parts, labels }) {
    const end = [at[0] + dx * length, at[1] + dy * length];
    const way = boxOf([at, end]);
    const body = pin.part && pin.part.body;
    if (
      body &&
      [0.25, 0.5, 1].some((t) => {
        const [x, y] = [at[0] + dx * length * t, at[1] + dy * length * t];
        return x > body[0][0] && x < body[1][0] && y > body[0][1] && y < body[1][1];
      })
    ) {
      return Infinity;
    }
    const text = this.covers(net, this.beside(at, [dx, dy]));
    const near = wider(boxOf([...way, ...text]), 2 * this.step);
    const isNear = (box) => meet(near, wider(box, 1));
    let cost = 0;
    for (const { points } of wires) {
      if (!isNear(boxOf(points))) continue;
      const ends = [points[0], points[points.length - 1]];
      if (
        along(points, end) !== undefined ||
        ends.some((one) => !isAt(one, at) && isOn(one, at, end))
      ) {
        return Infinity;
      }
      if (
        points.slice(1).some((one, k) => meet(wider(boxOf([points[k], one]), 0.5), wider(way, 0.5)))
      ) {
        cost += 8;
      }
      if (points.slice(1).some((one, k) => meet(wider(boxOf([points[k], one]), 0.5), text))) {
        cost += 3;
      }
    }
    for (const other of pins) {
      if (other !== pin) {
        for (const box of other.boxes) {
          if (isNear(box)) if (meet(wider(box, 1), wider(way, 1))) return Infinity;
        }
      }
    }
    for (const part of parts) {
      if (part !== pin.part && part.pins.length && isNear(part.box)) {
        if (meet(part.body, wider(way, 1))) cost += 20;
        if (meet(part.body, text)) cost += 5;
        else if (meet(part.box, text)) cost += 1;
      }
    }
    for (const label of labels) if (meet(this.covers(label.text, label), text)) cost += 4;
    return cost + (this.dots.some((dot) => isOn(dot.at, at, end)) ? Infinity : 0);
  }
  // The name of a net on one of its wires, or on a new short one
  name(group, net) {
    const free = group.wires
      .filter(({ isWide }) => !isWide)
      .flatMap((wire) => wire.points.slice(1).map((b, k) => ({ wire, a: wire.points[k], b })))
      .map(({ wire, a, b }) => {
        const [from, to] = a[0] < b[0] || (a[0] === b[0] && a[1] < b[1]) ? [a, b] : [b, a];
        const isLevel = a[1] === b[1];
        const how = this.beside(from, isLevel ? [1, 0] : [0, 1]);
        const text = this.covers(net, how);
        return {
          wire,
          how,
          cost:
            (this.labels.some((label) => meet(this.covers(label.text, label), text)) ? 1000 : 0) +
            (this.parts.some((part) => part.pins.length && meet(part.body, text)) ? 400 : 0) +
            (isLevel ? 0 : 60) -
            Math.min(far(from, to), 200),
        };
      })
      .sort((x, y) => x.cost - y.cost)[0];
    if (free) return void this.write(net, free.wire, free.how);
    if (group.wires.length) refuse("it is a wire of a bus");
    const pins = group.pins.filter((pin) => !(pin.count > 1));
    for (const pin of pins) {
      try {
        return void this.stub(pin, net);
      } catch (e) {
        if (!(e instanceof Refusal) || pin === pins[pins.length - 1]) throw e;
      }
    }
    refuse("it is a pin of a bus");
  }
  // After a change: the parts of each of these nets have its name, if there are several, or if it
  // had one
  mend(nets) {
    for (const net of new Set(nets)) {
      const { groups } = this.read();
      const own = groups.filter(({ pins }) => pins.some((pin) => pin.net === net));
      if (own.length > 1 || (own.length && !isMade(net))) {
        for (const group of own) if (!group.names.has(net)) this.name(group, net);
      }
    }
  }

  // ------------------------------------------------------------------- changes
  // A pin moves to another net. Has it a wire with a name for itself, only the name changes. (On a
  // device that stands for several, it is the pin of all of them)
  connect(pin, net) {
    const was = pin.net;
    this.attempt([was, net].filter(Boolean), () => {
      const group = this.read().of.get(pin);
      const labels = this.labels.filter(({ wire }) => group.wires.includes(wire));
      const isAlone =
        group.pins.length === 1 &&
        group.wires.length > 0 &&
        group.wires.every(({ isWide }) => !isWide);
      if (pin.count > 1 || /[<,(].*[:,*]/.test(was || "")) refuse("it is a pin of a bus");
      pin.net = net;
      if (isAlone) {
        for (const wire of group.wires) wire.net = net;
        for (const label of labels) {
          this.erase(label);
          this.write(net, label.wire, label);
        }
        if (!labels.length) this.name(group, net);
      } else {
        this.free(pin);
        this.stub(pin, net);
      }
    });
  }
  // A device goes with the wires that only it needs, and so does a symbol of ground or supply that
  // nothing uses then
  remove(part) {
    this.attempt([...new Set(part.pins.map(({ net }) => net).filter(Boolean))], () => {
      const supplies = new Set();
      for (const pin of part.pins) {
        for (const other of this.read().of.get(pin).pins) {
          if (
            other.part &&
            other.part !== part &&
            other.part.pins.length === 1 &&
            isGlobal(other.name)
          ) {
            supplies.add(other.part);
          }
        }
        this.free(pin, true);
      }
      this.parts = this.parts.filter((one) => one !== part);
      this.did("drop", part.name);
      for (const one of supplies) {
        const { pins, wires } = this.read().of.get(one.pins[0]);
        if (pins.length === 1 && !wires.length) {
          this.parts = this.parts.filter((other) => other !== one);
          this.did("drop", one.name);
        }
      }
    });
  }
  // A new device beside another one. `symbol`: { lib, cell, view, box, body, pins }; `nets`: its
  // net of each pin
  add(name, symbol, nets, beside) {
    this.attempt([...new Set(Object.values(nets).filter(Boolean))], () => {
      const part = this.put(name, symbol, nets, beside);
      this.did("make", name, part.lib, part.cell, part.view, part.at, "R0");
      for (const pin of part.pins) if (pin.net) this.stub(pin, pin.net);
    });
  }
  // It gets its place, and no wire yet
  put(name, { lib, cell, view, box, body, pins }, nets, beside) {
    const at = this.room({ box, body, pins }, nets, beside);
    const move = ([x, y]) => [x + at[0], y + at[1]];
    const part = partOf(
      {
        name,
        lib,
        cell,
        view,
        at,
        orient: "R0",
        count: 1,
        box: box.map(move),
        body: body.map(move),
      },
      pins.map(([pin, , ...boxes]) => [
        pin,
        nets[pin] ?? null,
        ...boxes.map((one) => one.map(move)),
      ]),
    );
    this.parts.push(part);
    return part;
  }
  // A free place for it with its wires and their names, near the other one, best in the same row
  room({ box, body, pins }, nets, beside) {
    const { step } = this;
    const own = partOf({ name: "", box, body, count: 1 }, pins);
    const reach = own.pins.flatMap((pin) => {
      const at = middle(pin.boxes[0]);
      const [[dx, dy]] = this.sides(pin, at);
      const length =
        step *
        Math.min(12, Math.max(4, Math.ceil(0.6 * String(nets[pin.name] || "").length + 0.8)));
      return [at, [at[0] + dx * length, at[1] + dy * length]];
    });
    const need = wider(boxOf([...box, ...body, ...reach]), step);
    const pace = 2 * step;
    const takenBy = ({ parts, pins: all, wires, labels }) => [
      ...parts.filter((part) => part.pins.length).map((part) => boxOf([...part.box, ...part.body])),
      ...all
        .filter(({ isPort }) => isPort)
        .flatMap(({ boxes }) => boxes.map((one) => wider(one, pace))),
      ...wires.flatMap(({ points }) =>
        points.slice(1).map((b, k) => wider(boxOf([points[k], b]), 1)),
      ),
      ...labels.map((label) => this.covers(label.text, label)),
    ];
    const ends = () => {
      let [x0, y0, x1, y1] = [Infinity, Infinity, -Infinity, -Infinity];
      for (const [[a, b], [c, d]] of takenBy({ ...this, pins: this.ports })) {
        [x0, y0, x1, y1] = [Math.min(x0, a), Math.min(y0, b), Math.max(x1, c), Math.max(y1, d)];
      }
      return x0 > x1
        ? [
            [0, 0],
            [0, 0],
          ]
        : [
            [x0, y0],
            [x1, y1],
          ];
    };
    const from = beside ? beside.at : (([[, low], [right]]) => [right, low])(ends());
    const start = from.map((one) => Math.round(one / pace) * pace);
    const here = need.map(([x, y]) => [x + start[0], y + start[1]]);
    // `isTaken`: a row for each step to the right, in which something is in the way at these steps
    // upwards
    const isTaken = Array.from({ length: SIDE }, () => new Uint8Array(SIDE));
    const within = (n) => Math.max(0, Math.min(SIDE, n));
    for (const [[x0, y0], [x1, y1]] of takenBy(this.near(here, pace * (AROUND + 1)))) {
      const [[a, c], [b, d]] = [
        [x0 - here[1][0], x1 - here[0][0]],
        [y0 - here[1][1], y1 - here[0][1]],
      ].map(([low, high]) => [
        within(Math.floor(low / pace) + 1 + AROUND),
        within(Math.ceil(high / pace) + AROUND),
      ]);
      for (let x = a; x < c; x++) isTaken[x].fill(1, b, d);
    }
    const free = allTries().find(([, x, y]) => !isTaken[x + AROUND][y + AROUND]);
    if (free) return [start[0] + pace * free[1], start[1] + pace * free[2]];
    // below all that is there
    const [[left, low]] = ends();
    return [
      Math.ceil((left - need[0][0]) / pace) * pace,
      Math.floor((low - need[1][1]) / pace) * pace,
    ];
  }
}
const pinOf = (pin) => ({ ...pin, count: pin.count || 1, net: bare(pin.net ?? null) });
const partOf = (part, pins) => {
  part.count ||= 1;
  part.pins = (pins || []).map(([name, net, ...boxes]) =>
    pinOf({
      name,
      net,
      boxes,
      part,
      count:
        (/<(\d+):(\d+)>$/.exec(name) || [0, 0, 0]).slice(1).reduce((a, b) => Math.abs(a - b)) + 1,
    }),
  );
  return part;
};

module.exports = { Sheet, Refusal };
