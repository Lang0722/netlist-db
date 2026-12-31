// A level of the netlist as the designer has drawn it: which device, wire and text in the copy of a schematic (copies.js) is what in the
// netlist, and what is different between the two. media/copied.js draws it.
//
// The places are those of the schematic, and all names of nets are those of the netlist. A wire of several nets has the name that it
// has in the schematic, and `buses` says which nets these are.
const { Plan } = require("./update");
const { USUAL, inForm, isSame, waveOf, written } = require("./form");
const { low, spread, isMade, isGlobal, namesIn } = require("./names");
const Words = require("./media/words");
const { lookOf } = require("./copies");

// ----------------------------------------------------------------------- the values of a device

// What the schematic shows of a device is in the fields of its form, and the netlist can have another value since it was written. Then
// that is what is drawn, as it is what is simulated. `pairs`: the names of the netlister, [[one in the netlist, its field]]
class Values {
  constructor(element, pairs, own) {
    const all = (this.all = new Map(Object.entries({ ...element.params, ...element.given }).map(([name, value]) => [low(name), value]))), { values = [] } = element.wave ? waveOf([element.wave, ...(element.values || [])].join(" ")) : {};
    Object.assign(this, { pairs, own, model: element.model || element.cell, wave: new Map(values.flatMap(([, fields, value]) => fields.map((field) => [field, value]))), fingers: [all.get("nf"), all.get("ng")].map(Words.number).find((n) => n > 1) || 1 });
  }
  // [the name of a value in the netlist, the value] that belongs into a field
  find(field) {
    const key = low(field), names = [...this.pairs.filter(([, one]) => low(one) === key).map(([name]) => low(name)), key, ...(key === "nfin" ? [] : Object.keys(USUAL).filter((name) => USUAL[name].some((one) => low(one) === key)))], name = names.find((one) => this.all.has(one));
    return name === undefined ? [key, this.wave.get(key)] : [name, this.all.get(name)];
  }
  // The text for a field that has `held` in the schematic, when the netlist has something else; otherwise undefined
  other(field, held) {
    if (/^model(name)?$/i.test(field)) return this.model && low(held) !== low(this.model) ? this.model : undefined;
    const [name, value] = this.find(field), x = Words.number(value), here = inForm(held), n = name === "w" ? this.fingers : 1;
    if (value === undefined || value === "" || isSame(held, value)) return undefined;
    if (x === undefined) return written(value, held, this.own);
    // (of a formula in the schematic the netlist has only what comes of it. A width can be that of one finger, or of all of them)
    if (here === undefined || (n > 1 && [x / n, x * n].some((one) => isSame(held, one)))) return undefined;
    return written(/^(fw|wfg|wf|fingerw(idth)?)$/i.test(field) ? x / n : value, held, this.own);
  }
}

// ----------------------------------------------------------------------- the texts of a symbol

// In a symbol stand texts, and expressions from which Virtuoso makes one for each device: [@w:w=%:w=200n], cdsParam(2), cdsTerm("D")
const ASKS = /\[@([^\]:|]+)(?:[:|]([^\]:|]*))?(?:[:|]([^\]]*))?\]/g, CALL = /^\s*cds(Name|Param|Term)\(\s*"?([^")]*)"?\s*\)\s*$/;

// `{ is, at, justify, orient, height, layer, purpose, … }`, and `is` says what it shows: "text": always `text`; "pin": the name of its pin
// number `pin`; "term": what is on that pin; "name": the name of the device; "value": what `of(device)` gives, `device` as `shown` makes
// it. Undefined: something that only Virtuoso can work out
function textIn([layer, purpose, type, text, at, justify, orient, height, how], { lib, cell, view, words }, pins) {
  const place = { at, justify, orient, height, layer, purpose }, said = String(text ?? "");
  if (type === "textDisplay" || !/^(NLP|IL)Label$/.test(how)) return pins.has(said) ? { is: "pin", text: said, pin: pins.get(said), ...place } : said.trim() ? { is: "text", text: said, ...place } : undefined;
  if (how === "ILLabel") {
    const [, what, given] = CALL.exec(said) || [], [param, isAlone, usual] = (what === "Param" && words[Number(given) - 1]) || [];
    if (what === "Name") return { is: "name", ...place };
    if (what === "Term") return pins.has(given) ? { is: "term", pin: pins.get(given), ...place } : undefined;
    return param ? { is: "value", of: ({ value }) => { const one = value(param, usual); return one === "" ? "" : isAlone ? one : `${param}=${one}`; }, ...place } : undefined;
  }
  const known = { cellName: cell, partName: cell, masterName: cell, libName: lib, viewName: view }, fixed = said.replace(ASKS, (all, name) => known[name] ?? all);
  if (/^\[@instanceName\]$/.test(fixed)) return { is: "name", ...place };
  if (!fixed.includes("[@")) return fixed.trim() ? { is: "text", text: fixed, ...place } : undefined;
  return { is: "value", of: ({ name, value }) => fixed.replace(ASKS, (_, asked, form, usual = "") => { const one = asked === "instanceName" ? name : value(asked, ""); return one === "" ? usual : form ? form.replace("%", () => one) : one; }), ...place };
}

// ----------------------------------------------------------------------- the whole

// `copy`: one of copies.js. `level`: the answer of the engine to `children`, with all of its elements.
// { lib, cell, view, seen, saved, isEdited, isCurrent, unit,
//   symbols: [{ cell, box, body, pins: [[name, ...boxes]], shapes, texts: as `textIn` gives them }],
//   parts: [{ is, name, elements, label: its name in the schematic, symbol: the number of it, at, orient, nets: one for each pin, values: its
//            texts for those of the symbol that are "value" }], `is`: "part", which is in the netlist as `elements`; "supply", which names
//            a net; "mark", another one that is only drawn; "apart", a device that the netlist does not have. One without a symbol has `box`
//   wires: [[points, net, isWide]], dots: [[box, net]], labels: [[text, at, justify, orient, height, net]], ports: [{ name, net, figures: [[symbol, at, orient]], boxes }],
//   notes: [shape, net]: what else is drawn, and the net of the pin whose name it is, buses: { name: [nets] },
//   differences: { missing: [names of elements], extra: [names in the schematic], wrong: [{ part: its number, at: the number of the pin, name, pin, net, here }],
//            values: [{ name, field, here, now }] } }
function drawnFrom(copy, level) {
  const { symbols, devices, ports, wires, labels, dots, notes, unit } = copy.content, plan = new Plan({ cell: { rows: [] }, level, look: lookOf(copy.content) }), { sheet } = plan, { pairs, missing, is, taken, wrong } = plan.match();

  // ---- the nets
  const { netOf } = namesIn({ elements: level.elements, ports: level.ports.map(([name]) => [name, name]) }), known = new Map(), names = new Map(), buses = {};
  // (where no device tells which one it is, its name does)
  const oneOf = (net) => { const named = taken.get(net) ?? (isMade(net) ? undefined : netOf(net)); return named !== undefined && (is.get(named) ?? net) === net ? named : undefined; };
  const single = (net) => { if (!known.has(net)) known.set(net, oneOf(net)); return known.get(net); };
  const netFor = (net) => {
    if (net === null || net === undefined) return null;
    if (!names.has(net)) {
      const bits = [...new Set(spread(net).map(single).filter((one) => one !== undefined))];
      if (bits.length > 1) buses[net] = bits;
      names.set(net, bits.length > 1 ? net : bits[0] ?? null);
    }
    return names.get(net);
  };
  // (a wire that was drawn after the last check has none: what it touches can tell it)
  const touched = (wire) => { const { wires: all, pins } = sheet.read().of.get(wire); return [...pins, ...all].map(({ net }) => net).find((net) => net !== null && net !== undefined); };
  const netOn = (wire) => netFor(wire.net ?? touched(wire)), nets = new Map(sheet.wires.map((wire) => [wire, netOn(wire)])), corners = new Map(sheet.wires.flatMap((wire) => wire.points.map(([x, y]) => [`${x} ${y}`, nets.get(wire)])));

  // ---- the devices
  const own = Object.keys(level.defaults || {}).map(low), others = [], members = new Map(), numbers = new Map(sheet.parts.map((part, k) => [part, k]));
  for (const { element, part } of pairs) if (members.has(part)) members.get(part).push(element); else members.set(part, [element]);
  const looks = symbols.map((symbol) => { const pins = new Map(symbol.pins.map(([name], k) => [name, k])); return { ...symbol, texts: symbol.shapes.filter(([, , type]) => /^(label|textDisplay)$/.test(type)).map((shape) => textIn(shape, symbol, pins)).filter(Boolean) }; });
  // The values of a device by the names of its fields, as its texts show them
  function shown({ name, values }, element, rules) {
    const given = new Map(values), held = (field, usual) => String(given.get(field) ?? usual ?? "");
    if (!element) return { name, value: held };
    const words = (rules[0] || []).filter((one) => one !== null).map((one) => String(one.word ?? one)), its = new Values(element, words.flatMap((one, k) => (k % 2 ? [[words[k - 1], one], [one, words[k - 1]]] : [])), own);
    return { name, value(field, usual) {
      const here = held(field, usual), now = here === "" ? undefined : its.other(field, here);
      if (now !== undefined) others.push({ name: element.name, field, here, now });
      return now ?? here;
    } };
  }
  const parts = devices.map((device, k) => {
    const { name, symbol, lost, at, orient, count, action } = device, part = sheet.parts[k], all = members.get(part) || [], about = { label: name, at, orient, nets: part.pins.map(({ net }) => netFor(net)) };
    if (all.length > 1) all.sort((a, b) => plan.numberOf(part, a.name) - plan.numberOf(part, b.name));
    const kind = all.length ? "part" : part.pins.length > 1 || lost ? "apart" : part.pins.some((pin) => isGlobal(pin.name) || isGlobal(pin.net || "")) ? "supply" : "mark";
    Object.assign(about, { is: kind, ...(all.length && { name: all[0].name, elements: all.map((one) => one.name), count }), ...(kind === "apart" && action === "ignore" && { isIgnored: true }) });
    if (lost) return { ...about, cell: lost.cell, box: lost.box || [at, at] };
    const { texts, rules } = looks[symbol], said = shown(device, all[0], rules);
    return { ...about, symbol, values: texts.filter((one) => one.is === "value").map((one) => one.of(said)) };
  });

  // ---- what is beside them
  const dotNet = ([[x1, y1], [x2, y2]]) => corners.get(`${(x1 + x2) / 2} ${(y1 + y2) / 2}`) ?? null;
  const entries = ports.map(({ name, net, figures, boxes }) => ({ name, net: netFor(net ?? name), figures, boxes }));
  // (the name of a pin is a text beside it)
  const pinOf = ([layer, , type, text]) => (layer === "pin" && /^(label|textDisplay)$/.test(type) ? (entries.find(({ name }) => name === text) || {}).net : undefined) ?? null;
  const differences = {
    missing, extra: parts.filter((one) => one.is === "apart" && !one.isIgnored).map(({ label }) => label), values: others,
    wrong: wrong.map(({ pair: { element, part, here }, k }) => ({ part: numbers.get(part), at: part.pins.indexOf(here[k].pin), name: element.name, pin: element.pins[k][0], net: element.pins[k][1], here: netFor(here[k].net) ?? here[k].net })),
  };
  return {
    lib: copy.lib, cell: copy.cell, view: copy.view, seen: copy.seen, saved: copy.saved, isEdited: !!copy.edited, isCurrent: !!copy.current, unit,
    symbols: looks.map(({ cell, box, body, pins, shapes, texts }) => ({ cell, box, body, pins, shapes: shapes.filter(([, , type]) => !/^(label|textDisplay)$/.test(type)), texts: texts.map(({ of, ...text }) => text) })),
    parts, wires: sheet.wires.map((wire) => [wire.points, nets.get(wire), wire.isWide]), dots: dots.map((box) => [box, dotNet(box)]),
    labels: sheet.labels.map(({ text, at, justify, orient, height, wire }) => [text, at, justify, orient, height, wire ? nets.get(wire) : netFor(text)]),
    ports: entries, notes: notes.map((shape) => [shape, pinOf(shape)]), buses, differences,
  };
}

module.exports = { drawnFrom, textIn, Values };
