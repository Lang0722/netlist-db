// What a name means in the circuit that is open. A model and a person name a thing in many ways: XLDO.XAMP.MN0, or MN0 while its
// level is open; /I0/M7 as Virtuoso shows it; v(xldo.gate); error_amp, a cell.
//
// A place is `{ at, what, element, cell }`: the path of a level, `{ part }` or `{ net }` in it with the element as the engine tells
// it, and for a cell or the top level only the level.
const path = require("path");

const join = (above, name) => (above ? `${above}.${name}` : name);
const lower = (text) => String(text).toLowerCase();
const levelName = (at) => at || "the top level";
const GROUND = /^(gnd!?|ground)$/i;
// Of a level with very many elements the engine tells the blocks alone, and each element when it is asked for it
const isWhole = ({ count = 0, elements = [] }) => count <= elements.length;

// How the engine is asked: `ask` gives its answer, `once` keeps it until the netlist or its operating point is another one, and
// `know` does the same and throws an error of the engine
function questionsOf(circuit) {
  const ask = (...question) => circuit.ask(...question.map((field) => String(field).replace(/[\t\r\n]+/g, " ").trim()));
  const kept = new Map();
  let ofNow = "";
  function once(...question) {
    const { version, result } = circuit.state(), now = `${version} ${result && `${result.file} ${result.open}`}`, key = question.join("\t");
    if (now !== ofNow) kept.clear();
    ofNow = now;
    if (!kept.has(key)) kept.set(key, ask(...question));
    return kept.get(key);
  }
  async function know(...question) {
    const answer = await once(...question);
    if (answer.error) throw new Error(answer.error);
    return answer;
  }
  return { ask, know, once };
}

function placesOf(circuit, { ask, know, once }) {
  // The elements and the nets of a level, by their names in small letters. inner: elements by their names without the first
  // letter (Virtuoso shows `M7` and writes `mm7`), those that are not clear undefined
  const indexes = new WeakMap();
  function indexOf(level) {
    if (!indexes.has(level)) {
      const { elements = [], ports = [] } = level, index = { elements: new Map(), nets: new Map(), inner: new Map() }, add = (map, name, one) => map.has(lower(name)) || map.set(lower(name), one);
      for (const e of elements) {
        const inner = lower(e.name.slice(1));
        add(index.elements, e.name, e);
        index.inner.set(inner, index.inner.has(inner) ? undefined : e);
      }
      for (const net of [...elements.flatMap((e) => (e.pins || []).map(([, net]) => net)), ...ports.map(([net]) => net)]) add(index.nets, net, net);
      indexes.set(level, index);
    }
    return indexes.get(level);
  }
  const elementIn = async (level, name) => (isWhole(level) ? indexOf(level).elements.get(lower(name)) : (await once("element", level.path, name)).element);
  async function netIn(level, name) {
    if (isWhole(level)) { const net = indexOf(level).nets.get(lower(name)); return net === undefined ? undefined : { at: level.path, what: { net } }; }
    const net = await once("net", level.path, name, 0);
    return net.error ? undefined : { at: net.home, what: { net: net.name } };
  }
  // (a source is often called as its net, `VREF vref 0`: then the one that is spelled so is meant)
  async function inLevel(level, name) {
    if (!name) return undefined;
    const key = GROUND.test(name) ? "0" : name, element = await elementIn(level, key), net = await netIn(level, key);
    return element && (element.name === name || !net || net.what.net !== name) ? { at: level.path, what: { part: element.name }, element } : net;
  }
  // The same for a name as the schematic in Virtuoso has it
  async function inSchematic(level, name) {
    const element = indexOf(level).inner.get(lower(name));
    return (await inLevel(level, name)) || (element && { at: level.path, what: { part: element.name }, element });
  }
  // The end of a path of such names from this level on: `/I0/M7`, or `I0.M7`
  async function follow(level, path) {
    let at = level, found;
    for (const [k, name] of path.split(path.includes("/") ? "/" : ".").filter(Boolean).entries()) {
      if (k) at = found.element ? await once("children", join(at.path, found.element.name)) : {};
      found = await inSchematic(at, name);
      if (!found) return undefined;
    }
    return found;
  }
  const first = async (all, find) => { for (const one of all) { const found = await find(one); if (found) return found; } return undefined; };

  const isDeck = (name) => lower(name) === lower(path.basename(circuit.state().deck)); // (so the top circuit is cited)
  // The place that a name means. It can be one of the level that is open (or of the first of `levels` that has it), a path from
  // the top or from there, or that of a cell. undefined: nothing has it
  async function resolve(text, levels = [circuit.state().level]) {
    const name = String(text).trim().replace(/^`(.*)`$/, "$1").replace(/^[vi]\((.*)\)$/i, "$1").trim();
    return !name || isDeck(name) ? { at: "" } : (await written(name, levels)) || drawn(name, levels);
  }
  // A name of the netlist
  async function written(name, levels) {
    const dot = name.lastIndexOf("."), [above, last] = dot > 0 ? [name.slice(0, dot), name.slice(dot + 1)] : [];
    const below = async (at) => { const one = last && (await once("children", at)); return one && !one.error ? inLevel(one, last) : undefined; };
    const known = (await first(levels, (one) => inLevel(one, name))) || (await below(above)) || (await first(levels, (one) => one.path && below(join(one.path, above))));
    if (known) return known;
    const own = await once("children", name);
    if (!own.error) return { at: own.path, cell: own.cell }; // (a top cell, or one that nothing uses)
    const top = levels.some((one) => one.path) && (await inLevel(await once("children", ""), name));
    if (top) return top;
    const cells = await once("cells"), cell = !cells.error && cells.find((one) => lower(one.cell) === lower(name));
    if (cell) return { at: cell.first, cell: cell.cell };
    const net = await once("net", levels[0].path, name, 0);
    return net.error ? undefined : { at: net.home, what: { net: net.name } };
  }
  // A name of the schematic: a path is one from the top, unless there is none. What is left can come from a testbench around this
  // netlist, or from another tool: if it means one place only
  async function drawn(name, levels) {
    const top = await once("children", ""), isPath = /[./]/.test(name), found = await first(isPath ? [top, ...levels] : [...levels, top], async (one) => (await inSchematic(one, name)) || follow(one, name));
    if (found || !/[./(]/.test(name)) return found;
    const { rows = [], total } = await once("find", name, 2, levels[0].path), [one] = rows;
    return total !== 1 ? undefined : one.kind === "cell" ? { at: one.path, cell: one.cell } : inLevel(await once("children", one.path), one.name);
  }
  // The same; it throws that there is none. `near`: the path of the level where the name is one, not the one that is open
  async function find(name, near) {
    const one = await resolve(name, near === undefined ? undefined : [await know("children", near)]);
    if (one) return one;
    const { rows = [] } = await ask("find", String(name).split(/[./]/).pop() || name, 8, circuit.state().level.path);
    throw new Error(`Nothing in the netlist is called ${name}.${rows.length ? ` Similar names: ${rows.map((r) => (r.kind === "cell" ? `cell ${r.name}` : join(r.path, r.name))).join(", ")}` : ""}`);
  }
  const levelIn = ({ at, what, element }) => (what && element && element.cell ? join(at, what.part) : at); // of a block the one in it

  // The level that a name means: that of an instance or a cell, or the one that is open
  async function levelOf(name) {
    if (name === undefined || name === null) return circuit.state().level;
    const asked = String(name).trim(), isTop = /^(top|the top level)$/i.test(asked), isLevel = (one) => !!one && (!one.what || !!(one.element || {}).cell);
    if (!asked || isDeck(asked)) return know("children", "");
    const own = await ask("children", asked);
    if (!own.error) return own;
    const found = await (isTop ? resolve : find)(asked);
    if (isLevel(found)) return know("children", levelIn(found));
    if (isTop) return know("children", ""); // (nothing else has this name: a cell can be called `top`, too)
    if (found.what.net !== undefined) throw new Error(`${name} is a net. circuit_net tells what is on it.`);
    throw new Error((found.element || {}).kind === "instance" ? `${name} is an instance of ${found.element.model}, and the netlist does not have this cell.` : `${name} is a device: there is nothing in it.`);
  }

  // ---- for the names in an answer (names.js)

  // The path of the level that a name leads to; undefined: there is none
  const pathOf = async (name) => { const one = circuit.state() && (await resolve(name).catch(() => undefined)); return one && levelIn(one); };
  // The levels with these paths, if they are there, and at the end the one that is open
  async function levelsAt(paths) {
    const all = [...new Set(await Promise.all(paths))].filter((at) => at !== undefined);
    return [...(await Promise.all(all.map((at) => once("children", at)))).filter((one) => !one.error), circuit.state().level];
  }
  async function isElementOrCell(name, levels) {
    const cells = await once("ports");
    return Boolean(await first(levels, (one) => elementIn(one, name))) || (!cells.error && cells.some((one) => lower(one.cell) === lower(name)));
  }
  // (`what` can be several things, `{ parts, nets }`)
  function wordsFor({ at, what, cell }) {
    if (!what) return `the schematic of ${levelName(at)}${cell ? ` (cell ${cell})` : ""}`;
    const { part, net, parts = part === undefined ? [] : [part], nets = net === undefined ? [] : [net] } = what;
    return `${circuit.library().Words.names([...parts, ...nets.map((name) => `the net ${name}`)], 12)} in the schematic of ${levelName(at)}`;
  }

  return { resolve, find, levelIn, levelOf, elementIn, pathOf, levelsAt, isElementOrCell, wordsFor };
}

module.exports = { questionsOf, placesOf, isWhole, join, lower, levelName };
