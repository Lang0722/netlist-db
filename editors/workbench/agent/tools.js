// What an agent can ask about the circuit that is open. The answers are for a model to read: short, and close to a netlist.
//
// `circuit` is the interface of the circuit plugin (the end of its extension.js). `folder()`: where the agent works; files in
// it are named from there.
const fs = require("fs");
const path = require("path");

const SIGNS = [[1e12, "t"], [1e9, "g"], [1e6, "meg"], [1e3, "k"], [1, ""], [1e-3, "m"], [1e-6, "u"], [1e-9, "n"], [1e-12, "p"], [1e-15, "f"], [1e-18, "a"]];
// A number as a netlist writes it, `2.5u`. (A formula stays as it is)
function si(x, digits = 6) {
  if (typeof x !== "number" || !x || !Number.isFinite(x)) return x === null ? "?" : String(x);
  const [size, sign] = SIGNS.find(([one]) => Math.abs(x) >= one * 0.9999995) || [];
  return size === undefined ? x.toExponential(3) : `${+(x / size).toPrecision(digits)}${sign}`;
}
const join = (above, name) => (above ? `${above}.${name}` : name);
const lower = (text) => String(text).toLowerCase();
const count = (n, one, many = one + "s") => `${n} ${n === 1 ? one : many}`;
const GROUND = /^(gnd!?|ground)$/i;
const MOST = 30000; // letters of an answer
const cut = (text) => (text.length > MOST ? `${text.slice(0, text.lastIndexOf("\n", MOST))}\n… cut here: ask for a smaller part.` : text);

const ABOUT = `The person designs circuits. They have a netlist open in the Circuit Workbench and see it as a schematic, one level at a time. The tools circuit_… know the circuit: all files are read, parameters are calculated, and nets are followed through all levels. Prefer them to reading files when you want to know what is connected to what. They see the netlist as it is saved.

A path names an instance level by level, X1.X2.M3. A net has the path of the highest level it is in: XLDO.gate. The ground is the net 0 in the answers, also where the netlist writes gnd or gnd!. In a file that only defines cells the path begins with a top cell (TOPCELL.X1), and that of a cell that nothing uses with its name in parentheses. A netlist from Virtuoso puts a letter before the names of the schematic there: /I0/M7 is xi0.mm7. All tools take both.

They can cite a part of the netlist in a message. Then its full name stands there, and the end of the message says what it is: (From the netlist ldo.sp: XLDO.XAMP is a block of the cell error_amp).

When they ask what a block, a cell or the whole circuit does, look at its level first, and one level down where the answer lies there. Say what it is, by the name that designers have for it, what it does here, and what in the connections shows that. Then how it works: which devices form which part, what sets the currents, the way of the signal. Of a top circuit say what each block is for and how they work together, and offer to go into one of them.

The names in your answer are links for the person, and the drawing lights them up. Write names in backticks: \`XLDO.gate\`. A full path is always right. A short name (M3) leads to the level that you looked at last: so write the paths in an answer about several levels.

When you explain a place, show it with circuit_show: the person then sees it lit in the drawing. Do that for the place that matters most, not for each one that you mention.

The drawing here is made from the netlist. If Virtuoso wrote the netlist, the schematic that the designer drew is there: the button Virtuoso above the drawing opens it, with what is selected here, and a right click on the empty drawing shows here what is selected there. A change of the netlist is not in that schematic yet, and it is gone when Virtuoso writes the netlist again. The corner of the drawing tells the person so, and the button "Update Virtuoso …" there brings it over: values, models, connections, new devices and those that go. New cells and new pins of a cell have to be drawn in Virtuoso first, and analyses, options and parameters are set in ADE. Only the person can do all this: tell them how when they want to go from one to the other, and when a change that you made needs something by hand there.`;

// Commands of the person, by their names after the slash
const PROMPTS = [
  { name: "explain", description: "explain what is selected, or the level that is open", text: `Explain to me what the end of this message names. If it names nothing, explain what is selected in the schematic, or else the level that is open.

Say first, in one or two sentences, what it is, what it does here, and what shows that. Then how it works: which devices form which part, what sets the currents, where the signal comes in and where it goes. Then what is worth to know about it: ratios, unusual sizes, what the checks say, and the operating point if there is one. For a net: what drives it, what it controls, and what else hangs on it. Stay under 40 lines.` },
  { name: "checks", description: "go through what may be a mistake in the netlist", text: `Go through the checks of the open netlist with me: all of them, or those of what the end of this message names. Look at the circuit around each one, and tell apart what is a mistake, what is intended here, and what only the designer can decide.

Report the mistakes first, each with its place, what goes wrong because of it, and the change that corrects it. Checks that are alike belong together in one point. Change nothing yet: ask me at the end which of them you shall correct.` },
  { name: "complete", description: "complete the netlist at the cursor", text: `Complete the netlist: at the place that the end of this message names, or else where my cursor is. Look first at what is begun there: which ports and nets have no connection yet, what the comments announce, and how the neighbours are written. If it is clear what belongs there, write it. If not, ask me one question.` },
  { name: "testbench", description: "write a testbench for the cell that is open or selected", text: `Write a testbench for the cell that the end of this message names, or else for the one that is selected or open. Make it a file of its own beside the netlist that includes the netlist, and give it supplies, bias, inputs, loads, analyses and measurements that fit what the cell is. Take the models, the corner, the options and the supply voltages from the open netlist where it has them.

Tell me first in a few lines what it measures and what you had to assume.` },
];

function toolsOf(circuit, folder) {
  const library = () => circuit.library(), kindOf = (e) => library().Schematic.kindOf(e);
  const ask = (...question) => circuit.ask(...question.map((field) => String(field).replace(/[\t\r\n]+/g, " ").trim()));
  // The same, kept until the netlist or its operating point is another one
  const kept = new Map();
  let ofNow = "";
  function once(...question) {
    const { version, result } = circuit.state(), now = `${version} ${result && `${result.file} ${result.open}`}`, key = question.join("\t");
    if (now !== ofNow) kept.clear();
    ofNow = now;
    if (!kept.has(key)) kept.set(key, ask(...question));
    return kept.get(key);
  }
  // The answer of the engine; its error is thrown, in words
  async function know(...question) {
    const answer = await ask(...question);
    if (answer.error) throw new Error(answer.error);
    return answer;
  }
  const fileName = (file) => { const way = path.relative(folder(), file); return way && !way.startsWith("..") ? way : file; };
  const place = (file, line) => `${fileName(file || circuit.state().deck)}:${line}`;
  const levelName = (at) => at || "the top level";

  // ---------------------------------------------------------------- names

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
  // (a source is often called as its net, `VREF vref 0`: then the one that is spelled so is meant)
  function inLevel(level, name) {
    const key = GROUND.test(name) ? "0" : lower(name), { elements, nets } = indexOf(level), e = elements.get(key), net = nets.get(key);
    return e && (e.name === name || net !== name) ? { at: level.path, what: { part: e.name }, element: e } : net === undefined ? undefined : { at: level.path, what: { net } };
  }
  // The same for a name as the schematic in Virtuoso has it
  function inSchematic(level, name) {
    const element = indexOf(level).inner.get(lower(name));
    return inLevel(level, name) || (element && { at: level.path, what: { part: element.name }, element });
  }
  // The end of a path of such names from this level on: `/I0/M7`, or `I0.M7`
  async function follow(level, path) {
    let at = level, found;
    for (const [k, name] of path.split(path.includes("/") ? "/" : ".").filter(Boolean).entries()) {
      if (k) at = found.element ? await once("children", join(at.path, found.element.name)) : {};
      found = inSchematic(at, name);
      if (!found) return undefined;
    }
    return found;
  }
  const first = async (all, find) => { for (const one of all) { const found = await find(one); if (found) return found; } return undefined; };

  const isDeck = (name) => lower(name) === lower(path.basename(circuit.state().deck)); // (so the top circuit is cited)
  // What a name means: `{ at, what, element, cell }`, the path of a level, `{ part }` or `{ net }` in it, and for a cell or the
  // top level only the level. The name can be one of the level that is open (or of the first of `levels` that has it), a path
  // from the top or from there, or that of a cell. undefined: nothing has it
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
    const top = levels.some((one) => one.path) && inLevel(await once("children", ""), name);
    if (top) return top;
    const cells = await once("cells"), cell = !cells.error && cells.find((one) => lower(one.cell) === lower(name));
    if (cell) return { at: cell.first, cell: cell.cell };
    const net = await once("net", levels[0].path, name, 0);
    return net.error ? undefined : { at: net.home, what: { net: net.name } };
  }
  // A name of the schematic: a path is one from the top, unless there is none. What is left can come from a testbench around this
  // netlist, or from another tool: if it means one place only
  async function drawn(name, levels) {
    const top = await once("children", ""), isPath = /[./]/.test(name), found = await first(isPath ? [top, ...levels] : [...levels, top], (one) => inSchematic(one, name) || follow(one, name));
    if (found || !/[./(]/.test(name)) return found;
    const { rows = [], total } = await once("find", name, 2, levels[0].path), [one] = rows;
    return total !== 1 ? undefined : one.kind === "cell" ? { at: one.path, cell: one.cell } : inLevel(await once("children", one.path), one.name);
  }
  async function find(name, near) {
    const one = await resolve(name, near === undefined ? undefined : [await know("children", near)]);
    if (one) return one;
    const { rows = [] } = await ask("find", String(name).split(/[./]/).pop() || name, 8, circuit.state().level.path);
    throw new Error(`Nothing in the netlist is called ${name}.${rows.length ? ` Similar names: ${rows.map((r) => (r.kind === "cell" ? `cell ${r.name}` : join(r.path, r.name))).join(", ")}` : ""}`);
  }
  const levelIn = ({ at, what, element }) => (what && element && element.cell ? join(at, what.part) : at); // of a block the one in it
  // For the names in an answer (names.js). The path of the level that a name leads to; undefined: there is none
  const pathOf = async (name) => { const one = circuit.state() && (await resolve(name).catch(() => undefined)); return one && levelIn(one); };
  // The levels with these paths, if they are there, and at the end the one that is open
  async function levelsAt(paths) {
    const all = [...new Set(await Promise.all(paths))].filter((at) => at !== undefined);
    return [...(await Promise.all(all.map((at) => once("children", at)))).filter((one) => !one.error), circuit.state().level];
  }
  async function isElementOrCell(name, levels) {
    const cells = await once("ports");
    return levels.some((one) => indexOf(one).elements.has(lower(name))) || (!cells.error && cells.some((one) => lower(one.cell) === lower(name)));
  }
  // The level that a name means: that of an instance or a cell, or the one that is open
  async function levelOf(name) {
    if (name === undefined || name === null) return circuit.state().level;
    if (/^(|top|the top level)$/i.test(String(name).trim()) || isDeck(String(name).trim())) return know("children", "");
    const own = await ask("children", name);
    if (!own.error) return own;
    const { at, what, element } = await find(name);
    if (what && what.net !== undefined) throw new Error(`${name} is a net. circuit_net tells what is on it.`);
    if (what && !(element || {}).cell) throw new Error(`${name} is a device: there is nothing in it.`);
    return know("children", what ? join(at, what.part) : at);
  }

  // ------------------------------------------------------------- elements

  const isMos = (kind) => /^(nmos|pmos|mosfet)$/.test(kind);
  function pointOf(e, kind) {
    if (!e.op) return "";
    if (kind === "block") return (e.op.into ? (e.pins || []).flatMap(([, net, way], k) => (way === "supply" && e.op.into[k] ? [`${si(e.op.into[k], 4)} from ${net}`] : [])) : []).join(", ");
    const { region, ...rest } = e.op, names = isMos(kind) ? ["id", "vgs", "vds", "vbs", "vth", "vdsat", "gm", "gds"].filter((name) => rest[name] || (name !== "vbs" && rest[name] === 0)) : Object.keys(rest);
    return [region, ...names.map((name) => `${name}=${si(rest[name], 4)}`)].filter(Boolean).join(" ");
  }
  const inOrder = ({ elements = [], file }) => (elements.every((e) => !e.file || e.file === file) ? [...elements].sort((a, b) => a.line - b.line) : elements); // as the netlist has them
  // An element in a line, `MN1 d=out g=in s=tail b=vss nch w=10u l=200n | saturation id=20u …`
  function lineOf(e) {
    const kind = kindOf(e), pins = e.pins || [], isNamed = pins.some(([pin]) => !/^n?\d+$/i.test(pin));
    const what = kind === "block" ? e.cell || `${e.model || "a cell"} (the netlist does not have it)` : e.model || e.cell;
    const values = Object.entries({ ...e.params, ...e.given, ...e.passed }).map(([name, x]) => `${name}=${si(x)}`);
    const wave = e.wave && `${e.wave}(${(e.values || []).map((x) => si(x)).join(" ")}${e.numbers > (e.values || []).length ? " …" : ""})`;
    const kindWord = !what && !/^(resistor|capacitor|inductor|vsource|isource|block)$/.test(kind) ? library().Words.kind(kind) : undefined, point = pointOf(e, kind);
    return [e.name, ...pins.map(([pin, net]) => (isNamed ? `${pin}=${net}` : net)), what, kindWord && `(${kindWord})`, ...values, wave, (e.controls || []).length && `controlled by ${e.controls.join(", ")}`, point && `| ${point}`].filter(Boolean).join(" ");
  }
  function matchesOf({ matches = [] }) {
    const { Words } = library();
    return matches.map((one) => {
      const { title, ratio, branches } = Words.match(one);
      return one.kind === "mirror" ? `${title} ${branches.map(([names]) => names.join("+")).join(" : ")} = ${ratio}` : `${title} ${branches.map(([names]) => names.join("+")).join(", ")} (${ratio})`;
    });
  }
  const checkLine = (c) => `${c.level}: ${c.title}. ${c.more} [${[c.element ? join(c.path, c.element) : levelName(c.path), c.cell && `cell ${c.cell}`, c.copies > 1 && `${c.copies} copies`, c.line && place(c.file, c.line)].filter(Boolean).join(", ")}]`;

  // ------------------------------------------------------------- the answers

  async function overview() {
    const { deck, files, result, changes } = circuit.state(), [top, cells, checks, made, about] = await Promise.all([know("children", ""), know("cells"), know("checks"), know("content", ""), simulation()]);
    const own = cells.filter((one) => !one.device), isLibrary = top.definitions, listed = [...own].sort((a, b) => b.mosfets - a.mosfets).slice(0, 120);
    const elements = inOrder(top), few = elements.slice(0, 80);
    return [
      `Netlist: ${deck}`, files.length > 1 && `It includes ${count(files.length - 1, "file")}: ${files.filter((file) => file !== deck).slice(0, 30).map(fileName).join(", ")}${files.length > 31 ? " …" : ""}`,
      `${count(top.mosfets ?? own.reduce((sum, one) => Math.max(sum, one.mosfets), 0), "transistor")}, ${count(own.length, "cell")}${made.rows && made.rows.length ? `. Devices: ${made.rows.slice(0, 30).map((r) => `${r.count} ${r.model || r.kind}`).join(", ")}` : ""}`,
      "", isLibrary ? "The file only defines cells. Its top cells:" : "Top level:", ...few.map((e) => (isLibrary ? `${e.name} (${count(e.mosfets, "transistor")})` : `${e.line} ${lineOf(e)}`)), elements.length > few.length && `… and ${elements.length - few.length} more (circuit_level with path "")`,
      "", `Cells, by size${own.length > listed.length ? `, the first ${listed.length}` : ""}:`, ...listed.map((one) => `${one.cell}: ${count(one.mosfets, "transistor")}, ${one.copies ? `used ${count(one.copies, "time")}, first at ${one.first}` : "nothing uses it"}`),
      "", `Checks: ${count(checks.errors, "error")}, ${count(checks.warnings, "warning")}, ${count(checks.notes, "note")}`, about, changes && `It is compared with ${changes.file || changes.name} (circuit_compare)`, result ? undefined : "No operating point of a simulation is shown.",
    ].filter((line) => line !== undefined && line !== false).join("\n");
  }

  async function level({ path: name, first = 1 }) {
    const one = await levelOf(name), { ports = [] } = one, elements = inOrder(one), from = Math.max(1, first), some = elements.slice(from - 1, from + 199), [{ rows = [] }, cells] = await Promise.all([ask("checks"), ask("cells")]), { result } = circuit.state();
    if (one.definitions) return `This file only defines cells. Its top cells:\n${elements.map((e) => `${e.name} (${count(e.mosfets, "transistor")})`).join("\n")}`;
    const all = (Array.isArray(cells) && cells.find((c) => c.cell === one.cell && c.copies > one.copies) || one).copies, each = count(one.mosfets, "transistor"); // (`one.copies`: with the same parameters)
    const matches = matchesOf(one), mine = rows.filter((c) => c.definition === one.definition).slice(0, 40), volts = Object.entries(one.volts || {}), given = Object.entries({ ...one.defaults, ...one.passed });
    return cut([
      one.path ? `${one.path} is ${one.path === one.top || /^\(/.test(one.path) ? "the cell itself" : "an instance"} of the cell ${one.cell} (${place(one.file, one.line)}): ${each}${all > 1 ? ` each, and ${all} copies in the circuit${all > one.copies ? `, ${one.copies} of them with these parameters` : ""}` : "; the circuit has it once"}.` : `The top level of ${circuit.state().deck}: ${count(one.mosfets, "transistor")} in all.`,
      ports.length > 0 && `Ports in their order: ${ports.map(([name, above, way]) => `${name}${above && lower(above) !== lower(name) ? ` = ${above}` : ""} (${way})`).join(", ")}`,
      given.length > 0 && `Parameters: ${given.map(([name, x]) => `${name}=${si(x)}${one.passed && name in one.passed ? "" : " (default)"}`).join(", ")}`,
      `Elements${some.length < elements.length ? `, ${from} to ${from - 1 + some.length} of ${elements.length}` : ""}, with their lines${some.some((e) => e.op) ? `, and behind | the operating point of ${path.basename(result.file)}` : ""}:`, ...some.map((e) => `${e.file && e.file !== one.file ? place(e.file, e.line) : e.line} ${lineOf(e)}`),
      matches.length > 0 && `To match: ${matches.join("; ")}`, volts.length > 0 && volts.length <= 200 && `Voltages: ${volts.map(([net, x]) => `${net}=${si(x, 4)}`).join(" ")}`,
      mine.length > 0 && `Checks here:\n${mine.map(checkLine).join("\n")}`,
    ].filter(Boolean).join("\n"));
  }

  async function text({ path: name, first = 1 }) {
    const found = name === undefined ? { at: circuit.state().level.path } : await find(name);
    if (found.what && found.what.net !== undefined) throw new Error(`${name} is a net. circuit_net tells what is on it.`);
    const inner = !found.what ? found.at : (found.element || {}).cell ? join(found.at, found.what.part) : undefined, one = await know("children", inner === undefined ? found.at : inner);
    const { deck } = circuit.state(), file = (inner === undefined && found.element && found.element.file) || one.file || deck, lines = (await fs.promises.readFile(file, "utf8")).split(/\r?\n/);
    let [start, end] = [one.line || 1, lines.length];
    if (inner === undefined) start = Math.max(1, (found.element || {}).line - 3); // a device: some lines around it
    if (inner === undefined) end = Math.min(lines.length, start + 7);
    else if (one.line) {
      let depth = 0;
      for (end = start; end < lines.length; end++) { // to its own .ends
        if (/^\s*\.(subckt|macro)\b/i.test(lines[end - 1])) depth++;
        if (/^\s*\.(ends|eom)\b/i.test(lines[end - 1]) && --depth === 0) break;
      }
    }
    const from = start + Math.max(1, first) - 1, last = Math.min(end, from + 399);
    return cut(`${place(file, from)} to ${last}${last < end ? ` of ${end} (go on with first: ${last - start + 2})` : ""}\n${lines.slice(from - 1, last).map((line, k) => `${String(from + k).padStart(6)}\t${line}`).join("\n")}`);
  }

  async function net({ net: name, path: near }) {
    const at = near === undefined ? undefined : (await levelOf(near)).path, found = await find(name, at);
    if (!found.what || found.what.net === undefined) throw new Error(`${name} is ${found.what ? "an element" : "a cell or a level"}, not a net.`);
    const one = await know("net", found.at, found.what.net, 60), { volts = {} } = await ask("children", found.at), x = (volts || {})[found.what.net];
    const WORDS = { drives: "Drains, sources, supplies", gates: "Gates", passives: "Resistors, capacitors and others", bulks: "Bulks", unknowns: "Pins of cells that are not in the netlist" };
    const lines = Object.entries(WORDS).flatMap(([key, words]) => {
      const all = one.ends[key] || [], total = one.counts[key];
      return total ? [`${words} (${total}): ${all.map((e) => `${join(e.path, e.name)} ${e.pin} (${e.kind})`).join(", ")}${total > all.length ? ` … and ${total - all.length} more` : ""}`] : [];
    });
    return cut([`${one.whole}${one.kind !== "net" ? ` (${one.kind})` : ""}, all that is on it in all levels:`, ...lines, !lines.length && "Nothing is on it.", x !== undefined && `Voltage in the operating point: ${si(x, 5)}`].filter(Boolean).join("\n"));
  }

  async function search({ text: part }) {
    const { rows, total } = await know("find", part, 100, circuit.state().level.path);
    if (!total) return `Nothing has a name like ${part}. A part of a name is enough, and * and ? stand for any letters.`;
    return [`${total} found${total > rows.length ? `, the first ${rows.length}` : ""}. Of a cell that is used often only one copy is listed:`, ...rows.map((r) => (r.kind === "cell" ? `cell ${r.name}, first at ${r.path}, ${count(r.copies, "copy", "copies")}` : `${join(r.path, r.name)} ${r.kind}${r.of ? ` ${r.of}` : ""}${r.cell ? `, in cell ${r.cell}` : ""}${r.copies > 1 ? `, ${r.copies} copies` : ""}`))].join("\n");
  }

  async function uses({ cell }) {
    const one = await levelOf(cell);
    if (!one.cell) throw new Error("The top level is used nowhere: it uses the others");
    const { rows, total } = await know("uses", one.definition, 200), copies = total > rows.length ? undefined : rows.reduce((sum, r) => sum + r.copies, 0);
    return [`${one.cell} (${place(one.file, one.line)}) stands in ${count(total, "place")} of the netlist${copies ? `, ${count(copies, "copy", "copies")} in the circuit` : ""}:`, ...rows.map((r) => `${join(r.path, r.name)}, ${r.cell ? `in cell ${r.cell}` : "at the top level"}${r.copies > 1 ? `, ${r.copies} copies` : ""}`), total > rows.length && `… and ${total - rows.length} more`].filter(Boolean).join("\n");
  }

  async function devices({ path: name, where = "", first = 1 }) {
    const { Devices } = library(), one = await levelOf(name ?? ""), { cells, unlisted } = await know("devices", one.path, 50000);
    const wanted = where.replace(/\s+(and|&&)\s+|\s*,\s*/gi, " "), [open] = /\S*(<=|>=|!=|<|>|=)\s*$/.exec(wanted) || []; // (one without a number is left out in the table: there it is being typed)
    const rows = cells.flatMap(({ devices, ...place }) => devices.map((e) => Devices.rowOf(e, place))), { test, fault } = open ? { fault: `${open.trim()} has no value` } : Devices.filterOf(wanted, rows);
    if (fault) throw new Error(`${fault}. The filter takes parts of names and conditions, as nch l<40n m>=2 net=vout`);
    const found = rows.filter(test), from = Math.max(1, first), some = found.slice(from - 1, from + 199), out = [];
    out.push(`${found.length} of ${count(rows.length, "device")} in ${levelName(one.path)} and below${where ? ` fit ${where}` : ""}${some.length < found.length ? `, ${from} to ${from - 1 + some.length}` : ""}. Those of a cell that is used often are listed once:`);
    let last;
    for (const r of some) {
      if (r.path !== last) out.push(`${levelName(r.path)}${r.cell ? ` (cell ${r.cell}${r.copies > 1 ? `, ${r.copies} copies` : ""})` : ""}:`);
      last = r.path;
      out.push(`  ${r.element.line} ${lineOf(r.element)}`);
    }
    if (unlisted) out.push(`(${count(unlisted, "block")} have no cell in the netlist, or more devices than can be listed)`);
    return cut(out.join("\n"));
  }

  async function checks({ path: name, first = 1 } = {}) {
    const all = await know("checks"), one = name === undefined ? undefined : await levelOf(name), rows = one ? all.rows.filter((c) => c.definition === one.definition) : all.rows, from = Math.max(1, first), some = rows.slice(from - 1, from + 79);
    if (!rows.length) return "The checks find nothing.";
    return cut([one ? `${count(rows.length, "check")} in ${one.cell ? `the cell ${one.cell}` : "the top level"}:` : `${count(all.errors, "error")}, ${count(all.warnings, "warning")}, ${count(all.notes, "note")}${some.length < rows.length ? `, here ${from} to ${from - 1 + some.length} of ${rows.length}` : ""}:`, ...some.map(checkLine)].join("\n"));
  }

  async function simulation() {
    const { Words } = library(), { result } = circuit.state(), { analyses, params, measures, temperatures } = await know("simulation"), names = result && Words.points(result.points);
    const commands = [...analyses, ...measures].map((one) => `${one.text} (${place(one.file, one.line)})`);
    return [
      commands.length ? `What is simulated:\n${commands.slice(0, 60).join("\n")}${commands.length > 60 ? "\n…" : ""}` : "The netlist has no analysis.", temperatures.length > 0 && `Temperature: ${temperatures.join(", ")} °C`,
      params.length > 0 && `Parameters: ${params.slice(0, 80).map((one) => `${one.name}=${one.text}`).join(", ")}${params.length > 80 ? " …" : ""}`,
      result && [`Operating point: ${result.file}, ${names.length > 1 ? `point ${result.open + 1} of ${names.length}: ` : ""}${names[result.open]}${result.power !== undefined ? `, power ${si(result.power, 4)} W` : ""}`, result.isOld && "The netlist was changed after this simulation: the values can be those of other sizes.", result.odd > 0 && `${count(result.odd, "device")} do not fit the netlist: it can be the simulation of another version.`, !result.points[result.open].devices && "It has only the voltages of the nets: the netlist needs the command .op for the devices."].filter(Boolean).join(" "),
    ].filter(Boolean).join("\n");
  }

  async function compare({ file }) {
    const { Words } = library(), { deck, changes: known } = circuit.state(), name = file && path.resolve(folder(), file);
    if (!name && !known) throw new Error("No other version is open. Give the file of one.");
    const changes = name ? { ...(await know("compare", name)), file: name } : known;
    if (name) circuit.compare(name); // the person sees it, too
    const cells = changes.cells.slice(0, 60).map(({ cell, path: at, copies, rows, count: number, ports, defaults = [] }) => [
      `${cell ? `Cell ${cell}` : "The top level"}${at ? ` (${at}${copies > 1 ? `, ${copies} copies` : ""})` : ""}: ${count(number, "difference")}`,
      ports && `  ports: ${[ports.new.length && `new ${ports.new.join(" ")}`, ports.gone.length && `gone ${ports.gone.join(" ")}`, ports.order && "another order"].filter(Boolean).join(", ")}`,
      ...defaults.map(([name, was, now]) => `  parameter ${name}: ${was || "none"} → ${now || "none"}`),
      ...rows.slice(0, 60).map((r) => `  ${r.is} ${r.element}${r.line ? ` (line ${r.line})` : ""}: ${r.is === "new" || r.is === "gone" ? r.about : [...Words.changes(r).map(([what, was, now]) => `${what} ${was || "none"} → ${now || "none"}`), r.layout && "values of the layout"].filter(Boolean).join("; ")}`),
      rows.length > 60 && `  … ${rows.length - 60} more`]);
    const others = [["New cells", changes.new], ["Cells that are gone", changes.gone]].filter(([, all]) => all.length).map(([words, all]) => `${words}: ${all.slice(0, 100).map((one) => one.cell || "the top level").join(", ")}`);
    const commands = [...changes.params, ...changes.lines.map(([was, now]) => ["line", was, now])].map(([name, was, now]) => `${name}: ${was || "none"} → ${now || "none"}`);
    const said = [...cells.flat(), ...others, ...commands].filter(Boolean);
    return cut([`${deck}, compared with the older ${changes.file || changes.name} (was → now):`, ...(said.length ? said : ["The circuit is the same."])].join("\n"));
  }

  async function open({ file }) {
    const name = path.resolve(folder(), file), was = circuit.state();
    await fs.promises.access(name, fs.constants.R_OK).catch(() => { throw new Error(`There is no file ${name} that can be read.`); });
    await circuit.open(name);
    const now = circuit.state();
    if (!now || (now.deck !== name && (!was || now.deck === was.deck))) throw new Error(`${file} was not opened: the window tells why.`);
    return overview();
  }

  const wordsFor = ({ at, what, cell }) => (what ? `${what.part || `the net ${what.net}`} in the schematic of ${levelName(at)}` : `the schematic of ${levelName(at)}${cell ? ` (cell ${cell})` : ""}`);
  async function show({ name, inside }) {
    const found = await find(name), into = levelIn(found), one = inside && into !== found.at ? { at: into } : found, why = await circuit.show(one.at, one.what);
    if (why) throw new Error(why);
    return `The person now sees ${wordsFor(one)}.`;
  }

  const string = (description) => ({ type: "string", description }), number = (description) => ({ type: "integer", minimum: 1, description });
  // `files`: those of its arguments that name a file. The agent asks the person first, if it is not one of theirs
  const tool = (run, name, description, properties, required = [], files = []) => ({ name: `circuit_${name}`, description, schema: { type: "object", properties, required, additionalProperties: false }, readOnly: true, files, run });
  const LEVEL = "Path of an instance (X1.X2) or name of a cell; \"\" is the top level. Without it: the level that the person has open";
  const tools = [
    tool(overview, "overview", "The netlist that is open: its files, the top level, all cells with their sizes, what is simulated, and how many checks there are. Begin with it when you do not know the netlist yet.", {}),
    tool(level, "level", "One level of the circuit: the ports with the nets that they are connected to above, every element with its nets and calculated values, mirrors and differential pairs, the operating point if there is one, and the checks of this cell. At most 200 elements at a time.", { path: string(LEVEL), first: number("The first element to list, from 1") }),
    tool(net, "net", "Everything that is on a net, through all levels of the hierarchy: drains, sources, gates, resistors, capacitors, bulks.", { net: string("Its full name (XLDO.gate), or its name in the open level or in that of `path`"), path: string("The level in which the net has this name") }, ["net"]),
    tool(search, "find", "Finds instances, devices, nets and cells by a part of the name or of the path. * and ? stand for any letters; paths may look as other tools write them: X1.X2.M3, /I1/I2/M3, v(x1.out).", { text: string("The name, or a part of it") }, ["text"]),
    tool(devices, "devices", "The devices in a level and in all levels below it, with their sizes, nets and operating points, those that fit a filter. For questions such as: which transistors are shorter than 40n, which are not in saturation, what hangs on vout.", { path: string("Path of an instance or name of a cell. Without it: the whole netlist"), where: string("Parts of names, and conditions that all must hold: nch l<40n m>=2 net=vout d=out region=linear id>10u margin<50m gm/id>15 w/l>100"), first: number("The first device to list, from 1") }),
    tool(uses, "uses", "Where a cell is used: all its instances.", { cell: string("Name of the cell") }, ["cell"]),
    tool(checks, "checks", "What looks like a mistake: missing cells and models, wrong numbers of pins, open gates and inputs, nets that nothing drives, bulks on the wrong supply, mirrors and pairs that do not match, and with an operating point those that are not in saturation. It is a first look at the netlist, no LVS or ERC, and some of it can be intended.", { path: string("Only those of this cell or instance"), first: number("The first one to list, from 1") }),
    tool(text, "text", "The lines of a cell in the netlist, from .subckt to .ends, with their numbers, or the lines around a device: to see comments and how it is written before you change it.", { path: string("Path of an instance or a device, or name of a cell. Without it: the cell that is open"), first: number("The first line of the cell to show, from 1") }),
    tool(simulation, "simulation", "What the netlist simulates: analyses, measurements, parameters, temperatures; and which operating point of HSPICE is shown.", {}),
    tool(compare, "compare", "What is different in the circuit from another version of the netlist, cell by cell: sizes, models, connections, new and missing devices. The person sees it in the schematic too.", { file: string("The file of the older version. Without it: the one that it is compared with already") }, [], ["file"]),
    tool(show, "show", "Shows a device, a block, a net or a cell to the person in the schematic, selected and lit.", { name: string("Path of an instance or a device (X1.M3), full name of a net, or name of a cell"), inside: { type: "boolean", description: "Of a block: show what is in it, not the block itself" } }, ["name"]),
    tool(open, "open", "Opens another netlist in the workbench, in place of the one that is open. Only when the person wants to see it.", { file: string("The file") }, ["file"], ["file"]),
  ];

  // The answer of a tool, `{ text, isError }`
  async function call(name, given = {}) {
    const one = tools.find((tool) => tool.name === name);
    if (!one) return { text: `There is no tool ${name}.`, isError: true };
    if (one.run !== open && !circuit.state()) return { text: "No netlist is open in the workbench. Open one with circuit_open if you know which, or ask the person to open one.", isError: true };
    try {
      return { text: await one.run(given || {}) };
    } catch (e) {
      return { text: `${e.message[0].toUpperCase()}${e.message.slice(1)}`, isError: true };
    }
  }

  // Where the person is, for the model. `cursor`: `{ file, line, text }` in the text of a netlist, `from` and `to` if lines are
  // selected there
  function context(cursor) {
    const now = circuit.state(), lines = [];
    if (now) {
      const { deck, level: one, selected, result, changes } = now, element = selected && selected.part !== undefined && one.elements.find((e) => e.name === selected.part);
      lines.push(`Netlist: ${deck}`, `Level that is open in the schematic: ${one.path ? `${one.path} (cell ${one.cell})` : "the top level"}`);
      if (element) lines.push(`Selected: ${join(one.path, element.name)}, line ${element.line}: ${lineOf(element)}`);
      else if (selected && selected.net !== undefined) lines.push(`Selected: the net ${selected.full}`);
      if (result) lines.push(`Operating point: ${result.file}`);
      if (changes) lines.push(`Compared with: ${changes.file || changes.name}`);
    }
    if (cursor) lines.push(`Cursor: ${cursor.file}:${cursor.line}${cursor.text.trim() ? `: ${cursor.text.trim().slice(0, 200)}` : " (an empty line)"}${cursor.from ? ` (selected: line ${cursor.from}${cursor.to > cursor.from ? ` to ${cursor.to}` : ""})` : ""}${cursor.isDirty ? " (the file has changes that are not saved)" : ""}`);
    return lines.join("\n");
  }

  return { about: ABOUT, prompts: PROMPTS, tools: tools.map(({ run, ...one }) => one), call, context, resolve, pathOf, levelsAt, isElementOrCell, wordsFor };
}

// What a change did to the checks: `before` and `after` are answers to `checks`
function differenceOf(before, after) {
  const keyOf = (c) => lower([c.kind, c.cell, c.element, c.net, c.title].join("\t")), known = (all) => new Set((all.rows || []).map(keyOf)), [was, now] = [known(before), known(after)];
  return { added: (after.rows || []).filter((c) => !was.has(keyOf(c))), gone: (before.rows || []).filter((c) => !now.has(keyOf(c))) };
}
// The same in words, for the agent
function newsOf(before, after) {
  const { added, gone } = differenceOf(before, after);
  const list = (all) => all.slice(0, 12).map((c) => `- ${c.level}: ${c.title}. ${c.more} (${[c.element ? join(c.path, c.element) : levelNameOf(c), c.line && `line ${c.line}`].filter(Boolean).join(", ")})`).join("\n") + (all.length > 12 ? `\n- … and ${all.length - 12} more` : "");
  const said = [added.length > 0 && `The checks find ${added.length} new:\n${list(added)}`, gone.length > 0 && `Gone from the checks: ${gone.length}\n${list(gone)}`].filter(Boolean);
  return said.length ? said.join("\n") : "The checks find nothing new.";
}
const levelNameOf = (c) => c.path || "the top level";

module.exports = { toolsOf, differenceOf, newsOf, si };
