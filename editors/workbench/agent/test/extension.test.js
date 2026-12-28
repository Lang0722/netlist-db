// The plugin as a whole, beside the circuit plugin in a window without a screen (circuit/test/window.js): what a person does there,
// and what the page and the agent are told then. The agent is agent.js, or the real one with a stand-in for Claude (claude.js).
// CIRCUIT_ENGINE, CIRCUIT_AGENT and AGENTTUI are the real programs.
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");
const { windowOf, until } = require("../../circuit/test/window");
const { claude, MODELS: [MODEL, OTHER] } = require("./claude");
const { eachLine, parse, send, privateFolder, ownName } = require("../lines");

const programs = { "circuit-engine": process.env.CIRCUIT_ENGINE, "circuit-agent": process.env.CIRCUIT_AGENT, agenttui: process.env.AGENTTUI };
const skip = Object.values(programs).some((one) => !one) && "CIRCUIT_ENGINE, CIRCUIT_AGENT and AGENTTUI are not set";
const LDO = fs.readFileSync(path.join(__dirname, "../../circuit/example/ldo.sp"), "utf8"), lineOf = (start, text = LDO) => text.split("\n").findIndex((one) => one.startsWith(start)) + 1;
const pause = (time) => new Promise((done) => setTimeout(done, time));
const OWN = { "agent.command": [process.execPath, path.join(__dirname, "agent.js")] }; // an agent of the person's own

// (the agent keeps its conversations and sockets there, and not in the folders of who runs the tests)
const own = fs.mkdtempSync(path.join(os.tmpdir(), "agent-"));
Object.assign(process.env, { XDG_DATA_HOME: own, XDG_CONFIG_HOME: own, XDG_RUNTIME_DIR: own });
for (const name of ["ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN"]) delete process.env[name];
test.after(() => fs.rmSync(own, { recursive: true, force: true }));

// Both plugins, with this netlist open, and the page of the agent: the chat, or without `isChat` the one that the settings have.
// `isShown`: the page is there from the start
async function start(t, { files = { "ldo.sp": LDO }, first = "ldo.sp", settings = OWN, secrets = {}, isChat = true, isShown = true, before = () => {} } = {}) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "desk-")), at = (name) => path.join(folder, name);
  t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
  for (const [name, text] of Object.entries(files)) fs.writeFileSync(at(name), text);
  const w = windowOf(t, { folder, settings: { "circuit.engine": programs["circuit-engine"], ...(isChat && { "agent.page": "chat" }), ...settings } });
  await before(w);
  await w.start("circuit", { programs });
  if (first) await w.circuit.open(at(first));
  await w.start("agent", { programs, secrets });
  const show = () => { w.showView("agent.page", { size: [90, 30] }); return w.pages["agent.page"]; }, page = isShown && show();
  const events = (type) => page.all("event").map(({ m }) => m).filter((m) => m.type === type), hears = (type) => page.gets("event", ({ m }) => m.type === type).then(({ m }) => m);
  if (page && isChat) await page.gets("all"); // (it is there now)
  // The person selects something in the drawing
  const pick = async (level, what) => { await w.circuit.show(level); w.pages["circuit.schematic"].tells("picked", { at: level, what }); };
  return { w, page, at, folder, secrets, show, pick, events, hears, says: (...parts) => page.tells("say", { parts }), answers: () => events("agent_message").map(({ message }) => message) };
}


// ------------------------------------------------------------------------ the conversation

test("a message and its answer; the page has what the person has in front", { skip }, async (t) => {
  const { w, page, says, hears, answers } = await start(t);
  const { here, netlist, checks } = await page.gets("place");
  assert.deepEqual([here.map(({ kind, full }) => [kind, full]), netlist, checks], [[["netlist", "ldo.sp"]], "ldo.sp", 2]);
  assert.equal(page.last("notice").text, undefined); // (an agent of the person's own needs no key from here)
  assert.equal((await hears("session_configured")).agent_name, "Test Agent");
  await w.run("circuit.go", "XLDO.XAMP");
  assert.deepEqual((await page.gets("place", (m) => m.here.length && m.here[0].full === "XLDO.XAMP")).here[0].words, "a block of the cell error_amp");
  says("What does ", { full: "XLDO.XAMP", words: "a block of the cell error_amp" }, " do?");
  assert.equal((await page.gets("given")).text, "What does XLDO.XAMP do?\n\n(From the netlist ldo.sp: XLDO.XAMP is a block of the cell error_amp)");
  await page.gets("busy", ({ is }) => is);
  assert.ok((await hears("agent_message")).message.startsWith("I got: What does XLDO.XAMP do?"));
  await page.gets("busy", ({ is }) => !is);
  assert.deepEqual([answers().length, w.contexts["agent.isBusy"], w.boxes], [1, false, []]);
  // a page that begins anew gets all of it again
  page.begin();
  const { log, isBusy } = await page.gets("all", (m) => m.log.length > 3);
  assert.deepEqual([log.map(({ type, m }) => (m ? m.type : type)).filter((type) => /given|agent_message|task/.test(type)), isBusy], [["given", "task_started", "agent_message", "task_complete"], false]);
});

test("messages wait for the end of a turn, and it can be stopped", { skip }, async (t) => {
  const { w, page, says, hears } = await start(t);
  await hears("session_configured");
  says("wait");
  await page.gets("busy", ({ is }) => is);
  assert.equal(w.contexts["agent.isBusy"], true);
  await w.run("agent.checks"); // (a command of ours goes in order, and shows the page)
  await w.run("agent.correct", w.circuit.state().deck, 5, "a net has one connection");
  assert.deepEqual((await page.gets("waits", ({ all }) => all.length === 2)).all.map((text) => text.split("\n")[0]), ["/checks", "Look at ldo.sp:5 and tell me what is wrong there and how to correct it: a net has one connection"]);
  assert.ok(w.pages["agent.page"].shows >= 2);
  page.tells("unsay", { k: 0 });
  assert.equal((await page.gets("waits", ({ all }) => all.length === 1)).all.length, 1);
  await w.run("agent.stop");
  await hears("turn_aborted");
  assert.deepEqual([page.last("waits").all, page.last("busy").is], [[], false]); // (what waited is gone, too: the person wants it to stop)
});

test("messages that wait go on with the conversation when the way to Claude changes", { skip }, async (t) => {
  const [first, other] = [await claude(t, [{ name: "exec_command", input: { cmd: "make" } }]), await claude(t, ["Both are fine."])], { w, page, says, hears } = await start(t, { settings: { "agent.baseUrl": first.url } });
  says("Is it up to date?");
  await hears("exec_approval_request");
  await w.run("agent.checks");
  await page.gets("waits", ({ all }) => all.length === 1);
  // a page that begins anew shows them, too
  page.begin();
  assert.deepEqual((await page.gets("waits")).all, ["/checks"]);
  w.set({ "agent.baseUrl": other.url });
  assert.equal((await hears("agent_message")).message, "Both are fine.");
  assert.match(JSON.stringify(other.asked[0].messages), /Is it up to date\?[^]*Go through the checks of the open netlist/);
  assert.deepEqual(page.last("waits").all, []);
});

test("the agent ends: the page says why, and the next message begins a new conversation", { skip }, async (t) => {
  const { w, page, says, hears, answers } = await start(t);
  await hears("session_configured");
  says("end");
  const over = await page.gets("over");
  assert.deepEqual([over.text, over.acts.map(([, act]) => act), w.contexts["agent.isBusy"]], ["The agent has ended: code 3.", ["again", "earlier"], false]);
  says("hello");
  assert.equal((await hears("agent_message")).message, "I got: hello");
  assert.deepEqual(answers(), ["I got: hello"]);
  // and the button for that
  says("end");
  await page.gets("over");
  page.tells("act", { act: "again" });
  await page.gets("begin");
  await hears("session_configured");
  // what waits for the end of a turn does not stay on the page
  says("wait");
  await page.gets("busy", ({ is }) => is);
  await w.run("agent.checks");
  await page.gets("waits", ({ all }) => all.length === 1);
  says("/model end");
  assert.equal((await page.gets("over")).text, "The agent has ended: code 4.");
  assert.deepEqual(page.last("waits").all, []);
});

test("a question: the person gets a note if the page is not seen, and a message is an answer, too", { skip }, async (t) => {
  const { w, page, says, hears } = await start(t);
  await hears("session_configured");
  says("choose");
  const asked = await page.gets("event", ({ m }) => m.type === "selection_request");
  assert.deepEqual([asked.key, page.view.badge.value, w.boxes], ["choice\tq1", 1, []]);
  page.tells("answer", { key: asked.key, index: 1 });
  assert.equal((await hears("agent_message")).message, "You took 1");
  assert.deepEqual([page.last("answered"), page.view.badge.value], [{ type: "answered", key: asked.key, is: "1" }, 0]);
  await page.gets("busy", ({ is }) => !is);
  page.view.visible = false;
  w.answers.push([/asks you something/, "Show"]);
  says("choose");
  await until(() => w.boxes.length, "the note");
  await until(() => w.done.includes("agent.page.focus"), "the page is shown");
  says("neither of them"); // (what the person says in place of an answer)
  assert.equal((await hears("agent_message")).message, "You took -1");
  assert.equal((await hears("agent_message")).message, "I got: neither of them");
});

// ------------------------------------------------------------------------ what the person asks for with a command

test("commands name what is meant: a place in the drawing, a row, a line, some lines", { skip }, async (t) => {
  const { w, page, at, hears, pick, answers } = await start(t);
  await hears("session_configured");
  const given = async (...command) => { await w.run(...command); return (await page.gets("given")).text.split("\n\n(From the netlist ldo.sp: "); };
  assert.deepEqual(await given("agent.explain"), ["/explain ldo.sp", "ldo.sp is the whole netlist)"]); // nothing is selected: all of it
  await pick("XLDO.XAMP", { part: "MN1" });
  assert.deepEqual(await given("agent.explain"), ["/explain XLDO.XAMP.MN1", "XLDO.XAMP.MN1 is an NMOS transistor (nch))"]);
  assert.deepEqual(await given("agent.testbench"), ["/testbench XLDO.XAMP.MN1", "XLDO.XAMP.MN1 is an NMOS transistor (nch))"]);
  // a row of the lists: a block, a cell that is used, one that is not
  assert.equal((await given("agent.explain", { path: "XLDO", cell: "ldo" }))[0], "/explain XLDO");
  assert.equal((await given("agent.explain", { first: "XLDO.XAMP", cell: "error_amp", copies: 1 }))[0], "/explain error_amp");
  assert.equal((await given("agent.explain", { first: "(error_amp)", cell: "error_amp", copies: 0 }))[0], "/explain (error_amp)");
  // the text
  const editor = await w.show(at("ldo.sp")), line = lineOf("MN1 mirror"), cell = lineOf(".subckt error_amp");
  w.put(editor, line, "MN1");
  assert.equal((await given("agent.explain", editor.document.uri))[0], "/explain XLDO.XAMP.MN1");
  w.put(editor, cell, "error_amp");
  assert.equal((await given("agent.explain", editor.document.uri))[0], "/explain error_amp");
  const { Selection } = w.vscode;
  editor.selection = new Selection(line - 1, 0, line + 1, 3);
  assert.deepEqual(await given("agent.explain", editor.document.uri), [`/explain ldo.sp:${line} to ${line + 2}`, `ldo.sp:${line} to ${line + 2} is a place in the text)`]);
  // for a question of the person's own it goes into the box
  await w.run("agent.ask", { path: "XLDO", cell: "ldo" });
  assert.deepEqual(await page.gets("cite"), { type: "cite", cite: { kind: "block", name: "XLDO", full: "XLDO", words: "a block of the cell ldo", where: "ldo in the top level" } });
  // the agent of the person's own gets the whole text of a command, and not only its name
  assert.match(answers()[0], /^I got: (?!\/explain)[^]+ldo\.sp is the whole netlist\)$/);
});

test("write here: the place, and what is missing", { skip }, async (t) => {
  const { w, page, at } = await start(t);
  await w.run("agent.writeHere");
  assert.match(w.boxes.at(-1).text, /^Put the cursor in the text/);
  const editor = await w.show(at("ldo.sp")), line = lineOf("MN1 mirror");
  w.put(editor, line);
  w.answers.push([/^What Is Missing at ldo.sp:/, "a cascode"], [/^What Is Missing/, ""]);
  await w.run("agent.writeHere");
  assert.equal((await page.gets("given")).text, `/complete ldo.sp:${line} a cascode\n\n(From the netlist ldo.sp: ldo.sp:${line} is a place in the text)`);
  await w.run("agent.writeHere");
  assert.equal((await page.gets("given")).text.split("\n\n")[0], `/complete ldo.sp:${line}`);
  await w.run("agent.writeHere"); // the person closes the box
  await pause(100);
  assert.equal(page.all("given").length, 2);
});

test("without a netlist", { skip }, async (t) => {
  const { w, page } = await start(t, { first: "" });
  assert.deepEqual(await page.gets("place"), { type: "place", here: [], netlist: undefined, checks: 0 });
  await w.run("agent.explain");
  assert.match(w.boxes.at(-1).text, /^Open a netlist first/);
  await w.run("agent.ask"); // shows the page, and cites nothing
  assert.equal(page.last("cite"), undefined);
});

test("a diagnostic goes to the agent, and other agents get their line", { skip }, async (t) => {
  const { w, at } = await start(t), { document } = await w.show(at("ldo.sp")), { Range } = w.vscode;
  const [one] = w.providers.actions.provideCodeActions(document, undefined, { diagnostics: [{ message: "A net has one connection\nmore", range: new Range(4, 0, 4, 9) }] });
  assert.deepEqual([one.title, one.command.command, one.command.arguments], ["Ask the agent: A net has one connection", "agent.correct", [at("ldo.sp"), 5, "A net has one connection\nmore"]]);
  w.answers.push([/Another agent can ask this window/, "Copy It"]);
  await w.run("agent.connect");
  assert.equal(w.clipboard, `claude mcp add circuit-workbench -- ${programs["circuit-agent"]} mcp`);
});

// ------------------------------------------------------------------------ names in the text of the agent

test("names in an answer lead into the drawing and into the text", { skip }, async (t) => {
  const { w, page, at, hears, says, pick } = await start(t);
  await hears("session_configured");
  says("look at XLDO.XAMP");
  await hears("agent_message");
  page.tells("names", { id: 7, units: [{ words: ["XLDO.XAMP", "error_amp", "nothing_here", "ldo.sp:12", "word"], text: "XLDO.XAMP, error_amp, nothing_here, ldo.sp:12, word" }] });
  const { id, known: [known] } = await page.gets("names");
  assert.deepEqual([id, Object.keys(known), known["ldo.sp:12"]], [7, ["XLDO.XAMP", "error_amp", "ldo.sp:12"], "Show this line"]);
  page.tells("open", { word: "XLDO.XAMP", text: "XLDO.XAMP" });
  const drawing = w.pages["circuit.schematic"], shown = await drawing.gets("level", ({ level }) => level.path === "XLDO");
  assert.deepEqual(shown.what, { part: "XAMP" }); // (it is seen where it is, not from inside)
  page.tells("open", { word: "ldo.sp:12", text: "ldo.sp:12" });
  await until(() => { const editor = w.window.visibleTextEditors[0]; return editor && editor.document.uri.fsPath === at("ldo.sp") && editor.selection.start.line === 11; }, "the line");
  page.tells("open", { full: "XNONE.M1" });
  await until(() => w.status.length, "what is wrong");
  assert.equal(w.status.at(-1), "Nothing in the netlist that is open is called XNONE.M1");
  // the line with the place of the person leads to what is selected there
  await pick("XLDO.XBIAS", { part: "MN1" });
  page.tells("act", { act: "place" });
  assert.deepEqual((await drawing.gets("select", ({ what }) => what)).what, { part: "MN1" });
  page.tells("act", { act: "settings" });
  await until(() => w.done.includes("workbench.action.openSettings"), "the settings");
  // the mouse on a name only shows where it is
  page.tells("glance", { word: "XLDO.XBIAS", text: "XLDO.XBIAS" });
  await until(() => drawing.last("glance"), "a sign in the drawing");
});

// ------------------------------------------------------------------------ what the agent asks the window

// The socket for the tools, as the harness uses it
function socketOf(t) {
  const link = net.connect(path.join(privateFolder(), `${ownName()}.tools.sock`)), waiting = new Map();
  let last = 0;
  eachLine(link, (line) => { const { id, answer, error } = parse(line), done = waiting.get(id); waiting.delete(id); done(error === undefined ? answer : { error }); });
  t.after(() => link.destroy());
  return (ask, more) => new Promise((done) => { waiting.set(++last, done); send(link, { id: last, ask, ...more }); });
}

test("the tools: the circuit, files that are open, and changes in the editor", { skip }, async (t) => {
  const { w, at } = await start(t, { files: { "ldo.sp": LDO, "note.txt": "one\ntwo\n", "other.txt": "" } }), ask = socketOf(t);
  const { about, tools, prompts } = await ask("tools");
  assert.ok(about && tools.length > 10 && prompts.length > 3);
  const { text } = await ask("call", { name: "circuit_level", arguments: { path: "XLDO.XAMP" } });
  assert.match(text, /error_amp/);
  assert.deepEqual(await ask("nothing"), { error: "there is no question nothing" });
  // a file that the agent may read without a question: one of the netlist, or one with a tab
  assert.deepEqual([await ask("has", { path: at("ldo.sp") }), await ask("has", { path: at("note.txt") })], [{ has: true }, { has: false }]);
  const editor = await w.show(at("note.txt")), { document } = editor;
  assert.deepEqual(await ask("has", { path: at("note.txt") }), { has: true });
  // the text is the one in the editor
  document.text = "one\n2\n";
  document.isDirty = true;
  assert.deepEqual([await ask("read", { path: at("note.txt") }), await ask("read", { path: at("other.txt") })], [{ text: "one\n2\n" }, {}]);
  w.put(editor, 2, "2");
  assert.match((await ask("context")).text, /note\.txt/);
  // a file with changes of the person is changed, and not saved
  const { done, note } = await ask("write", { path: at("note.txt"), text: "one\n2\n3\n" });
  assert.deepEqual([done, /not saved now either/.test(note), document.getText(), fs.readFileSync(at("note.txt"), "utf8")], [true, true, "one\n2\n3\n", "one\ntwo\n"]);
  // one that is not open the harness writes, and then tells about it
  assert.deepEqual(await ask("write", { path: at("other.txt"), text: "x" }), { done: false });
  assert.deepEqual(await ask("changed", { path: at("other.txt") }), { note: "The netlist that is open does not use this file." });
  // the netlist: it is read again, and the agent hears what the checks say now
  await w.show(at("ldo.sp"));
  const version = w.circuit.state().version, news = await ask("write", { path: at("ldo.sp"), text: LDO.replace(/^COUT .*$/m, "COUT vout 0 1u\nRLOST vout lost 1k") });
  assert.deepEqual([news.done, w.circuit.state().version > version, fs.readFileSync(at("ldo.sp"), "utf8").includes("RLOST")], [true, true, true]);
  assert.match(news.note, /^The checks find 1 new:\n- .*RLOST/);
  // the harness has written it, but it cannot be read
  fs.rmSync(at("ldo.sp"));
  assert.match((await ask("changed", { path: at("ldo.sp") })).note, /^The netlist cannot be read now: ./);
});

// ------------------------------------------------------------------------ the real agent, with a stand-in for Claude

const wire = (one) => JSON.stringify(one.messages.at(-1).content); // what the model got last

test("completion without a key: the message has a button for one", { skip }, async (t) => {
  const { w, at, secrets } = await start(t, { settings: {}, isShown: false }), { document } = await w.show(at("ldo.sp")), { Position } = w.vscode;
  w.answers.push([/no key for Claude that works/, "Set the Key"], [/^The Key for Claude/, "sk-ant-test"]);
  await w.providers.completion.provideInlineCompletionItems(document, new Position(1, 0), { triggerKind: 0 }, { onCancellationRequested() {} });
  await until(() => secrets.anthropicKey, "the key");
  assert.equal(secrets.anthropicKey, "sk-ant-test");
});

test("the key: the page asks for one, and the conversation goes on with it", { skip }, async (t) => {
  const model = await claude(t, ["Hello."], ["Again."]), { w, page, hears, says, secrets } = await start(t, { settings: {} });
  const notice = await page.gets("notice", ({ text }) => text);
  assert.deepEqual([notice.text, notice.acts.map(([, act]) => act)], ["The agent has no key for Claude yet.", ["key", "settings"]]);
  const { session_id: first } = await hears("session_configured");
  says("hello");
  assert.equal((await hears("error")).message, "The agent needs a key for Claude before it can answer.");
  await page.gets("busy", ({ is }) => !is);
  w.answers.push([/^The Key for Claude/, " sk-ant-test\n"]);
  page.tells("act", { act: "key" });
  await until(() => w.boxes.some(({ text }) => text === "The agent has its key now."), "the key");
  assert.deepEqual([secrets, page.last("notice").text], [{ anthropicKey: "sk-ant-test" }, undefined]);
  assert.equal((await hears("session_configured")).session_id, first); // (something was said in it)
  // the way to Claude changes: the conversation goes on over the new one
  w.set({ "agent.baseUrl": model.url });
  assert.equal((await hears("session_configured")).session_id, first);
  says("hello again");
  assert.equal((await hears("agent_message")).message, "Hello.");
  assert.deepEqual([model.asked[0].key, model.asked[0].messages.length > 0, wire(model.asked[0]).includes("hello again")], ["sk-ant-test", true, true]);
  await w.run("agent.removeKey");
  assert.deepEqual(secrets, {});
});

test("settings count for the next conversation, and at once where nothing was said yet", { skip }, async (t) => {
  const model = await claude(t, ["One."]), { w, hears, says, events, answers } = await start(t, { settings: { "agent.baseUrl": model.url } });
  const { session_id: first, model: name } = await hears("session_configured");
  assert.equal(name, MODEL);
  w.set({ "agent.model": OTHER });
  const { session_id: second, model: other } = await hears("session_configured");
  assert.deepEqual([first !== second, other], [true, OTHER]);
  says("one");
  await hears("task_complete");
  w.set({ "agent.model": MODEL });
  await pause(200);
  assert.deepEqual([events("session_configured").length, answers()], [2, ["One."]]); // (the conversation is still there)
  await w.run("agent.new");
  const { session_id: third, model: last } = await hears("session_configured");
  assert.deepEqual([third !== second, last], [true, MODEL]);
  await w.run("agent.new"); // nothing was said in this one: it is new already
  await pause(200);
  assert.equal(events("session_configured").length, 3);
});

test("in a folder that is not trusted the agent asks before each change, until the person trusts it", { skip }, async (t) => {
  const write = { name: "write_file", input: { path: "note.txt", text: "one" } }, model = await claude(t, [write], ["Not done."], [write], ["Done."]);
  const { w, page, at, hears, says, events } = await start(t, { settings: { "agent.baseUrl": model.url, "agent.approval": "edit" }, before: (w) => void (w.isTrusted = false) });
  const { session_id: first, approval_mode: mode } = await hears("session_configured");
  assert.equal(mode, "on-request");
  says("Write a note");
  const { key } = await page.gets("event", ({ m }) => m.type === "apply_patch_approval_request");
  w.trust(); // (while the agent works: that is not cut off)
  await pause(200);
  page.tells("answer", { key, decision: "denied" });
  await hears("task_complete");
  const { session_id: next, approval_mode: now } = await hears("session_configured");
  assert.deepEqual([next, now, fs.existsSync(at("note.txt"))], [first, "commands only", false]);
  says("Write it now");
  await hears("task_complete");
  assert.deepEqual([fs.readFileSync(at("note.txt"), "utf8"), events("apply_patch_approval_request").length], ["one", 1]);
});

const HALF = { name: "edit_file", input: { path: "ldo.sp", edits: [{ old: "R1 vout vfb 120k", new: "R1 vout vfb 60k" }], reason: "a lower output" } };

test("a change: the drawing has it before the file, the agent hears what the checks say, and it can be taken back", { skip }, async (t) => {
  const model = await claude(t, [{ name: "circuit_level", input: { path: "XLDO" } }], [{ name: "read_file", input: { path: "ldo.sp" } }], ["I change R1.", HALF], ["Done."], ["Good."]);
  const { w, page, at, hears, says } = await start(t, { settings: { "agent.baseUrl": model.url } }), drawing = w.pages["circuit.schematic"], text = () => fs.readFileSync(at("ldo.sp"), "utf8");
  await w.show(at("ldo.sp"));
  says("Make R1 half as large");
  const { key, m } = await page.gets("event", (one) => one.m.type === "apply_patch_approval_request");
  assert.deepEqual([Object.keys(m.changes), m.reason], [[at("ldo.sp")], "a lower output"]);
  const facts = await page.gets("facts");
  assert.deepEqual([facts.of, facts.why, facts.changes.cells.map(({ cell }) => cell), facts.worse, facts.better], [key, undefined, ["ldo"], [], []]);
  assert.ok((await drawing.gets("level", ({ draft }) => draft)).level, "it is drawn");
  assert.equal(text(), LDO);
  page.tells("answer", { key, decision: "approved" });
  await hears("task_complete");
  assert.equal(text(), LDO.replace("R1 vout vfb 120k", "R1 vout vfb 60k"));
  assert.match(wire(model.asked[1]), /error_amp/); // what the tool for the circuit said
  assert.match(wire(model.asked[3]), /The checks find nothing new/);
  assert.deepEqual(w.circuit.state().version, 2);
  // the person takes it back, and the agent hears of that with the next message
  page.tells("undo", { of: key });
  assert.deepEqual(await page.gets("is"), { type: "is", of: key, is: "undone" });
  assert.equal(text(), LDO);
  says("And now?");
  await hears("task_complete");
  assert.match(wire(model.asked[4]), /And now\?\\n\\n\(I have undone your change of ldo\.sp\.\)/);
});

test("a change that the person does not want, and a new file", { skip }, async (t) => {
  const model = await claude(t, [{ name: "read_file", input: { path: "ldo.sp" } }], [HALF], ["Then not."], [{ name: "write_file", input: { path: "tb.sp", text: "* test\n.include 'ldo.sp'\nR9 vcore 0 1k\n" } }], ["Written."]);
  const { w, page, at, hears, says } = await start(t, { settings: { "agent.baseUrl": model.url } });
  says("Make R1 half as large");
  const { key } = await page.gets("event", ({ m }) => m.type === "apply_patch_approval_request");
  await page.gets("facts");
  page.tells("answer", { key, decision: "denied" });
  await hears("task_complete");
  assert.deepEqual([page.last("answered").is, fs.readFileSync(at("ldo.sp"), "utf8") === LDO, w.circuit.state().version], ["denied", true, 1]);
  assert.match(wire(model.asked[2]), /said no|did not|not made/i);
  says("Write a test bench");
  const next = await page.gets("event", ({ m }) => m.type === "apply_patch_approval_request"), facts = await page.gets("facts", ({ of }) => of === next.key);
  assert.deepEqual([facts.made.elements.map(({ name }) => name), facts.made.others], [["R9"], ["ldo.sp"]]);
  page.tells("answer", { key: next.key, decision: "approved" });
  await hears("task_complete");
  assert.ok(fs.existsSync(at("tb.sp")));
  await until(() => (w.circuit.state() || {}).deck === at("tb.sp"), "the new netlist is open");
});

test("an earlier conversation is opened again", { skip }, async (t) => {
  const model = await claude(t, ["One."], ["Two."]), { w, page, hears, says } = await start(t, { settings: { "agent.baseUrl": model.url } });
  const { session_id: first } = await hears("session_configured");
  says("the first question");
  await hears("task_complete");
  await w.run("agent.new");
  await hears("session_configured");
  await w.run("agent.earlier");
  const { sessions } = await page.gets("list", (m) => m.sessions);
  assert.ok(sessions.some(({ id, title }) => id === first && title === "the first question"));
  page.tells("resume", { id: first });
  const again = await hears("session_configured");
  assert.deepEqual([again.session_id, again.initial_messages.filter(({ type }) => /_message$/.test(type)).map(({ message }) => message)], [first, ["the first question", "One."]]);
  // the menus of the agent come from the commands, too
  await w.run("agent.chooseApproval");
  assert.equal((await hears("selection_request")).title, "What may the agent do?");
});

// ------------------------------------------------------------------------ the page of agenttui

const plain = (all) => all.map(({ text }) => text).join("").replace(/\x1b\[[0-9;?<>=]*[ -/]*[@-~]|\x1b\][^\x07\x1b]*(\x07|\x1b\\)|\x1b[=>78M]/g, "");

test("the page is the terminal, unless the chat is set", { skip }, async (t) => {
  const { w, page } = await start(t, { isChat: false, files: { "ldo.sp": LDO, "a.sp": "old text\n" } }), shows = (text) => until(() => plain(page.all("out")).includes(text), `"${text}" in the terminal`);
  assert.match(page.html, /page\.js/);
  await shows("Test Agent");
  page.tells("input", { text: "hello\r" });
  await shows("I got: hello");
  // a change is asked about there, and is shown beside the text until the person has said something
  const beside = () => w.groups.flatMap(({ tabs }) => tabs).filter(({ input }) => input instanceof w.vscode.TabInputTextDiff);
  page.tells("input", { text: "change\r" });
  await shows("to see it");
  await until(() => beside().length === 1, "the change beside the text");
  page.tells("input", { text: "y" });
  await shows("You said approved");
  assert.equal(beside().length, 0);
});

test("the terminal: the same conversation on the other page", { skip }, async (t) => {
  const model = await claude(t, ["One."], ["Two."], ["Three."]), { w, page, hears, says } = await start(t, { settings: { "agent.baseUrl": model.url } });
  await hears("session_configured");
  says("the first question");
  await hears("task_complete");
  assert.match(page.html, /media.*chat\.js|chat\.js/);
  w.set({ "agent.page": "terminal" });
  await until(() => plain(page.all("out")).includes("the first question"), "the conversation in the terminal");
  assert.match(page.html, /page\.js/);
  const { parts, acts } = await page.gets("place", ({ parts }) => parts);
  assert.deepEqual([parts, acts.map(([, act]) => act)], [["ldo.sp", "top level"], ["explain", "checks"]]);
  page.tells("input", { text: "typed there" });
  await until(() => plain(page.all("out")).includes("typed there"), "what was typed");
  page.tells("input", { text: "\r" });
  await until(() => plain(page.all("out")).includes("Two."), "the answer");
  // a command of ours: the page shows its name, and the agent gets what it means
  await w.run("agent.explain", { path: "XLDO", cell: "ldo" });
  await until(() => plain(page.all("out")).includes("Three."), "the next answer");
  assert.ok(plain(page.all("out")).includes("/explain XLDO"));
  // what is cited is typed
  await w.run("agent.ask", { path: "XLDO", cell: "ldo" });
  await until(() => plain(page.all("out")).split("XLDO").length > 2, "the name in the box");
  // and back: the chat has all of it
  w.set({ "agent.page": "chat" });
  const { initial_messages: all } = await hears("session_configured");
  assert.deepEqual(all.filter(({ type }) => type === "agent_message").map(({ message }) => message), ["One.", "Two.", "Three."]);
});

// ------------------------------------------------------------------------ completion

test("completion at the cursor: asked for, on its own, and off", { skip }, async (t) => {
  const model = await claude(t, ["<insert>vss vss nch w=1u l=0.1u</insert>"], ["<insert>vss vss nch</insert>"]), files = { "a.sp": ".subckt half a y vdd vss\nMN y a \n.ends\nX1 in out vdd 0 half\n" };
  const { w, at } = await start(t, { files, first: "a.sp", settings: { "agent.baseUrl": model.url } }), { document } = await w.show(at("a.sp")), { Position } = w.vscode;
  const token = { isCancellationRequested: false, onCancellationRequested() {} }, ask = (triggerKind) => w.providers.completion.provideInlineCompletionItems(document, new Position(1, 7), { triggerKind }, token), [byKey, byTyping] = [0, 1];
  const [one] = await ask(byKey);
  assert.match(one.insertText, /^vss vss nch w=1u/);
  assert.match(JSON.stringify(model.asked[0]), /The cursor is in this cell/);
  assert.equal(await ask(byTyping), undefined); // only the key counts
  w.set({ "agent.complete": "typing" });
  assert.equal((await ask(byTyping)).length, 1);
  w.set({ "agent.complete": "off" });
  assert.equal(await ask(byKey), undefined);
  // the model does not answer: who has asked hears why
  w.set({ "agent.complete": "key" });
  assert.equal(await ask(byKey), undefined);
  await until(() => w.boxes.length, "why");
  assert.match(w.boxes.at(-1).text, /^The netlist was not completed: .*the test has no answer for this/);
  // with an agent of the person's own there is none
  w.set(OWN);
  assert.equal(await ask(byKey), undefined);
  assert.match(w.status.at(-1), /^Your own agent \(agent.command\) does not complete/);
  assert.equal(model.asked.length, 3);
});

test("completions that come close together all know the cells of the netlist", { skip }, async (t) => {
  const model = await claude(t, ["<insert>a</insert>"], ["<insert>b</insert>"]), { w, at } = await start(t, { files: { "ldo.sp": LDO, "more.sp": "* more\nX1 in \n" }, settings: { "agent.baseUrl": model.url } });
  const { document } = await w.show(at("more.sp")), ask = () => w.providers.completion.provideInlineCompletionItems(document, new w.vscode.Position(1, 6), { triggerKind: 0 }, { isCancellationRequested: false, onCancellationRequested() {} });
  await Promise.all([ask(), ask()]);
  for (const question of model.asked) assert.match(JSON.stringify(question), /Cells of the netlist[^"]*error_amp[^]*Models in use: [^"]*nch \(nmos\)/);
  assert.equal(model.asked.length, 2);
});
