// Schematics as they are drawn in Virtuoso, copied from there (`copy` in virtuoso.js). A copy is
// kept: so the schematic is there at once the next time, also without Virtuoso, and Virtuoso only
// has to say whether it is still the same. What of a copy is what in a netlist is in drawn.js, and
// copying.js says when one is made.
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const zlib = require("zlib");
const { isDeepStrictEqual, promisify } = require("util");

const [pack, unpack] = [promisify(zlib.gzip), promisify(zlib.gunzip)];
const { stat, readFile, writeFile, readdir, rename, rm, mkdir, utimes } = fs.promises;
const MANY = 400;
const NEAR = 40; // how many are kept on the disk, and how many of them in memory as well

// ----------------------------------------------------------------------- what is in a copy

// Its records (virtuoso.il has them all), put together. A place is `[x, y]` in units of the
// database, y goes up, and a box is two corners. A symbol has places of its own: a device stands at
// `at`, and is turned by `orient`
const TAKE = {
  symbol: ({ symbols }, [lib, cell, view, box, body, words, rules]) =>
    symbols.push({
      lib,
      cell,
      view,
      box,
      body: body || box,
      words: words || [],
      rules: rules || [],
      pins: [],
      shapes: [],
    }),
  pin: ({ symbols }, [name, ...boxes]) => symbols[symbols.length - 1].pins.push([name, ...boxes]),
  shape: ({ symbols }, shape) => symbols[symbols.length - 1].shapes.push(shape),
  port: ({ ports }, [name, net, count, boxes, ...figures]) =>
    // (a figure: [symbol, at, orient])
    ports.push({ name, net, count, boxes: boxes || [], figures }),
  device: ({ devices }, [name, symbol, at, orient, count, action, nets, values]) =>
    devices.push({
      name,
      symbol,
      at,
      orient,
      count,
      action,
      nets: nets || [],
      values: values || [],
    }),
  lost: ({ devices }, [name, lib, cell, view, at, orient, count, action, box, nets]) =>
    devices.push({
      name,
      lost: { lib, cell, view, box },
      at,
      orient,
      count,
      action,
      nets: nets || [],
      values: [],
    }), // (its symbol cannot be found: nets has [pin, net])
  wire: ({ wires }, [points, net, isWide]) => wires.push({ points, net, isWide: !!isWide }),
  label: ({ labels }, [text, at, justify, orient, height, wire]) =>
    labels.push({ text, at, justify, orient, height, wire }), // (`wire`: its number)
  dot: ({ dots }, [box]) => dots.push(box),
  // (a shape: [layer, purpose, type, ...]. CwbFigure of virtuoso.il says what follows)
  note: ({ notes }, shape) => notes.push(shape),
};
function contentOf({ unit, records }) {
  const all = {
    unit,
    symbols: [],
    ports: [],
    devices: [],
    wires: [],
    labels: [],
    dots: [],
    notes: [],
  };
  for (const [kind, ...record] of records) if (kind in TAKE) TAKE[kind](all, record);
  return all;
}

// How a symbol is turned: first that, then it goes to its place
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
function placed([dx, dy], orient) {
  const turn = TURN[orient] || TURN.R0;
  const point = ([x, y]) => {
    const [a, b] = turn(x, y);
    return [a + dx, b + dy];
  };
  return {
    point,
    box: (box) => {
      const [[x1, y1], [x2, y2]] = box.map(point);
      return [
        [Math.min(x1, x2), Math.min(y1, y2)],
        [Math.max(x1, x2), Math.max(y1, y2)],
      ];
    },
  };
}

// The same as CwbRead tells it, for update.js: all in places of the schematic. The devices stand in
// their order
function lookOf({ unit, symbols, ports, devices, wires, labels, dots }) {
  const parts = devices.map(({ name, symbol, lost, at, orient, count, action, nets }) => {
    if (lost) {
      const box = lost.box || [at, at];
      return [name, lost.lib, lost.cell, lost.view, at, orient, count, box, box, nets, action];
    }
    const { lib, cell, view, box, body, pins } = symbols[symbol];
    const to = placed(at, orient);
    return [
      name,
      lib,
      cell,
      view,
      at,
      orient,
      count,
      to.box(box),
      to.box(body),
      pins.map(([pin, ...boxes], k) => [pin, nets[k], ...boxes.map(to.box)]),
      action,
    ];
  });
  return {
    isFixed: true,
    unit,
    parts,
    dots,
    wires: wires.map(({ points, net, isWide }) => [points, net, isWide]),
    labels: labels.map(({ text, at, justify, orient, height, wire }) => [
      text,
      at,
      justify,
      orient,
      height,
      wire,
    ]),
    ports: ports.map(({ name, net, count, boxes }) => [name, net, count, ...boxes]),
    orders: symbols.map(({ lib, cell, rules }) => [lib, cell, rules[1]]),
  };
}

// ----------------------------------------------------------------------- the copies that are kept

const idOf = ({ lib, cell, view = "schematic" }) => [lib, cell, view].join("/");

// A copy is { lib, cell, view, number: another one when something in it is different, seen: when it
// was made or was still the same, in milliseconds, saved, edited, current, files, content }. Except
// for `content` it is as CwbCopy of virtuoso.il tells it. `id`: under which name it is kept
class Copies {
  // `version`: that of virtuoso.il. Another one can tell a copy in another way
  constructor(folder, version) {
    Object.assign(this, {
      folder,
      version: String(version),
      near: new Map(),
      count: 0,
      last: Promise.resolve(),
    });
  }
  inTurn(act) {
    return (this.last = this.last.then(act, act));
  }
  place(id) {
    return path.join(this.folder, `${crypto.createHash("sha1").update(id).digest("hex")}.gz`);
  }
  // (the ones that were used last stay in memory)
  hold(id, copy) {
    this.near.delete(id);
    this.near.set(id, copy);
    for (const old of [...this.near.keys()].slice(0, -NEAR)) this.near.delete(old);
    return copy;
  }
  copyOf({ records, unit, ...more }) {
    return { ...more, number: ++this.count, content: contentOf({ unit, records }) };
  }

  // Undefined: there is none. What another version has written is none, either
  async of(id) {
    const near = this.near.get(id);
    if (near) return this.hold(id, near);
    return this.inTurn(async () => {
      const place = this.place(id);
      const text = this.near.has(id)
        ? undefined
        : await readFile(place)
            .then(unpack)
            .catch(() => undefined);
      const { version, id: own, ...answer } = text ? JSON.parse(text) : {};
      if (version !== this.version || own !== id) return this.near.get(id);
      utimes(place, new Date(), new Date()).catch(() => {});
      return this.hold(id, this.copyOf(answer));
    }).catch(() => undefined); // (it is broken: then it is copied again)
  }
  // Keeps what Virtuoso has answered for a schematic, `{ lib, cell, view }`, and gives the copy
  keep(id, { lib, cell, view }, { unit, saved, edited, current, files, records }) {
    const was = this.near.get(id);
    const answer = {
      lib,
      cell,
      view,
      seen: Date.now(),
      unit,
      saved,
      edited,
      current,
      files,
      records,
    };
    const copy = this.copyOf(answer);
    if (
      was &&
      was.saved === saved &&
      !was.edited === !edited &&
      isDeepStrictEqual(was.content, copy.content)
    ) {
      copy.number = was.number;
    } // (one with changes that are not saved is copied each time)
    this.write(id, answer);
    return this.hold(id, copy);
  }
  // (nobody waits for it: without it the schematic is copied again after the next start)
  write(id, answer) {
    return this.inTurn(async () => {
      const own = this.place(id);
      const next = `${own}.${crypto.randomBytes(6).toString("hex")}`;
      await mkdir(this.folder, { recursive: true });
      await writeFile(
        next,
        await pack(Buffer.from(JSON.stringify({ version: this.version, id, ...answer })), {
          level: 1,
        }),
        { mode: 0o600 },
      );
      await rename(next, own);
      const all = await Promise.all(
        (await readdir(this.folder))
          .filter((name) => name.endsWith(".gz"))
          .map(async (name) => {
            const at = path.join(this.folder, name);
            return [
              at,
              await stat(at).then(
                (is) => is.mtimeMs,
                () => 0,
              ),
            ];
          }),
      );
      for (const [at] of all.sort((a, b) => b[1] - a[1]).slice(MANY)) await rm(at, { force: true });
    }).catch(() => {});
  }
}

module.exports = { Copies, contentOf, lookOf, placed, idOf };
