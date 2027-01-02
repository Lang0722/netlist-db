// A level of the netlist as the designer has drawn it: which device, wire and text in the copy of a
// schematic (copies.js) is what in the netlist, and what is different between the two.
// media/copied.js draws it.
//
// The places are those of the schematic, and all names of nets are those of the netlist. A wire of
// several nets has the name that it has in the schematic, and `buses` says which nets these are.
//
// The netlist can have been changed since it was written from there, and it can be one of two
// versions that are compared. Both are drawn as the designer has arranged them: what only the
// schematic has still stands there, and what only the netlist has gets a place beside it.
const { Plan, alike } = require("./update");
const { USUAL, inForm, isSame, waveOf, written } = require("./form");
const { low, spread, isMade, isGlobal, nameFor, namesIn, chainsOf, howFar } = require("./names");
const { Refusal } = require("./wires");
const Schematic = require("./media/schematic.js");
const Words = require("./media/words");
const { lookOf } = require("./copies");

// ----------------------------------------------------------------------- the values of a device

// What the schematic shows of a device is in the fields of its form, and the netlist can have
// another value since it was written. Then that is what is drawn, as it is what is simulated.
// `pairs`: the names of the netlister, [[one in the netlist, its field]]
class Values {
  constructor(element, pairs, own) {
    const all = (this.all = new Map(
      Object.entries({ ...element.params, ...element.given }).map(([name, value]) => [
        low(name),
        value,
      ]),
    ));
    const { values = [] } = element.wave
      ? waveOf([element.wave, ...(element.values || [])].join(" "))
      : {};
    Object.assign(this, {
      pairs,
      own,
      model: element.model || element.cell,
      wave: new Map(values.flatMap(([, fields, value]) => fields.map((field) => [field, value]))),
      fingers: [all.get("nf"), all.get("ng")].map(Words.number).find((n) => n > 1) || 1,
    });
  }
  // [the name of a value in the netlist, the value] that belongs into a field
  find(field) {
    const key = low(field);
    const names = [
      ...this.pairs.filter(([, one]) => low(one) === key).map(([name]) => low(name)),
      key,
      ...(key === "nfin"
        ? []
        : Object.keys(USUAL).filter((name) => USUAL[name].some((one) => low(one) === key))),
    ];
    const name = names.find((one) => this.all.has(one));
    return name === undefined ? [key, this.wave.get(key)] : [name, this.all.get(name)];
  }
  // The text for a field that has `held` in the schematic, when the netlist has something else;
  // otherwise undefined
  other(field, held) {
    if (/^model(name)?$/i.test(field)) {
      return this.model && low(held) !== low(this.model) ? this.model : undefined;
    }
    const [name, value] = this.find(field);
    const x = Words.number(value);
    const here = inForm(held);
    const n = name === "w" ? this.fingers : 1;
    if (value === undefined || value === "" || isSame(held, value)) return undefined;
    if (x === undefined) return written(value, held, this.own);
    // (of a formula in the schematic the netlist has only what comes of it. A width can be that of
    // one finger, or of all of them)
    if (here === undefined || (n > 1 && [x / n, x * n].some((one) => isSame(held, one)))) {
      return undefined;
    }
    return written(/^(fw|wfg|wf|fingerw(idth)?)$/i.test(field) ? x / n : value, held, this.own);
  }
  // The text for a field of a device that is not in the schematic. `twin`: the values of the one
  // that is made alike and has `held` there
  like(twin, field, held) {
    const [, value] = this.find(field);
    return (
      this.other(field, held) ??
      (held === "" && value !== undefined
        ? written(value, held, this.own)
        : value === undefined && twin.find(field)[1] !== undefined
          ? ""
          : held)
    );
  }
}

// ----------------------------------------------------------------------- the texts of a symbol

// In a symbol stand texts, and expressions from which Virtuoso makes one for each device:
// [@w:w=%:w=200n], cdsParam(2), cdsTerm("D")
const ASKS = /\[@([^\]:|]+)(?:[:|]([^\]:|]*))?(?:[:|]([^\]]*))?\]/g;
const CALL = /^\s*cds(Name|Param|Term)\(\s*"?([^")]*)"?\s*\)\s*$/;

// `{ is, at, justify, orient, height, layer, purpose, … }`, and `is` says what it shows: "text":
// always `text`; "pin": the name of its pin number `pin`; "term": what is on that pin; "name": the
// name of the device; "value": what `of(device)` gives, `device` as `shown` makes it. Undefined:
// something that only Virtuoso can work out
function textIn(
  [layer, purpose, type, text, at, justify, orient, height, how],
  { lib, cell, view, words },
  pins,
) {
  const place = { at, justify, orient, height, layer, purpose };
  const said = String(text ?? "");
  if (type === "textDisplay" || !/^(NLP|IL)Label$/.test(how)) {
    return pins.has(said)
      ? { is: "pin", text: said, pin: pins.get(said), ...place }
      : said.trim()
        ? { is: "text", text: said, ...place }
        : undefined;
  }
  if (how === "ILLabel") {
    const [, what, given] = CALL.exec(said) || [];
    const [param, isAlone, usual] = (what === "Param" && words[Number(given) - 1]) || [];
    if (what === "Name") return { is: "name", ...place };
    if (what === "Term") {
      return pins.has(given) ? { is: "term", pin: pins.get(given), ...place } : undefined;
    }
    return param
      ? {
          is: "value",
          of: ({ value }) => {
            const one = value(param, usual);
            return one === "" ? "" : isAlone ? one : `${param}=${one}`;
          },
          ...place,
        }
      : undefined;
  }
  const known = { cellName: cell, partName: cell, masterName: cell, libName: lib, viewName: view };
  const fixed = said.replace(ASKS, (all, name) => known[name] ?? all);
  if (/^\[@instanceName\]$/.test(fixed)) return { is: "name", ...place };
  if (!fixed.includes("[@")) {
    return fixed.trim() ? { is: "text", text: fixed, ...place } : undefined;
  }
  return {
    is: "value",
    of: ({ name, value }) =>
      fixed.replace(ASKS, (_, asked, form, usual = "") => {
        const one = asked === "instanceName" ? name : value(asked, "");
        return one === "" ? usual : form ? form.replace("%", () => one) : one;
      }),
    ...place,
  };
}

const textsOf = (symbol) => {
  const pins = new Map(symbol.pins.map(([name], k) => [name, k]));
  return symbol.shapes
    .filter(([, , type]) => /^(label|textDisplay)$/.test(type))
    .map((shape) => textIn(shape, symbol, pins))
    .filter(Boolean);
};

// ----------------------------------------------------------------------- the devices of another
// version

// Two versions of the netlist are compared, and the schematic is that of one of them: under which
// names it can have the devices that are not in both, or have another name there. `rows`: these
// elements, { element, was, is }, as the engine tells them; `isBefore`: the older version is drawn.
// { names: Map(the name of an element in lower case: those to look for), fresh: a Set of the
// elements that the other version does not have, gone: [[a name there, the one in the schematic]]
// of those that only the other one has }
function versionsOf(plan, rows, isBefore) {
  const isNamed = howFar(chainsOf(rows), (name) => plan.partOf({ name }) !== undefined);
  const names = new Map();
  const fresh = new Set();
  const gone = [];
  for (const row of rows) {
    const is = isNamed.get(row);
    const both = [
      row.is === "gone" ? "" : row.element,
      row.is === "new" ? "" : row.was || row.element,
    ];
    const [own, other] = isBefore ? [both[1], both[0]] : both;
    const there = (
      is === undefined ? [own, other] : is === null ? [own] : [both[is ? 0 : 1]]
    ).filter(Boolean);
    if (own) names.set(low(own), there);
    else if (there.length) gone.push([other, there[0]]);
    if (!other) fresh.add(low(own));
  }
  return { names, fresh, gone };
}

// so many elements get a place: with more than that nobody would see the schematic of the designer
// in it. (`MANY` of media/copied.js is the same)
const MANY = 40;
// (the symbols of these are much the same, whatever the model)
const LIKE = /^([np]mos|npn|pnp|resistor|capacitor|inductor|diode)$/;
// The nets on each pin of a symbol, [[net, …], …]. Where no name and no order tells which pin it
// is, those that are left are taken as they come
function netsAt({ pins, rules }, element, plan) {
  const all = pins.map(() => []);
  const places = pins.flatMap(([name], k) => spread(name).map((one, j) => ({ name: one, k, j })));
  const here = plan.pinsOf(
    element,
    places,
    (rules[1] || []).filter(Boolean).map((one) => String(one.word ?? one)),
  );
  const left = places.filter((one) => !here.includes(one));
  const isSure = left.length === here.filter((one) => !one).length;
  element.pins.forEach(([, net], n) => {
    const one = here[n] || (isSure ? left.shift() : undefined);
    if (one) all[one.k][one.j] = net;
  });
  return all;
}
// A symbol of this program, as `Schematic.symbolsOf` gives it, in units of the database. Its body
// has its own name for the net there
function symbolFrom({ kind, pins, hit, width, height }, unit) {
  const k = unit / 160;
  const boxOf = (x0, y0, x1, y1) => [
    [x0 * k, 0 - y1 * k],
    [x1 * k, 0 - y0 * k],
  ];
  const places = new Set();
  const [xs, ys] = [1, 2].map((n) => pins.map((pin) => pin[n]));
  const [x0, y0, x1, y1] = [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)];
  const thin = [x0 === x1 ? 6 : 0, y0 === y1 ? 6 : 0]; // (of two ends the body is between them)
  const own = pins.filter(([name, x, y]) => {
    const key = `${x} ${y}`;
    const isNew = !places.has(key) && !(kind === "mosfet" && name === "b");
    places.add(key);
    return isNew;
  });
  return {
    box: boxOf(hit.x, hit.y, hit.x + hit.width, hit.y + hit.height),
    body:
      kind === "block"
        ? boxOf(0, 0, width, height)
        : boxOf(x0 - thin[0], y0 - thin[1], x1 + thin[0], y1 + thin[1]),
    pins: own.map(([, x, y]) => ["", boxOf(x - 2, y - 2, x + 2, y + 2)]),
    nets: own.map(([, , , net]) => net),
  };
}

// What only the netlist has: each of these elements beside the device that it is connected with the
// most, and at each of its pins a short wire with the name of the net, as when Virtuoso gets it
// (update.js). It has the symbol of a device there that is made alike, or of one of its kind;
// without one it looks as in the other drawings of this program. `looks`: the symbols; another
// model adds one. [{ element, label, at, symbol: the number of it, or own, twin: the pair whose
// symbol it has, nets: of each pin, wires: [[wire, net]], open: [{ at, net, isLeft }], the pins
// that got none }]
function addedTo(plan, { pairs, is, names, level, unit, looks, symbolOf, busOf }) {
  const { sheet } = plan;
  const wanted = new Set(names);
  const known = pairs.filter(({ part }) => symbolOf(part) !== undefined);
  const there = known.map(({ element }) => element);
  const words = pairs.map(({ name, part }) => [name, part.name]);
  const others = new Map();
  const wordOf = (net) => {
    const own = is.get(net);
    return own !== undefined && !isMade(own) ? own : net;
  }; // (as the schematic calls it)
  const all = level.elements
    .filter(({ name }) => wanted.has(name))
    .map((element) => {
      const kind = Schematic.kindOf(element);
      const twin =
        alike(element, there) ||
        (LIKE.test(kind)
          ? there.find(
              (one) => Schematic.kindOf(one) === kind && one.pins.length === element.pins.length,
            )
          : undefined);
      return { element, twin: twin && known[there.indexOf(twin)] };
    });
  const own = new Map(
    Schematic.symbolsOf(
      level,
      all.filter(({ twin }) => !twin).map(({ element }) => element.name),
    ).map(([name, ...how]) => [name, how]),
  );
  plan.steady = [...pairs];
  return all.map(({ element, twin }) => {
    const [p, buses] = own.get(element.name) || [];
    const label = nameFor(element.name, words);
    const made = element.model || element.cell;
    const number = twin && symbolOf(twin.part);
    const key = `${number} ${made}`;
    let symbol = number;
    if (twin && made && low(made) !== low(twin.element.model || twin.element.cell)) {
      // (its texts have the name of the cell)
      if (!others.has(key)) {
        const look = { ...looks[number], cell: made };
        others.set(key, looks.push({ ...look, texts: textsOf(look) }) - 1);
      }
      symbol = others.get(key);
    }
    const { nets, ...look } = twin
      ? { ...looks[number], nets: netsAt(looks[number], element, plan).map((all) => busOf(all)) }
      : symbolFrom(p, unit);
    const wires = [];
    const open = [];
    for (const [name, all] of buses || []) busOf(all, name);
    const part = sheet.put(
      label,
      { ...look, pins: look.pins.map(([, ...boxes], k) => [String(k), undefined, ...boxes]) },
      nets,
      plan.neighbour(element),
    );
    part.pins.forEach((pin, k) => {
      const net = nets[k];
      const [[x0, y0], [x1, y1]] = pin.boxes[0];
      const at = [(x0 + x1) / 2, (y0 + y1) / 2];
      if (net === null) return;
      try {
        wires.push([sheet.stub(pin, wordOf(net)), net]);
      } catch (e) {
        if (!(e instanceof Refusal)) throw e;
        open.push({ at, net, isLeft: 2 * at[0] < part.body[0][0] + part.body[1][0] });
      }
    });
    plan.steady.push({ element, part });
    return { element, label, at: part.at, symbol, own: p, twin, nets, wires, open };
  });
}

// ----------------------------------------------------------------------- the whole

// `copy`: one of copies.js. `level`: the answer of the engine to `children`, with all of its
// elements. `rows` and `isBefore`, when it is compared with another version: as in `versionsOf`.
// { lib, cell, view, seen, saved, isEdited, isCurrent, unit,
//   symbols: [{ cell, box, body, pins: [[name, ...boxes]], shapes, texts: as `textIn` gives them
//     }],
//   parts: [{ is, name, elements, label: its name in the schematic, symbol: the number of it, at,
//     orient, nets: one for each pin, values: its texts for those of the symbol that are "value"
//     }], `is`: "part", which is in the netlist as `elements`; "supply", which names a net; "mark",
//     another one that is only drawn; "apart", a device that the netlist does not have, `gone`: its
//     names in the other version, if that has it. One without a symbol has `box`. `isAdded`: the
//     schematic does not have it, so its place is not from the designer, and it can have `own` in
//     place of a symbol: how this program draws it
//   wires: [[points, net, isWide, isAdded]], dots: [[box, net]], labels: [[text, at, justify,
//     orient, height, net]], ports: [{ name, net, figures: [[symbol, at, orient]], boxes }],
//   notes: [shape, net]: what else is drawn, and the net of the pin whose name it is, buses: {
//     name: [nets] },
//   open: [{ at, net, isLeft }]: the pins of what was added that have no wire with a name,
//   differences: { missing: [names of elements], extra: [names in the schematic], wrong: [{ part:
//     its number, at: the number of the pin, name, pin, net, here }], values: [{ name, field, here,
//     now }] } }
function drawnFrom(copy, level, { rows = [], isBefore = false } = {}) {
  const { symbols, devices, ports, dots, notes, unit } = copy.content;
  const plan = new Plan({ cell: { rows: [] }, level, look: lookOf(copy.content) });
  const { sheet } = plan;
  const { names: found, fresh, gone } = versionsOf(plan, rows, isBefore);
  const { pairs, missing, is, taken, wrong } = plan.match(found);

  // ---- the nets
  const { netOf } = namesIn({
    elements: level.elements,
    ports: level.ports.map(([name]) => [name, name]),
  });
  const known = new Map();
  const names = new Map();
  const buses = {};
  // (where no device tells which one it is, its name does)
  const oneOf = (net) => {
    const named = taken.get(net) ?? (isMade(net) ? undefined : netOf(net));
    return named !== undefined && (is.get(named) ?? net) === net ? named : undefined;
  };
  const single = (net) => {
    if (!known.has(net)) known.set(net, oneOf(net));
    return known.get(net);
  };
  const netFor = (net) => {
    if (net === null || net === undefined) return null;
    if (!names.has(net)) {
      const bits = [
        ...new Set(
          spread(net)
            .map(single)
            .filter((one) => one !== undefined),
        ),
      ];
      if (bits.length > 1) buses[net] = bits;
      names.set(net, bits.length > 1 ? net : (bits[0] ?? null));
    }
    return names.get(net);
  };
  // (a wire that was drawn after the last check has none: what it touches can tell it)
  const touched = (wire) => {
    const { wires: all, pins } = sheet.read().of.get(wire);
    return [...pins, ...all].map(({ net }) => net).find((net) => net !== null && net !== undefined);
  };
  const netOn = (wire) => netFor(wire.net ?? touched(wire));
  const wires = sheet.wires.map((wire) => [wire, netOn(wire)]);
  const nets = new Map(wires);
  const corners = new Map(
    wires.flatMap(([wire, net]) => wire.points.map(([x, y]) => [`${x} ${y}`, net])),
  );

  // ---- the devices
  const own = Object.keys(level.defaults || {}).map(low);
  const values = [];
  const members = new Map();
  const numbers = new Map(sheet.parts.map((part, k) => [part, k]));
  const away = new Map();
  for (const pair of pairs) {
    if (members.has(pair.part)) members.get(pair.part).push(pair);
    else members.set(pair.part, [pair]);
  }
  for (const [name, there] of gone) {
    const part = plan.partOf({ name: there });
    if (part && !members.has(part)) away.set(part, [...(away.get(part) || []), name]);
  }
  const looks = symbols.map((symbol) => ({ ...symbol, texts: textsOf(symbol) }));
  const valuesFor = (element, rules) => {
    const words = (rules[0] || [])
      .filter((one) => one !== null)
      .map((one) => String(one.word ?? one));
    return new Values(
      element,
      words.flatMap((one, k) =>
        k % 2
          ? [
              [words[k - 1], one],
              [one, words[k - 1]],
            ]
          : [],
      ),
      own,
    );
  };
  // The values of a device by the names of its fields, as its texts show them. `twin`: the element
  // whose device it is, if it only looks like that
  function shown(name, { values: held, symbol }, element, twin) {
    const { rules } = symbols[symbol];
    const given = new Map(held);
    const valueOf = (field, usual) => String(given.get(field) ?? usual ?? "");
    if (!element) return { name, value: valueOf };
    const its = valuesFor(element, rules);
    const like = twin && valuesFor(twin, rules);
    return {
      name,
      value(field, usual) {
        const here = valueOf(field, usual);
        const now = like
          ? its.like(like, field, here)
          : here === ""
            ? undefined
            : its.other(field, here);
        if (now !== undefined && !like) values.push({ name: element.name, field, here, now });
        return now ?? here;
      },
    };
  }
  const saidBy = ({ texts }, said) =>
    texts.filter((one) => one.is === "value").map((one) => one.of(said));
  const words = pairs.map(({ name, part }) => [name, part.name]);
  const parts = devices.map((device, k) => {
    const { symbol, lost, at, orient, count, action } = device;
    const part = sheet.parts[k];
    const own = (members.get(part) || []).sort(
      (a, b) => plan.numberOf(part, a.name) - plan.numberOf(part, b.name),
    );
    const all = own.map(({ element }) => element);
    const isRenamed = own.length === 1 && low(own[0].name) !== low(all[0].name);
    // (the other version has the name of the schematic)
    const name = isRenamed ? nameFor(all[0].name, words) : device.name;
    const about = { label: name, at, orient, nets: part.pins.map(({ net }) => netFor(net)) };
    const kind = all.length
      ? "part"
      : part.pins.length > 1 || lost
        ? "apart"
        : part.pins.some((pin) => isGlobal(pin.name) || isGlobal(pin.net || ""))
          ? "supply"
          : "mark";
    Object.assign(about, {
      is: kind,
      ...(all.length && { name: all[0].name, elements: all.map((one) => one.name), count }),
      ...(kind === "apart" && action === "ignore" && { isIgnored: true }),
      ...(away.has(part) && { gone: away.get(part) }),
    });
    return lost
      ? { ...about, cell: lost.cell, box: lost.box || [at, at] }
      : { ...about, symbol, values: saidBy(looks[symbol], shown(name, device, all[0])) };
  });

  // ---- what only the netlist has. (First what the other version does not have: one wants to see
  // that)
  const isFresh = (name) => Number(fresh.has(low(name)));
  const busOf = (all, name) => {
    const bits = all.filter((net) => net !== undefined);
    const some = [...new Set(bits)];
    if (some.length < 2) return some[0] ?? null;
    name ||= Schematic.vector(bits) || bits.join();
    buses[name] = some;
    return name;
  };
  const added = missing.length
    ? addedTo(plan, {
        pairs,
        is,
        level,
        unit,
        looks,
        busOf,
        names: [...missing].sort((a, b) => isFresh(b) - isFresh(a)).slice(0, MANY),
        symbolOf: (part) => devices[numbers.get(part)].symbol,
      })
    : [];
  const isNew = new Set(added.flatMap((one) => one.wires.map(([wire]) => wire)));
  const open = [];
  for (const { element, label, at, symbol, own, twin, nets: on, wires: all, open: bare } of added) {
    for (const [wire, net] of all) nets.set(wire, net);
    open.push(...bare);
    parts.push({
      is: "part",
      isAdded: true,
      name: element.name,
      elements: [element.name],
      label,
      at,
      orient: "R0",
      nets: on,
      ...(twin
        ? {
            symbol,
            values: saidBy(
              looks[symbol],
              shown(label, devices[numbers.get(twin.part)], element, twin.element),
            ),
          }
        : { own }),
    });
  }

  // ---- what is beside them
  const dotNet = ([[x1, y1], [x2, y2]]) => corners.get(`${(x1 + x2) / 2} ${(y1 + y2) / 2}`) ?? null;
  const entries = ports.map(({ name, net, figures, boxes }) => ({
    name,
    net: netFor(net ?? name),
    figures,
    boxes,
  }));
  // (the name of a pin is a text beside it)
  const pinOf = ([layer, , type, text]) =>
    (layer === "pin" && /^(label|textDisplay)$/.test(type)
      ? (entries.find(({ name }) => name === text) || {}).net
      : undefined) ?? null;
  const differences = {
    missing,
    extra: parts.filter((one) => one.is === "apart" && !one.isIgnored).map(({ label }) => label),
    values,
    wrong: wrong.map(({ pair: { element, part, here }, k }) => ({
      part: numbers.get(part),
      at: part.pins.indexOf(here[k].pin),
      name: element.name,
      pin: element.pins[k][0],
      net: element.pins[k][1],
      here: netFor(here[k].net) ?? here[k].net,
    })),
  };
  return {
    lib: copy.lib,
    cell: copy.cell,
    view: copy.view,
    seen: copy.seen,
    saved: copy.saved,
    isEdited: !!copy.edited,
    isCurrent: !!copy.current,
    unit,
    symbols: looks.map(({ cell, box, body, pins, shapes, texts }) => ({
      cell,
      box,
      body,
      pins,
      shapes: shapes.filter(([, , type]) => !/^(label|textDisplay)$/.test(type)),
      texts: texts.map(({ of, ...text }) => text),
    })),
    parts,
    wires: sheet.wires.map((wire) => {
      const net = nets.get(wire);
      return isNew.has(wire)
        ? [wire.points, net, net in buses, true]
        : [wire.points, net, wire.isWide];
    }),
    dots: dots.map((box) => [box, dotNet(box)]),
    labels: sheet.labels.map(({ text, at, justify, orient, height, wire }) => [
      text,
      at,
      justify,
      orient,
      height,
      wire ? nets.get(wire) : netFor(text),
    ]),
    ports: entries,
    notes: notes.map((shape) => [shape, pinOf(shape)]),
    buses,
    open,
    differences,
  };
}

module.exports = { drawnFrom, textIn, Values };
