// What the page says of a change: beside the symbols (../media/chips.js), in the line above the drawing (../media/changed.js), in the list of what is
// different (../media/changes.js), and in the one of the versions (../media/versions.js). Some of it needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { load, toolsOf } = require("../picture");
const { it, asker } = require("./asker");
const { copier } = require("./desk");

const { make, Schematic, Words, Symbols, Copied, elk } = (({ make, Schematic, Words, Symbols, Copied }) => ({ make, Schematic, Words, Symbols, Copied, elk: require("./shown").elk }))(toolsOf());
// A node of the page as the tests need it: its tag with the classes, what it was given, and what is in it
const h = (tag, props = {}, ...inside) => ({ tag, props, inside: inside.flat(Infinity).filter((one) => one !== undefined && one !== false && one !== null && one !== "") }), icon = (name) => h(`svg.${name}`);
const textOf = (node) => (Array.isArray(node) ? node.map(textOf).join("") : node && node.inside ? node.inside.map(textOf).join("") : String(node ?? "")), nodesIn = (node) => [node, ...((node && node.inside) || []).flatMap(nodesIn)];
const find = (nodes, tag) => [nodes].flat(Infinity).flatMap(nodesIn).filter((node) => node && node.tag && (node.tag === tag || node.tag.startsWith(`${tag}.`)));
const Chips = load("chips.js", "Chips", { Words, Symbols, make }), Changed = load("changed.js", "Changed", { Words, h, icon });
const fromTo = (words, was, now) => h("span.diff", {}, `${words} ${was} → ${now}`), Versions = load("versions.js", "Versions", { Words, Changed, h, icon, fromTo }), Changes = load("changes.js", "Changes", { Words, Changed, h, icon });

const { measure } = Schematic.style, LDO = fs.readFileSync(path.join(__dirname, "../example/ldo.sp"), "utf8");
const row = (is, element, more) => ({ is, element, kind: "nmos", about: "nch w=1u l=100n", ...more }), none = { cells: [], new: [], gone: [], params: [], lines: [], same: 3, inside: {} };
const linesIn = ({ lines }) => lines.map((line) => line.map(([, text]) => text).join(" "));

// --------------------------------------------------------------- at the symbols

// A netlist and what it was: `ask(level)` is `{ drawing, said, place(scale, room), ... }` of a level in the one that is asked for
async function compared(t, changes, text = LDO) {
  const now = changes.reduce((text, [was, is]) => { assert.ok(text.includes(was), was); return text.replace(was, is); }, text), ask = await asker(t, { "now.sp": now, "was.sp": text });
  const answer = await ask("before", ask.file("now.sp"), ask.file("was.sp"));
  return async (at, { isBefore = false, under = at } = {}) => {
    const level = await (isBefore ? ask("was", "children", under) : ask("children", at)), here = isBefore ? await ask("children", at) : level, drawing = await Schematic.layout(level, elk), change = answer.cells.find((c) => c.definition === here.definition);
    const box = Symbols.boxOf(drawing, measure), room = [box.x - 20, box.y - 20, box.x + box.width + 20, box.y + box.height + 20], said = Chips.of(drawing, change, answer.inside, isBefore), rooms = Symbols.roomsOf(drawing, measure), parts = new Map(drawing.parts.map((p) => [p.name, p]));
    const marked = said.marks.map(({ part }) => [part, Symbols.groundOf(parts.get(part))]);
    return { answer, change, drawing, said, rooms, room, parts, place: (scale = 1) => Chips.place(said.chips, Chips.groundOf(rooms, marked), room, scale, measure), saidOf: (part) => said.chips.filter((one) => one.part === part).flatMap(linesIn) };
  };
}
const isOver = ([a, b, c, d], [x, y, u, v], by = 0.01) => Math.min(c, u) - Math.max(a, x) > by && Math.min(d, v) - Math.max(b, y) > by;

const ANALOG = [["MN1 mirror inp tail vss nch w=10u l=0.2u", "MN1 mirror inp tail vss nch w=20u l=0.4u"], ["MN2 out inn tail vss nch w=10u l=0.2u", "MN2 out inn tail vss nch w=20u l=0.4u"], ["MPD out pdb vdd vdd", "MPD out pd vdd vdd"], ["MPD2 mirror pd_n vdd vdd pch w=2u l=0.1u\n", ""]];
it("beside each symbol stands what it was and what it is, and no name is covered", async (t) => {
  const level = await compared(t, ANALOG), { said, rooms, parts, place, saidOf, drawing } = await level("xldo.xamp");
  assert.deepEqual(said.marks.map(({ part, is }) => `${part} ${is}`).sort(), ["MN1 changed", "MN2 changed", "MPD changed"]);
  assert.deepEqual([saidOf("MN1"), saidOf("MN2"), saidOf("MPD")], [["W 10 → 20 µm", "L 200 → 400 nm"], ["W 10 → 20 µm", "L 200 → 400 nm"], ["Gate pdb → pd"]]);
  // the pin that is on another net has a ring, where the drawing has this pin
  const mpd = parts.get("MPD"), [, x, y] = mpd.pins.find(([name]) => name === "g");
  assert.deepEqual(said.spots, [{ part: "MPD", at: [mpd.x + x, mpd.y + y] }]);
  // what is gone has no symbol any more: it is told at a net where it was, and a line leads there
  const gone = said.chips.find(({ is }) => is === "gone");
  assert.deepEqual([linesIn(gone), gone.elements, gone.part], [["MPD2 is gone", "pch 2 µm / 100 nm", "on mirror, pd_n and vdd"], ["MPD2"], undefined]);
  assert.ok(drawing.wires.some(({ net, pieces }) => net === gone.net && pieces.some(([a, b, c, d]) => Math.min(a, c) <= gone.at[0] && Math.max(a, c) >= gone.at[0] && Math.min(b, d) <= gone.at[1] && Math.max(b, d) >= gone.at[1])), "it is at a wire");
  for (const scale of [1, 1.41, 2, 2.83]) {
    const placed = place(scale), names = (one) => linesIn(said.chips[one.k])[0];
    assert.equal(placed.length, said.chips.length);
    for (const one of placed) {
      assert.deepEqual(one.own.map((v) => v.toFixed(3)), [one.x, one.y, one.x + one.size[0] * scale, one.y + one.size[1] * scale].map((v) => v.toFixed(3)));
      if (scale <= 2) assert.deepEqual(rooms.things.filter((thing) => isOver(one.own, thing)), [], `${names(one)} at ${scale}`); // (else nobody can read those names)
      assert.deepEqual(placed.filter((other) => other !== one && isOver(one.own, other.own)).map(names), [], `${names(one)} at ${scale}`);
      if (one.line) assert.ok(one.line[0][0] >= one.own[0] - 0.01 && one.line[0][0] <= one.own[2] + 0.01 && one.line[0][1] >= one.own[1] - 0.01 && one.line[0][1] <= one.own[3] + 0.01, "the line begins at it");
      // one that stands aside says of what it is
      const { part } = said.chips[one.k];
      if (part) assert.equal(one.lines[0][0][1] === `${part}:`, one.line !== undefined, names(one));
    }
  }
});

it("the version before has the same said of it, with its own names and the symbols that are gone now", async (t) => {
  const level = await compared(t, ANALOG), { said, saidOf } = await level("xldo.xamp", { isBefore: true });
  assert.deepEqual(said.marks.map(({ part, is }) => `${part} ${is}`).sort(), ["MN1 changed", "MN2 changed", "MPD changed", "MPD2 gone"]);
  assert.deepEqual([saidOf("MN1"), saidOf("MPD"), saidOf("MPD2")], [["W 10 → 20 µm", "L 200 → 400 nm"], ["Gate pdb → pd"], ["gone"]]);
  // the value that is drawn is the one that stands out, and the other one is not crossed out
  const looks = said.chips.find(({ part }) => part === "MN1").lines[0].map(([look]) => look);
  assert.deepEqual(looks, ["what", "is", "what", "will"]);
});

it("a block says how much is different inside, and its pins on which net they were", async (t) => {
  const level = await compared(t, [...ANALOG, ["XAMP vfb vref gate vbn pd vin vss error_amp", "XAMP vref vfb gate vbn pd vin vss error_amp"], ["CFF vout vfb 2p", "CFF vout vfb 3p\nRNEW vout vfb 1meg"]]);
  const { said, saidOf, place } = await level("xldo"), at = (pin) => said.chips.filter(({ side }) => side).map((one) => [linesIn(one)[0], one.side, one.part]).find(([text]) => text.startsWith(pin));
  assert.deepEqual([at("vfb"), at("vref")], [["vfb → vref", -1, "XAMP"], ["vref → vfb", -1, "XAMP"]]);
  assert.deepEqual([saidOf("XAMP").at(-1), saidOf("CFF"), saidOf("RNEW")], ["4 changes inside", ["C 2 → 3 pF"], ["new"]]);
  assert.equal(place().length, said.chips.length);
  // one level above it is the sum of all that is below
  const top = await level("");
  assert.deepEqual([top.said.marks, top.said.chips.map(linesIn), top.said.chips[0].isInside], [[{ part: "XLDO", is: "inside" }], [["7 changes inside"]], true]);
});

test("the same change of equal devices is said once, and many lines are cut", () => {
  const part = (name, more) => ({ name, kind: "mosfet", x: 0, y: 0, width: 60, height: 60, hit: { x: 0, y: 0, width: 60, height: 60 }, pins: [["g", 0, 30, "a"]], lines: [], rails: [], e: {}, ...more }), none = { buses: new Map(), wires: [], labels: [], ports: [] };
  const w = (element, was, now) => row("changed", element, { values: [["w", was, now]] }), several = { ...none, parts: [part("m1")], drawnAs: new Map([["m2", "m1"], ["m3", "m1"]]) };
  const of = (rows, drawing = several, inside = {}) => Chips.of(drawing, { rows }, inside).chips.map(linesIn);
  assert.deepEqual(of([w("m1", "1u", "2u"), w("m2", "1u", "2u"), w("m3", "1u", "2u")]), [["W 1 → 2 µm"]]);
  assert.deepEqual(of([w("m1", "1u", "2u"), w("m3", "1u", "2u")]), [["m1 and m3: W 1 → 2 µm"]]);
  assert.deepEqual(of([w("m1", "1u", "2u"), w("m2", "1u", "3u")]), [["m1: W 1 → 2 µm", "m2: W 1 → 3 µm"]]);
  const values = [["w", "1u", "2u"], ["l", "1u", "2u"], ["nf", "1", "2"], ["m", "1", "2"], ["vt", "1", "2"]], one = { ...none, parts: [part("m1")], drawnAs: new Map() };
  assert.deepEqual(of([row("changed", "m1", { values })], one)[0], ["W 1 → 2 µm", "L 1 → 2 µm", "NF 1 → 2", "and 2 more"]);
  // another name alone, or other values of the layout, are not worth a mark
  assert.deepEqual(Chips.of(one, { rows: [row("renamed", "m1", { was: "m9" }), row("changed", "m1", { layout: true })] }), { marks: [], chips: [], spots: [] });
  // of many equal blocks only the first ones say what is in them
  const blocks = { ...none, drawnAs: new Map(), parts: Array.from({ length: 9 }, (_, k) => part(`x${k}`, { kind: "block", x: 100 * k, e: { cell: "inv" } })) }, inside = Chips.of(blocks, undefined, { inv: 2 });
  assert.deepEqual([inside.marks.length, inside.chips.length], [9, 3]);
});

it("in a schematic from Virtuoso what is gone still stands, and what is only in the netlist is marked", async (t) => {
  const { compared } = await copier(t, { changed: [["\nmm7 ", "\nmm20 net1 clk gnd! gnd! nch w=2e-6 l=30e-9 m=1\nmm7 "], ["\nmm9 outn clk vdd! vdd! pch l=30e-9 w=1e-6 m=1", ""], ["nch l=60e-9 w=6e-6 m=1", "nch l=60e-9 w=9e-6 m=1"]] }), { change, now, before, level, old } = await compared("xi0", "strongarm");
  const [after, past] = [Copied.drawingOf(now, level), Copied.drawingOf(before, old)], said = Chips.of(after, change), inShort = ({ chips }) => chips.map((one) => [one.part ?? one.left ?? one.net, one.is, ...linesIn(one)]), [lost] = after.marks;
  assert.deepEqual(inShort(said), [["mm0", "changed", "W 6 → 9 µm"], ["mm20", "new", "new"], ["M9", "gone", "gone"]]);
  // (the ground is at the symbol that still stands there, and nothing leads to a wire)
  assert.deepEqual(said.marks.map(({ part, left, is, room }) => [part ?? left, is, room]), [["mm0", "changed", undefined], ["mm20", "new", undefined], ["M9", "gone", Symbols.groundOf(lost)]]);
  assert.deepEqual([said.chips[2].room, said.chips[2].at, said.chips[2].elements], [Symbols.groundOf(lost), undefined, ["mm9"]]);
  assert.deepEqual(inShort(Chips.of(past, change, {}, true)), [["mm0", "changed", "W 6 → 9 µm"], ["mm9", "gone", "gone"]]);
  // when nothing is compared, one sees which places are not from the designer
  assert.deepEqual([Chips.of(after), Chips.of(past)], [{ marks: [{ part: "mm20", is: "added" }], chips: [], spots: [] }, { marks: [], chips: [], spots: [] }]);
});

test("a chip that stands aside says once what it is about", () => {
  const wall = { things: [[-70, -70, 130, 130]], wires: [] }, one = (lines, more) => ({ is: "changed", part: "m1", elements: ["m1"], lines, room: [0, 0, 60, 60], ...more }), firstOf = (chip) => Chips.place([chip], Chips.groundOf(wall), [-600, -600, 600, 600], 1, measure)[0].lines[0].map(([, text]) => text).join(" ");
  const w = (element, was, now) => row("changed", element, { values: [["w", was, now]] }), part = { name: "m1", kind: "mosfet", x: 0, y: 0, hit: { x: 0, y: 0, width: 60, height: 60 }, pins: [], e: {} }, drawing = { parts: [part], drawnAs: new Map([["m2", "m1"], ["m3", "m1"]]), buses: new Map(), wires: [], labels: [], ports: [] };
  const [both] = Chips.of(drawing, { rows: [w("m2", "1u", "2u"), w("m3", "1u", "2u")] }).chips;
  assert.deepEqual([firstOf(one([[["what", "W"], ["was", "1"]]])), firstOf(both), firstOf(one([[["is", "gone"]]], { part: undefined, left: "M9", is: "gone" }))], ["m1: W 1", "m2 and m3: W 1 → 2 µm", "M9: gone"]);
});

test("what is said gets larger than a small drawing, and from afar only dots are left", () => {
  assert.deepEqual([2, 1, 0.9, 0.6, 0.45, 0.3, 0.2].map((k) => +Chips.scaleFor(k).toFixed(2)), [1, 1, 1, 1.41, 2, 2.83, 4]);
  assert.deepEqual([0.9, 0.3, 0.2, 0.1].map((k) => Chips.isAfar(Chips.scaleFor(k))), [false, false, false, true]);
  const said = { marks: [], spots: [{ part: "m1", at: [5, 5] }], chips: [{ is: "changed", part: "m1", elements: ["m1"], lines: [[["what", "W"], ["was", "1"]]], room: [0, 0, 20, 20] }, { is: "changed", part: "x1", elements: ["x1"], lines: [[["was", "a"]]], room: [0, 0, 4, 4], side: 1 }] };
  assert.equal(String(Chips.draw(said, [], 8)), '<g><circle cx="10" cy="10" r="40" class="chip changed dot"></circle></g>'); // (none for a pin: its block has one)
  const placed = Chips.place(said.chips.slice(0, 1), Chips.groundOf({ things: [], wires: [] }), [-200, -200, 200, 200], 1, measure), text = String(Chips.draw(said, placed, 1));
  assert.match(text, /class="spot"/);
  assert.match(text, /<tspan class="what">W<\/tspan>.<tspan class="was">1<\/tspan>/);
});

test("many changes on a large sheet are placed in no time", () => {
  const things = [], chips = [];
  for (let k = 0; k < 3000; k++) things.push([(k % 60) * 150, Math.floor(k / 60) * 150, (k % 60) * 150 + 90, Math.floor(k / 60) * 150 + 80]);
  for (let k = 0; k < 300; k++) chips.push({ is: "changed", part: `m${k}`, elements: [`m${k}`], lines: [[["what", "W"], ["was", "10"], ["what", "→"], ["is", "20 µm"]]], room: things[k * 9] });
  const wires = things.slice(0, 2900).map(([x, y]) => [x + 90, y + 40, x + 150, y + 40]), ground = Chips.groundOf({ things, wires }, chips.map(({ part, room }) => [part, room])), start = performance.now();
  for (const scale of [1, 2, 4]) assert.ok(Chips.place(chips, ground, [0, 0, 9000, 7500], scale, measure).length > 250);
  assert.ok(performance.now() - start < 3000, `${performance.now() - start}`);
});

// ------------------------------------------------------------- above the drawing

const NOW = new Date(2027, 0, 5, 15, 0).getTime(), at = (hours, minutes = 0) => new Date(2027, 0, 5, hours, minutes).getTime();
const step = (by, title, more) => ({ id: `v${title.length}`, time: at(14, 32), by, title, text: "", ...more });
const ALL = { ...none, name: "the version of 14:10", cells: [{ cell: "ldo", definition: 3, real: 4, count: 4, rows: [] }, { cell: "error_amp", definition: 5, real: 2, count: 3, rows: [] }] };
const since = (steps, more) => ({ id: "v0", time: at(14, 10), by: "first", title: "First version here", steps, ...more }), line = (about) => Changed.of({ deck: "ldo.sp", on: 3, changes: ALL, ...about }, NOW), saysOf = ({ acts }) => acts.map(({ words, say }) => [words, say.type, say.do ?? say.is].filter((one) => one !== undefined).join(" "));

test("the line above the drawing: who has changed the netlist, how much, where and why", () => {
  const asked = "The LDO rings with 1 µF\nat the output", one = line({ since: since([step("agent", "A wider pass device", { asked, text: "The dropout was 180 mV." })]) });
  assert.deepEqual([one.is, one.title, one.sum, one.why], ["change", "Changed by the agent at 14:32", "4 changes here and 2 in error_amp", "A wider pass device · “The LDO rings with 1 µF at the output”"]);
  assert.equal(one.tip, "“The LDO rings with 1 µF\nat the output”\n\nAt 14:32, by the agent: A wider pass device\nThe dropout was 180 mV.");
  assert.deepEqual([saysOf(one), one.sides], [["Text history text", "Take it back history back", "OK agree"], ["Now", "As it was before: the version of 14:10", "As it is now"]]);
  // several steps for one question: this is the reason for all of them
  const several = line({ since: since([step("agent", "A zero", { asked }), step("agent", "A wider pass device", { asked })]) });
  assert.deepEqual([several.why, saysOf(several)[1]], ["“The LDO rings with 1 µF at the output”", "Take all back history back"]);
  // others say no more than who they are
  assert.deepEqual(["program", "virtuoso", "hand"].map((by) => { const { title, why } = line({ since: since([step(by, { program: "Changed by another program", virtuoso: "New netlist from Virtuoso", hand: "Changed by hand" }[by])]) }); return [title, why]; }),
    [["Changed by another program at 14:32", ""], ["New netlist from Virtuoso, 14:32", ""], ["Changed by hand at 14:32", ""]]);
  const both = line({ since: since([step("program", "Changed by another program"), step("agent", "A zero")]) });
  assert.deepEqual([both.title, both.why], ["Changed by the agent and by another program since 14:10", "A zero"]);
  // hundreds of them, in one answer or in many: only the newest ones are told one by one
  const many = (more) => line({ since: since(Array.from({ length: 300 }, (_, k) => step("agent", `Step ${300 - k}`, more(k)))) }), one300 = many(() => ({ asked })), parts = one300.tip.split("\n\n");
  assert.deepEqual([one300.why, parts.length, parts[1], parts[2], parts.at(-1)], ["“The LDO rings with 1 µF at the output”", 14, "288 changes before these", "At 14:32, by the agent: Step 289", "At 14:32, by the agent: Step 300"]);
  assert.equal(many(() => ({})).why, "Step 1 · Step 2 · Step 3 · Step 4 · Step 5 · and 295 more");
});

test("the line above the drawing: at work, not compared, asked for, not readable, proposed, and an earlier version", () => {
  const work = line({ since: since([step("agent", "A zero"), step("agent", "More")], { isWork: true }), changes: undefined });
  assert.deepEqual([work.is, work.title, work.sum, work.why, work.acts], ["work", "The agent is at work on ldo.sp", "2 changes until now", "What is different is shown when it is done", undefined]);
  const notice = line({ since: since([step("program", "Changed by another program")], { isNotice: true }), changes: undefined });
  assert.deepEqual([notice.is, notice.sum, saysOf(notice)], ["notice", undefined, ["Show what is different history compare", " agree"]]);
  const named = line({ since: since([step("hand", "Changed by hand")], { isAsked: true, name: "before layout" }) });
  assert.deepEqual([named.title, named.why, saysOf(named), named.sides[1]], ["Compared with “before layout”", "1 change since then, by hand", ["Text history text", "Go back to it history back", "Stop comparing noCompare"], "As it is in “before layout”"]);
  const fault = line({ since: since([step("agent", "A zero")], { fault: "it is not a text" }), changes: undefined });
  assert.deepEqual([fault.is, fault.title, fault.sum, fault.why, saysOf(fault)], ["fault", "ldo.sp cannot be read now", "Changed by the agent at 14:32", "it is not a text", ["Text history text", "Take it back history back"]]);
  const draft = { id: "p1", reason: "A wider pass device\nIt was too narrow." }, proposed = line({ draft }), done = line({ draft: { ...draft, isDone: true } });
  assert.deepEqual([proposed.title, proposed.why, saysOf(proposed), proposed.sides[0]], ["The agent wants to change ldo.sp", "A wider pass device", ["Apply decide true", "Don't apply decide false"], "After"]);
  assert.deepEqual([done.title, done.acts, line({ draft: { id: "p2", isNew: true }, changes: undefined }).title], ["Applying …", undefined, "ldo.sp is not saved yet"]);
  const past = line({ draft: { id: "v1", past: { id: "v1", time: at(13, 20), steps: [step("agent", "A zero", { time: at(13, 20) })] } } });
  assert.deepEqual([past.title, past.why, saysOf(past)], ["ldo.sp as it was at 13:20", "changed then by the agent: A zero", ["Text history text", "Compare with now history compare", "Go back to it history back", "Close history close"]]);
  // another file, and nothing at all
  assert.deepEqual([line({ changes: { ...ALL, name: "old.sp", place: "in old" } }).title, line({ changes: undefined })], ["Compared with old.sp", undefined]);
});

test("the list of what is different: who has done it and why, in the order in which it was done, and each change can be taken back", () => {
  const told = [], tell = new Proxy({}, { get: (_, name) => (...all) => told.push([name, ...all]) }), link = (words, onclick) => h("button.link", { onclick }, words), section = (title, count, ...inside) => h("section", {}, title, inside);
  const content = Changes({ section, link, list: (key, rows, make, most) => rows.slice(0, most).map(make) }, tell), open = new Map(), asked = "More phase margin", cells = [{ cell: "ldo", definition: 3, path: "xldo", copies: 1, real: 2, count: 2, rows: [row("changed", "MPASS", { values: [["w", "50u", "60u"]] }), row("gone", "RZ")] }];
  const steps = [step("agent", "1 kΩ puts it where the load pole is", { asked }), step("agent", "A zero in the loop", { asked, time: at(14, 31) })], nodes = content({ ...none, cells }, { deck: "ldo.sp", since: since(steps), open, here: 3 });
  assert.match(textOf(find(nodes, "div.versions")), /^Changed by the agent .*at 14:32“More phase margin”14:31A zero in the loop14:321 kΩ puts it where the load pole is$/);
  assert.match(textOf(nodes), /1 cell is different, 3 are the same\..*MPASS.*Width 50 µm → 60 µm.*RZ/);
  const press = (node) => { node.props.onclick({}); return told.splice(0)[0]; };
  assert.deepEqual([...find(nodes, "button.change"), ...find(nodes, "button.plain")].map(press), [["go", "xldo", { part: "MPASS" }], ["before", cells[0], { part: "RZ" }], ["undo", cells[0], cells[0].rows[0]], ["undo", cells[0], cells[0].rows[1]]]);
  // what is not of this netlist, or only proposed, can't be taken back
  for (const about of [{ draft: { id: "p1", reason: "A zero" } }, {}]) assert.equal(find(content({ ...none, cells, name: "old.sp", place: "in old" }, { deck: "ldo.sp", open, here: 3, ...about }), "button.plain").length, 0);
  assert.match(textOf(content(none, { deck: "ldo.sp", since: since(steps), open, here: 3 })), /The circuit is the same\./);
});

test("how much is different, in words", () => {
  const cell = (cell, definition, real) => ({ cell, definition, real, count: real, rows: [] }), sum = (more, on = 1) => Changed.sumOf({ ...none, ...more }, on);
  assert.equal(sum({ cells: [cell("a", 1, 1)] }), "1 change here");
  assert.equal(sum({ cells: [cell("a", 2, 1), cell("", 3, 3)] }), "1 change in a and 3 in the top level");
  assert.equal(sum({ cells: [cell("a", 1, 2), ...["b", "c", "d", "e"].map((name, k) => cell(name, k + 2, 5))] }), "2 changes here and 20 in 4 other cells");
  assert.equal(sum({ new: [{ cell: "buf", definition: 7 }], gone: [{ cell: "old" }, { cell: "older" }], params: [["vdd", "1", "2"]], lines: [["", ".op"], [".tran 1n", ""]] }), "A new cell buf, 2 cells are gone, parameter vdd 1 → 2 and 2 commands");
  assert.deepEqual([sum({ params: [["vdd", "1", "2"]] }), sum({ cells: [cell("a", 1, 1)], params: [["vdd", "1", "2"], ["vss", "0", "1"]], lines: [[".temp 25", ".temp 125"]] }), sum({ lines: [["", `.meas tran ${"x".repeat(40)}`]] })], ["Parameter vdd 1 → 2", "1 change here, 2 parameters and .temp 25 → .temp 125", "1 command"]);
  assert.equal(sum({ new: [{ cell: "buf", definition: 1 }] }), "This cell is new");
  assert.deepEqual([sum({ cells: [cell("a", 1, 0)] }), sum({})], ["Only names, or values of the layout, are different", "The circuit is the same"]);
});

test("from one change to the next, through all cells", () => {
  const all = { ...none, cells: [{ cell: "ldo", definition: 3, path: "x1", rows: [row("changed", "MPASS"), row("renamed", "M9", { was: "M8" }), row("gone", "R2")] }, { cell: "amp", definition: 5, path: "x1.xa", ports: { new: ["en"], gone: [] }, rows: [row("new", "M1"), row("changed", "M2", { was: "M3" })] }], new: [{ cell: "buf", definition: 9, path: "x1.xb" }, { cell: "unused", definition: 10, path: "" }] };
  const places = Changed.placesOf(all), names = places.map(({ change, row }) => `${change.cell} ${row ? row.element : ""}`.trim());
  assert.deepEqual(names, ["ldo MPASS", "ldo R2", "amp", "amp M1", "amp M2", "buf"]);
  assert.deepEqual([Changed.placeAt(places, 5, "M2"), Changed.placeAt(places, 5, "M3", true), Changed.placeAt(places, 5, "M3"), Changed.placeAt(places, 3, "M2"), Changed.placeAt(places, 3)], [4, 4, -1, -1, -1]);
  // from nowhere it is the first one of the open cell, or of all; after the last one comes the first
  assert.deepEqual([Changed.nextPlace(places, -1, 1, 5), Changed.nextPlace(places, -1, -1, 5), Changed.nextPlace(places, -1, 1, 77), Changed.nextPlace(places, 5, 1), Changed.nextPlace(places, 0, -1)], [2, 4, 0, 0, 5]);
});

test("the line as nodes of the page: its buttons say to the plugin what they stand for", () => {
  const told = [], tell = { say: (m) => told.push(m), list: () => told.push("list"), step: (by) => told.push(by), turn: (is) => told.push(is ? "before" : "now") }, places = [{}, {}, {}];
  const press = (nodes, words) => { const all = find(nodes, "button").filter((b) => (textOf(b) || b.props.title) === words); assert.equal(all.length, 1, words); all[0].props.onclick(); return told.splice(0); };
  const here = Changed.nodesOf(line({ since: since([step("agent", "A zero")]) }), { places, k: 1, isBefore: false }, tell);
  assert.match(textOf(here), /^Changed by the agent at 14:324 changes here and 2 in error_ampA zero2 of 3BeforeNowTextTake it backOK$/);
  assert.deepEqual([press(here, "4 changes here and 2 in error_amp"), press(here, "Before"), press(here, "Now"), press(here, "The next change (N)"), press(here, "Take it back"), press(here, "OK")], [["list"], ["before"], ["now"], [1], [{ type: "history", do: "back", id: "v0" }], [{ type: "agree" }]]);
  // in a cell where nothing is different there is no other side: a button goes to the first change
  const away = Changed.nodesOf(line({ on: 77, since: since([step("agent", "A zero")]) }), { places, k: -1 }, tell);
  assert.deepEqual([press(away, "Show it"), find(away, "span.sides").length, textOf(find(away, "span.steps"))], [[1], 0, "3"]);
});

// ------------------------------------------------------------ the list of the versions

const version = (id, by, title, time, more) => ({ id, by, title, time, text: "", ...more }), VERSIONS = [
  version("v6", "program", "Changed by another program", at(14, 50), { words: ["the top level: CLOAD C 50 → 80 fF"] }),
  version("v5", "agent", "A wider pass device", at(14, 32), { turn: "t2", asked: "Make it stable", text: "The dropout was 180 mV.", words: ["ldo: MPASS W 50 → 60 µm"], together: ["ldo: MPASS W 50 → 60 µm", "ldo: new CZ (1 pF)"] }),
  version("v4", "agent", "A zero", at(14, 30), { turn: "t2", asked: "Make it stable", words: ["ldo: new CZ (2 pF)"] }),
  version("v3", "agent", "Less current", at(14, 20), { turn: "t1", asked: "Save power", words: ["bias: RS R 4 → 8 kΩ"] }),
  version("v2", "hand", "Changed by hand", at(14, 15), { name: "before layout", words: ["bias: RS R 3 → 4 kΩ"] }),
  version("v1", "first", "First version here", at(14, 10) - 86400000)];

test("what the agent has done for one question is one entry in the history", () => {
  const entries = Versions.entriesOf(VERSIONS);
  assert.deepEqual(entries.map(({ id, was, versions }) => [id, was, versions.length]), [["v6", "v5", 1], ["v5", "v3", 2], ["v3", "v2", 1], ["v2", "v1", 1], ["v1", undefined, 1]]);
  assert.deepEqual([entries[1].words, entries[2].words, entries[4].words], [["ldo: MPASS W 50 → 60 µm", "ldo: new CZ (1 pF)"], ["bias: RS R 4 → 8 kΩ"], undefined]); // (what all of them have changed together, if that is known)
  assert.deepEqual(Versions.entriesOf(VERSIONS.map(({ together, ...one }) => one))[1].words, ["ldo: MPASS W 50 → 60 µm", "ldo: new CZ (2 pF)"]);
  assert.deepEqual(Versions.entriesOf(VERSIONS.slice(0, 3), "v3").map(({ id, was }) => [id, was]), [["v6", "v5"], ["v5", "v3"]]); // (there are older ones, which the page does not have)
  assert.deepEqual(entries.map((one) => Versions.wordsOf(one, NOW)), [{ title: "Changed by another program", why: "", about: "14:50" }, { title: "“Make it stable”", why: "", about: "14:32 · by the agent · 2 changes" }, { title: "“Save power”", why: "Less current", about: "14:20 · by the agent" }, { title: "Changed by hand", why: "", about: "14:15" }, { title: "First version here", why: "", about: "14:10" }]);
  assert.deepEqual(Versions.wordsOf({ versions: [VERSIONS[1]] }, NOW, true), { title: "A wider pass device", why: "The dropout was 180 mV.", about: "14:32 · by the agent" });
});

test("the history in the panel: a click shows a version, and each entry says what one can do with it", () => {
  const told = [], tell = { history: (step, more) => told.push([step, more]), menu: (acts) => told.push(acts.map(([words]) => words)), copy: (text) => told.push(text) }, link = (words, onclick) => h("button.link", { onclick }, words), card = (one) => h("div.card", {}, one.title, one.more), list = (key, rows, make, most) => rows.slice(0, most).map(make);
  const tab = Versions.Tab({ link, card, list }, tell), content = (more) => tab.content({ versions: VERSIONS, isMore: true, place: "/home/me/history/ldo.git", shortPlace: "ldo.git", ...more }, "v2"), press = (node) => { node.props.onclick({}); return told.splice(0); }, idsOf = (nodes) => find(nodes, "button.change").map(({ props: { data } }) => data.id);
  // the entry of a question has its versions below it when somebody unfolds it, and still has them after there is another one
  const first = content(), [fold] = find(first, "details"), unfold = (isOpen) => { fold.open = isOpen; fold.ontoggle(); };
  fold.append = (...more) => fold.inside.push(...more);
  assert.deepEqual([idsOf(first), textOf(fold)], [["v6", "v5", "v3", "v2", "v1"], "2 changes, one by one"]);
  unfold(true);
  unfold(false);
  assert.deepEqual([idsOf(first), idsOf(content())], [["v6", "v5", "v5", "v4", "v3", "v2", "v1"], ["v6", "v5", "v3", "v2", "v1"]]);
  unfold(true);
  assert.equal(idsOf(first).length, 7); // (they are not there twice)
  const added = { ...VERSIONS[1], id: "v7" }, hundreds = [...Array.from({ length: 500 }, (_, k) => ({ ...added, id: `x${k}` })), ...VERSIONS.slice(1)];
  assert.deepEqual([idsOf(content({ versions: [added, ...VERSIONS.slice(1)] })), idsOf(content({ versions: hundreds })).length], [["v7", "v7", "v5", "v4", "v3", "v2", "v1"], 1 + 40 + 3]);
  const nodes = content(), rows = find(nodes, "button.change");
  assert.deepEqual(idsOf(nodes), ["v6", "v5", "v5", "v4", "v3", "v2", "v1"]);
  assert.deepEqual([press(rows[1]), press(rows[2]), press(rows[4])], [[["show", { id: "v5", was: "v3" }]], [["show", { id: "v5" }]], [["show", { id: "v3" }]]]);
  assert.deepEqual(find(nodes, "button.change.is-shown").map(({ props: { data } }) => data.id), ["v2"]);
  assert.match(textOf(rows[1]), /^“Make it stable”14:32 · by the agent · 2 changesldo: MPASS W 50 → 60 µmldo: new CZ \(1 pF\)$/);
  assert.match(textOf(rows[5]), /^Changed by hand14:15before layoutbias: RS R 3 → 4 kΩ$/);
  const acts = find(nodes, "button.plain.more-acts").map((node) => press(node)[0]);
  assert.deepEqual([acts[0], acts[1], acts[5]], [["Give it a name …", "Show the text"], ["Compare with now", "Go back to it", "Give it a name …", "Show the text"], ["Compare with now", "Go back to it", "Change its name …", "Show the text"]]);
  assert.deepEqual([press(find(nodes, "button.more")[0]), press(find(nodes, "button.plain").at(-1))], [[["more", undefined]], ["/home/me/history/ldo.git"]]);
  assert.match(textOf(nodes), /Show older versions.*git log/);
  // nothing is there yet, it is switched off, or Git cannot keep it
  assert.match(textOf(tab.content({})), /^There is no version of this netlist yet/);
  assert.match(textOf(tab.content({ isOff: true })), /switched off/);
  assert.match(textOf(tab.content({ fault: "No space left" })), /^The history is not keptNo space left/);
});

test("what has happened to one device", () => {
  const tab = Versions.Tab({ link: h, card: h }, { history: () => {} }), nodes = tab.ofElement({ unknown: 0, found: [
    { version: VERSIONS[1], row: row("changed", "MPASS", { kind: "pmos", values: [["w", "50u", "60u"]] }) }, { version: VERSIONS[4], row: row("renamed", "MPASS", { was: "M1" }) }, { version: VERSIONS[5], row: row("new", "M1", { about: "pch w=50u l=200n" }) }] });
  const when = (k) => Words.start(Words.moment(VERSIONS[k].time));
  assert.deepEqual(nodes.map(textOf), [`W 50 → 60 µm${when(1)} by the agent“Make it stable”`, `was M1${when(4)} by hand`, `New: pch 50 µm / 200 nm${when(5)} `]);
  // nothing, or nobody knows it
  assert.deepEqual(tab.ofElement({ found: [], unknown: 0 }).map(textOf), ["It is as it was in the first version here."]);
  const [step, left] = tab.ofElement({ found: [{ version: VERSIONS[5], row: row("new", "M1", { about: "with its cell" }) }], unknown: 2 }).map(textOf);
  assert.match(step, /^New: with its cell/);
  assert.match(left, /^Not known for 2 versions: /);
});
