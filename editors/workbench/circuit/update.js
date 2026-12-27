// What has to be done in a schematic, so that it has the changes of the netlist that was written from it. Three things are
// compared: the netlist as Virtuoso wrote it, the netlist as it is now (the engine has compared these two, engine/changes.h), and
// the schematic as it is now (CwbRead of virtuoso.il). So of each change one of these is true, and the designer sees which:
//   "do"     the schematic has what the old netlist had: it can be changed
//   "is"     it has what the netlist has now
//   "other"  it has something else (`here`): somebody has changed it there, and that is not written over
//   "hand"   it has to be done in Virtuoso itself, and `why`
const Words = require("./media/words");
const { Form, pair, isSame, waveOf } = require("./form");
const { Sheet, Refusal } = require("./wires");
const { low, plain, spread, isMade, isName, isNet, Names, cut, nameFor } = require("./names");

// ----------------------------------------------------------------------- devices

// What a device is made of: devices with the same are drawn alike
const madeOf = (one) => low(one.model || one.cell || `${one.kind} ${one.wave || ""}`).trim();
const alike = (one, all) => all.find((other) => other.kind === one.kind && madeOf(other) === madeOf(one)) || (!one.model && !one.cell && !one.wave ? all.find((other) => other.kind === one.kind && !other.wave) : undefined);
// The symbols that all have, for a device without a model when the schematic has none like it
const ANALOG = { capacitor: "cap", resistor: "res", inductor: "ind", vsource: "vdc", isource: "idc", "vsource pulse": "vpulse", "vsource sin": "vsin", "vsource pwl": "vpwl", "vsource exp": "vexp", "isource pulse": "ipulse", "isource sin": "isin", "isource pwl": "ipwl", "isource exp": "iexp" };
// The values of a new device as its line has them, also formulas: [[name, value, the usual names of its field]]. Those of a waveform
// each have a field. Without a value: a waveform that the form does not have, or not all points of it (which is another signal)
const valuesOf = ({ given }, form) => Object.entries(given).flatMap(([name, value]) => {
  if (name !== "waveform") return [[name, value]];
  const { kind, values } = waveOf(value), isWhole = values && (kind !== "pwl" || values.every(([word, usual]) => form.places(word, usual).length));
  return isWhole ? values.filter(([, , one]) => one !== "").map(([word, usual, one]) => [word, one, usual]) : [["the waveform"]];
});
// The pins of a transistor, whatever its symbol calls them
const PINS = { d: /^d(rain)?$/i, g: /^g(ate)?$/i, s: /^s(ource)?$/i, b: /^(b|bulk|body|sub)$/i };

// ----------------------------------------------------------------------- the plan

// `cell`: one of the cells in the answer of the engine to `since`. `level`: its answer to `children` for it. `look`: the
// schematic. `origins`: the { lib, cell, view } of the cells of the netlist, by their names. `symbols`: what CwbSymbols has told,
// by "lib/name/view"; what is missing there is in `wanted`, and then the plan is made once more. `skip`: the elements whose
// changes are left out.
// { rows: [{ row, part: its name in the schematic, items: [{ what, name, was, now, state, why, here, note }] }], steps, shown: the
// devices to look at after it, wanted: { "lib/name/view": [lib, name, view] } }
class Plan {
  constructor({ cell, level, look, origins = {}, symbols = {}, skip = [] }) {
    Object.assign(this, { cell, level, symbols, wanted: new Map(), sheet: new Sheet(look), values: [], fills: [], names: [], shown: new Set(), made: new Map() });
    this.forms = new Map((look.forms || []).map(([name, form]) => [name, new Form(form)]));
    this.orders = new Map((look.orders || []).map(([lib, name, order]) => [`${lib}/${name}`, (order || []).filter(Boolean).flatMap((one) => spread(one.word || one))]));
    this.found = new Map((look.found || []).map(([word, hits]) => [low(word), (hits || []).map(([name]) => name)]));
    this.origins = new Map(Object.entries(origins).map(([name, one]) => [low(name), one]));
    this.own = Object.keys(level.defaults || {}).map(low); // the parameters of the cell
    this.members = new Names(this.sheet.parts.flatMap((part) => spread(part.name).map((name) => [name, part])));
    this.nets = new Names([...new Set(this.sheet.pins().flatMap(({ net }) => (net ? spread(net) : [])))].map((net) => [net, net]));
    this.elements = new Map(level.elements.map((one) => [low(one.name), one]));
    const changed = new Set(cell.rows.map(({ element }) => low(element)));
    this.steady = level.elements.filter(({ name }) => !changed.has(low(name))).map((element) => ({ element, part: this.partOf(element) })).filter(({ part }) => part); // (devices without a change)
    // devices that go make room, and new ones come last
    const order = { gone: 0, renamed: 1, changed: 2, new: 3 }, rows = new Map(cell.rows.map((row) => [row, { row, items: [], part: undefined }]));
    this.rows = [...rows.values()];
    const left = new Set(skip.map(low));
    this.todo = [...cell.rows].filter(({ element }) => !left.has(low(element))).sort((a, b) => order[a.is] - order[b.is]);
    for (const row of this.todo) this.look(row, rows.get(row));
  }
  get steps() { return [...this.values, ...this.sheet.steps, ...this.names, ...this.fills]; }

  // An item, or the reason why it is to be done by hand
  add(to, item, run) {
    try { to.items.push({ ...item, ...run() }); } catch (e) {
      if (!(e instanceof Refusal)) throw e;
      to.items.push({ ...item, state: "hand", why: e.message });
    }
  }
  symbol(lib, name, view) {
    const key = `${lib}/${name}/${view}`;
    if (!(key in this.symbols)) this.wanted.set(key, [lib, name, view]);
    return this.symbols[key];
  }

  // The device of the schematic for one of the netlist. (XM0 and M0 can both be xm0: then it is the one made of the same)
  partOf({ name, model, cell }) {
    const all = [...new Set([...this.members.of(name), ...this.members.of(cut(name))])].filter((part) => !part.isIgnored);
    return all.find((part) => low(part.cell) === low(model || cell)) || all[0];
  }
  // The single pins of a device with their nets. q<0:1> on a,b is q<0> on a and q<1> on b. `name`: which one of I1<0:1> it is
  bits(part, name) {
    const which = Math.max(0, part.count > 1 ? spread(part.name).findIndex((one) => [plain(name), plain(cut(name))].includes(plain(one))) : 0);
    return part.pins.flatMap((pin) => {
      const names = spread(pin.name), nets = pin.net === null ? [null] : spread(pin.net);
      return names.map((one, k) => ({ name: one, pin, net: nets[(which * names.length + k) % nets.length] }));
    });
  }
  // The pin for one of the netlist: by its name, by the usual names of a transistor, by the order in which they are written, or by
  // its net
  pin(bits, name, k, order = [], net) {
    const only = (is) => { const all = bits.filter(is); return all.length === 1 ? all[0] : undefined; };
    return only((one) => plain(one.name) === plain(name)) || (PINS[name] && only((one) => PINS[name].test(one.name))) || (order[k] && only((one) => one.name === order[k])) || (net && only((one) => one.net === net));
  }
  orderOf(part) { return this.orders.get(`${part.lib}/${part.cell}`); }

  // The net of the schematic for a net of the netlist. A name that Virtuoso has made (net12) can be another net after the
  // schematic was changed: the devices on it tell which one it is. `isNew`: it may be one that is not there yet
  net(net, isNew) {
    if (this.made.has(net)) return this.made.get(net);
    const name = net === "0" ? "gnd!" : net, same = this.nets.of(name), seen = this.steady.filter(({ element }) => element.pins.some(([, one]) => one === net)).map(({ element, part }) => new Set(this.bits(part, element.name).map((one) => one.net)));
    if (same.length > 1) throw new Refusal(`${same.join(" and ")} are both ${net} in the netlist`);
    if (same.length && (!isMade(same[0]) || seen.every((all) => all.has(same[0])))) return same[0];
    const all = seen.length ? [...seen[0]].filter((one) => one && isMade(one) && seen.every((nets) => nets.has(one))) : [];
    if (all.length === 1) return all[0];
    if (same.length || seen.length) throw new Refusal(`it is not clear which net of the schematic is ${net}`);
    if (!isNew) return undefined;
    if (!isNet(name)) throw new Refusal(`${name} cannot be the name of a net in Virtuoso`);
    this.made.set(net, name);
    return name;
  }

  look(row, to) {
    const element = this.elements.get(low(row.element)), hits = (this.found.get(low(row.element)) || []).filter((name) => !this.sheet.part(name)?.isIgnored), part = hits.length === 1 ? this.sheet.part(hits[0]) : hits.length ? undefined : this.partOf(element || { name: row.element }) || (row.was && this.partOf({ ...element, name: row.was })), many = `${hits.length} devices of the schematic have this name`;
    to.part = part && part.name;
    const whole = { what: row.is, name: row.element, was: row.is === "gone" ? row.about : "", now: row.is === "new" ? row.about : "" };
    // it can stand for several devices of the netlist: a step for it is right when all of them are changed alike. The first one does it
    const twins = part && part.count > 1 ? this.todo.filter((one) => this.partOf(this.elements.get(low(one.element)) || { name: one.element }) === part) : [row], way = ({ is, was, of, values, pins }) => (was ? NaN : JSON.stringify([is, of, values, pins]));
    this.isAll = twins.length === ((part && part.count) || 1) && (twins.length === 1 || twins.every((one) => way(one) === way(row)));
    const [first] = this.isAll ? this.rows.filter((one) => one !== to && one.items.length && twins.includes(one.row)) : [];
    if (first) return void to.items.push(...first.items);
    if (row.is === "new") return this.add(to, whole, () => (part ? this.same(row, element, part) : hits.length ? { state: "other", here: many } : this.create(row, element)));
    if (row.is === "gone") return this.add(to, whole, () => {
      if (hits.length > 1) throw new Refusal(many);
      if (!part) return { state: "is" };
      this.whole(part);
      this.sheet.remove(part);
      return { state: "do" };
    });
    if (!part) return this.add(to, { ...whole, what: "device" }, () => { throw new Refusal(hits.length ? many : "the schematic has no such device"); });
    const before = this.steps.length, form = this.forms.get(part.name) || new Form();
    if (row.of) this.add(to, { what: "model", name: "", was: row.of[0], now: row.of[1] }, () => this.model(row, part, form));
    if (row.values) this.change(row, element, to, part, form);
    for (const [name, was, now] of row.pins || []) this.add(to, { what: "pin", name, was, now }, () => this.move(element, part, name, was, now));
    if (this.steps.length > before) this.shown.add(part.name);
    if (row.was) this.add(to, { what: "name", name: "", was: row.was, now: row.element }, () => this.rename(row, part));
  }
  // Asked before each step for a device: a part of I1<0:3> cannot be changed alone
  whole(part) { if (!this.isAll) throw new Refusal(`${part.name} stands for ${part.count} devices`); }

  change(row, element, to, part, form) {
    const has = (name) => { const [, was, now] = row.values.find(([one]) => low(one) === name) || [], is = { ...element.params, ...element.given }[name]; return [was ?? is, now ?? is].map((one) => Words.number(one) || 1); };
    const fingers = [has("nf"), has("ng")].find((all) => all.some((n) => n > 1)), pairs = [], { own } = this;
    const set = (name, was, now, usual, words) => this.add(to, { what: "value", name, was, now, words }, () => {
      const { place, to: value, ...item } = form.change(usual ? usual[0] : name, was, now, { own, fingers, usual });
      if (place) { this.whole(part); pairs.push(pair(place, value)); }
      return item;
    });
    for (const [name, was, now] of row.values) {
      if (name === "waveform") {
        const [old, fresh] = [waveOf(was), waveOf(now)];
        if (old.kind === fresh.kind && old.values && fresh.values) fresh.values.forEach(([word, fields, value], k) => { const [, , before] = old.values.find(([one]) => one === word) || [0, 0, ""]; if (!isSame(before, value)) set(word, before, value, fields, word === "points" ? ["Points", before, value] : Words.waveChange(row.kind, fresh.kind, k - (fresh.kind === "pwl" ? 1 : 0), before, value)); });
        else this.add(to, { what: "value", name, was, now }, () => { throw new Refusal("it is another kind of source"); });
      } else if (/^(controls|inductors|form|values)$/.test(name)) this.add(to, { what: "value", name, was, now }, () => { throw new Refusal("this is not a field of its form"); });
      else set(name, was, now);
    }
    if (pairs.length) this.values.push(["value", part.name, pairs]);
  }

  // Another model or cell: the device gets another symbol, or its form has a field for it
  model(row, part, form) {
    const [was, now] = row.of.map(low), like = this.steady.find(({ element }) => low(element.model || element.cell) === now), [old, fresh] = [this.origins.get(was), this.origins.get(now) || (like && like.part)], [field] = form.params.filter(({ value }) => typeof value === "string" && [was, now].includes(low(value)));
    if (low(part.cell) === low(fresh ? fresh.cell : now)) return { state: "is" };
    if (low(part.cell) === low(old ? old.cell : was)) {
      const lib = fresh ? fresh.lib : part.lib, own = this.symbol(part.lib, part.cell, part.view), other = this.symbol(lib, fresh ? fresh.cell : row.of[1], part.view), places = ({ pins }) => pins.map(([name, , ...boxes]) => `${name} ${JSON.stringify(boxes)}`).sort().join();
      if (!other || !own) throw new Refusal(`the library ${lib} has no symbol for ${row.of[1]}`);
      if (places(own) !== places(other)) throw new Refusal(`the symbol of ${row.of[1]} has its pins in other places`);
      this.whole(part);
      this.values.push(["symbol", part.name, other.lib, other.cell, other.view]);
      return { state: "do" };
    }
    if (!field) return { state: "other", here: part.cell };
    if (low(field.value) === now) return { state: "is" };
    if (field.isLocked) throw new Refusal("its form does not let this be changed");
    this.whole(part);
    this.values.push(["value", part.name, [pair(field, row.of[1])]]);
    return { state: "do" };
  }

  // A pin on another net
  move({ name: word, cell, pins }, part, name, was, now) {
    const k = pins.findIndex(([one]) => one === name), [from, to] = [this.net(was), this.net(now, true)], bits = this.bits(part, word), one = this.pin(bits, name, k, this.orderOf(part), from) || this.pin(bits, name, k, [], to);
    if (!one) throw new Refusal(cell && !bits.some((one) => plain(one.name) === plain(name)) ? `the symbol of ${part.cell} has no pin ${name} yet` : `it is not clear which pin of ${part.name} this is`);
    if (one.net === to) return { state: "is" };
    if (one.net !== from && one.net !== null) return { state: "other", here: one.net };
    this.whole(part);
    this.sheet.connect(one.pin, to);
    return { state: "do" };
  }

  rename(row, part) {
    const word = row.element, name = nameFor(word, this.steady.map(({ element, part: other }) => [element.name, other.name]));
    if ([plain(word), plain(cut(word))].includes(plain(part.name))) return { state: "is" };
    this.whole(part);
    if (!isName(name)) throw new Refusal(`${name} cannot be the name of a device in Virtuoso`);
    if (this.sheet.part(name) || this.names.some(([, , other]) => other === name)) throw new Refusal(`the schematic has another ${name}`);
    this.names.push(["name", part.name, name]);
    this.shown.delete(part.name);
    this.shown.add(name);
    return { state: "do" };
  }

  // A new device: the symbol, the pins and the fields are those of one that is made of the same
  create(row, element) {
    const twin = alike(element, this.steady.filter(({ part }) => part.count === 1).map((one) => one.element)), sample = twin && this.partOf(twin), origin = this.origins.get(low(element.cell));
    if (/[<>]/.test(element.name)) throw new Refusal("it is one of several devices with one name");
    const named = element.model || element.cell, where = sample || origin || (named ? { lib: "", cell: named } : { lib: "analogLib", cell: ANALOG[madeOf(element)] || element.kind }), symbol = this.symbol(where.lib, where.cell, sample ? sample.view : "symbol");
    if (!symbol) throw new Refusal(named ? `no library has a symbol for ${named} yet` : "no library has a symbol for it");
    if (symbol.pins.some(([pin]) => spread(pin).length > 1)) throw new Refusal("its symbol has pins of buses");
    const name = nameFor(element.name, this.steady.map((one) => [one.element.name, one.part.name])), own = new Form(symbol.form), form = (sample && this.forms.get(sample.name)) || own, nets = {};
    if (!isName(name)) throw new Refusal(`${name} cannot be the name of a device in Virtuoso`);
    const other = this.sheet.part(name);
    if (other) throw new Refusal(other.isIgnored ? `the schematic has ${name}, but the netlister is told to ignore it` : `the schematic has another ${name}`);
    const pins = symbol.pins.map(([pin]) => ({ name: pin, net: sample ? sample.pins.find((one) => one.name === pin)?.net : undefined }));
    element.pins.forEach(([pin, net], k) => {
      const one = this.pin(pins, pin, k, own.order, twin && twin.pins[k] ? this.net(twin.pins[k][1]) : undefined);
      if (!one || one.name in nets) throw new Refusal(`it is not clear which pin of its symbol is ${Words.pin(row.kind, pin)}`);
      nets[one.name] = this.net(net, true);
    });
    const pairs = [], left = [], old = twin ? { ...twin.params, ...twin.given } : {};
    for (const [key, value, usual] of valuesOf(row, form)) {
      const place = value !== undefined && form.placeOf(key, usual ? undefined : old[key], usual), to = place ? form.write(place, value, this.own) : undefined;
      if (to === undefined) left.push(key); else pairs.push([place.name, to]);
    }
    this.sheet.add(name, symbol, nets, this.neighbour(element));
    if (pairs.length) this.fills.push(["fill", name, pairs]);
    this.shown.add(name);
    return { state: "do", ...(left.length && { note: `Then set ${left.join(", ")} in its form` }) };
  }
  // The device that shares the most nets with it, without ground and supplies
  neighbour(element) {
    const own = new Set(element.pins.map(([, net]) => net).filter((net) => net !== "0" && !/!$/.test(net))), all = this.steady.map(({ element: one, part }) => [one.pins.filter(([, net]) => own.has(net)).length, part]).sort((a, b) => b[0] - a[0]);
    return all.length ? all[0][1] : undefined;
  }
  // A new device of the netlist that the schematic has already: is it the same?
  same(row, element, part) {
    const bits = this.bits(part, element.name), form = this.forms.get(part.name) || new Form(), differs = [];
    element.pins.forEach(([pin, net], k) => { const one = this.pin(bits, pin, k, this.orderOf(part)); if (one && one.net !== this.net(net)) differs.push(`${pin} on ${one.net || "nothing"}`); });
    for (const [key, value, usual] of valuesOf(row, form)) { const places = value === undefined ? [] : form.places(key, usual); if (places.length && !places.some((one) => isSame(one.value, value))) differs.push(`${key}=${places[0].value || "?"}`); }
    return differs.length ? { state: "other", here: differs.slice(0, 4).join(", ") } : { state: "is" };
  }

  check() {
    const pins = [], missing = [], nets = new Map(), is = new Map(), taken = new Map();
    for (const element of this.level.elements) {
      const part = this.partOf(element), bits = part && this.bits(part, element.name);
      if (!part) missing.push(element.name);
      else element.pins.forEach(([pin, net], k) => { const one = this.pin(bits, pin, k, this.orderOf(part)); if (one) pins.push({ name: element.name, pin, net, here: one.net }); });
    }
    for (const { net, here } of pins) { if (!nets.has(net)) nets.set(net, new Map()); nets.get(net).set(here, (nets.get(net).get(here) || 0) + 1); }
    // the net with its name, or the one that most of its pins have; names that are the same count more than others
    const best = [...nets].map(([net, all]) => { const [same] = this.nets.of(net === "0" ? "gnd!" : net), isSure = all.has(same) && !isMade(same), [here, n] = isSure ? [same, Infinity] : [...all].sort((a, b) => b[1] - a[1])[0]; return [net, here, n]; }).sort((a, b) => b[2] - a[2]);
    for (const [net, here] of best) { is.set(net, here); if (here !== null && !taken.has(here)) taken.set(here, net); }
    return { devices: this.level.elements.length - missing.length, wrong: pins.filter(({ net, here }) => here === null || is.get(net) !== here || taken.get(here) !== net), missing };
  }
}

// Is a schematic connected as the netlist says? Each net of the netlist has to be one net there, and none of them another one's:
// { devices: how many were compared, wrong: [{ name, pin, net, here }], missing: devices that the schematic does not have }
const connected = (level, look) => new Plan({ cell: { rows: [] }, level, look }).check();

// The devices whose forms the plan needs: [[word of the netlist, its cell or model]]. With both, CwbFind takes the right one of
// two that fit
function asked(cell, level) {
  const elements = new Map(level.elements.map((one) => [low(one.name), one])), changed = new Set(cell.rows.map(({ element }) => low(element))), steady = level.elements.filter(({ name }) => !changed.has(low(name))), all = new Map(), add = (one, isOpen) => all.set(low(one.name), isOpen ? null : one.model || one.cell || null);
  for (const row of cell.rows) {
    const one = elements.get(low(row.element)) || { name: row.element }, twin = row.is === "new" && alike(one, steady);
    add(one, row.of);
    if (row.was) add({ name: row.was });
    if (twin) add(twin);
  }
  return [...all];
}

module.exports = { Plan, asked, connected };
