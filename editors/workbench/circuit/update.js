// What has to be done in a schematic, so that it has the changes of the netlist that was written
// from it. Three things are compared: the netlist as Virtuoso wrote it, the netlist as it is now
// (the engine has compared these two, src/view/changes.h), and the schematic as it is now (CwbRead
// of virtuoso.il). So of each change one of these is true, and the designer sees which:
//   "do"     the schematic has what the old netlist had: it can be changed
//   "is"     it has what the netlist has now
//   "other"  it has something else (`here`): somebody has changed it there, and that is not written
//            over, unless the designer wants it
//   "hand"   it has to be done in Virtuoso itself, and `why`
const Words = require("./media/words");
const { Form, pair, isOne, isSame, waveOf } = require("./form");
const { Sheet, Refusal } = require("./wires");
const {
  low,
  plain,
  spread,
  isMade,
  isName,
  isNet,
  Names,
  cut,
  nameFor,
  chainsOf,
  howFar,
  netsOf,
} = require("./names");

// ----------------------------------------------------------------------- devices

// What a device is made of: devices with the same are drawn alike
const madeOf = (one) => low(one.model || one.cell || `${one.kind} ${one.wave || ""}`).trim();
const alike = (one, all) =>
  all.find((other) => other.kind === one.kind && madeOf(other) === madeOf(one)) ||
  (!one.model && !one.cell && !one.wave
    ? all.find((other) => other.kind === one.kind && !other.wave)
    : undefined);
// The symbols that all have, for a device without a model when the schematic has none like it
const ANALOG = {
  capacitor: "cap",
  resistor: "res",
  inductor: "ind",
  vsource: "vdc",
  isource: "idc",
  "vsource pulse": "vpulse",
  "vsource sin": "vsin",
  "vsource pwl": "vpwl",
  "vsource exp": "vexp",
  "isource pulse": "ipulse",
  "isource sin": "isin",
  "isource pwl": "ipwl",
  "isource exp": "iexp",
};
// The values of a new device as its line has them, also formulas: [[name, value, the usual names of
// its field]]. Those of a waveform each have a field. When the form cannot hold it, or not all
// points of it, it stays as a whole, and last comes why
const valuesOf = ({ given }, form) =>
  Object.entries(given).flatMap(([name, value]) => {
    if (name !== "waveform") {
      return isOne(name, value) && !form.places(name).length ? [] : [[name, value]];
    }
    const { kind, values } = waveOf(value);
    const isWhole =
      values &&
      (kind !== "pwl" || values.every(([word, usual]) => form.places(word, usual).length));
    return isWhole
      ? values.filter(([, , one]) => one !== "").map(([word, usual, one]) => [word, one, usual])
      : [[name, value, undefined, "its form cannot hold this waveform"]];
  });
const only = (all) => (all.length === 1 ? all[0] : undefined);
// The things by their names; undefined for a name that several have. (A cell can have thousands of
// pins)
function single(all, nameOf) {
  const found = new Map();
  for (const one of all) {
    const name = nameOf(one);
    found.set(name, found.has(name) ? undefined : one);
  }
  return found;
}
// The pins of a transistor, whatever its symbol calls them
const PINS = { d: /^d(rain)?$/i, g: /^g(ate)?$/i, s: /^s(ource)?$/i, b: /^(b|bulk|body|sub)$/i };
// Drain and source, or the ends of a resistor, can change places, and it is the same circuit (for
// the engine, too): the place of the other end for that of one. (An X line can be a `device` of a
// PDK)
function otherEnd({ kind: line, device: kind = line, pins }, k) {
  const ends =
    pins.length === 4 && /^([np]mos|mosfet)$/.test(kind)
      ? [0, 2]
      : pins.length === 2 && /^(resistor|capacitor)$/.test(kind)
        ? [0, 1]
        : [];
  return ends.includes(k) ? ends[0] + ends[1] - k : undefined;
}

// ----------------------------------------------------------------------- the plan

// `cell`: one of the cells in the answer of the engine to `since`. `level`: its answer to
// `children` for it. `look`: the schematic. `origins`: the { lib, cell, view } of the cells of the
// netlist, by their names. `symbols`: what CwbSymbols has told, by "lib/name/view"; what is missing
// there is in `wanted`, and then the plan is made once more. `skip`: the elements whose changes are
// left out. `over`: those whose changes go in although somebody has changed the same in the
// schematic.
// { rows: [{ row, part: its name in the schematic, items: [{ what, name, was, now, state, why,
// here, note, isFree: it can be written over }] }], steps, shown: the devices to look at after it,
// wanted: { "lib/name/view": [lib, name, view] } }
class Plan {
  constructor({ cell, level, look, origins = {}, symbols = {}, skip = [], over = [] }) {
    Object.assign(this, {
      cell,
      level,
      symbols,
      wanted: new Map(),
      over: new Set(over.map(low)),
      sheet: new Sheet(look),
      values: [],
      fills: [],
      names: [],
      shown: new Set(),
      made: new Map(),
      numbers: new Map(),
      ...netsOf(cell, level),
    });
    this.forms = new Map((look.forms || []).map(([name, form]) => [name, new Form(form)]));
    // (an entry like progn(bn), for a bulk that is no pin, is a list)
    this.orders = new Map(
      (look.orders || []).map(([lib, name, order]) => [
        `${lib}/${name}`,
        (order || [])
          .filter(Boolean)
          .flatMap((one) => (Array.isArray(one) ? [""] : spread(one.word || one))),
      ]),
    );
    this.found = new Map(
      (look.found || []).map(([word, hits]) => [low(word), (hits || []).map(([name]) => name)]),
    );
    this.origins = new Map(Object.entries(origins).map(([name, one]) => [low(name), one]));
    this.own = Object.keys(level.defaults || {}).map(low); // the parameters of the cell
    this.members = new Names(
      this.sheet.parts.flatMap((part) => spread(part.name).map((name) => [name, part])),
    );
    this.nets = new Names(
      [...new Set(this.sheet.pins().flatMap(({ net }) => (net ? spread(net) : [])))].map((net) => [
        net,
        net,
      ]),
    );
    this.elements = new Map(level.elements.map((one) => [low(one.name), one]));
    const changed = new Set(cell.rows.map(({ element }) => low(element)));
    this.steady = level.elements
      .filter(({ name }) => !changed.has(low(name)))
      .map((element) => ({ element, part: this.partOf(element) }))
      .filter(({ part }) => part); // (devices without a change)
    // devices that go make room, one gives its name away before another one gets it, and new ones
    // come last
    const order = { gone: 0, renamed: 1, changed: 1, new: 2 };
    const rows = new Map(cell.rows.map((row) => [row, { row, items: [], part: undefined }]));
    const chains = chainsOf(cell.rows);
    const turns = new Map(chains.flatMap((chain) => chain.rows.map((row, k) => [row, k])));
    this.rows = [...rows.values()];
    this.isNamed = howFar(
      chains,
      (name) => this.hits(name).length > 0 || this.partOf({ name }) !== undefined,
    );
    for (const chain of chains) {
      if (this.isNamed.get(chain.rows[0]) === null) {
        // (then the nets tell it, when they fit one of both only)
        const both = chain.rows.filter(({ was }) => was);
        const [isOld, isNew] = [
          both.every((row) => this.isAt(row, row.was)),
          both.every((row) => this.isAt(row, row.element)),
        ];
        if (isOld !== isNew) for (const row of chain.rows) this.isNamed.set(row, isNew);
      }
    }
    const left = new Set(skip.map(low));
    const turn = (row) => turns.get(row) || 0;
    this.todo = [...cell.rows]
      .filter(({ element }) => !left.has(low(element)))
      .sort((a, b) => order[a.is] - order[b.is] || turn(b) - turn(a));
    // (all of them before the first one is changed on paper)
    this.devices = new Map(this.todo.map((row) => [row, this.deviceOf(row)]));
    for (const row of this.todo) this.look(row, rows.get(row));
  }
  // (first by the names that the devices have. A name is free when its device is dropped or has
  // another one)
  get steps() {
    const isDrop = ([kind]) => kind === "drop";
    const { steps } = this.sheet;
    return [
      ...this.values,
      ...steps.filter(isDrop),
      ...this.names,
      ...steps.filter((step) => !isDrop(step)),
      ...this.fills,
    ];
  }
  isTaken(name) {
    return (
      this.names.some(([, , now]) => now === name) ||
      (this.sheet.part(name) !== undefined && !this.names.some(([, was]) => was === name))
    );
  }

  // An item, or the reason why it is to be done by hand. `left`: values that have to be set by hand
  // all the same, [[name, value, why]]
  add(to, item, run) {
    try {
      const { left = [], ...is } = run();
      to.items.push(
        { ...item, ...is },
        ...left.map(([name, now, why]) => ({
          what: "value",
          name,
          was: "",
          now,
          state: "hand",
          why,
        })),
      );
    } catch (e) {
      if (!(e instanceof Refusal)) throw e;
      to.items.push({ ...item, state: "hand", why: e.message });
    }
  }
  // Somebody has changed it in the schematic: it has `here`. `check` throws a Refusal when that
  // cannot be written over from here, and `act` does it, if the designer wants that
  other(here, check, act) {
    try {
      check();
    } catch (e) {
      if (!(e instanceof Refusal)) throw e;
      return { state: "other", here };
    }
    return this.isOver ? { state: "do", ...act() } : { state: "other", here, isFree: true };
  }
  symbol(lib, name, view) {
    const key = `${lib}/${name}/${view}`;
    if (!(key in this.symbols)) this.wanted.set(key, [lib, name, view]);
    return this.symbols[key];
  }

  // The names under which the schematic can have the device of a row: the one that it has now, and
  // the one that it had
  namesOf(row) {
    const isNamed = this.isNamed.get(row);
    const all = [
      row.is === "gone" ? "" : row.element,
      row.is === "new" ? "" : row.was || row.element,
    ];
    return (isNamed === undefined ? all : isNamed === null ? [] : [all[isNamed ? 0 : 1]]).filter(
      Boolean,
    );
  }
  // The device of the schematic for a row, `part`, and all that Virtuoso has found for its name
  deviceOf(row) {
    const names = this.namesOf(row);
    const hits = names.length ? this.hits(names[0]) : [];
    const element = row.is === "gone" ? undefined : this.elements.get(low(row.element));
    return {
      hits,
      part:
        hits.length === 1
          ? this.sheet.part(hits[0])
          : hits.length
            ? undefined
            : names.map((name) => this.partOf({ ...element, name })).find(Boolean),
    };
  }
  // The devices that Virtuoso has found for a name of the netlist
  hits(name) {
    return (this.found.get(low(name)) || []).filter((one) => !this.sheet.part(one)?.isIgnored);
  }
  // The device of the schematic for one of the netlist. (XM0 and M0 can both be xm0: then it is the
  // one made of the same)
  partOf({ name, model, cell }) {
    const all = [...new Set([...this.members.of(name), ...this.members.of(cut(name))])].filter(
      (part) => !part.isIgnored,
    );
    return all.find((part) => low(part.cell) === low(model || cell)) || all[0];
  }
  // Which one of I1<0:1> has this name in the netlist
  numberOf(part, name) {
    if (part.count === 1) return 0;
    if (!this.numbers.has(part)) {
      this.numbers.set(
        part,
        new Map(
          spread(part.name)
            .map((one, k) => [plain(one), k])
            .reverse(),
        ),
      );
    }
    const all = this.numbers.get(part);
    return all.get(plain(name)) ?? all.get(plain(cut(name))) ?? 0;
  }
  // The single pins of a device with their nets. q<0:1> on a,b is q<0> on a and q<1> on b. `name`:
  // which one of I1<0:1> it is
  bits(part, name) {
    const which = this.numberOf(part, name);
    return part.pins.flatMap((pin) => {
      const names = spread(pin.name);
      const nets = pin.net === null ? [null] : spread(pin.net);
      return names.map((one, k) => ({
        name: one,
        pin,
        net: nets[(which * names.length + k) % nets.length],
      }));
    });
  }
  // The pins in the schematic for those of an element, of these `bits`: by the name, by the usual
  // names of a transistor, or by the order in which they are written. One that has the name of a
  // pin is no other one, and the order of a cell can be from a time when it had more pins or less
  pinsOf({ cell, pins }, bits, order = []) {
    const byName = single(bits, (one) => plain(one.name));
    const named = pins.map(([name]) => byName.get(plain(name)));
    const taken = new Set(named);
    const free = bits.filter((one) => !taken.has(one));
    const isOld = cell && order.length !== pins.length;
    const byWord = single(free, (one) => one.name);
    return pins.map(
      ([name], k) =>
        named[k] ||
        (PINS[name] && only(free.filter((one) => PINS[name].test(one.name)))) ||
        (isOld ? undefined : byWord.get(order[k])),
    );
  }
  orderOf(part) {
    return this.orders.get(`${part.lib}/${part.cell}`);
  }
  // The nets of the schematic on which each pin of a changed element can be: as the netlist has it
  // now, and as it had it before
  netsFor({ pins = [] }, element) {
    const known = (find) => {
      try {
        return find();
      } catch (e) {
        if (!(e instanceof Refusal)) throw e;
      }
    };
    return element.pins.map(([pin, net]) => [
      known(() => this.net(net)),
      ...pins.filter(([one]) => one === pin).map(([, was]) => known(() => this.oldNet(was))),
    ]);
  }
  // Is the device with this name on the nets that the netlist has for a changed element, or had?
  isAt(row, name) {
    const element = this.elements.get(low(row.element));
    const part = this.partOf({ ...element, name });
    if (!part) return false;
    const here = this.pinsOf(element, this.bits(part, name), this.orderOf(part));
    const nets = this.netsFor(row, element);
    return [(k) => k, (k) => otherEnd(element, k) ?? k].some((place) =>
      nets.every((all, k) => !here[place(k)] || all.includes(here[place(k)].net)),
    );
  }

  // The net of the schematic for a net of the netlist as it is now. `isNew`: it may be one that is
  // not there yet
  net(net, isNew) {
    const was = this.before.get(low(net)) || net;
    const name = was === "0" ? "gnd!" : was;
    const there = this.made.get(net) || this.find(was, net);
    if (there || !isNew) return there;
    if (!isNet(name)) throw new Refusal(`${name} cannot be the name of a net in Virtuoso`);
    if (this.nets.of(name).length) throw new Refusal(`the schematic has another ${name}`);
    this.made.set(net, name);
    return name;
  }
  // The same by the name that it had when Virtuoso wrote the netlist
  oldNet(net) {
    return this.find(net, this.after.get(low(net)) ?? net);
  }
  // By its name then, which the schematic has, and by the one that it has now ("": it is gone):
  // somebody can have given it that one there, too. A name that Virtuoso has made (net12), or that
  // was made here for a new net, can be another net after the schematic was changed: the devices
  // without a change tell which one it is, and on a new net are none
  find(was, now) {
    const isNew = this.fresh.has(low(now));
    const isGiven = (name) => !isMade(name) && !(isNew && was !== now);
    const named = (net) => (net ? this.nets.of(net === "0" ? "gnd!" : net) : []);
    const same = named(was).length || this.after.has(low(now)) ? named(was) : named(now);
    const seen = this.steady
      .filter(({ element }) => element.pins.some(([, one]) => one === now))
      .map(({ element, part }) => new Set(this.bits(part, element.name).map((one) => one.net)));
    if (same.length > 1) {
      throw new Refusal(`${same.join(" and ")} are both ${now || was} in the netlist`);
    }
    if (
      same.length &&
      (isGiven(same[0]) ||
        (seen.length ? seen.every((all) => all.has(same[0])) : !this.hasOther(same[0], isNew)))
    ) {
      return same[0];
    }
    const all = seen.length
      ? [...seen[0]].filter((one) => one && isMade(one) && seen.every((nets) => nets.has(one)))
      : [];
    if (all.length === 1) return all[0];
    if (seen.length || (same.length && !isNew)) {
      throw new Refusal(`it is not clear which net of the schematic is ${now || was}`);
    }
    return undefined;
  }
  // (new nets that get another name than in the netlist)
  noteOn(nets) {
    return nets
      .filter((net) => this.fresh.has(low(net)) && this.before.has(low(net)))
      .map((net) => `The schematic has another ${net}, so this one is ${this.net(net)} there`)[0];
  }
  // Is a device on this net of the schematic that has no change? `orUnknown`: or one that the
  // netlist does not have
  hasOther(net, orUnknown) {
    const own = new Set(
      (orUnknown ? this.cell.rows.flatMap(({ element, was = element }) => [element, was]) : []).map(
        (name) => this.partOf({ name }),
      ),
    );
    const still = new Set(this.steady.map(({ part }) => part));
    return this.sheet.parts.some(
      (part) =>
        (orUnknown ? !own.has(part) : still.has(part)) &&
        part.pins.some((pin) => pin.net && spread(pin.net).includes(net)),
    );
  }

  look(row, to) {
    const { part, hits } = this.devices.get(row);
    const element = this.elements.get(low(row.element));
    const many = `${hits.length} devices of the schematic have this name`;
    to.part = part && part.name;
    const whole = {
      what: /^(new|gone)$/.test(row.is) ? row.is : "device",
      name: row.element,
      was: row.is === "gone" ? row.about : "",
      now: row.is === "new" ? row.about : "",
    };
    if (this.isNamed.get(row) === null) {
      return this.add(to, whole, () => {
        throw new Refusal(
          "its name goes from one device to another, and the schematic does not tell which one has it",
        );
      });
    }
    // it can stand for several devices of the netlist: a step for it is right when all of them are
    // changed alike. The first one does it
    const twins =
      part && part.count > 1
        ? this.todo.filter((one) => this.devices.get(one).part === part)
        : [row];
    const way = ({ is, was, of, values, pins }) =>
      was ? NaN : JSON.stringify([is, of, values, pins]);
    this.isAll =
      twins.length === ((part && part.count) || 1) &&
      (twins.length === 1 || twins.every((one) => way(one) === way(row)));
    this.isOver = twins.some((one) => this.over.has(low(one.element)));
    const [first] =
      this.isAll && row.is !== "new"
        ? this.rows.filter((one) => one !== to && one.items.length && twins.includes(one.row))
        : [];
    if (first) {
      return void to.items.push(
        ...first.items.map((one) => (one.what === whole.what ? { ...one, ...whole } : one)),
      );
    }
    if (row.is === "new") {
      return this.add(to, whole, () =>
        part
          ? this.same(row, element, part)
          : hits.length
            ? { state: "other", here: many }
            : this.create(row, element),
      );
    }
    if (row.is === "gone") {
      return this.add(to, whole, () => {
        if (hits.length > 1) throw new Refusal(many);
        if (!part) return { state: "is" };
        this.whole(part);
        this.sheet.remove(part);
        return { state: "do" };
      });
    }
    if (!part) {
      return this.add(to, whole, () => {
        throw new Refusal(hits.length ? many : "the schematic has no such device");
      });
    }
    const before = this.steps.length;
    const form = this.forms.get(part.name) || new Form();
    if (row.of) {
      this.add(to, { what: "model", name: "", was: row.of[0], now: row.of[1] }, () =>
        this.model(row, part, form),
      );
    }
    if (row.values) this.change(row, element, to, part, form);
    for (const [name, was, now, isNow] of row.pins || []) {
      this.add(to, { what: "pin", name, was, now, isNow }, () =>
        this.move(row, element, part, [name, was, now]),
      );
    }
    if (this.steps.length > before) this.shown.add(part.name);
    if (row.was) {
      this.add(to, { what: "name", name: "", was: row.was, now: row.element }, () =>
        this.rename(row, part),
      );
    }
  }
  // Asked before each step for a device: a part of I1<0:3> cannot be changed alone
  whole(part) {
    if (!this.isAll) throw new Refusal(`${part.name} stands for ${part.count} devices`);
  }

  change(row, element, to, part, form) {
    const has = (name) => {
      const [, was, now] = row.values.find(([one]) => low(one) === name) || [];
      const is = { ...element.params, ...element.given }[name];
      return [was ?? is, now ?? is].map((one) => Words.number(one) || 1);
    };
    const fingers = [has("nf"), has("ng")].find((all) => all.some((n) => n > 1));
    const pairs = [];
    const { own } = this;
    const set = (name, was, now, usual, words) =>
      this.add(to, { what: "value", name, was, now, words }, () => {
        const {
          place,
          to: value,
          ...item
        } = form.change(usual ? usual[0] : name, was, now, { own, fingers, usual });
        const check = () => this.whole(part);
        const act = () => void pairs.push(pair(place, value));
        if (place && item.state === "other") return this.other(item.here, check, act);
        if (place) {
          check();
          act();
        }
        return item;
      });
    for (const [name, was, now] of row.values) {
      if (name === "waveform") {
        const [old, fresh] = [waveOf(was), waveOf(now)];
        if (old.kind === fresh.kind && old.values && fresh.values) {
          fresh.values.forEach(([word, fields, value], k) => {
            const [, , before] = old.values.find(([one]) => one === word) || [0, 0, ""];
            if (!isSame(before, value)) {
              set(
                word,
                before,
                value,
                fields,
                word === "points"
                  ? ["Points", before, value]
                  : Words.waveChange(
                      row.kind,
                      fresh.kind,
                      k - (fresh.kind === "pwl" ? 1 : 0),
                      before,
                      value,
                    ),
              );
            }
          });
        } else {
          this.add(to, { what: "value", name, was, now }, () => {
            throw new Refusal("it is another kind of source");
          });
        }
      } else if (/^(controls|inductors|form|values)$/.test(name)) {
        this.add(to, { what: "value", name, was, now }, () => {
          throw new Refusal("this is not a field of its form");
        });
      } else set(name, was, now);
    }
    if (pairs.length) this.values.push(["value", part.name, pairs]);
  }

  // Another model or cell: the device gets another symbol, or its form has a field for it
  model(row, part, form) {
    const [was, now] = row.of.map(low);
    const like = this.steady.find(({ element }) => low(element.model || element.cell) === now);
    const [old, fresh] = [this.origins.get(was), this.origins.get(now) || (like && like.part)];
    const [field] = form.params.filter(
      ({ value }) => typeof value === "string" && [was, now].includes(low(value)),
    );
    const symbol = () => {
      const lib = fresh ? fresh.lib : part.lib;
      const own = this.symbol(part.lib, part.cell, part.view);
      const other = this.symbol(lib, fresh ? fresh.cell : row.of[1], part.view);
      const places = ({ pins }) =>
        pins
          .map(([name, , ...boxes]) => `${name} ${JSON.stringify(boxes)}`)
          .sort()
          .join();
      if (!other || !own) throw new Refusal(`the library ${lib} has no symbol for ${row.of[1]}`);
      if (places(own) !== places(other)) {
        throw new Refusal(`the symbol of ${row.of[1]} has its pins in other places`);
      }
      this.whole(part);
      return ["symbol", part.name, other.lib, other.cell, other.view];
    };
    const value = (one) => {
      if (one.isLocked) throw new Refusal("its form does not let this be changed");
      this.whole(part);
      return ["value", part.name, [pair(one, row.of[1])]];
    };
    if (
      low(part.cell) === low(fresh ? fresh.cell : now) ||
      (field && low(field.value) === now && low(part.cell) !== low(old ? old.cell : was))
    ) {
      return { state: "is" };
    }
    if (low(part.cell) === low(old ? old.cell : was) || field) {
      this.values.push(low(part.cell) === low(old ? old.cell : was) ? symbol() : value(field));
      return { state: "do" };
    }
    // it has a third one: the field of its form for the model says it, or else its symbol
    const said = form.params.find(
      ({ name, value: one, isLocked }) =>
        /^model(_?name)?$/i.test(name) && typeof one === "string" && one && !isLocked,
    );
    const make = () => (said ? value(said) : symbol());
    return this.other(said ? said.value : part.cell, make, () => void this.values.push(make()));
  }

  // A pin on another net. `was` is empty for a new pin of a cell, and `now` for one that is gone:
  // the symbol gets these by hand
  move(row, element, part, [name, was, now]) {
    const { pins } = element;
    const k = pins.findIndex(([one]) => one === name);
    const end = otherEnd(element, k);
    const bits = this.bits(part, element.name);
    const all = this.pinsOf(element, bits, this.orderOf(part));
    const free = bits.filter((one) => !all.includes(one));
    if (!now) {
      if (free.length) throw new Refusal(`the symbol of ${part.cell} still has this pin`);
      return { state: "is" };
    }
    if (!was && !all[k]) throw new Refusal(`the symbol of ${part.cell} has no pin ${name} yet`);
    // (without its name and an order its net tells it, when no other pin that is left can be on
    // that one)
    const [from, to] = [was ? this.oldNet(was) : undefined, this.net(now, true)];
    const nets = this.netsFor(row, element);
    const isElse = (net) => nets.some((some, n) => n !== k && !all[n] && some.includes(net));
    let one =
      all[k] ||
      [from, to]
        .filter((net) => net && !isElse(net))
        .map((net) => only(free.filter((other) => other.net === net)))
        .find(Boolean);
    if (!one) throw new Refusal(`it is not clear which pin of ${part.name} this is`);
    // (the other end has its place there: then it is that one which goes to another net)
    if (
      end !== undefined &&
      one.net !== to &&
      one.net !== from &&
      one.net === this.net(pins[end][1])
    ) {
      one = all[end] || one;
    }
    if (one.net === to) return { state: "is" };
    // (a new pin hangs free until it is connected, and Virtuoso has a net of its own for it)
    const isFree =
      one.net === null ||
      (!was &&
        isMade(one.net) &&
        this.sheet.pins().filter(({ net }) => net === one.net).length === 1);
    const act = () => {
      this.sheet.connect(one.pin, to);
      return { note: this.noteOn([now]) };
    };
    if (one.net !== from && !isFree) {
      return this.other(
        one.net,
        () => {
          this.whole(part);
          this.sheet.probe(act);
        },
        act,
      );
    }
    this.whole(part);
    return { state: "do", ...act() };
  }

  rename(row, part) {
    const word = row.element;
    const name = nameFor(
      word,
      this.steady.map(({ element, part: other }) => [element.name, other.name]),
    );
    if ([plain(word), plain(cut(word))].includes(plain(part.name))) return { state: "is" };
    this.whole(part);
    if (!isName(name)) throw new Refusal(`${name} cannot be the name of a device in Virtuoso`);
    if (this.isTaken(name)) throw new Refusal(`the schematic has another ${name}`);
    this.names.push(["name", part.name, name]);
    this.shown.delete(part.name);
    this.shown.add(name);
    return { state: "do" };
  }

  // A new device: the symbol, the pins and the fields are those of one that is made of the same
  create(row, element) {
    const twin = alike(
      element,
      this.steady.filter(({ part }) => part.count === 1).map((one) => one.element),
    );
    const sample = twin && this.partOf(twin);
    const origin = this.origins.get(low(element.cell));
    if (/[<>]/.test(element.name)) throw new Refusal("it is one of several devices with one name");
    const named = element.model || element.cell;
    const where =
      sample ||
      origin ||
      (named
        ? { lib: "", cell: named }
        : { lib: "analogLib", cell: ANALOG[madeOf(element)] || element.kind });
    const symbol = this.symbol(where.lib, where.cell, sample ? sample.view : "symbol");
    if (!symbol) {
      throw new Refusal(
        named ? `no library has a symbol for ${named} yet` : "no library has a symbol for it",
      );
    }
    if (symbol.pins.some(([pin]) => spread(pin).length > 1)) {
      throw new Refusal("its symbol has pins of buses");
    }
    const name = nameFor(
      element.name,
      this.steady.map((one) => [one.element.name, one.part.name]),
    );
    const own = new Form(symbol.form);
    const form = (sample && this.forms.get(sample.name)) || own;
    const nets = {};
    if (!isName(name)) throw new Refusal(`${name} cannot be the name of a device in Virtuoso`);
    if (this.isTaken(name)) {
      throw new Refusal(
        this.sheet.part(name)?.isIgnored
          ? `the schematic has ${name}, but the netlister is told to ignore it`
          : `the schematic has another ${name}`,
      );
    }
    const pins = symbol.pins.map(([pin]) => ({
      name: pin,
      net: sample ? sample.pins.find((one) => one.name === pin)?.net : undefined,
    }));
    const all = this.pinsOf(element, pins, own.order);
    const free = pins.filter((one) => !all.includes(one));
    element.pins.forEach(([pin, net], k) => {
      const there = twin && twin.pins[k] && this.net(twin.pins[k][1]);
      const one = all[k] || (there && only(free.filter((other) => other.net === there)));
      if (!one && element.cell && all.some(Boolean)) {
        throw new Refusal(`its symbol has no pin ${pin} yet`);
      }
      if (!one || one.name in nets) {
        throw new Refusal(`it is not clear which pin of its symbol is ${Words.pin(row.kind, pin)}`);
      }
      nets[one.name] = this.net(net, true);
    });
    const pairs = [];
    const left = [];
    const old = twin ? { ...twin.params, ...twin.given } : {};
    for (const [key, value, usual, isNot] of valuesOf(row, form)) {
      const { place, to, why } = isNot
        ? { why: isNot }
        : form.put(key, value, { old: usual ? undefined : old[key], usual, own: this.own });
      if (why) left.push([key, value, why]);
      else pairs.push([place.name, to]);
    }
    this.sheet.add(name, symbol, nets, this.neighbour(element));
    if (pairs.length) this.fills.push(["fill", name, pairs]);
    this.shown.add(name);
    return { state: "do", left, note: this.noteOn(element.pins.map(([, net]) => net)) };
  }
  // The device that shares the most nets with it, without ground and supplies
  neighbour(element) {
    const own = new Set(
      element.pins.map(([, net]) => net).filter((net) => net !== "0" && !/!$/.test(net)),
    );
    const all = this.steady
      .map(({ element: one, part }) => [one.pins.filter(([, net]) => own.has(net)).length, part])
      .sort((a, b) => b[0] - a[0]);
    return all.length ? all[0][1] : undefined;
  }
  // A new device of the netlist that the schematic has already: is it the same?
  same(row, element, part) {
    const here = this.pinsOf(element, this.bits(part, element.name), this.orderOf(part));
    const form = this.forms.get(part.name) || new Form();
    const differs = [];
    const left = [];
    const pins = [];
    const pairs = [];
    element.pins.forEach(([pin, net], k) => {
      if (here[k] && here[k].net !== this.net(net)) {
        differs.push(`${pin} on ${here[k].net || "nothing"}`);
        pins.push([here[k].pin, net]);
      }
    });
    for (const [key, value, usual, isNot] of valuesOf(row, form)) {
      const places = form.places(key, usual);
      const { place, to, why } = isNot
        ? { why: isNot }
        : form.put(key, value, { usual, own: this.own });
      if (places.some((one) => isSame(one.value, value))) continue;
      if (why) left.push([key, value, why]);
      else {
        differs.push(`${key}=${places[0].value || "?"}`);
        pairs.push(pair(place, to));
      }
    }
    const wire = () => pins.forEach(([pin, net]) => this.sheet.connect(pin, this.net(net, true)));
    return {
      left,
      ...(differs.length
        ? this.other(
            differs.slice(0, 4).join(", "),
            () => {
              this.whole(part);
              this.sheet.probe(wire);
            },
            () => {
              wire();
              if (pairs.length) this.values.push(["value", part.name, pairs]);
              this.shown.add(part.name);
            },
          )
        : { state: "is" }),
    };
  }

  // What of the schematic each element and each net of the netlist is: { pairs: [{ element, part,
  // name: as `part` is found, here: for each pin of the element the one of the schematic, { name,
  // pin, net } }], missing: the names of the elements that it does not have, is: Map(net of the
  // netlist: net of the schematic), taken: Map(the other way), wrong: the pins that are on another
  // net there, [{ pair, k }] }. `names`: Map(the name of an element in lower case: those to look
  // for), when that is not only its own
  match(names = new Map()) {
    const pairs = [];
    const missing = [];
    const nets = new Map();
    const is = new Map();
    const taken = new Map();
    for (const element of this.level.elements) {
      const [name] = (names.get(low(element.name)) || [element.name]).filter((name) =>
        this.partOf({ ...element, name }),
      );
      const part = name && this.partOf({ ...element, name });
      if (part) {
        pairs.push({
          element,
          part,
          name,
          here: this.pinsOf(element, this.bits(part, name), this.orderOf(part)),
        });
      } else missing.push(element.name);
    }
    for (const { element, here } of pairs) {
      element.pins.forEach(([, net], k) => {
        if (!here[k]) return;
        if (!nets.has(net)) nets.set(net, new Map());
        nets.get(net).set(here[k].net, (nets.get(net).get(here[k].net) || 0) + 1);
      });
    }
    // the net with its name, or the one that most of its pins have; names that are the same count
    // more than others
    const best = [...nets]
      .map(([net, all]) => {
        const [same] = this.nets.of(net === "0" ? "gnd!" : this.before.get(low(net)) || net);
        const isSure = all.has(same) && !isMade(same);
        const [there, n] = isSure
          ? [same, Infinity]
          : [...all].sort((a, b) => b[1] - a[1] || (b[0] === same) - (a[0] === same))[0];
        return [net, there, n];
      })
      .sort((a, b) => b[2] - a[2]);
    for (const [net, there] of best) {
      is.set(net, there);
      if (there !== null && !taken.has(there)) taken.set(there, net);
    }
    const isRight = (net, { net: there }) =>
      there !== null && is.get(net) === there && taken.get(there) === net;
    const isTurned = ({ pins }, here, k, end) =>
      here[end] !== undefined && isRight(pins[k][1], here[end]) && isRight(pins[end][1], here[k]);
    const wrong = pairs.flatMap((pair) => {
      const { element, here } = pair;
      return here.flatMap((one, k) =>
        !one || isRight(element.pins[k][1], one) || isTurned(element, here, k, otherEnd(element, k))
          ? []
          : [{ pair, k }],
      );
    });
    return { pairs, missing, is, taken, wrong };
  }
  check() {
    const { pairs, missing, wrong } = this.match();
    return {
      devices: pairs.length,
      wrong: wrong.map(({ pair: { element, here }, k }) => ({
        name: element.name,
        pin: element.pins[k][0],
        net: element.pins[k][1],
        here: here[k].net,
      })),
      missing,
    };
  }
}

// Is a schematic connected as the netlist says? Each net of the netlist has to be one net there,
// and none of them another one's: { devices: how many were compared, wrong: [{ name, pin, net, here
// }], missing: devices that the schematic does not have }
const connected = (cell, level, look) =>
  new Plan({ cell: { ...cell, rows: [] }, level, look }).check();

// The devices whose forms the plan needs: [[word of the netlist, its cell or model]]. With both,
// CwbFind takes the right one of two that fit
function asked(cell, level) {
  const elements = new Map(level.elements.map((one) => [low(one.name), one]));
  const changed = new Set(cell.rows.map(({ element }) => low(element)));
  const steady = level.elements.filter(({ name }) => !changed.has(low(name)));
  const all = new Map();
  const add = (one, isOpen) =>
    all.set(low(one.name), isOpen ? null : one.model || one.cell || null);
  for (const row of cell.rows) {
    const one = elements.get(low(row.element)) || { name: row.element };
    const twin = row.is === "new" && alike(one, steady);
    add(one, row.of);
    if (row.was) add({ name: row.was });
    if (twin) add(twin);
  }
  return [...all];
}

module.exports = { Plan, alike, asked, connected };
