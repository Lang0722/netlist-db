// What has happened to a netlist, in a window without a screen (window.js), with the real engine and the real Git: who has changed it, what is different
// since then, and the way back. CIRCUIT_GIT: the program git; without it, the one of this computer.
const test = require("node:test");
const assert = require("node:assert/strict");
const { execFileSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { windowOf, until, remove } = require("./window");

const ENGINE = process.env.CIRCUIT_ENGINE, GIT = process.env.CIRCUIT_GIT || "git", LDO = fs.readFileSync(path.join(__dirname, "../example/ldo.sp"), "utf8");
const isThere = (() => { try { execFileSync(GIT, ["--version"]); return true; } catch { return false; } })(), it = (name, act) => test(name, { skip: !isThere && "there is no git" }, act);
const changed = (text, ...all) => all.reduce((one, [from, to]) => { assert.ok(one.includes(from), `not in the text: ${from}`); return one.replace(from, to); }, text);
const WIDER = ["pch w=50u l=0.2u m=16", "pch w=60u l=0.2u m=20"], LOWER = ["R2 vfb vss 120k", "R2 vfb vss 100k"], MORE = ["CFF vout vfb 2p\n", "CFF vout vfb 3p\nRZ vout nz 1k\nCZ nz gate 1p\n"], DRIVEN = ["MPD2 mirror pd_n", "MPD2 mirror pdb"];

// A folder with these files: `{ name: text }`. `window()`: one that opens the first of them; all of them have the same history
function desk(t, files = { "ldo.sp": LDO }) {
  const top = fs.mkdtempSync(path.join(os.tmpdir(), "history-")), at = (name) => path.join(top, "work", name), [deck] = Object.keys(files);
  t.after(() => remove(top));
  const put = (name, text) => { fs.mkdirSync(path.dirname(at(name)), { recursive: true }); fs.writeFileSync(at(name), text); }, textOf = (name = deck) => fs.readFileSync(at(name), "utf8"), write = (name, ...changes) => put(name, changed(textOf(name), ...changes));
  for (const [name, text] of Object.entries(files)) put(name, text);
  async function window({ first = deck, settings } = {}) {
    const w = windowOf(t, { settings: { "circuit.engine": ENGINE, "circuit.git": GIT, "circuit.historyFolder": path.join(top, "history"), ...settings } });
    await w.start("circuit");
    await w.circuit.open(at(first));
    const page = w.pages["circuit.schematic"], { history } = w.circuit, versions = () => page.last("history").versions, tell = (step, more) => page.tells("history", { do: step, ...more });
    const own = {
      w, page, history, versions, tell,
      // The list, when it has so many versions, and words for the newest one
      has: (count) => until(() => versions().length === count && (count === 1 || versions()[0].words) && versions(), `${count} versions with words`),
      // The person writes something else in the editor, and saves it
      async edit(name, ...changes) { await (await own.type(name, ...changes)).save(); await w.circuit.read(); },
      async type(name, ...changes) { const document = await w.workspace.openTextDocument(at(name)); return Object.assign(document, { text: changed(document.isDirty ? document.getText() : textOf(name), ...changes), isDirty: true }); },
      // The agent writes it
      async agent(name, who, ...changes) { await history.begin(at(name), { by: "agent", ...who }); write(name, ...changes); await history.end(at(name)); await w.circuit.read(); },
      // The level that the page has, when it is like that
      shown: (is) => until(() => { const level = page.last("level"); return is(level) && level; }, "the level"),
      since: () => { const { since } = w.circuit.state(); return since && [since.title, since.steps.map(({ title }) => title)]; },
      marks: ({ changes } = w.circuit.state()) => changes && changes.cells.flatMap(({ cell, rows }) => rows.map(({ element, is }) => `${cell} ${element} ${is}`)),
    };
    await until(() => page.last("history") && versions().length, "the first version");
    return own;
  }
  return { top, at, put, write, textOf, window };
}
const short = (all) => all.map(({ by, title, text, words }) => [by, title, text, words && words[0]]);

// ------------------------------------------------------------------------ what is recorded

it("whoever changes the netlist: each change is a version, with who it was, why, and what is different", async (t) => {
  const { write, put, textOf, window } = desk(t), { w, edit, agent, has, history } = await window();
  assert.deepEqual(short(await has(1)), [["first", "First version here", "", undefined]]);
  await edit("ldo.sp", LOWER);
  await has(2);
  await agent("ldo.sp", { title: "A wider pass device", text: "The dropout was 180 mV.", turn: "a-1", asked: "Lower the dropout" }, WIDER);
  await has(3);
  write("ldo.sp", ["CLOAD clk_div 0 50f", "CLOAD clk_div 0 80f"]); // (nobody has told of it)
  await w.circuit.read();
  await has(4);
  const end = history.command({ text: "sed -i s/120k/90k/ ldo.sp", turn: "a-2", asked: "Try 90k" });
  write("ldo.sp", ["R1 vout vfb 120k", "R1 vout vfb 90k"]);
  end();
  await w.circuit.read();
  await has(5);
  put("ldo.sp", `** Generated on: Mar  3 13:20:00 2026\n${textOf("ldo.sp")}`);
  await w.circuit.read(); // (it says from now on when Virtuoso has made it, but it did not before)
  await has(6);
  write("ldo.sp", ["Mar  3 13:20:00", "Mar  3 14:05:00"], DRIVEN);
  await w.circuit.read();
  const all = await has(7);
  assert.deepEqual(short(all), [
    ["virtuoso", "New netlist from Virtuoso", "", "error_amp: MPD2 Gate pd_n → pdb"],
    ["virtuoso", "New netlist from Virtuoso", "", "The circuit is the same"],
    ["agent", "With a command", "sed -i s/120k/90k/ ldo.sp", "ldo: R1 R 120 → 90 kΩ"],
    ["program", "Changed by another program", "", "the top level: CLOAD C 50 → 80 fF"],
    ["agent", "A wider pass device", "The dropout was 180 mV.", "ldo: MPASS W 50 → 60 µm, M 16 → 20"],
    ["hand", "Changed by hand", "", "ldo: R2 R 120 → 100 kΩ"],
    ["first", "First version here", "", undefined],
  ]);
  assert.deepEqual([all[4].asked, all[4].turn, all[2].turn, w.boxes], ["Lower the dropout", "a-1", "a-2", []]);
  // Git itself can read it
  const { place } = w.pages["circuit.schematic"].last("history"), log = execFileSync(GIT, [`--git-dir=${place}`, "log", "--format=%an <%ae>"], { encoding: "utf8", env: { ...process.env, ...(path.isAbsolute(GIT) && { GIT_EXEC_PATH: path.dirname(GIT) }) } }).trim().split("\n");
  assert.deepEqual([log.length, log[2], log[5]], [7, "The agent <agent@workbench>", `${os.userInfo().username} <hand@workbench>`]);
});

it("what was changed while the netlist was not open is a version when it is opened, and a line tells of it", async (t) => {
  const { write, window } = desk(t);
  await window().then(({ w }) => w.close());
  const again = await window();
  assert.deepEqual([again.versions().length, again.since()], [1, undefined]); // (it is as it was)
  again.w.close();
  write("ldo.sp", WIDER);
  const { has, since, page, tell, marks, w } = await window();
  assert.deepEqual(short(await has(2))[0], ["program", "Changed by another program", "It was not open here at that time.", "ldo: MPASS W 50 → 60 µm, M 16 → 20"]);
  const told = page.last("changes");
  assert.deepEqual([since(), told.since.isNotice, told.changes], [["First version here", ["Changed by another program"]], true, undefined]); // (nothing is marked until somebody asks for it)
  tell("compare", { id: told.since.id });
  await until(marks, "what is different");
  assert.deepEqual([marks(), page.last("changes").since.isAsked, page.last("changes").isNew], [["ldo MPASS changed"], true, true]);
  // the drawing of the last session comes back: an old change is not told of once more
  w.close();
  const last = await window({ settings: {} });
  assert.equal(last.since(), undefined);
});

it("a netlist that nobody can read is a version as well, and the next one tells what is different from the last good one", async (t) => {
  const { put, textOf, window } = desk(t), { w, has, versions, agent } = await window(), good = textOf();
  put("ldo.sp", "\x00\x01\x02\x03".repeat(100));
  assert.match(await w.circuit.read(), /it is not a text/);
  await until(() => versions().length === 2 && versions()[0].words, "the one that is broken");
  assert.deepEqual([versions()[0].isBroken, versions()[0].words], [true, ["The netlist cannot be read: it is not a text"]]);
  put("ldo.sp", changed(good, WIDER));
  await w.circuit.read();
  assert.deepEqual((await has(3))[0].words, ["ldo: MPASS W 50 → 60 µm, M 16 → 20"]);
  // the agent corrects what it has broken: that is compared with the good one, too
  await agent("ldo.sp", { title: "More", turn: "1" }, LOWER);
  assert.deepEqual((await has(4))[0].words, ["ldo: R2 R 120 → 100 kΩ"]);
});

it("all files of the netlist that a designer changes, and no models", async (t) => {
  const [start, ...rest] = LDO.split("* ---------------------------------------------------------------- analog\n"), cells = rest.join("").slice(0, rest.join("").indexOf("* ---------------------------------------------------------------- the test bench")), bench = rest.join("").slice(cells.length).replace(/^\.model.*\n/gm, "");
  const { at, window, write } = desk(t, { "tb.sp": `${start}.include 'parts/analog.inc'\n.include '../pdk/models.inc'\n${bench}`, "parts/analog.inc": cells, "../pdk/models.inc": `${LDO.match(/^\.model.*$/gm).join("\n")}\n${"* process\n".repeat(300000)}` });
  const { edit, has, w } = await window();
  await edit("parts/analog.inc", WIDER);
  assert.deepEqual((await has(2))[0].words, ["ldo: MPASS W 50 → 60 µm, M 16 → 20"]);
  write("../pdk/models.inc", ["vto=0.4", "vto=0.45"]);
  await w.circuit.read();
  const { place } = w.pages["circuit.schematic"].last("history"), files = execFileSync(GIT, [`--git-dir=${place}`, "ls-tree", "-r", "--name-only", "main"], { encoding: "utf8", env: { ...process.env, ...(path.isAbsolute(GIT) && { GIT_EXEC_PATH: path.dirname(GIT) }) } });
  assert.equal(files, "parts/analog.inc\ntb.sp\n");
  assert.equal(w.pages["circuit.schematic"].last("history").versions.length, 2);
  assert.ok(!fs.readdirSync(at(".")).some((name) => name.startsWith(".")), "nothing is written beside the netlist");
});

it("the person has edits that are not saved when the agent writes into the same text", async (t) => {
  const { at, window } = desk(t), { w, history, type, has } = await window(), document = await type("ldo.sp", LOWER);
  await history.begin(at("ldo.sp"), { by: "agent", title: "A wider pass device", turn: "1" });
  document.text = changed(document.getText(), WIDER); // (in the editor)
  await history.end(at("ldo.sp"), { isLate: true });
  await w.circuit.read();
  assert.equal((await has(1)).length, 1);
  await document.save();
  const [one] = await has(2);
  assert.deepEqual([one.by, one.title, one.text, one.words], ["agent", "A wider pass device", "It was saved by hand, with other changes.", ["ldo: R2 R 120 → 100 kΩ", "ldo: MPASS W 50 → 60 µm, M 16 → 20"]]);
  document.text = changed(document.getText(), DRIVEN);
  await document.save();
  assert.equal((await has(3))[0].by, "hand"); // (that one is over)
});

it("the agent writes a netlist that is not open, and a new one", async (t) => {
  const { at, put, window } = desk(t, { "ldo.sp": LDO, "other.sp": LDO }), { w, history, has } = await window();
  for (const name of ["other.sp", "new.sp"]) {
    await history.begin(at(name), { by: "agent", title: `Written: ${name}`, turn: "1" });
    put(name, changed(LDO, WIDER));
    await history.end(at(name));
  }
  await history.begin(at("notes.txt"), { by: "agent", title: "Notes" });
  put("notes.txt", "a text");
  await history.end(at("notes.txt"));
  assert.equal((await has(1)).length, 1); // (none of them is of this netlist)
  await w.circuit.open(at("other.sp"));
  await until(() => w.pages["circuit.schematic"].last("history").versions.length === 2, "both versions of the other one");
  assert.deepEqual(w.pages["circuit.schematic"].last("history").versions.map(({ title }) => title), ["Written: other.sp", "First version here"]);
  await w.circuit.open(at("new.sp"));
  await until(() => w.pages["circuit.schematic"].last("history").versions[0].title === "Written: new.sp", "that of the new one");
});

it("without Git, and when nobody wants a history", async (t) => {
  const { top, window, write } = desk(t), w = windowOf(t, { settings: { "circuit.engine": ENGINE, "circuit.git": "/none/git", "circuit.historyFolder": path.join(top, "history") } });
  await w.start("circuit");
  await w.circuit.open(path.join(top, "work/ldo.sp"));
  const page = w.pages["circuit.schematic"], told = await until(() => page.all("history").find(({ fault }) => fault), "why there is none");
  assert.deepEqual([told.fault, told.versions, w.boxes], ["the program git is not there", [], []]);
  write("ldo.sp", WIDER);
  assert.equal(await w.circuit.read(), undefined);
  assert.equal(w.circuit.state().level.elements.length > 5, true);
  // it is switched off, and on again
  const other = await window({ settings: { "circuit.history": true } });
  other.w.set({ "circuit.history": false });
  await until(() => other.page.last("history").isOff, "the end of it");
  write("ldo.sp", LOWER);
  await other.w.circuit.read();
  other.w.set({ "circuit.history": true });
  assert.equal((await other.has(2))[0].by, "program");
});

// ------------------------------------------------------------------------ what is shown of it

it("what the agent has changed is marked, all of one answer together, until the person has seen it", async (t) => {
  const { window } = desk(t), { w, page, agent, edit, since, marks, tell } = await window();
  await agent("ldo.sp", { title: "A wider pass device", turn: "1" }, WIDER);
  assert.deepEqual([since(), marks()], [["First version here", ["A wider pass device"]], ["ldo MPASS changed"]]);
  const { level, changes, since: told } = page.last("level");
  assert.deepEqual([level.path, changes.name, told.steps[0].by, told.isNotice, w.contexts["circuit.isCompared"]], ["", `the version of ${new Date(told.time).toTimeString().slice(0, 5)}`, "agent", undefined, true]); // (it comes with the level)
  await agent("ldo.sp", { title: "And a zero", turn: "1" }, MORE);
  assert.deepEqual([since(), marks()], [["First version here", ["And a zero", "A wider pass device"]], ["ldo RZ new", "ldo CFF changed", "ldo CZ new", "ldo MPASS changed"]]);
  await edit("ldo.sp", LOWER); // what the person changes then is marked with it
  assert.deepEqual([since()[1], marks().length], [["Changed by hand", "And a zero", "A wider pass device"], 5]);
  // the next answer begins anew
  await agent("ldo.sp", { title: "The gate of MPD2", turn: "2" }, DRIVEN);
  assert.deepEqual([since(), marks()], [["Changed by hand", ["The gate of MPD2"]], ["error_amp MPD2 changed"]]);
  // it was seen: and what comes in the same answer after that is marked alone
  page.tells("agree");
  await until(() => !since(), "the end of it");
  assert.deepEqual([page.last("changes").changes, page.last("changes").since, w.contexts["circuit.isCompared"]], [undefined, undefined, false]);
  await agent("ldo.sp", { title: "The load", turn: "2" }, ["CLOAD clk_div 0 50f", "CLOAD clk_div 0 80f"]);
  assert.deepEqual([since(), marks()], [["The gate of MPD2", ["The load"]], [" CLOAD changed"]]);
  // what is as it was before marks nothing any more
  await agent("ldo.sp", { title: "The load as it was", turn: "2" }, ["CLOAD clk_div 0 80f", "CLOAD clk_div 0 50f"]);
  assert.deepEqual([since(), marks()], [undefined, undefined]);
  // by hand alone: nothing. With an earlier version that was asked for it stays, and goes along
  await edit("ldo.sp", ["R1 vout vfb 120k", "R1 vout vfb 90k"]);
  assert.equal(since(), undefined);
  tell("compare", { id: page.last("history").versions.at(-1).id });
  await until(since, "the first version");
  assert.deepEqual([marks().length, page.last("changes").since.isAsked], [7, true]);
  await agent("ldo.sp", { title: "Back", turn: "3" }, ["R1 vout vfb 90k", "R1 vout vfb 120k"]);
  assert.deepEqual([marks().length, since()[0], page.last("level").since.isAsked], [6, "First version here", true]);
  await w.run("circuit.noCompare");
  assert.equal(since(), undefined);
});

it("what comes from Virtuoso or from another program is marked, and the comparison with a file goes before it", async (t) => {
  const { write, put, textOf, window, at } = desk(t, { "ldo.sp": `** Generated on: Mar  3 13:20:00 2026\n${LDO}`, "old.sp": LDO }), { w, since, marks, page } = await window();
  write("ldo.sp", WIDER);
  await w.circuit.read();
  assert.deepEqual([since(), marks()], [["First version here", ["Changed by another program"]], ["ldo MPASS changed"]]);
  put("ldo.sp", changed(textOf(), ["13:20:00", "13:40:00"], LOWER));
  await w.circuit.read();
  assert.deepEqual([since(), marks()], [["Changed by another program", ["New netlist from Virtuoso"]], ["ldo R2 changed"]]);
  await w.run("circuit.compareWith", w.vscode.Uri.file(at("old.sp")));
  assert.deepEqual([since(), marks(), page.last("changes").since], [undefined, ["ldo R2 changed", "ldo MPASS changed"], undefined]);
  write("ldo.sp", DRIVEN);
  await w.circuit.read();
  assert.deepEqual([since(), marks().length], [undefined, 3]);
});

it("an earlier version is drawn as it was, with what was different from the one before", async (t) => {
  const { window } = desk(t), { w, page, agent, edit, has, tell, marks, shown } = await window();
  await agent("ldo.sp", { title: "A wider pass device", text: "The dropout.", turn: "1", asked: "Lower it" }, WIDER);
  await edit("ldo.sp", LOWER);
  await agent("ldo.sp", { title: "And a zero", turn: "2" }, MORE);
  const [newest, , wider, first] = await has(4);
  page.tells("go", { path: "XOSC" });
  await shown(({ level }) => level.path === "XOSC");
  tell("show", { id: wider.id });
  const then = await shown(({ draft }) => draft && draft.past), { past } = then.draft, paramsOf = ({ level }, name) => (level.elements.find((one) => one.name === name) || {}).params;
  assert.deepEqual([then.level.path, past.title, past.text, past.asked, past.by, marks(then), then.since], ["XLDO", "A wider pass device", "The dropout.", "Lower it", "agent", ["ldo MPASS changed"], null]);
  assert.deepEqual([paramsOf(then, "MPASS").w, paramsOf(then, "R2").r, paramsOf(then, "RZ")], [6e-5, 120000, undefined]);
  // questions are about that one, and `was` about the one before. All others get the netlist as it is
  page.tells("ask", { id: "q1", question: ["was", "element", "XLDO", "MPASS"] });
  assert.equal((await page.gets("answer", ({ id }) => id === "q1")).answer.element.params.w, 5e-5);
  assert.equal((await w.circuit.ask("element", "XLDO", "R2")).element.params.r, 100000);
  // the lists show it, too; and the netlist is read again meanwhile: it stays
  assert.deepEqual((await w.views["circuit.cells"].rows.getChildren()).filter((row) => /different/.test(w.views["circuit.cells"].rows.getTreeItem(row).description)).map(({ cell }) => cell), ["ldo"]);
  await edit("ldo.sp", DRIVEN);
  assert.equal(page.last("level").draft.past.id, wider.id);
  // the first one has none before it
  tell("show", { id: first.id });
  const start = await shown(({ draft }) => draft && draft.past && draft.past.id === first.id);
  assert.deepEqual([start.changes, paramsOf(start, "MPASS").w], [null, 5e-5]);
  tell("close");
  const now = await shown(({ draft }) => !draft);
  assert.deepEqual([now.level.path, paramsOf(now, "MPASS").w, paramsOf(now, "RZ").r], ["XLDO", 6e-5, 1000]);
  // the newest one is the netlist itself
  tell("show", { id: (await has(5))[0].id });
  await until(() => (w.circuit.state().since || {}).isAsked, "what is different in it");
  assert.deepEqual([marks(), page.last("level").draft, newest.title], [["error_amp MPD2 changed"], undefined, "And a zero"]);
});

it("what the agent proposes comes back after an earlier version, unless it is decided meanwhile", async (t) => {
  const { at, textOf, window } = desk(t), { w, page, edit, has, tell, shown: level } = await window();
  await edit("ldo.sp", LOWER);
  const [, first] = await has(2), by = (id) => ({ id, reason: "More current", texts: () => ({ [at("ldo.sp")]: changed(textOf(), WIDER) }), decide() {}, showText() {}, hideText() {} }), shown = () => { const { draft } = page.last("level"); return draft && (draft.past ? draft.past.title : draft.id); }, comes = (what) => level(() => shown() === what);
  await w.circuit.propose(by("p1"));
  assert.equal(page.last("level").draft.reason, "More current");
  tell("show", { id: first.id });
  await comes("First version here");
  tell("close");
  await comes("p1");
  tell("show", { id: first.id });
  await comes("First version here");
  await w.circuit.endProposal("p1");
  tell("close");
  await comes(undefined);
  // and a proposal takes the place of an earlier version
  tell("show", { id: first.id });
  await comes("First version here");
  await w.circuit.propose(by("p2"));
  assert.equal(shown(), "p2");
  await w.circuit.endProposal("p2");
  assert.equal(shown(), undefined);
});

it("the text of a version, beside that of the one before, and beside the one that it has now", async (t) => {
  const { at, window } = desk(t, { "tb.sp": "* tb\n.include 'amp.inc'\nV1 in 0 1\nX1 in out amp\n.end\n", "amp.inc": ".subckt amp a b\nR1 a b 1k\nC1 b 0 1p\n.ends\n" }), { w, has, edit, tell, shown } = await window();
  await edit("amp.inc", ["1k", "2k"]);
  await edit("tb.sp", ["V1 in 0 1", "V1 in 0 2"]);
  const [, second, first] = await has(3), tabs = () => w.groups.flatMap((group) => group.tabs).map(({ input }) => [input.original, input.modified || input.uri].filter(Boolean)), texts = async () => Promise.all(tabs().filter(([one, other]) => other || (one && one.scheme === "circuit-version")).at(-1).map(async (uri) => [path.basename(uri.path), (await w.workspace.openTextDocument(uri)).getText().match(/R1.*|V1.*/)[0]]));
  tell("text", { id: second.id });
  await until(() => tabs().some(([, other]) => other), "both texts");
  assert.deepEqual(await texts(), [["amp.inc", "R1 a b 1k"], ["amp.inc", "R1 a b 2k"]]);
  tell("text", { id: first.id, isNow: true });
  await until(async () => (await texts())[0][1] === "V1 in 0 1", "the netlist as it is now");
  assert.deepEqual([await texts(), tabs().at(-1)[1].scheme], [[["tb.sp", "V1 in 0 1"], ["tb.sp", "V1 in 0 2"]], "file"]);
  tell("text", { id: first.id }); // (there is none before it)
  await until(async () => (await texts()).length === 1, "the first one alone");
  assert.deepEqual(await texts(), [["tb.sp", "V1 in 0 1"]]);
  // the text of what is drawn: that of the version, where it is another one
  tell("show", { id: second.id });
  await shown(({ draft }) => draft && draft.past);
  w.pages["circuit.schematic"].tells("text", { what: { part: "X1" } });
  await until(async () => (await texts())[0][0] === "tb.sp" && tabs().at(-1).length === 1, "the text with X1");
  assert.equal(at("tb.sp"), tabs().at(-1)[0].path);
  tell("close");
  await until(() => !tabs().flat().some((uri) => uri && uri.scheme === "circuit-version"), "the end of the texts");
});

it("a version gets a name, and one element tells what has happened to it", async (t) => {
  const { window } = desk(t), { w, page, edit, has, tell, versions } = await window();
  w.answers.push([/^A Name for the Version of/, " before the new bias "]);
  await w.run("circuit.nameVersion");
  assert.equal(versions()[0].name, "before the new bias");
  await edit("ldo.sp", WIDER);
  await edit("ldo.sp", ["MPASS vout", "MP0 vout"]);
  await edit("ldo.sp", LOWER);
  await edit("ldo.sp", ["w=60u", "w=70u"]);
  const all = await has(5);
  w.answers.push([/^A Name/, "before the new bias"]);
  tell("name", { id: all[0].id });
  await until(() => w.boxes.some(({ text }) => /^Another version is called/.test(text)), "that it is taken");
  w.answers.push([/^A Name/, ""]);
  tell("name", { id: all[4].id });
  await until(() => !versions()[4].name, "the end of the name");
  page.tells("ask", { id: "h", question: ["history", "ldo", "mp0"] });
  const { answer } = await page.gets("answer", ({ id }) => id === "h");
  assert.deepEqual(answer.map(({ version, row: { is, element, was, values } }) => [version.id, is, element, was, values]), [[all[0].id, "changed", "MP0", undefined, [["w", "60u", "70u"]]], [all[2].id, "renamed", "MP0", "MPASS", undefined], [all[3].id, "changed", "MPASS", undefined, [["w", "50u", "60u"], ["m", "16", "20"]]]]);
});

// ------------------------------------------------------------------------ the way back

it("back to an earlier version: that is a version as well, so there is a way back from it", async (t) => {
  const { at, textOf, window } = desk(t), { w, page, agent, edit, has, tell, since, type } = await window();
  fs.chmodSync(at("ldo.sp"), 0o640);
  await agent("ldo.sp", { title: "A wider pass device", turn: "1" }, WIDER);
  const wider = textOf(), [, first] = await has(2);
  tell("back", { id: first.id });
  await has(3);
  await until(() => w.boxes.some(({ text }) => /^ldo\.sp is again as it was at/.test(text)), "the message");
  assert.deepEqual([textOf() === LDO, since(), page.last("level").level.elements.length > 0, fs.statSync(at("ldo.sp")).mode & 0o777, fs.readdirSync(path.dirname(at("ldo.sp")))], [true, undefined, true, 0o640, ["ldo.sp"]]);
  const [back] = await has(3);
  assert.deepEqual([back.by, back.title, back.words], ["back", `Back to the version of ${new Date(first.time).toTimeString().slice(0, 5)}`, ["ldo: MPASS W 60 → 50 µm, M 20 → 16"]]);
  // "Undo" in the message, with edits that are not saved: they are a version of their own first
  await type("ldo.sp", LOWER);
  w.answers.push([/has edits that are not saved$/, "Save and Go Back"], [/^ldo\.sp is again as it was/, "Undo"]);
  const before = w.boxes.length;
  tell("back", { id: (await has(3))[1].id });
  await until(() => w.boxes.length >= before + 3, "the second way back");
  const all = await has(6);
  assert.deepEqual([short(all).slice(0, 3).map(([by, , , words]) => [by, words]), textOf().includes("R2 vfb vss 100k"), textOf().includes("w=50u l=0.2u m=16")], [[["back", "ldo: R2 R 120 → 100 kΩ"], ["back", "ldo: R2 R 100 → 120 kΩ"], ["hand", "ldo: R2 R 120 → 100 kΩ"]], true, true]);
  assert.ok(wider !== textOf());
  // the person does not want that, and a file that they may not write
  await type("ldo.sp", DRIVEN);
  tell("back", { id: first.id });
  await until(() => w.boxes.filter(({ text }) => /has edits that are not saved$/.test(text)).length === 2, "the question");
  await new Promise((done) => setTimeout(done, 50));
  assert.equal(page.last("history").versions.length, 6);
  w.documents.find(({ isDirty }) => isDirty).isDirty = false;
  fs.chmodSync(at("ldo.sp"), 0o440);
  tell("back", { id: first.id });
  await until(() => w.boxes.some(({ text }) => text === "Nothing was changed: you may not write ldo.sp."), "why not");
  tell("back", { id: page.last("history").versions[0].id });
  await until(() => w.boxes.some(({ text }) => /^ldo\.sp is as it was /.test(text)), "that it is so already");
  assert.equal(page.last("history").versions.length, 6);
});

it("back to a version with a file that is gone, and the other netlists of the folder stay as they are", async (t) => {
  const AMP = ".subckt amp a b\nR1 a b 1k\nC1 b 0 1p\n.ends\n", TOP = "* tb\n.include 'parts/amp.inc'\nV1 in 0 1\nX1 in out amp\n.end\n";
  const { at, put, textOf, window } = desk(t, { "tb.sp": TOP, "parts/amp.inc": AMP, "other.sp": TOP.replace("V1 in 0 1", "V1 in 0 3") }), { w, page, has, tell, shown } = await window();
  await w.circuit.open(at("other.sp"));
  await until(() => page.last("history").versions.length === 2, "the other netlist"); // (the file with the amplifier is in both)
  await w.circuit.open(at("tb.sp"));
  put("other.sp", TOP.replace("V1 in 0 1", "V1 in 0 7"));
  put("tb.sp", TOP.replace(".include 'parts/amp.inc'\n", AMP));
  fs.rmSync(at("parts"), { recursive: true });
  await w.circuit.read();
  const all = await has(2);
  tell("show", { id: all[1].id });
  const then = await shown(({ draft }) => draft && draft.past);
  assert.deepEqual([then.level.elements.map(({ name, cell }) => [name, cell]), then.changes], [[["X1", "amp"], ["V1", undefined]], null]);
  tell("back", { id: all[1].id });
  await until(() => w.boxes.some(({ text }) => /^tb\.sp is again as it was/.test(text)), "the way back");
  assert.deepEqual([textOf("tb.sp"), textOf("parts/amp.inc"), textOf("other.sp").includes("V1 in 0 7"), page.last("level").draft], [TOP, AMP, true, undefined]);
  assert.deepEqual((await until(() => page.last("history").versions[0].by === "back" && page.last("history").versions, "its version")).map(({ by }) => by), ["back", "program", "first"]);
});

it("one change is taken back, and all others stay", async (t) => {
  const { textOf, window } = desk(t), { w, page, agent, has, tell, marks } = await window(), said = () => page.all("say").at(-1).text, undo = async (cell, element, is) => { const count = page.last("history").versions.length; tell("undo", { cell, element, is }); await has(count + 1); await until(() => !w.circuit.state().changes || !marks().includes(`${cell} ${element} ${is}`), "that it is as it was"); return said(); };
  const all = [WIDER, MORE, DRIVEN, LOWER, ["R1 vout vfb 120k\n", ""], ["MP3 mirror mirror vdd vdd pch w=6u l=0.5u", "MPX mirror mirror vdd vdd pch w=6u l=0.5u"], ["VREF vref 0 'vref'", "VREF vref 0 0.7"]];
  await agent("ldo.sp", { title: "Several things", turn: "1" }, ...all);
  assert.deepEqual(marks(), [" VREF changed", "ldo R2 changed", "ldo RZ new", "ldo CFF changed", "ldo CZ new", "ldo MPASS changed", "ldo R1 gone", "error_amp MPX renamed", "error_amp MPD2 changed"]);
  assert.equal(await undo("ldo", "MPASS", "changed"), "Taken back: ldo: MPASS W 50 → 60 µm, M 16 → 20");
  assert.ok(textOf().includes("MPASS vout gate vin vin pch w=50u l=0.2u m=16\n"));
  assert.equal(await undo("error_amp", "MPD2", "changed"), "Taken back: error_amp: MPD2 Gate pd_n → pdb");
  assert.equal(await undo("ldo", "R1", "gone"), "Taken back: ldo: R1 (120 kΩ) is gone");
  assert.equal(await undo("error_amp", "MPX", "renamed"), "Taken back: error_amp: MP3 is MPX now");
  assert.equal(await undo("", "VREF", "changed"), "Taken back: the top level: VREF DC vref → 700 mV");
  await undo("ldo", "CFF", "changed");
  await undo("ldo", "R2", "changed");
  await undo("ldo", "RZ", "new");
  await undo("ldo", "CZ", "new");
  assert.deepEqual([w.circuit.state().since, w.circuit.state().changes, w.boxes], [undefined, undefined, []]);
  assert.deepEqual([...textOf().split("\n")].sort(), [...LDO.split("\n")].sort()); // (the one that was gone is at the end of its cell)
  const [{ by, title, words }] = page.last("history").versions;
  assert.deepEqual([by, title, words], ["back", "Took back: ldo: new CZ (1 pF)", ["ldo: CZ (1 pF) is gone"]]);
});

it("a change that cannot be taken back alone, and one that is in a parameter", async (t) => {
  const { textOf, window } = desk(t, { "a.sp": "* a\n.param wp=2u\n.subckt buf a y vdd\nM1 n1 a 0 0 nch w=1u l=0.1u\nM2 y n1 0 0 nch w=wp l=0.1u\nR1 vdd n1 1k\nR2 vdd y 1k\n.ends\nX1 in out vdd buf\nV1 vdd 0 1\nV2 in 0 1\n.model nch nmos\n.end\n" }), { w, agent, marks, tell } = await window();
  await agent("a.sp", { title: "Names", turn: "1" }, ["n1 a 0 0 nch w=1u", "mid a 0 0 nch w=3u"], ["y n1 0 0", "y mid 0 0"], ["vdd n1 1k", "vdd mid 1k"], [".param wp=2u", ".param wp=4u"]);
  const before = textOf(), rows = marks();
  // the net has another name now: the statement gets that one
  assert.deepEqual(rows.filter((one) => /^buf M1/.test(one)), ["buf M1 changed"]);
  tell("undo", { cell: "buf", element: "M1", is: "changed" });
  await until(() => textOf() !== before, "the change");
  assert.ok(textOf().includes("M1 mid a 0 0 nch w=1u l=0.1u\n"), textOf());
  if (marks().includes("buf M2 changed")) {
    tell("undo", { cell: "buf", element: "M2", is: "changed" });
    await until(() => w.boxes.some(({ text }) => /^The line of M2 is as it was: its values come from a parameter/.test(text)), "why not");
  }
});
