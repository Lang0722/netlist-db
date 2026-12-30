// What an agent can ask about the circuit that is open. The answers are for a model to read: short, and close to a netlist.
//
// `circuit` is the interface of the circuit plugin (the end of its extension.js). `folder()`: where the agent works; files in
// it are named from there.
const fs = require("fs");
const path = require("path");
const { ABOUT, PROMPTS } = require("./about");
const { questionsOf, placesOf, isWhole, join, lower, levelName } = require("./places");

const SIGNS = [[1e12, "t"], [1e9, "g"], [1e6, "meg"], [1e3, "k"], [1, ""], [1e-3, "m"], [1e-6, "u"], [1e-9, "n"], [1e-12, "p"], [1e-15, "f"], [1e-18, "a"]];
// A number as a netlist writes it, `2.5u`. (A formula stays as it is)
function si(x, digits = 6) {
  if (typeof x !== "number" || !x || !Number.isFinite(x)) return x === null ? "?" : String(x);
  const [size, sign] = SIGNS.find(([one]) => Math.abs(x) >= one * 0.9999995) || [];
  return size === undefined ? x.toExponential(3) : `${+(x / size).toPrecision(digits)}${sign}`;
}
const whole = (n) => n.toLocaleString("en-US");
const count = (n, one, many = one + "s") => `${whole(n)} ${n === 1 ? one : many}`;
const brackets = (...words) => (words.some(Boolean) ? ` (${words.filter(Boolean).join(", ")})` : "");
const bytes = (n) => (n < 1000 ? `${n} B` : n < 1e6 ? `${(n / 1e3).toPrecision(3)} kB` : n < 1e9 ? `${(n / 1e6).toPrecision(3)} MB` : `${(n / 1e9).toPrecision(3)} GB`);
const MOST = 30000; // letters of an answer
function cut(text) {
  const end = text.lastIndexOf("\n", MOST); // (a block with a thousand pins has one line, and it alone can be longer)
  return text.length > MOST ? `${text.slice(0, end > MOST / 2 ? end : MOST)}\n… cut here: ask for a smaller part.` : text;
}
const PAGE = { elements: 200, devices: 100, checks: 80, lines: 400 }; // how many of them are in one answer
const FEW = 40; // elements that the person has selected, and that are told with every message
// As many of these lines as fit into an answer, beside the other things that it tells
function fitting(lines, beside = 5000) {
  let size = beside;
  const end = lines.findIndex((line) => (size += line.length + 1) > MOST);
  return end < 0 ? lines : lines.slice(0, Math.max(1, end));
}
// Where a part of a list with `n` entries begins, as it was asked for
function startOf(first, n) {
  if (first > Math.max(1, n)) throw new Error(`the list has only ${count(n, "entry", "entries")}.`);
  return Math.max(1, first);
}
// The devices of a netlist are looked at in portions, as there can be millions, and not for longer than this (ms)
const PORTION = 50000, PATIENCE = 60000;

// The lines of a file from one on, `[number, text]`. (It can have more than a hundred megabytes: what is not asked for is no text here)
async function* linesOf(file, first) {
  const none = Buffer.alloc(0), text = (bytes) => bytes.toString("utf8").replace(/\r$/, "");
  let number = 1, begun = none;
  for await (const piece of fs.createReadStream(file, { highWaterMark: 1 << 20 })) {
    let start = 0;
    for (let end = piece.indexOf(10); end >= 0; end = piece.indexOf(10, start)) {
      if (number >= first) yield [number, text(Buffer.concat([begun, piece.subarray(start, end)]))];
      [start, begun] = [end + 1, none];
      number++;
    }
    if (number >= first) begun = Buffer.concat([begun, piece.subarray(start)]);
  }
  if (begun.length) yield [number, text(begun)];
}

function toolsOf(circuit, folder) {
  const library = () => circuit.library(), kindOf = (e) => library().Schematic.kindOf(e);
  const questions = questionsOf(circuit), { ask, know } = questions, places = placesOf(circuit, questions), { find, levelOf, levelIn, elementIn, wordsFor } = places;
  const fileName = (file) => { const way = path.relative(folder(), file); return way && !way.startsWith("..") ? way : file; };
  const place = (file, line) => `${fileName(file || circuit.state().deck)}:${line}`;

  // ------------------------------------------------------------- elements

  const isMos = (kind) => /^(nmos|pmos|mosfet)$/.test(kind);
  function pointOf(e, kind) {
    const value = (x) => si(Math.abs(x) < 1e-18 ? 0 : x, 4); // (the simulator writes `5.55e-88` for nothing)
    if (!e.op) return "";
    if (kind === "block") return (e.op.into ? (e.pins || []).flatMap(([, net, way], k) => (way === "supply" && e.op.into[k] ? [`${value(e.op.into[k])} from ${net}`] : [])) : []).join(", ");
    const { region, ...rest } = e.op, names = isMos(kind) ? ["id", "vgs", "vds", "vbs", "vth", "vdsat", "gm", "gds"].filter((name) => rest[name] || (name !== "vbs" && rest[name] === 0)) : Object.keys(rest);
    return [region, ...names.map((name) => `${name}=${value(rest[name])}`)].filter(Boolean).join(" ");
  }
  const inOrder = ({ elements = [], file }) => (elements.every((e) => !e.file || e.file === file) ? [...elements].sort((a, b) => a.line - b.line) : elements); // as the netlist has them

  // `800n`, also where the line has `8e-07`; of a formula both, `'2*wn'=800n` or `wn=400n`, or the formula alone if nobody can
  // calculate it
  function valueOf(x, calculated) {
    const number = library().Words.number(x ?? "");
    if (typeof x !== "string" || number !== undefined) return si(x === null ? x : number);
    return `${/^[\w.:/]*$/.test(x) ? x : `'${x}'`}${calculated === undefined ? "" : `=${si(calculated)}`}`;
  }
  // A PDK has more than ten values of the layout on each line of a transistor. They follow from its size, and would hide the others
  const isLeftOut = (kind, name) => kind !== "block" && library().Words.isLayout(name);
  const leftOut = (elements) => elements.some((e) => Object.keys({ ...e.params, ...e.given }).some((name) => isLeftOut(kindOf(e), name))) && "(Values of the layout, as ad and pd, are left out: circuit_text shows the lines as they are written.)";
  // What an element is, `d=out g=in s=tail b=vss nch w=10u l=200n | saturation id=20u …`
  function aboutOf(e) {
    const kind = kindOf(e), pins = e.pins || [], isNamed = pins.some(([pin]) => !/^n?\d+$/i.test(pin)), { calculated = {} } = e;
    const what = kind === "block" ? e.cell || `${e.model || "a cell"} (the netlist does not have it)` : e.model || e.cell;
    const values = Object.entries({ ...e.params, ...e.given }).filter(([name]) => !isLeftOut(kind, name)).map(([name, x]) => `${name}=${valueOf(x, calculated[name])}`);
    const wave = e.wave && `${e.wave}(${(e.values || []).map((x) => si(x)).join(" ")}${e.numbers > (e.values || []).length ? " …" : ""})`;
    const kindWord = !what && !/^(resistor|capacitor|inductor|vsource|isource|block)$/.test(kind) ? library().Words.kind(kind) : undefined, point = pointOf(e, kind);
    return [...pins.map(([pin, net]) => (isNamed ? `${pin}=${net}` : net)), what, kindWord && `(${kindWord})`, ...values, wave, (e.controls || []).length && `controlled by ${e.controls.join(", ")}`, point && `| ${point}`].filter(Boolean).join(" ");
  }
  const lineOf = (e) => `${e.name} ${aboutOf(e)}`, numbered = (e, { file }) => `${e.file && e.file !== file ? place(e.file, e.line) : e.line} ${lineOf(e)}`; // (its line in the file of the level)
  // Mirrors and differential pairs. false: there are none
  function toMatch(matches = []) {
    const { Words } = library();
    const all = matches.map((one) => {
      const { title, ratio, branches } = Words.match(one);
      return one.kind === "mirror" ? `${title} ${branches.map(([names]) => names.join("+")).join(" : ")} = ${ratio}` : `${title} ${branches.map(([names]) => names.join("+")).join(", ")} (${ratio})`;
    });
    return all.length > 0 && `To match: ${all.slice(0, 40).join("; ")}${all.length > 40 ? `; and ${all.length - 40} more` : ""}`;
  }
  const checkLine = (c) => `${c.level}: ${[c.title, c.more].filter(Boolean).join(". ")} [${[c.element ? join(c.path, c.element) : (c.path !== undefined || !c.cell) && levelName(c.path), c.cell && `cell ${c.cell}${c.path === undefined ? ", which nothing uses" : ""}`, c.copies > 1 && `${c.copies} copies`, c.line && place(c.file, c.line)].filter(Boolean).join(", ")}]`;

  // ------------------------------------------------------------- the answers

  // What the netlist simulates, and how
  async function simulated() {
    const { Words } = library(), { result } = circuit.state(), { analyses, params, measures, temperatures, libraries, options } = await know("simulation"), names = result && Words.points(result.points);
    const commands = [...analyses, ...measures].map((one) => `${one.text} (${place(one.file, one.line)})`), some = (all, most, textOf) => `${all.slice(0, most).map(textOf).join(", ")}${all.length > most ? " …" : ""}`;
    return [
      commands.length ? `What is simulated:\n${commands.slice(0, 60).join("\n")}${commands.length > 60 ? "\n…" : ""}` : "The netlist has no analysis.", temperatures.length > 0 && `Temperature: ${temperatures.join(", ")} °C`,
      libraries.length > 0 && `Sections of libraries (the corner): ${some(libraries, 30, (one) => `${one.section} of ${one.library} (${place(one.file, one.line)})`)}`,
      options.length > 0 && `Options: ${some(options, 60, (one) => `${one.name}${one.text === undefined ? "" : `=${one.text}`}`)}`, params.length > 0 && `Parameters: ${some(params, 80, (one) => `${one.name}=${one.text}`)}`,
      result ? [`Operating point: ${result.file}, ${names.length > 1 ? `point ${result.open + 1} of ${names.length}: ` : ""}${names[result.open]}${result.power !== undefined ? `, power ${si(result.power, 4)} W` : ""}`, result.isOld && "The netlist was changed after this simulation: the values can be those of other sizes.", result.odd > 0 && `${count(result.odd, "device")} do not fit the netlist: it can be the simulation of another version.`, !result.points[result.open].devices && "It has only the voltages of the nets: the netlist needs the command .op for the devices."].filter(Boolean).join(" ") : "No operating point of a simulation is shown.",
    ].filter(Boolean);
  }

  // What simulations of it have left beside it
  async function results() {
    const { own, others, more } = await circuit.results(), list = (words, all) => all.length > 0 && `${words}: ${all.map(({ from, to, count: n, size }) => `${n > 1 ? `${from} to ${to}` : from}${brackets(n > 1 && `${n} files`, size !== undefined && `${n > 1 ? "up to " : ""}${bytes(size)}`)}`).join(", ")}`;
    return [
      list("Results of a simulation, beside the netlist", own.filter(({ isOld }) => !isOld)), list("Results from before the last change of the netlist", own.filter(({ isOld }) => isOld)),
      others.length > 0 && `${list("Results of other files in this folder", others)}${more ? `, and ${more} more` : ""}`,
    ].filter(Boolean);
  }

  async function overview() {
    const now = circuit.state(), { deck, files, changes } = now, [top, cells, checks, made, simulation, left] = await Promise.all([know("children", ""), know("cells"), know("checks"), know("content", ""), simulated(), results()]);
    const own = cells.filter((one) => !one.device), isLibrary = top.definitions, listed = [...own].sort((a, b) => b.mosfets - a.mosfets).slice(0, 60), elements = inOrder(top), few = elements.slice(0, 60);
    const parts = [
      [`Netlist: ${deck}`, files.length > 1 && `It includes ${count(files.length - 1, "file")}: ${files.filter((file) => file !== deck).slice(0, 30).map(fileName).join(", ")}${files.length > 31 ? " …" : ""}`,
        `${count(top.mosfets ?? own.reduce((sum, one) => Math.max(sum, one.mosfets), 0), "transistor")}, ${count(own.length, "cell")}${made.rows && made.rows.length ? `. Devices: ${made.rows.slice(0, 30).map((r) => `${whole(r.count)} ${r.model || r.kind}`).join(", ")}` : ""}`],
      [isLibrary ? "The file only defines cells. Its top cells:" : isWhole(top) ? "Top level:" : `The top level has ${count(top.count, "element")}, too many to list${elements.length ? ". Its blocks:" : ", and no block"}`,
        ...few.map((e) => (isLibrary ? `${e.name} (${count(e.mosfets, "transistor")})` : `${e.line} ${lineOf(e)}`)), elements.length > few.length && `… and ${whole(elements.length - few.length)} more (circuit_level with path "")`, leftOut(few)],
      own.length > 0 && [`Cells, by size${own.length > listed.length ? `, the first ${listed.length}` : ""}:`, ...listed.map((one) => `${one.cell}: ${count(one.mosfets, "transistor")}, ${one.copies ? `used ${count(one.copies, "time")}, first at ${one.first}` : "nothing uses it"}`)],
      [...simulation, ...left, `Checks: ${found(checks)}`, changes && `It is compared with ${changes.file || changes.name} (circuit_compare)`],
    ];
    return cut(parts.filter(Boolean).map((lines) => lines.filter(Boolean).join("\n")).join("\n\n"));
  }

  // Elements of a level with their lines, from the `first` one on, then `more`, and what belongs to them
  function listOf(one, { elements, matches, volts = {}, checks }, first, words, more = []) {
    const all = inOrder({ elements, file: one.file }), from = startOf(first, all.length), lines = fitting(all.slice(from - 1, from - 1 + PAGE.elements).map((e) => numbered(e, one))), some = all.slice(from - 1, from - 1 + lines.length), nets = Object.entries(volts);
    return [
      all.length > 0 && `${words}${some.length < all.length ? `, ${whole(from)} to ${whole(from - 1 + some.length)} of ${whole(all.length)}` : ""}, with their lines${some.some((e) => e.op) ? `, and behind | the operating point of ${path.basename(circuit.state().result.file)}` : ""}:`, ...lines, leftOut(some), ...more,
      toMatch(matches), nets.length > 0 && (nets.length <= 200 ? `Voltages: ${nets.map(([net, x]) => `${net}=${si(x, 4)}`).join(" ")}` : "(circuit_net tells the voltage of a net.)"),
      checks.length > 0 && `Checks here:\n${checks.slice(0, 20).map(checkLine).join("\n")}${checks.length > 20 ? `\n… and ${checks.length - 20} more (circuit_checks)` : ""}`,
    ];
  }

  async function level({ path: name, first = 1, selected: isPart }) {
    if (isPart) return part(first);
    const one = await levelOf(name), { ports = [], calculated = {}, elements } = one;
    if (one.definitions) return cut(`This file only defines cells. Its top cells:\n${elements.map((e) => `${e.name} (${count(e.mosfets, "transistor")})`).join("\n")}`);
    const [checked, cells, content] = await Promise.all([know("checks", one.path), know("cells"), isWhole(one) ? undefined : know("content", one.path)]), own = checked.rows.filter((c) => c.definition === one.definition);
    const all = (cells.find((c) => c.cell === one.cell && c.copies > one.copies) || one).copies, each = count(one.mosfets, "transistor"); // (`one.copies`: with the same parameters)
    const given = library().Words.parameters(one).map(([name, text, isDefault, number]) => `${name}=${valueOf(text, number ?? calculated[name])}${isDefault ? " (default)" : ""}`);
    return cut([
      one.path ? `${one.path} is ${one.path === one.top || /^\(/.test(one.path) ? "the cell itself" : "an instance"} of the cell ${one.cell} (${place(one.file, one.line)}): ${each}${all > 1 ? ` each, and ${whole(all)} copies in the circuit${all > one.copies ? `, ${whole(one.copies)} of them with these parameters` : ""}` : "; the circuit has it once"}.` : `The top level of ${circuit.state().deck}: ${count(one.mosfets, "transistor")} in all.`,
      ports.length > 0 && `Ports in their order: ${ports.map(([name, above, way]) => `${name}${above && lower(above) !== lower(name) ? ` = ${above}` : ""}${brackets(way)}`).join(", ")}`, given.length > 0 && `Parameters: ${given.join(", ")}`,
      content && `It has ${count(one.count, "element")}, too many to list (with all below: ${content.rows.slice(0, 20).map((r) => `${whole(r.count)} ${r.model || r.kind}`).join(", ")}). Ask circuit_devices with a filter, circuit_net or circuit_find for a part of them.`,
      ...listOf(one, { ...one, checks: own }, first, content ? "Its blocks" : "Elements"),
      ...checksOfLine(one, checked), numberOf(checked) > own.length && `Checks ${one.path ? "in it and in all levels below" : "of the whole netlist"}: ${whole(numberOf(checked))} (circuit_checks${one.path ? " with this path" : ""})`,
    ].filter(Boolean).join("\n"));
  }

  // What the person has selected in the open level is a part of it: how it is connected in itself, and with the rest
  async function part(first) {
    const { level: one } = circuit.state(), some = await chosen();
    if (!some) throw new Error("the person has selected nothing in the schematic.");
    const nets = new Set(some.nets.map(({ net }) => net)), { rows } = await know("checks", one.path), isOf = ({ definition, element, net }) => definition === one.definition && (element ? some.names.has(element) : nets.has(net));
    return cut([`In ${levelName(one.path)}${one.cell ? ` (cell ${one.cell}, ${place(one.file, one.line)})` : ""} the person has selected ${some.words}.`,
      ...listOf(one, { ...some, checks: rows.filter(isOf) }, first, "These elements", some.connections)].filter(Boolean).join("\n"));
  }
  // It is the engine's answer to `around`, with the `names` of the elements and what of them is to match, `words` for how much
  // it is, and lines about its `connections`. undefined: nothing is selected
  async function chosen() {
    const { level: one, selected } = circuit.state(), wanted = selected.nets.map(({ net }) => net);
    if (!selected.parts.length && !wanted.length) return undefined;
    const some = await know("around", one.path, 8, ...selected.parts, "", ...wanted), { elements, nets } = some, names = new Set(elements.map(({ name }) => name)), isPort = new Set((one.ports || []).map(([name]) => lower(name)));
    const endsOf = ({ net, others, names: few }) => [isPort.has(lower(net)) && "a port of the cell", ...few, others > few.length && `${whole(others - few.length)} more`].filter(Boolean).join(", "), withEnds = (wire) => `${wire.net}${endsOf(wire) && ` (${endsOf(wire)})`}`;
    const list = (words, all, textOf = withEnds) => all.length > 0 && `${words}: ${all.slice(0, 60).map(textOf).join("; ")}${all.length > 60 ? `; and ${whole(all.length - 60)} more` : ""}`, own = nets.filter(({ mine }) => mine), isSupply = ({ way }) => way === "supply", signals = own.filter((net) => !isSupply(net));
    return {
      ...some, names, matches: (one.matches || []).filter(({ branches }) => branches.some((branch) => branch.names.some((name) => names.has(name)))),
      words: [elements.length && count(elements.length, "element"), wanted.length && count(wanted.length, "net")].filter(Boolean).join(" and "),
      connections: [list("Nets only between them", signals.filter((net) => !endsOf(net))), list("Nets to the rest of the circuit", signals.filter(endsOf)), list("Supplies", own.filter(isSupply), ({ net }) => net), list("The nets that are selected", nets.filter(({ net }) => wanted.includes(net)))].filter(Boolean),
    };
  }

  async function text({ path: name, first = 1 }) {
    const found = name === undefined ? { at: circuit.state().level.path } : await find(name);
    if (found.what && found.what.net !== undefined) throw new Error(`${name} is a net. circuit_net tells what is on it.`);
    const { element } = found, isDevice = Boolean(element && (kindOf(element) !== "block" || !element.cell)), one = await know("children", isDevice ? found.at : levelIn(found)), file = (isDevice && element.file) || one.file || circuit.state().deck;
    const start = isDevice ? Math.max(1, element.line - 3) : one.line || 1, from = start + Math.max(1, first) - 1, lines = []; // (of a device some lines around it)
    let last = start, depth = 0, size = 0;
    for await (const [number, line] of linesOf(file, start)) {
      last = number;
      if (number === from + lines.length && lines.length < PAGE.lines && size < MOST - 2500) size += lines[lines.push(`${String(number).padStart(6)}\t${line.length > 2000 ? `${line.slice(0, 2000)} … (${whole(line.length)} letters)` : line}`) - 1].length + 1;
      if (isDevice ? number === start + 7 : one.line && (/^\s*\.(subckt|macro)\b/i.test(line) ? !++depth : /^\s*\.(ends|eom)\b/i.test(line) && !--depth)) break; // (a cell goes to its own .ends)
    }
    const to = from + lines.length - 1;
    if (!lines.length) throw new Error(`It has only ${count(last - start + 1, "line")}.`);
    return cut(`${place(file, from)} to ${to}${to < last ? ` of ${last} (go on with first: ${to - start + 2})` : ""}\n${lines.join("\n")}`);
  }

  const ENDS = { drives: "Drains, sources, supplies", gates: "Gates", passives: "Resistors, capacitors and others", bulks: "Bulks", unknowns: "Pins of cells that are not in the netlist" };
  async function net({ net: name, path: near }) {
    const at = near === undefined ? undefined : (await levelOf(near)).path, found = await find(name, at);
    if (!found.what || found.what.net === undefined) throw new Error(`${name} is ${found.what ? "an element" : "a cell or a level"}, not a net.`);
    const one = await know("net", found.at, found.what.net, 40), ends = Object.values(one.ends).flat(), total = Object.values(one.counts).reduce((sum, n) => sum + n, 0), isFew = total === ends.length && total <= 40;
    // Of a few what they are, too: sizes and the other nets
    const devices = isFew ? await Promise.all(ends.map(async (e) => (await ask("element", e.path, e.name)).element)) : [], whatOf = new Map(ends.map((e, k) => [e, devices[k]]));
    const lines = Object.entries(ENDS).flatMap(([key, words]) => {
      const all = one.ends[key] || [], number = one.counts[key], nameOf = (e) => `${join(e.path, e.name)} ${e.pin}`;
      if (!number) return [];
      if (isFew && key !== "bulks") return [`${words} (${number}):`, ...all.map((e) => `  ${nameOf(e)}: ${whatOf.get(e) ? aboutOf(whatOf.get(e)) : e.kind}`)];
      return [`${words} (${whole(number)}): ${all.map((e) => `${nameOf(e)} (${e.kind})`).join(", ")}${number > all.length ? ` … and ${whole(number - all.length)} more` : ""}`];
    });
    return cut([`${one.whole}${one.kind !== "net" ? ` (${one.kind})` : ""}, all that is on it in all levels:`, ...lines, !lines.length && "Nothing is on it.", !isFew && "(circuit_devices with net=NAME lists what is on a net of one level, with the sizes.)", leftOut(devices.filter(Boolean)), typeof one.volts === "number" && `Voltage in the operating point: ${si(one.volts, 5)}`].filter(Boolean).join("\n"));
  }

  async function search({ text: part }) {
    const { rows, total } = await know("find", part, 100, circuit.state().level.path), cell = rows.find((r) => r.kind === "cell" && lower(r.name) === lower(String(part).trim()));
    if (!total) return `Nothing has a name like ${part}. A part of a name is enough, and * and ? stand for any letters.`;
    const others = rows.filter((r) => r !== cell).slice(0, cell ? 40 : 100), more = total - others.length - (cell ? 1 : 0);
    return cut([...(cell ? await usesOf(cell) : []), others.length > 0 && `${cell ? `\n${whole(total - 1)} others have it in their name` : `${whole(total)} found`}${more ? `, here are ${others.length}` : ""}. Of a cell that is used often only one copy is listed:`,
      ...others.map((r) => (r.kind === "cell" ? `cell ${r.name}, first at ${r.path}, ${count(r.copies, "copy", "copies")}` : `${join(r.path, r.name)} ${r.kind}${r.of ? ` ${r.of}` : ""}${r.cell ? `, in cell ${r.cell}` : ""}${r.copies > 1 ? `, ${whole(r.copies)} copies` : ""}`))].filter(Boolean).join("\n"));
  }
  // Where a cell is used
  async function usesOf(cell) {
    const one = await know("children", cell.path), { rows, total } = await know("uses", one.definition, 100), copies = total > rows.length ? undefined : rows.reduce((sum, r) => sum + r.copies, 0);
    if (!total) return [`${one.cell} is a cell (${place(one.file, one.line)}). Nothing uses it.`];
    return [`${one.cell} is a cell (${place(one.file, one.line)}). It stands in ${count(total, "place")} of the netlist${copies ? `, ${count(copies, "copy", "copies")} in the circuit` : ""}:`,
      ...rows.map((r) => `${join(r.path, r.name)}, ${r.cell ? `in cell ${r.cell}` : "at the top level"}${r.copies > 1 ? `, ${whole(r.copies)} copies` : ""}`), total > rows.length && `… and ${whole(total - rows.length)} more`];
  }

  // `nch w=400n l=30n m=2`: devices of the same size have the same text
  const sizeOf = (r) => [r.model || r.type, ...["w", "l", "nf", "nfin", "value", "m"].filter((key) => (r[key] !== undefined ? key !== "m" || r.m !== 1 : r.texts[key])).map((key) => `${key}=${r[key] === undefined ? r.texts[key] : si(r[key])}`)].join(" ");
  async function devices({ path: name, where = "", first = 1 }) {
    const { Devices } = library(), one = await levelOf(name ?? ""), from = Math.max(1, first), start = Date.now(), page = [], sizes = new Map(), all = { here: 0, copies: 0 }, fit = { here: 0, copies: 0 };
    const wanted = where.replace(/\s+(and|&&)\s+|\s*,\s*/gi, " "), [open] = /\S*(<=|>=|!=|<|>|=)\s*$/.exec(wanted) || []; // (one without a number is left out in the table: there it is being typed)
    const add = (sum, r) => { sum.here++; sum.copies += r.copies; };
    let fault = open && `${open.trim()} has no value`, total = open ? 0 : 1;
    for (let at = 0, isGood = false; at < total && Date.now() - start < PATIENCE; at += PORTION) {
      const part = await ask("devices", one.path, PORTION, at);
      if (part.error) throw new Error(part.error);
      const rows = part.cells.flatMap(({ devices, ...place }) => devices.map((e) => Devices.rowOf(e, place))), filter = Devices.filterOf(wanted, rows);
      total = part.total;
      for (const r of rows) add(all, r);
      if (!filter.fault) [isGood, fault] = [true, undefined];
      else if (!isGood) fault = filter.fault; // (a value that none of these has: others can have it)
      for (const r of filter.fault ? [] : rows.filter(filter.test)) {
        const size = sizeOf(r), same = sizes.get(size) || { here: 0, copies: 0 };
        for (const sum of [fit, same]) add(sum, r);
        sizes.set(size, same);
        if (fit.here >= from && page.length < PAGE.devices) page.push(r);
      }
    }
    if (fault) throw new Error(`${fault}. The filter takes parts of names and conditions, as nch l<40n m>=2 net=vout`);
    startOf(from, fit.here);
    page.length = fitting(page.map((r) => `${r.path} ${lineOf(r.element)}`), 8000).length;
    const inAll = ({ copies }) => (all.copies > all.here ? ` (${whole(copies)} in the circuit)` : ""), isPart = page.length < fit.here, common = [...sizes].sort(([, a], [, b]) => b.here - a.here).slice(0, 20), out = [];
    out.push(`${count(total, "device")}${inAll(all)} in ${levelName(one.path)} and all below${where ? `. ${whole(fit.here)}${inAll(fit)} fit ${where}` : ""}.${all.copies > all.here ? " Those of a cell that is used often are listed once." : ""}`);
    if (all.here < total) out.push(`Only the first ${whole(all.here)} were looked at: ask for a level below.`);
    if (isPart && from === 1) out.push(`By model and size${common.length < sizes.size ? `, the most frequent ${common.length} of ${whole(sizes.size)}` : ""}:`, ...common.map(([size, sum]) => `  ${whole(sum.here)}${inAll(sum)}: ${size}`));
    if (isPart) out.push(`Here are ${whole(from)} to ${whole(from - 1 + page.length)}:`);
    let last;
    for (const r of page) {
      if (r.path !== last) out.push(`${levelName(r.path)}${r.cell ? ` (cell ${r.cell}${r.copies > 1 ? `, ${whole(r.copies)} copies` : ""})` : ""}:`);
      last = r.path;
      out.push(`  ${r.element.line} ${lineOf(r.element)}`);
    }
    return cut([...out, leftOut(page.map((r) => r.element))].filter(Boolean).join("\n"));
  }

  const found = ({ errors, warnings, notes }) => `${count(errors, "error")}, ${count(warnings, "warning")}, ${count(notes, "note")}`, numberOf = ({ errors, warnings, notes }) => errors + warnings + notes;
  // What is wrong with the pins of a block is found in the level above it, where its line is
  const checksOfLine = ({ path: at }, { line = [] }) => (line.length ? [`On the line of ${at} itself, in the level above:`, ...line.slice(0, 20).map(checkLine)] : []);
  async function checks({ path: name, first = 1 } = {}) {
    const one = name === undefined ? undefined : await levelOf(name), all = await know("checks", one ? one.path : ""), { rows } = all, from = startOf(first, rows.length), kinds = new Map();
    const where = one ? ` in ${levelName(one.path)}${one.cell ? ` (cell ${one.cell})` : ""} and all below it` : "", some = fitting(rows.slice(from - 1, from - 1 + PAGE.checks).map(checkLine)), isPart = numberOf(all) > rows.length; // (of very many the engine tells the first ones)
    for (const { kind } of rows) kinds.set(kind, (kinds.get(kind) || 0) + 1);
    return [...(one ? checksOfLine(one, all) : []), numberOf(all) ? `${found(all)}${where}:` : `The checks find nothing${where}.`,
      isPart && `(Only the first ${whole(rows.length)} are known here.)`,
      some.length < rows.length && `(${[...kinds].sort(([, a], [, b]) => b - a).map(([kind, n]) => `${whole(n)} ${kind.replace(/_/g, " ")}`).join(", ")}. Here are ${whole(from)} to ${whole(from - 1 + some.length)} of ${whole(rows.length)}.)`, ...some].filter(Boolean).join("\n");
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

  // Words as a statement of a netlist: when a line gets long, it goes on behind a +
  const statement = (words) => words.reduce((text, word) => `${text}${text.length - text.lastIndexOf("\n") + word.length > 100 ? "\n+" : ""} ${word}`);
  // Writes a cell to a file of its own, which a testbench includes. Without `cells`: the one that is open
  async function saveCell({ cells = [undefined], file }) {
    if (!file) throw new Error("file is missing.");
    const { Words } = library(), to = path.resolve(folder(), file), all = [];
    for (const one of cells) all.push(await levelOf(one));
    const did = await ask("write", to, ...all.map((one) => one.path));
    if (did.error) throw new Error(did.error);
    const { temperatures } = await know("simulation"), isOne = all.length === 1, own = did.instances, names = [...new Set(own.map(({ cell }) => cell))], [is, it, needs] = names.length === 1 ? ["cell", "it uses", "it needs"] : ["cells", "they use", "they need"];
    // (as many digits as it takes: `code=1048575` is another code than 1.04858meg. And a simulator that multiplies gets less than 1013 out of 1.013k)
    const isExact = (text, x) => Math.abs(Words.number(text) - x) <= 1e-12 * Math.abs(x) && !(Number.isInteger(x) && text.includes("."));
    const exact = (x) => (isExact(si(x), x) ? si(x) : String(Number.isInteger(x) ? x : +x.toPrecision(12))), few = (list, most) => `${list.slice(0, most).join(", ")}${list.length > most ? " …" : ""}`;
    const line = ({ ports = [] }, k) => statement([`xdut${isOne ? "" : k + 1}`, ...ports.map(([port]) => port), own[k].cell, ...own[k].params.map(({ name, value, text }) => `${name}=${value === undefined ? text : exact(value)}`)]);
    const above = ({ path: at, top, ports = [], volts = {} }, k) => ports.length > 0 && `${isOne ? "Its ports" : `The ports of xdut${k + 1}`}${at !== top ? `, and what they are on in the circuit (${at})` : ""}: ${ports.map(([port, net, way]) => `${port}${net ? ` = ${net}` : ""}${brackets(way, volts[port] !== undefined && `${si(volts[port], 4)} V`)}`).join(", ")}`;
    const nets = (all[0].globals || []).filter((net) => !/^(0|gnd!?|ground)$/i.test(net));
    const which = (are) => [...new Set(own.flatMap(({ params }) => params.filter((one) => one[are]).map((one) => one.name)))].join(", "), warm = which("warm"), random = which("random");
    return cut([
      `${fileName(to)} has the ${is} ${names.join(", ")}${did.cells ? `, ${count(did.cells, "cell")} that ${it} and what they need` : ` and what ${needs}`}, in ${count(did.lines, "line")}.${did.replaced ? " It took the place of the one that this tool had written there." : ""} A testbench in the same folder takes it so:`,
      `.include '${path.basename(to)}'`, ...all.map(line),
      warm && `With another temperature the netlist gives ${warm} another value than this one.`,
      random && `In a Monte Carlo analysis the netlist gives ${random} a random value in each run. This one is the nominal value.`,
      did.included.length > 0 && `It includes: ${few(did.included, 40)}`, did.missing.length > 0 && `It uses what the netlist does not show here, so the simulator has to find it: ${few(did.missing, 40)}`,
      did.left.length > 0 && `Commands of the netlist that are not in it: ${few(did.left, 40)}`,
      ...all.map(above), nets.length > 0 && `Nets of all levels, which need a source in the testbench if the ${is === "cell" ? "cell uses" : "cells use"} them: ${few(nets, 40)}`,
      `Not in it, as the testbench decides on them: sources, loads and analyses of the netlist, its temperature${temperatures.length ? ` (${temperatures.join(", ")} °C)` : ""}, initial conditions, and the options that say what is written (post, psf, probe).`,
    ].filter(Boolean).join("\n"));
  }

  async function show({ names: [first, ...others] = [], inside, alone: isAlone = false }) {
    if (first === undefined) throw new Error("names is missing.");
    const found = await find(first), into = levelIn(found), all = [found];
    for (const other of others) all.push(await find(other, found.at));
    const away = all.find(({ at }) => at !== found.at), cell = all.find(({ what }) => !what), pick = (key) => all.flatMap(({ what }) => (what[key] === undefined ? [] : [what[key]]));
    if (others.length && cell) throw new Error(`${wordsFor(cell)} is a level of its own: show it alone, or name devices and nets in it.`);
    if (away) throw new Error(`${wordsFor(found)}, but ${wordsFor(away)}: the person sees one level at a time. Name only what is in one level.`);
    const one = others.length ? { at: found.at, what: { parts: pick("part"), nets: pick("net") } } : inside && into !== found.at ? { at: into } : found, why = await circuit.show(one.at, one.what, { isAlone });
    if (why) throw new Error(why);
    return `The person now sees ${isAlone && one.what ? "only " : ""}${wordsFor(one)}.`;
  }

  const string = (description) => ({ type: "string", description }), number = (description) => ({ type: "integer", minimum: 1, description });
  // `files`, `writes`: those of its arguments that name a file to read or to write. The agent asks the person first, where that is needed
  const tool = (run, name, description, properties, required = [], files = [], writes = []) => ({ name: `circuit_${name}`, description, schema: { type: "object", properties, required, additionalProperties: false }, readOnly: !writes.length, files, writes, run });
  const LEVEL = "Path of an instance (X1.X2) or name of a cell; \"\" is the top level. Without it: the level that the person has open";
  const tools = [
    tool(overview, "overview", "The netlist that is open: its files, the top level, the cells with their sizes, what is simulated (analyses, measurements, corner, temperature, options, parameters), the operating point that is shown, the files with results of simulations, and how many checks there are. Begin with it when you do not know the netlist yet.", {}),
    tool(level, "level", "One level of the circuit: the ports with the nets that they are connected to above, its parameters, every element with its nets and calculated values, mirrors and differential pairs, the operating point if there is one, and the checks of this cell. At most 200 elements at a time.", { path: string(LEVEL), selected: { type: "boolean", description: "Only what the person has selected in the level that they have open, with the nets that are only between these elements and those that lead to the rest" }, first: number("The first element to list, from 1") }),
    tool(net, "net", "Everything that is on a net, through all levels of the hierarchy: drains, sources, gates, resistors, capacitors and bulks with their devices, and the voltage in the operating point.", { net: string("Its full name (XLDO.gate), or its name in the open level or in that of `path`"), path: string("The level in which the net has this name") }, ["net"]),
    tool(search, "find", "Where something is: instances, devices, nets and cells by a part of the name or of the path. The whole name of a cell gives all places where it is used. * and ? stand for any letters; paths may look as other tools write them: X1.X2.M3, /I1/I2/M3, v(x1.out).", { text: string("The name, or a part of it") }, ["text"]),
    tool(devices, "devices", "The devices in a level and in all levels below it that fit a filter, with their sizes, nets and operating points, and of many how often there is each size. For questions such as: which transistors are shorter than 40n, which are not in saturation, what hangs on vout, which sizes are used.", { path: string("Path of an instance or name of a cell. Without it: the whole netlist"), where: string("Parts of names, and conditions that all must hold: nch l<40n m>=2 net=vout d=out region=linear id>10u margin<50m gm/id>15 w/l>100"), first: number("The first device to list, from 1") }),
    tool(checks, "checks", "What looks like a mistake: missing cells and models, wrong numbers of pins, open gates and inputs, nets that nothing drives, bulks on the wrong supply, mirrors and pairs that do not match, and with an operating point those that are not in saturation. It is a first look at the netlist, no LVS or ERC, and some of it can be intended.", { path: string("Only those in this cell or instance, and in all levels below it"), first: number("The first one to list, from 1") }),
    tool(text, "text", "The lines of a cell in the netlist as they are written, from .subckt to .ends, with their numbers, or the lines around a device: to see comments, formulas and values of the layout, and before you change something.", { path: string("Path of an instance or a device, or name of a cell; \"\" is the file from its beginning. Without it: the cell that is open"), first: number("The first line of the cell to show, from 1") }),
    tool(compare, "compare", "What is different in the circuit from another version of the netlist, cell by cell: sizes, models, connections, new and missing devices. The person sees it in the schematic too.", { file: string("The file of the older version. Without it: the one that it is compared with already") }, [], ["file"]),
    tool(saveCell, "save_cell", "Writes a cell to a file of its own, with all that it needs: the cells that it uses, the parameters, options and global nets of the netlist, and the model files by their full paths. A testbench includes this file and simulates the block alone, also one of a netlist with a million lines, or with a top level and analyses of its own. The answer has the line of its instance, with the parameters that it has in the circuit, and what its ports are on there. The netlist stays as it is.", {
      cells: { type: "array", items: { type: "string" }, minItems: 1, description: "Path of an instance (with its parameters), or name of a cell. Several, if one testbench needs them all: two such files would both have the models. Without it: the cell that the person has open" }, file: string("The file to write, such as verify/ota/ota.sp. One that is there is only replaced if this tool has written it and nobody has changed it since"),
    }, ["file"], [], ["file"]),
    tool(show, "show", "Shows something to the person in the schematic, selected and lit: a device, a block, a net or a cell, or several devices, blocks and nets of one level, such as all that form a mirror or a bias circuit.", {
      names: { type: "array", items: { type: "string" }, minItems: 1, description: "Path of an instance or a device (X1.M3), full name of a net, or name of a cell. Several: all in the same level" },
      alone: { type: "boolean", description: "Draw nothing else of the level. Good for a part of a large one; the person can draw the rest again" }, inside: { type: "boolean", description: "Of one block: show what is in it, not the block itself" },
    }, ["names"]),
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
  async function context(cursor) {
    const now = circuit.state(), lines = [];
    if (now) {
      const { deck, level: one, selected: { parts, nets }, result, changes } = now, isOne = parts.length + nets.length === 1, element = isOne && parts.length > 0 && (await elementIn(one, parts[0])), some = isOne ? undefined : await chosen().catch(() => undefined);
      lines.push(`Netlist: ${deck}`, `Level that is open in the schematic: ${one.path ? `${one.path} (cell ${one.cell})` : "the top level"}`);
      if (element) lines.push(`Selected: ${join(one.path, element.name)}, line ${element.line}: ${lineOf(element)}`);
      else if (isOne && nets.length) lines.push(`Selected: the net ${nets[0].full}`);
      else if (some) {
        const few = inOrder({ elements: some.elements, file: one.file }).slice(0, FEW), isPart = few.length < some.elements.length;
        lines.push(`Selected: ${some.words} of this level${isPart ? `. circuit_level with selected: true has all of them, and their nets. The first ${FEW}` : ""}:`, ...few.map((e) => numbered(e, one)), ...(isPart ? [] : [...some.connections, toMatch(some.matches)].filter(Boolean)));
      }
      if (result) lines.push(`Operating point: ${result.file}`);
      if (changes) lines.push(`Compared with: ${changes.file || changes.name}`);
    }
    if (cursor) lines.push(`Cursor: ${cursor.file}:${cursor.line}${cursor.text.trim() ? `: ${cursor.text.trim().slice(0, 200)}` : " (an empty line)"}${cursor.from ? ` (selected: line ${cursor.from}${cursor.to > cursor.from ? ` to ${cursor.to}` : ""})` : ""}${cursor.isDirty ? " (the file has changes that are not saved)" : ""}`);
    return lines.join("\n");
  }

  return { ...places, about: ABOUT, prompts: PROMPTS, tools: tools.map(({ run, ...one }) => one), call, context };
}

// What a change did to the checks, in words for the agent: `before` and `after` are answers to `checks`
function newsOf(before, after) {
  const keyOf = (c) => lower([c.kind, c.cell, c.element, c.net, c.title].join("\t")), rowsOf = ({ rows = [] }, others) => { const known = new Set((others.rows || []).map(keyOf)); return rows.filter((c) => !known.has(keyOf(c))); };
  const added = rowsOf(after, before), gone = rowsOf(before, after);
  const list = (all) => all.slice(0, 12).map((c) => `- ${c.level}: ${c.title}. ${c.more} (${[c.element ? join(c.path, c.element) : levelNameOf(c), c.line && `line ${c.line}`].filter(Boolean).join(", ")})`).join("\n") + (all.length > 12 ? `\n- … and ${all.length - 12} more` : "");
  const said = [added.length > 0 && `The checks find ${added.length} new:\n${list(added)}`, gone.length > 0 && `Gone from the checks: ${gone.length}\n${list(gone)}`].filter(Boolean);
  return said.length ? said.join("\n") : "The checks find nothing new.";
}
const levelNameOf = (c) => c.path || "the top level";

module.exports = { toolsOf, newsOf, si };
