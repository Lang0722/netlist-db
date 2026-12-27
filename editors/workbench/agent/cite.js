// What a person can point at in a message: the whole netlist, a block, a cell, a device, a net, or a place in the text. On the page
// it is a small sign with a short name. The agent gets the full name in its place, and at the end of the message what each one is:
//
//     What does XLDO.XAMP do?
//
//     (From the netlist ldo.sp: XLDO.XAMP is a block of the cell error_amp)
//
// So any agent can read it, and the page (media/told.js) finds the signs again when it shows an earlier conversation.
const path = require("path");

const join = (above, name) => (above ? `${above}.${name}` : name);
const MOST = 40; // rows of a list to choose from

function citesOf(circuit, tools) {
  const words = () => circuit.library().Words;
  const levelName = (at) => at || "the top level";
  const whole = () => { const name = path.basename(circuit.state().deck); return { kind: "netlist", name, full: name, words: "the whole netlist", where: "The top circuit" }; };
  const cell = (name, copies) => ({ kind: "cell", name, full: name, words: "a cell", where: copies === undefined ? "Cell" : `Cell, ${words().used(copies)}` });
  const block = (at, name, of) => ({ kind: "block", name, full: join(at, name), words: of ? `a block of the cell ${of}` : "a block", where: `${of || "Block"} in ${levelName(at)}` });
  const device = (at, name, kind, of) => ({ kind: "device", name, full: join(at, name), words: `a ${words().kind(kind)}${of ? ` (${of})` : ""}`.replace(/^a (?=[aeiou]|N[A-Z]|S-)/, "an "), where: `${words().tag(kind) || "Element"} in ${levelName(at)}` });
  const net = (at, name, full = join(at, name)) => ({ kind: "net", name, full, words: full === join(at, name) ? "a net" : `a net (${name} in ${levelName(at)})`, where: `Net in ${levelName(at)}` });

  // What is at a place, `{ at, what }` as the circuit plugin has it: `what` is `{ part }` or `{ net, full }`, and without it the
  // level itself is meant. undefined: there is nothing
  async function of({ at = "", what }) {
    if (what && what.net !== undefined) {
      const one = what.full ? { whole: what.full } : await circuit.ask("net", at, what.net, 0);
      return net(at, what.net, one.whole);
    }
    const level = await circuit.ask("children", at);
    if (level.error) return undefined;
    if (what) {
      const e = level.elements.find((one) => one.name === what.part), kind = e && circuit.library().Schematic.kindOf(e);
      return e && (kind === "block" ? block(at, e.name, e.cell || e.model) : device(at, e.name, kind, e.model || e.cell));
    }
    if (!level.path) return whole();
    if (/^\(/.test(level.path) || level.path === level.top) return { ...cell(level.cell), full: level.path };
    const dot = level.path.lastIndexOf(".");
    return block(level.path.slice(0, Math.max(0, dot)), level.path.slice(dot + 1), level.cell);
  }
  // The same for a name, as the agent knows it: `XLDO.XAMP`, `error_amp`, `ldo.sp:67`
  async function named(name) {
    if (/:\d+/.test(name)) return { kind: "text", name: path.basename(name), full: name, words: "a place in the text", where: "Text" };
    if (!circuit.state()) return undefined;
    if (!name || name === whole().full) return whole();
    const one = await tools.resolve(name);
    return one && (one.cell && one.cell.toLowerCase() === name.toLowerCase() ? cell(one.cell) : of(one));
  }
  // Where it is: `{ at, what }`. undefined: the netlist that is open does not have it
  const placeOf = async (full) => (!circuit.state() ? undefined : full === whole().full ? { at: "" } : tools.resolve(full));

  // What the person has in front: what is selected in the drawing, and the level that is open
  async function here() {
    const now = circuit.state();
    if (!now) return [];
    const { level, selected } = now, all = await Promise.all([selected && of({ at: level.path, what: selected }), of({ at: level.path })]);
    return all.filter(Boolean);
  }
  const unique = (all) => all.filter((one, k) => all.findIndex(({ full }) => full === one.full) === k);
  const rowOf = (r) => (r.kind === "cell" ? cell(r.name, r.copies) : r.kind === "net" ? net(r.path, r.name) : r.kind === "block" ? block(r.path, r.name, r.of) : device(r.path, r.name, r.kind, r.of));
  // What fits a part of a name; without one what is near
  async function find(text) {
    const now = circuit.state(), part = text.replace(/[\t\r\n]+/g, " ").trim();
    if (!now) return [];
    if (part) {
      const { rows = [] } = await circuit.ask("find", part, MOST, now.level.path), isWhole = [whole().name, "top circuit", "whole netlist"].some((name) => name.toLowerCase().includes(part.toLowerCase()));
      return unique([...(isWhole ? [whole()] : []), ...rows.map(rowOf)]);
    }
    const levels = await tools.levelsAt([""]), blocksOf = ({ path: at, elements, definitions }) => elements.filter((e) => e.kind === "instance" && !e.device).slice(0, 12).map((e) => (definitions ? cell(e.name) : block(at, e.name, e.cell || e.model)));
    return unique([...(await here()), whole(), ...levels.reverse().flatMap(blocksOf)]).slice(0, MOST);
  }

  // What stands at the end of a message that has these names in it
  function noteOf(all) {
    const now = circuit.state();
    return all.length ? `\n\n(${now ? `From the netlist ${path.basename(now.deck)}: ` : ""}${unique(all).map((one) => `${one.full} is ${one.words}`).join("; ")})` : "";
  }
  // The message for the agent. `parts`: texts, and what is cited between them
  function textOf(parts) {
    const all = parts.filter((one) => typeof one !== "string"), isAlone = all.length > 0 && !parts.some((one) => typeof one === "string" && one.trim());
    return `${isAlone ? "Explain " : ""}${parts.map((one) => (typeof one === "string" ? one : one.full)).join("")}`.trim() + noteOf(all);
  }
  return { of, named, placeOf, here, find, noteOf, textOf };
}

module.exports = { citesOf };
