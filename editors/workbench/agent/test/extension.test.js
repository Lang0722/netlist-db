// The plugin as a whole, beside the circuit plugin in a window without a screen
// (circuit/test/window.js): what a person does there, and what the terminal shows then. The agent
// is agent.js, or the real one with a stand-in for its model (model.js). CIRCUIT_ENGINE,
// CIRCUIT_AGENT and AGENTTUI are the real programs, and SRP_MCP the parser of simulation results.
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const http = require("http");
const net = require("net");
const os = require("os");
const path = require("path");
const { windowOf, until } = require("../../circuit/test/window");
const { serve, MODELS } = require("./model");
const { eachLine, parse, send, privateFolder, ownName } = require("../lines");
const { namesIn } = require("../media/names");

const programs = {
  "circuit-engine": process.env.CIRCUIT_ENGINE,
  "circuit-agent": process.env.CIRCUIT_AGENT,
  agenttui: process.env.AGENTTUI,
};
const skip =
  Object.values(programs).some((one) => !one) &&
  "CIRCUIT_ENGINE, CIRCUIT_AGENT and AGENTTUI are not set";
const noParser = skip || (!process.env.SRP_MCP && "SRP_MCP is not set");
const LDO = fs.readFileSync(path.join(__dirname, "../../circuit/example/ldo.sp"), "utf8");
const lineOf = (start, text = LDO) =>
  text.split("\n").findIndex((one) => one.startsWith(start)) + 1;
const pause = (time) => new Promise((done) => setTimeout(done, time));
// an agent of the person's own
const OWN = { "agent.command": [process.execPath, path.join(__dirname, "agent.js")] };

// (the agent keeps its conversations there, and not in the folders of who runs the tests)
const own = fs.mkdtempSync(path.join(os.tmpdir(), "agent-"));
Object.assign(process.env, { XDG_DATA_HOME: own, XDG_CONFIG_HOME: own });
for (const name of ["OPENAI_BASE_URL", "OPENAI_API_KEY"]) delete process.env[name];
test.after(() => fs.rmSync(own, { recursive: true, force: true }));

// What a terminal is told, without the codes for places and colours. (What is typed comes in
// pieces: the page is drawn meanwhile)
const plain = (text) =>
  text.replace(/\x1b\[[0-9;?<>=]*[ -/]*[@-~]|\x1b\][^\x07\x1b]*(\x07|\x1b\\)|\x1b[=>78M]/g, "");

// Both plugins, with this netlist open, and the page of the agent. `isShown`: the page is there
// from the start
async function start(
  t,
  {
    files = { "ldo.sp": LDO },
    first = "ldo.sp",
    settings = OWN,
    secrets = {},
    isShown = true,
    before = () => {},
    parser,
  } = {},
) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "desk-"));
  const at = (name) => path.join(folder, name);
  t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
  // (a late program of the test before would come to a socket of the same name)
  process.env.XDG_RUNTIME_DIR = fs.mkdtempSync(path.join(own, "run-"));
  for (const [name, text] of Object.entries(files)) fs.writeFileSync(at(name), text);
  const w = windowOf(t, {
    folder,
    settings: { "circuit.engine": programs["circuit-engine"], ...settings },
  });
  await before(w);
  await w.start("circuit", { programs });
  if (first) {
    await w.circuit.open(at(first));
    // (what an agent changes before that would be in it)
    await until(async () => (await w.circuit.history.list(1)).length, "its first version");
  }
  await w.start("agent", { programs: { ...programs, "srp-mcp": parser }, secrets });
  const show = () => {
    w.showView("agent.page", { size: [90, 30] });
    return w.pages["agent.page"];
  };
  const page = isShown ? show() : undefined;
  const drawing = w.pages["circuit.schematic"];
  let begun;
  // the message that another conversation begins; letters of this one that were looked at
  let looked = 0;
  // What the terminal was told since the conversation has begun
  function text() {
    const { says } = w.pages["agent.page"];
    const k = says.findLastIndex((m) => m.type === "clear");
    if (says[k] !== begun) [begun, looked] = [says[k], 0];
    return plain(
      says
        .slice(k)
        .filter((m) => m.type === "out")
        .map((m) => m.text)
        .join(""),
    );
  }
  // It shows these, one after the other, and after what was looked for before
  async function shows(...all) {
    for (const one of all) {
      await until(() => text().indexOf(one, looked) >= 0, `"${one}" in the terminal`, 5000).catch(
        (e) => {
          throw new Error(`${e.message}. It has:\n${text().slice(looked).slice(-3000)}`);
        },
      );
      looked = text().indexOf(one, looked) + one.length;
    }
  }
  const type = (text) => w.pages["agent.page"].tells("input", { text });
  const says = (text) => type(`${text}\r`);
  const isBusy = (is = true) =>
    until(() => w.contexts["agent.isBusy"] === is, is ? "a turn" : "the end of the turn");
  // The links in a line of the terminal, `word: title`, as the page makes them (media/page.js)
  let lines = 0;
  async function linksIn(text) {
    const words = namesIn(text);
    const id = ++lines;
    page.tells("names", { id, text, words });
    const { titles } = await page.gets("names", (m) => m.id === id);
    return words
      .map(({ word, whole }, k) => titles[k] && !titles[whole] && `${word}: ${titles[k]}`)
      .filter(Boolean);
  }
  // The person selects something in the drawing: devices, and nets
  const pick = async (level, parts, nets = []) => {
    await w.circuit.show(level);
    drawing.tells("picked", {
      at: level,
      parts,
      nets: nets.map((net) => ({ net, full: `${level}.${net}` })),
    });
  };
  return {
    w,
    page,
    drawing,
    at,
    folder,
    secrets,
    show,
    text,
    shows,
    type,
    says,
    isBusy,
    pick,
    linksIn,
  };
}

// ------------------------------------------------------------------------ the conversation

test("a message and its answer, and above it what the person has in front", { skip }, async (t) => {
  const { w, page, shows, says, isBusy } = await start(t);
  const { parts, acts } = await page.gets("place");
  assert.deepEqual(
    [parts, acts.map(([, act]) => act), page.last("notice").text],
    [["ldo.sp", "top level"], ["explain", "checks"], undefined],
  ); // (an agent of the person's own needs no model from here)
  await shows("Test Agent");
  await w.run("circuit.go", "XLDO.XAMP");
  await page.gets("place", (m) => m.parts[1] === "XLDO.XAMP");
  says("hello");
  await shows("› hello", "I got: hello");
  await isBusy(false);
  assert.deepEqual(
    [page.last("place").acts.map(([, act]) => act), w.boxes],
    [["explain", "checks"], []],
  );
  // a page that begins anew gets all of it again
  page.begin();
  await page.gets("out", (m) => m.text.includes("Test Agent") && m.text.includes("I got: hello"));
});

test(
  "an agent of the person's own finds our tools, the parser of results and the skills",
  { skip },
  async (t) => {
    // (any program that is there)
    const { shows, says } = await start(t, { parser: process.execPath });
    await shows("Test Agent");
    says("programs");
    await shows("tools true, results true, skills true");
  },
);

test("messages wait for the end of a turn, and it can be stopped", { skip }, async (t) => {
  const { w, page, text, shows, says, isBusy } = await start(t);
  await shows("Test Agent");
  says("wait");
  await isBusy();
  assert.deepEqual(
    page.last("place").acts.map(([, act]) => act),
    ["stop"],
  );
  await w.run("agent.checks"); // (a command of ours goes in order, and shows the page)
  await w.run("agent.correct", w.circuit.state().deck, 5, "a net has one connection");
  assert.deepEqual(
    [w.boxes.map(({ text }) => text), page.shows],
    [Array(2).fill("The agent does this when it is done with the last question"), 2],
  );
  page.tells("act", { act: "stop" });
  await isBusy(false);
  await pause(200);
  // (what waited is gone, too: the person wants it to stop)
  assert.ok(!/checks|one connection/.test(text()));
  await w.run("agent.correct", w.circuit.state().deck, 5, "a net has one connection");
  await shows("I got: Look at ldo.sp:5 and tell me what is wrong there");
});

test(
  "messages that wait go on with the conversation when the model is elsewhere now",
  { skip },
  async (t) => {
    const [first, other] = [
      await serve(t, [{ name: "exec_command", input: { cmd: "make" } }]),
      await serve(t, ["Both are fine."]),
    ];
    const { w, page, shows, says } = await start(t, { settings: { "agent.baseUrl": first.url } });
    await shows("Circuit Agent");
    says("Is it up to date?");
    await shows("$ make");
    assert.equal(page.view.badge.value, 1);
    await w.run("agent.checks");
    w.set({ "agent.baseUrl": other.url });
    await shows("Is it up to date?", "/checks", "Both are fine.");
    assert.match(
      JSON.stringify(other.asked[0].messages),
      /Is it up to date\?[^]*Go through the checks of the open netlist/,
    );
    assert.equal(page.view.badge.value, 0);
  },
);

test(
  "the model is elsewhere again before the conversation is there: it still goes on",
  { skip },
  async (t) => {
    const [first, slow, other] = [
      await serve(t, ["One."]),
      await serve(t),
      await serve(t, ["Two."]),
    ];
    const { w, shows, says, isBusy } = await start(t, { settings: { "agent.baseUrl": first.url } });
    await shows("Circuit Agent");
    says("hello");
    await shows("One.");
    await isBusy(false);
    slow.isReady = false;
    w.set({ "agent.baseUrl": slow.url }); // (as somebody who still types the address)
    await until(() => slow.looked, "a question for the models");
    w.set({ "agent.baseUrl": other.url });
    await shows("› hello", "One.");
    says("and now?");
    await shows("Two.");
  },
);

test(
  "the agent ends: the page says why, and another conversation begins with a button, a key or a message",
  { skip },
  async (t) => {
    const { w, page, shows, says, isBusy } = await start(t);
    await shows("Test Agent");
    says("end");
    await shows("The agent has ended: code 3"); // (the terminal says why)
    const over = await page.gets("over");
    assert.deepEqual(
      [over.text, over.acts.map(([, act]) => act), w.contexts["agent.isBusy"]],
      ["The conversation has ended.", ["again", "earlier"], false],
    );
    page.tells("act", { act: "again" });
    await shows("Test Agent");
    says("wait");
    await isBusy();
    says("end"); // (it comes to the agent when this turn is over)
    await w.run("agent.stop");
    await page.gets("over");
    page.tells("again");
    await page.gets("clear");
    await shows("Test Agent");
    says("end");
    await page.gets("over");
    await w.run("agent.checks");
    await shows("Test Agent", "/checks", "I got: Go through the checks");
  },
);

test("a question: the person gets a note if the page is not seen", { skip }, async (t) => {
  const { w, page, shows, says, type, isBusy } = await start(t);
  await shows("Test Agent");
  says("choose");
  await shows("Which corner?");
  assert.deepEqual([page.view.badge.value, w.boxes], [1, []]);
  type("2");
  await shows("You took 1");
  await isBusy(false);
  assert.equal(page.view.badge.value, 0);
  page.view.visible = false;
  w.answers.push([/asks you something/, "Show"]);
  says("choose");
  await until(() => w.done.includes("agent.page.focus"), "the page is shown");
});

test("a page that is not there yet: what is said and written waits for it", { skip }, async (t) => {
  const { w, shows, says } = await start(t, { isShown: false });
  await w.run("agent.ask", { path: "XLDO", cell: "ldo" }); // (this brings the page)
  w.pages["agent.page"].first = { size: [90, 30] };
  await shows("Test Agent");
  await pause(300); // (the name is written then)
  says("is what?");
  await shows("I got: XLDO is what?");
});

// ------------------------------------------------------------------------ what the person asks for
// with a command

test(
  "commands name what is meant: a place in the drawing, a row, a line, some lines",
  { skip },
  async (t) => {
    const { w, page, at, shows, says, text, pick } = await start(t);
    await shows("Test Agent");
    const explains = async (name, ...given) => {
      await w.run("agent.explain", ...given);
      await shows(`› /explain ${name}  `, "I got: ");
    };
    await explains("the whole netlist"); // nothing is selected: all of it
    // the agent of the person's own gets the whole text of a command, and not only its name
    assert.match(text(), /I got: (?!\/explain)/);
    await pick("XLDO.XAMP", ["MN1"]);
    await explains("XLDO.XAMP.MN1");
    await w.run("agent.testbench");
    await shows("› /testbench XLDO.XAMP.MN1");
    await pick("XLDO.XAMP", [], ["tail"]);
    await explains("XLDO.XAMP.tail");
    // several are a part of the circuit
    await pick("XLDO.XAMP", ["MN0", "MN1", "MN2"], ["tail"]);
    assert.deepEqual(
      [page.last("place").parts, page.last("place").acts[0][2]],
      [["ldo.sp", "XLDO.XAMP", "MN0, MN1 and 2 others"], "Explain MN0, MN1 and 2 others (Ctrl+F9)"],
    );
    await explains("MN0, MN1, MN2 and tail in XLDO.XAMP");
    // a row of the lists: a block, a cell that is used, one that is not
    await explains("XLDO", { path: "XLDO", cell: "ldo" });
    await explains("error_amp", { first: "XLDO.XAMP", cell: "error_amp", copies: 1 });
    await explains("(error_amp)", { first: "(error_amp)", cell: "error_amp", copies: 0 });
    // the text
    const editor = await w.show(at("ldo.sp"));
    const line = lineOf("MN1 mirror");
    const cell = lineOf(".subckt error_amp");
    const { Selection } = w.vscode;
    const inText = (name) => explains(name, editor.document.uri);
    w.put(editor, line, "MN1");
    await inText("XLDO.XAMP.MN1");
    w.put(editor, cell, "error_amp");
    await inText("error_amp");
    editor.selection = new Selection(line - 1, 0, line + 1, 3);
    await inText(`ldo.sp:${line} to ${line + 2}`);
    // for a question of the person's own, the name goes into the message
    await w.run("agent.ask", { path: "XLDO", cell: "ldo" });
    says("is what?");
    await shows("I got: XLDO is what?");
  },
);

test(
  "several are selected in the drawing while its text is open: all of them are meant",
  { skip },
  async (t) => {
    const ALL = "MN0, MN1 and MN2 in XLDO.XAMP";
    const { w, page, drawing, shows, says, pick } = await start(t);
    const explained = (name = ALL) => shows(`› /explain ${name}  `, "I got: ");
    const clicks = (number) => drawing.tells("offer", { number });
    await shows("Test Agent");
    await pick("XLDO.XAMP", ["MN0", "MN1", "MN2"]);
    drawing.tells("look", { look: { isText: true } });
    drawing.tells("text", { what: { parts: ["MN0", "MN1", "MN2"], nets: [] } });
    const editor = await until(
      () => w.window.visibleTextEditors.find(({ marks }) => marks.length === 3),
      "the marked text",
    );
    // a right click in the drawing, the button on the page, and a key, the menu or the palette
    clicks(1);
    await explained();
    page.tells("act", { act: "explain" });
    await explained();
    await w.run("agent.explain");
    await explained();
    clicks(0);
    await pause(100); // (the name is written then)
    says("do what?");
    await shows(`I got: ${ALL} do what?`);
    // the person puts the cursor in the text: then a command is about that, and the drawing and the
    // page still show what is selected there
    w.put(editor, lineOf("MN1 mirror"), "MN1");
    await w.run("agent.explain");
    await explained("XLDO.XAMP.MN1");
    clicks(1);
    await explained();
    page.tells("act", { act: "explain" });
    await explained();
    // with several cursors
    w.select(editor, ...["MP4", "MN1 mirror"].map((one) => [lineOf(one), lineOf(one)]));
    await w.run("agent.explain", editor.document.uri);
    await explained("MP4 and MN1 in XLDO.XAMP");
  },
);

test(
  "a name is not written while a question waits: the letters would be the answer",
  { skip },
  async (t) => {
    const { w, shows, says, type } = await start(t, {
      files: { "ldo.sp": LDO, "a.sp": "old text\n" },
    });
    await shows("Test Agent");
    says("change");
    await shows("to see it");
    await w.run("agent.ask", { path: "any", cell: "any" }); // (`a`, `n` and `y` are answers)
    await pause(300);
    type("y");
    await shows("You said approved");
    await pause(300); // (the name is written then)
    says("more?");
    await shows("I got: any more?");
    // the same for a list that the person has asked for, where a number is an answer
    says("/model");
    await shows("Which model?");
    await w.run("agent.ask", { path: "X2", cell: "any" });
    await pause(300);
    type("1");
    await shows("You took 0");
    await pause(300);
    says("is what?");
    await shows("I got: X2 is what?");
  },
);

test("write here: the place, and what is missing", { skip }, async (t) => {
  const { w, at, shows, text } = await start(t);
  await w.run("agent.writeHere");
  assert.match(w.boxes.at(-1).text, /^Put the cursor in the text/);
  const editor = await w.show(at("ldo.sp"));
  const line = lineOf("MN1 mirror");
  w.put(editor, line);
  w.answers.push([/^What Is Missing at ldo.sp:/, "a cascode"], [/^What Is Missing/, ""]);
  await w.run("agent.writeHere");
  await shows(`› /complete ldo.sp:${line} a cascode`, "I got: ");
  await w.run("agent.writeHere");
  await shows(`› /complete ldo.sp:${line}`, "I got: ");
  await w.run("agent.writeHere"); // the person closes the box
  await pause(200);
  assert.equal(text().split("› /complete").length, 3);
});

test("without a netlist", { skip }, async (t) => {
  const { w, page, shows, says } = await start(t, { first: "" });
  assert.deepEqual((await page.gets("place")).parts, ["No netlist is open"]);
  await w.run("agent.explain");
  assert.match(w.boxes.at(-1).text, /^Open a netlist first/);
  await w.run("agent.ask"); // shows the page, and has nothing to write
  await shows("Test Agent");
  says("hello");
  await shows("I got: hello");
});

test("a diagnostic goes to the agent, and other agents get what they need", { skip }, async (t) => {
  const { w, at } = await start(t);
  const { document } = await w.show(at("ldo.sp"));
  const { Range } = w.vscode;
  const [one] = w.providers.actions.provideCodeActions(document, undefined, {
    diagnostics: [{ message: "A net has one connection\nmore", range: new Range(4, 0, 4, 9) }],
  });
  assert.deepEqual(
    [one.title, one.command.command, one.command.arguments],
    [
      "Ask the agent: A net has one connection",
      "agent.correct",
      [at("ldo.sp"), 5, "A net has one connection\nmore"],
    ],
  );
  w.answers.push([/Another agent can ask this window/, "Copy It"]);
  await w.run("agent.share");
  assert.deepEqual(JSON.parse(w.clipboard), {
    mcpServers: { "circuit-workbench": { command: programs["circuit-agent"], args: ["mcp"] } },
  });
});

// ------------------------------------------------------------------------ names in the text of the
// agent

test("names in an answer lead into the drawing and into the text", { skip }, async (t) => {
  const { w, page, drawing, at, shows, says, pick, linksIn } = await start(t);
  await shows("Test Agent");
  says("look at XLDO.XAMP");
  await shows("I got: look at XLDO.XAMP");
  assert.deepEqual(await linksIn("XLDO.XAMP, error_amp, nothing_here, ldo.sp:12, word"), [
    "XLDO.XAMP: Show XAMP in the schematic of XLDO",
    "error_amp: Show the schematic of XLDO.XAMP (cell error_amp)",
    "ldo.sp:12: Show this line",
  ]);
  // the pointer on a name only shows where it is
  page.tells("glance", { word: "XLDO.XAMP", text: "I got: look at XLDO.XAMP" });
  assert.deepEqual(await drawing.gets("glance"), {
    type: "glance",
    at: "XLDO",
    what: { part: "XAMP" },
  });
  page.tells("glance");
  assert.deepEqual(await drawing.gets("glance"), {
    type: "glance",
    at: undefined,
    what: undefined,
  });
  page.tells("open", { word: "XLDO.XAMP", text: "XLDO.XAMP" });
  const shown = await drawing.gets("level", ({ level }) => level.path === "XLDO");
  assert.deepEqual(shown.what, { part: "XAMP" }); // (it is seen where it is, not from inside)
  page.tells("open", { word: "ldo.sp:12", text: "ldo.sp:12" });
  await until(() => {
    const editor = w.window.visibleTextEditors[0];
    return (
      editor && editor.document.uri.fsPath === at("ldo.sp") && editor.selection.start.line === 11
    );
  }, "the line");
  page.tells("open", { word: "XNONE.M1", text: "XNONE.M1" });
  await until(() => w.boxes.length, "what is wrong");
  assert.equal(w.boxes.at(-1).text, "Nothing in the netlist that is open is called XNONE.M1");
  // the line with the place of the person leads to what is selected there
  await pick("XLDO.XBIAS", ["MN1"]);
  page.tells("act", { act: "place" });
  assert.deepEqual((await drawing.gets("select", ({ what }) => what)).what, { part: "MN1" });
  await pick("XLDO.XBIAS", ["MN1", "MP2"], ["vbn"]);
  page.tells("act", { act: "place" });
  assert.deepEqual((await drawing.gets("select", ({ what }) => what && what.parts)).what, {
    parts: ["MN1", "MP2"],
    nets: ["vbn"],
  });
  page.tells("act", { act: "settings" });
  await until(() => w.done.includes("workbench.action.openSettings"), "the settings");
});

// ------------------------------------------------------------------------ what the agent asks the
// window

// The socket for the tools, as the harness uses it
function socketOf(t) {
  const link = net.connect(path.join(privateFolder(), `${ownName()}.tools.sock`));
  const waiting = new Map();
  let last = 0;
  eachLine(link, (line) => {
    const { id, answer, error } = parse(line);
    const done = waiting.get(id);
    waiting.delete(id);
    done(error === undefined ? answer : { error });
  });
  t.after(() => link.destroy());
  return (ask, more) =>
    new Promise((done) => {
      waiting.set(++last, done);
      send(link, { id: last, ask, ...more });
    });
}

test(
  "the tools: the circuit, files that are open, and changes in the editor",
  { skip },
  async (t) => {
    const { w, at } = await start(t, {
      files: { "ldo.sp": LDO, "note.txt": "one\ntwo\n", "other.txt": "" },
    });
    const ask = socketOf(t);
    const { about, tools, prompts } = await ask("tools");
    assert.ok(about && tools.length === 14 && prompts.length > 3);
    const { text } = await ask("call", { name: "circuit_level", arguments: { path: "XLDO.XAMP" } });
    assert.match(text, /error_amp/);
    assert.deepEqual(await ask("nothing"), { error: "there is no question nothing" });
    // a file that the agent may read without a question: one of the netlist, or one with a tab
    assert.deepEqual(
      [await ask("has", { path: at("ldo.sp") }), await ask("has", { path: at("note.txt") })],
      [{ has: true }, { has: false }],
    );
    const editor = await w.show(at("note.txt"));
    const { document } = editor;
    assert.deepEqual(await ask("has", { path: at("note.txt") }), { has: true });
    // the text is the one in the editor, if it is not saved
    assert.deepEqual(await ask("read", { path: at("note.txt") }), {});
    document.text = "one\n2\n";
    document.isDirty = true;
    assert.deepEqual(
      [await ask("read", { path: at("note.txt") }), await ask("read", { path: at("other.txt") })],
      [{ text: "one\n2\n" }, {}],
    );
    w.put(editor, 2, "2");
    assert.match((await ask("context")).text, /note\.txt/);
    // a file with changes of the person is changed, and not saved
    assert.deepEqual(await ask("begin", { path: at("note.txt") }), { isOpen: true });
    const { note } = await ask("write", {
      path: at("note.txt"),
      unified_diff: "@@ -1,2 +1,3 @@\n one\n 2\n+3\n",
    });
    assert.deepEqual(
      [
        /not saved now either/.test(note),
        document.getText(),
        fs.readFileSync(at("note.txt"), "utf8"),
      ],
      [true, "one\n2\n3\n", "one\ntwo\n"],
    );
    // one that is not open the harness writes, and then tells about it
    assert.deepEqual(await ask("begin", { path: at("other.txt") }), { isOpen: false });
    assert.deepEqual(await ask("changed", { path: at("other.txt") }), {
      note: "The netlist that is open does not use this file.",
    });
    // an agent of the person's own can ask to write at once
    assert.deepEqual(
      [
        await ask("write", { path: at("other.txt"), unified_diff: "@@ -0,0 +1 @@\n+x\n" }),
        fs.readFileSync(at("other.txt"), "utf8"),
      ],
      [{ done: false }, ""],
    );
    assert.deepEqual(
      [
        (
          await ask("write", {
            path: at("note.txt"),
            unified_diff: "@@ -1,3 +1,2 @@\n-one\n 2\n-3\n+4\n",
          })
        ).done,
        document.getText(),
      ],
      [true, "2\n4\n"],
    );
    // a change for another text than the one that is there
    assert.deepEqual(
      [
        await ask("write", {
          path: at("note.txt"),
          unified_diff: "@@ -1,3 +1,3 @@\n-one\n+1\n 2\n 3\n",
        }),
        document.getText(),
      ],
      [
        {
          error:
            "the text in the editor is another one now. Nothing was written: read the file again",
        },
        "2\n4\n",
      ],
    );
    // the netlist: it is read again, and the agent hears what the checks say now
    await w.show(at("ldo.sp"));
    const version = w.circuit.state().version;
    const isOpen = await ask("begin", { path: at("ldo.sp") });
    const news = await ask("write", {
      path: at("ldo.sp"),
      unified_diff: `@@ -${lineOf("COUT ")},0 +${lineOf("COUT ") + 1} @@\n+RLOST vcore lost 1k\n`,
    });
    assert.deepEqual(
      [
        isOpen,
        w.circuit.state().version > version,
        fs.readFileSync(at("ldo.sp"), "utf8").includes("RLOST"),
      ],
      [{ isOpen: true }, true, true],
    );
    assert.match(news.note, /^The checks find 1 new:\n- .*RLOST/);
    // the harness has written it, but it cannot be read
    fs.rmSync(at("ldo.sp"));
    assert.match(
      (await ask("changed", { path: at("ldo.sp") })).note,
      /^The netlist cannot be read now: ./,
    );
  },
);

// A step at the input of the regulator, as a simulator writes it: one of the formats is text
const STEP = Array.from({ length: 200 }, (_, k) => [k * 50e-9, 1.2 * (1 - Math.exp(-k / 20))]);
const RESULT = `Title: * ldo\nPlotname: Transient Analysis\nFlags: real\nNo. Variables: 2\nNo. Points: ${STEP.length}\nVariables:\n\t0\ttime\ttime\n\t1\tv(vout)\tvoltage\nValues:\n${STEP.map(([time, volts], k) => ` ${k}\t${time}\n\t${volts}\n`).join("")}`;

test(
  "the result of a simulation: the agent finds it, reads it, and shows a plot of it",
  { skip: noParser },
  async (t) => {
    const model = await serve(
      t,
      [{ name: "circuit_overview", input: {} }],
      [{ name: "mcp__spice__extract", input: { path: "ldo.raw", names: "v(vout)" } }],
      [{ name: "mcp__spice__extract", input: { path: "ldo.raw", output: "png" } }],
      ["It settles: `ldo_raw_traces.png`"],
    );
    const { w, page, at, shows, says, type, isBusy, linksIn } = await start(t, {
      files: { "ldo.sp": LDO, "ldo.raw": RESULT, "amp.tr0": "" },
      settings: { "agent.baseUrl": model.url },
      parser: process.env.SRP_MCP,
    });
    const plot = at("ldo_raw_traces.png");
    const tabs = () =>
      w.window.tabGroups.all.flatMap(({ tabs: all }, k) =>
        all.map(({ input }) => [k, input.uri && input.uri.fsPath]),
      );
    await shows("Circuit Agent");
    page.tells("keys", { has: true });
    Object.assign(w, { keys: "agent.page" }); // (where the keyboard is)
    says("How does the output settle?");
    await shows("Write this file?");
    assert.ok(!fs.existsSync(plot));
    const given = page.shows; // (so often it got the keyboard back until now)
    type("\r");
    await shows("It settles");
    await isBusy(false);
    assert.match(
      wire(model.asked[1]),
      /Results of a simulation, beside the netlist: ldo\.raw \([\d.]+ kB\)/,
    );
    assert.match(wire(model.asked[1]), /Results of other files in this folder: amp\.tr0/);
    assert.match(wire(model.asked[2]), /v_vout/);
    assert.match(wire(model.asked[3]), /The person sees the plot now/);
    assert.deepEqual(
      [
        fs.readFileSync(plot).subarray(1, 4).toString(),
        tabs().filter(([, file]) => file === plot),
        w.sizes,
      ],
      ["PNG", [[1, plot]], [0.5, 0.5]],
    );
    // (the person can go on typing)
    assert.deepEqual([w.keys, page.shows > given], ["agent.page", true]);
    // its name in the answer leads to it again
    assert.deepEqual(await linksIn("It settles: ldo_raw_traces.png, and not other.png"), [
      "ldo_raw_traces.png: Show this picture",
    ]);
    const count = w.done.filter((name) => name === "vscode.open").length;
    page.tells("open", { word: "ldo_raw_traces.png", text: "It settles: ldo_raw_traces.png" });
    await until(
      () => w.done.filter((name) => name === "vscode.open").length > count,
      "the plot again",
    );
    // another agent gets it as a server of its own
    w.answers.push([/and read the results of simulations/, "Copy It"]);
    await w.run("agent.share");
    assert.deepEqual(JSON.parse(w.clipboard).mcpServers.spice, { command: process.env.SRP_MCP });
  },
);

test(
  "the skills: the model hears of the one that proves an answer, reads it without a question, and the page lists it",
  { skip },
  async (t) => {
    const file = path.join(__dirname, "../skills/verify-with-simulator/SKILL.md");
    const model = await serve(
      t,
      [{ name: "read_file", input: { path: file } }],
      ["It regulates, and here is the proof."],
      ["Again."],
    );
    const { w, page, shows, says, type, isBusy } = await start(t, {
      settings: { "agent.baseUrl": model.url },
    });
    await shows("Circuit Agent");
    await w.circuit.show("XLDO");
    page.tells("act", { act: "explain" });
    await shows("/explain XLDO", "It regulates, and here is the proof.");
    await isBusy(false);
    assert.ok(
      JSON.stringify(model.asked[0].messages[0]).includes(
        `- \`verify-with-simulator\` (${file}): `,
      ),
    );
    assert.match(wire(model.asked[1]), /The netlist is the code[^]*Take the shortest way to a run/);
    type("/skills\r");
    await shows("Choose an action");
    type("\r");
    await shows("verify-with-simulator");
    // the person names it in a message: its text goes with that
    type("\x1b");
    type("\x15");
    says("$verify-with-simulator does it start?");
    await shows("Again.");
    await isBusy(false);
    assert.match(wire(model.asked[2]), /<skill name=\\?"verify-with-simulator\\?"/);
  },
);

test(
  "a text that VS Code hands to no plugin, because it is too large, is written on the disk",
  { skip },
  async (t) => {
    const { w, at, shows } = await start(t);
    const ask = socketOf(t);
    const file = at("ldo.sp");
    await shows("Test Agent");
    w.large.add(file);
    await w.run("vscode.open", w.vscode.Uri.file(file), {
      viewColumn: 2,
      selection: new w.vscode.Range(0, 0, 0, 0),
    });
    // the editor reads it again, but it would not do so over changes of the person
    assert.deepEqual(
      [await ask("read", { path: file }), await ask("begin", { path: file })],
      [{}, { isOpen: false }],
    );
    w.groups[1].tabs[0].isDirty = true;
    assert.match(
      (await ask("begin", { path: file })).error,
      /^the person has changes in this file that are not saved, and it is too large/,
    );
  },
);

// ------------------------------------------------------------------------ a change that the agent
// proposes

const HALF = {
  name: "edit_file",
  input: {
    path: "ldo.sp",
    edits: [{ old: "R1 vout vfb 120k", new: "R1 vout vfb 60k" }],
    reason: "a lower output",
  },
};
const CHANGED = LDO.replace("R1 vout vfb 120k", "R1 vout vfb 60k");
const READ = { name: "read_file", input: { path: "ldo.sp" } };
const wire = (one) => JSON.stringify(one.messages.at(-1).content); // what the model got last
const besideText = (w) =>
  w.groups
    .flatMap(({ tabs }) => tabs)
    .filter(({ input }) => input instanceof w.vscode.TabInputTextDiff).length; // changes that are shown beside the text

test(
  "a change: the drawing and the text have it before the file, and the agent hears what the checks say",
  { skip },
  async (t) => {
    const model = await serve(
      t,
      [{ name: "circuit_level", input: { path: "XLDO" } }],
      [READ],
      ["I change R1.", HALF],
      ["Done."],
    );
    const { w, drawing, at, shows, says, type, isBusy } = await start(t, {
      settings: { "agent.baseUrl": model.url },
    });
    const text = () => fs.readFileSync(at("ldo.sp"), "utf8");
    await shows("Circuit Agent");
    says("Make R1 half as large");
    await shows("a lower output");
    const { level, draft, changes } = await drawing.gets("level", (m) => m.draft);
    assert.deepEqual(
      [
        draft.isNew,
        changes.cells.map(({ cell }) => cell),
        level.elements.find(({ name }) => name === "R1").params.r,
        text() === LDO,
      ],
      [undefined, ["ldo"], 60000, true],
    );
    await until(() => besideText(w) === 1, "the change beside the text");
    type("y");
    await shows("Done.");
    await isBusy(false);
    assert.deepEqual(
      [text(), besideText(w), w.circuit.state().version, drawing.last("level").draft],
      [CHANGED, 0, 2, undefined],
    );
    assert.match(wire(model.asked[1]), /error_amp/); // what the tool for the circuit said
    assert.match(wire(model.asked[3]), /The checks find nothing new/);
  },
);

test(
  "a change beside a character that nobody sees: the terminal has its number, the drawing and the text have it as it is",
  { skip },
  async (t) => {
    const [old, now] = [LDO, CHANGED].map((text) =>
      text.replace("R1 vout", "* the di\u00advider\nR1 vout"),
    );
    const model = await serve(t, [READ], [HALF], ["Done."]);
    const { w, drawing, at, shows, says, type, isBusy } = await start(t, {
      files: { "ldo.sp": old },
      settings: { "agent.baseUrl": model.url },
    });
    await shows("Circuit Agent");
    says("Make R1 half as large");
    await shows("the di<U+00AD>vider");
    const { level } = await drawing.gets("level", (m) => m.draft);
    assert.equal(level.elements.find(({ name }) => name === "R1").params.r, 60000);
    await until(() => besideText(w) === 1, "the change beside the text");
    assert.equal(w.window.activeTextEditor.document.getText(), now);
    type("y");
    await shows("Done.");
    await isBusy(false);
    assert.equal(fs.readFileSync(at("ldo.sp"), "utf8"), now);
  },
);

test(
  "a change is proposed while several are selected: they stay selected, and they are still what is meant",
  { skip },
  async (t) => {
    const model = await serve(
      t,
      [READ],
      [HALF],
      ["What about them?"],
      ["Done."],
      ["They set the output."],
    );
    const { w, drawing, at, shows, says, type, isBusy, pick } = await start(t, {
      settings: { "agent.baseUrl": model.url },
    });
    await shows("Circuit Agent");
    await pick("XLDO", ["R1", "R2"]);
    drawing.tells("look", { look: { isText: true } });
    drawing.tells("text", { what: { parts: ["R2", "R1"], nets: [] } });
    const selected = () =>
      drawing.says.filter(({ type: one, what }) => /^(level|select)$/.test(one) && what).length;
    const editor = await until(
      () => w.window.visibleTextEditors.find(({ marks }) => marks.length === 2),
      "the marked text",
    );
    assert.equal(selected(), 0); // (what the drawing is told to select)
    says("Make R1 half as large");
    await shows("a lower output");
    const { inView } = await drawing.gets("level", (m) => m.draft);
    await until(() => besideText(w) === 1, "the change beside the text");
    assert.deepEqual(
      [inView, w.window.activeTextEditor.document.uri.scheme],
      [{ part: "R1" }, "agent-change"],
    );
    // the change is in front now: a command is still about the drawing, until the person puts the
    // cursor there
    await w.run("agent.explain"); // (it waits for the end of the turn)
    await pause(300);
    w.put(w.window.activeTextEditor, lineOf("R2 vfb", CHANGED));
    await w.run("agent.explain", w.window.activeTextEditor.document.uri);
    type("y");
    await shows(
      "What about them?",
      "› /explain R1 and R2 in XLDO  ",
      "Done.",
      "› /explain XLDO.R2  ",
      "They set the output.",
    );
    await isBusy(false);
    await pause(300);
    assert.deepEqual(
      [
        fs.readFileSync(at("ldo.sp"), "utf8") === CHANGED,
        besideText(w),
        w.window.activeTextEditor === editor,
      ],
      [true, 0, true],
    );
    // (only this program was in the text then)
    assert.doesNotMatch(wire(model.asked[0]), /Cursor: /);
    assert.match(
      wire(model.asked[3]),
      /Selected: 2 elements of this level:\\n\d+ R1 [^]*\\n\d+ R2 /,
    );
  },
);

test("the answer to a change can be given in the drawing, too", { skip }, async (t) => {
  const model = await serve(t, [READ], [HALF], [HALF], ["Done."]);
  const { w, drawing, at, shows, says, isBusy } = await start(t, {
    settings: { "agent.baseUrl": model.url },
  });
  const text = () => fs.readFileSync(at("ldo.sp"), "utf8");
  await shows("Circuit Agent");
  says("Make R1 half as large");
  const first = await drawing.gets("level", (m) => m.draft);
  drawing.tells("decide", { id: first.draft.id, is: false });
  await shows("You canceled the request");
  await isBusy(false);
  assert.deepEqual(
    [text() === LDO, drawing.last("level").draft, besideText(w)],
    [true, undefined, 0],
  );
  says("But do it");
  const second = await drawing.gets("level", (m) => m.draft);
  drawing.tells("decide", { id: second.draft.id, is: true });
  await shows("Done.");
  await isBusy(false);
  assert.deepEqual([text() === CHANGED, w.done.includes("agent.page.focus")], [true, false]);
});

test(
  "where the terminal has another question in front, the answer has to be given there",
  { skip },
  async (t) => {
    const { w, drawing, at, shows, says, type } = await start(t, { files: { "ldo.sp": LDO } });
    await shows("Test Agent");
    says(`change twice ${at("ldo.sp")}`);
    await shows("to see it");
    const { draft } = await drawing.gets("level", (m) => m.draft);
    drawing.tells("decide", { id: draft.id, is: true });
    await until(() => w.done.includes("agent.page.focus"), "the page is shown");
    type("y");
    await shows("You said approved");
  },
);

test("a change that the person does not want, and a new netlist", { skip }, async (t) => {
  const model = await serve(
    t,
    [READ],
    [HALF],
    ["Then not."],
    [
      {
        name: "write_file",
        input: { path: "tb.sp", text: "* test\n.include 'ldo.sp'\nR9 vcore 0 1k\n" },
      },
    ],
    ["Written: tb.sp"],
  );
  const { w, page, drawing, at, shows, says, type, isBusy, linksIn } = await start(t, {
    settings: { "agent.baseUrl": model.url },
  });
  await shows("Circuit Agent");
  says("Make R1 half as large");
  await drawing.gets("level", (m) => m.draft);
  // (before that the terminal takes a letter for a part of the next message)
  await shows("Proposed Change ldo.sp");
  type("d"); // (no, and go on)
  await shows("Then not.");
  await isBusy(false);
  assert.deepEqual(
    [
      fs.readFileSync(at("ldo.sp"), "utf8") === LDO,
      w.circuit.state().version,
      drawing.last("level").draft,
    ],
    [true, 1, undefined],
  );
  assert.match(wire(model.asked[2]), /said no|did not|not made/i);
  says("Write a test bench");
  const { draft, level } = await drawing.gets("level", (m) => m.draft);
  assert.deepEqual(
    [draft.isNew, level.elements.some(({ name }) => name === "R9"), fs.existsSync(at("tb.sp"))],
    [true, true, false],
  );
  await shows("Proposed Change tb.sp");
  type("y");
  await shows("Written:");
  await isBusy(false);
  // it is about the netlist that is open: so that is drawn again. The name in the answer leads to
  // the text
  assert.deepEqual(
    [
      fs.existsSync(at("tb.sp")),
      w.circuit.state().deck,
      drawing.last("level").draft,
      drawing.last("level").deck,
    ],
    [true, at("ldo.sp"), undefined, "ldo.sp"],
  );
  await w.window.tabGroups.close(w.groups[1].tabs);
  fs.writeFileSync(at("tb.tr0"), Buffer.from([4, 0, 0, 0])); // (waves are no text)
  assert.deepEqual(await linksIn("Written: tb.sp, tb.tr0, none.sp"), ["tb.sp: Show this file"]);
  const seen = drawing.all("level").length;
  page.tells("open", { word: "tb.sp", text: "Written: tb.sp" });
  await until(
    () => w.window.visibleTextEditors.some(({ document }) => document.uri.fsPath === at("tb.sp")),
    "its text",
  );
  assert.deepEqual([drawing.all("level").length, w.boxes], [seen, []]);
});

test(
  "a link to a file means the one with this whole name, if the window can show it",
  { skip },
  async (t) => {
    const { w, page, at, folder, shows, linksIn } = await start(t, {
      files: {
        "ldo.sp": LDO,
        "tb.sp": "* one\n* two\n* three\n",
        "plot.png": "",
        "notes.txt": "meet at noon\n",
        "tb.tr0": "\0\0",
      },
    });
    const { HOME } = process.env;
    t.after(() => (process.env.HOME = HOME));
    process.env.HOME = folder;
    fs.mkdirSync(at("verify/Prüfung"), { recursive: true });
    fs.mkdirSync(at("folder.png"));
    fs.writeFileSync(at("verify/Prüfung/amp.sp"), "* amp\n");
    await shows("Test Agent");
    const FILE = "Show this file";
    const LINE = "Show this line";
    for (const [text, ...links] of [
      [
        "see tb.sp:2, tb.sp:2:1 and tb.sp:2-3.",
        `tb.sp:2: ${LINE}`,
        `tb.sp:2:1: ${LINE}`,
        `tb.sp:2-3: ${LINE}`,
      ],
      [
        "~/tb.sp (or ./tb.sp), verify/../tb.sp",
        `~/tb.sp: ${FILE}`,
        `./tb.sp: ${FILE}`,
        `verify/../tb.sp: ${FILE}`,
      ],
      [`${folder}/plot.png`, `${folder}/plot.png: Show this picture`],
      ["verify/Prüfung/amp.sp:1", `verify/Prüfung/amp.sp:1: ${LINE}`],
      ["I copy tb.sp to verify/ota/tb.sp", `tb.sp: ${FILE}`], // (the other one is still to come)
      // what grep has found, with the number of the line and without
      ["tb.sp:2:R1 vout vfb 120k", `tb.sp:2: ${LINE}`],
      ["verify/Prüfung/amp.sp:1:**error**", `verify/Prüfung/amp.sp:1: ${LINE}`],
      ["tb.sp:XLDO vout", `tb.sp: ${FILE}`, "XLDO: Show XLDO in the schematic of the top level"],
      ["ota/tb.sp:2:R1"],
      ["打开tb.sp看看，验证/tb.sp", `tb.sp: ${FILE}`],
      ["folder.png, folder.png:2, plot.png:2, tb.tr0, tb.tr0:3, gone.sp:3, 1.2003V, 12:30"],
    ]) {
      assert.deepEqual(await linksIn(text), links);
    }
    // a text that is no netlist does not become one by that: it would offer to show itself as a
    // schematic
    const languages = { "notes.txt": "plaintext", "tb.sp": "spice" };
    for (const word of Object.keys(languages)) {
      page.tells("open", { word, text: word });
      const editor = await until(
        () => w.window.visibleTextEditors.find(({ document }) => document.uri.fsPath === at(word)),
        word,
      );
      await pause(50);
      assert.equal(editor.document.languageId, languages[word], word);
    }
  },
);

test(
  "a change is over with its conversation, and one that is not in the netlist is only in the text",
  { skip },
  async (t) => {
    const { w, drawing, at, shows, says, type } = await start(t, {
      files: { "ldo.sp": LDO, "a.sp": "old text\n" },
    });
    await shows("Test Agent");
    says(`change ${at("ldo.sp")}`);
    await drawing.gets("level", (m) => m.draft);
    await w.run("agent.new");
    await drawing.gets("level", (m) => !m.draft);
    await shows("Test Agent");
    await pause(200); // (the text can still have been on its way)
    assert.equal(besideText(w), 0);
    const seen = drawing.all("level").length;
    says("change");
    await shows("to see it");
    await until(() => besideText(w) === 1, "the change beside the text");
    type("y");
    await shows("You said approved");
    assert.deepEqual(
      [
        besideText(w),
        drawing
          .all("level")
          .slice(seen)
          .filter((m) => m.draft),
      ],
      [0, []],
    );
  },
);

// ------------------------------------------------------------------------ all that an answer has
// changed, in one go

const edit = (old, now, reason, file = "ldo.sp") => ({
  name: "edit_file",
  input: { path: file, edits: [{ old, new: now }], ...(reason && { reason }) },
});
const run = (cmd, reason) => ({ name: "exec_command", input: { cmd, ...(reason && { reason }) } });
const MPASS = "MPASS vout gate vin vin pch w=50u l=0.2u m=16";
const readFile = (path) => ({ name: "read_file", input: { path } });
const kept = async (w) =>
  (await w.circuit.history.list(20)).map(({ by, title, asked, words }) => [
    by,
    title,
    asked,
    ...(words || []),
  ]); // the history of the netlist, the newest first

test(
  "while it changes files there is one line for each, and when it is done all of it is shown once",
  { skip },
  async (t) => {
    const model = await serve(
      t,
      [READ, readFile("notes.txt")],
      [
        "First the divider.",
        edit("R1 vout vfb 120k", "R1 vout vfb 60k", "Half the upper resistor"),
      ],
      [edit("R1 vout vfb 60k", "R1 vout vfb 80k", "More is enough")],
      [edit(MPASS, MPASS.replace("50u", "60u"), "A wider pass device")],
      [edit("old", "new", "The list of changes", "notes.txt")],
      ["Both are changed."],
      ["Nothing to do."],
    );
    const { w, drawing, shows, says, isBusy, text } = await start(t, {
      files: { "ldo.sp": LDO, "notes.txt": "old\n" },
      settings: { "agent.baseUrl": model.url, "agent.approval": "edit" },
    });
    const asked = "Lower the output and make the pass device wider";
    await shows("Circuit Agent");
    says(asked);
    await shows(
      "First the divider.",
      "• Edited ldo.sp (+1 -1): Half the upper resistor",
      "• Edited ldo.sp (+1 -1): More is enough",
      "• Edited ldo.sp (+1 -1): A wider pass device",
      "• Edited notes.txt (+1 -1): The list of changes",
      "Both are changed.",
    );
    await shows(
      "• Edited 2 files (+3 -3)",
      "ldo.sp (+2 -2)",
      `-${MPASS}`,
      "-R1 vout vfb 120k",
      `+${MPASS.replace("50u", "60u")}`,
      "+R1 vout vfb 80k",
      "notes.txt (+1 -1)",
      "-old",
      "+new",
      "• In the circuit:",
      "ldo: R1 R 120 → 80 kΩ",
      "ldo: MPASS W 50 → 60 µm",
    );
    await isBusy(false);
    // (what was there on the way is only in the history)
    assert.ok(!/[-+]R1 vout vfb 60k/.test(text()));
    // the drawing has the same, from before the question, and each edit is a version of its own
    const { since, changes } = await drawing.gets("changes", ({ since }) => since && !since.isWork);
    assert.deepEqual(
      [since.title, since.steps.length, changes.cells.map(({ cell, rows }) => [cell, rows.length])],
      ["First version here", 3, [["ldo", 2]]],
    );
    assert.deepEqual(
      await until(async () => {
        const all = await kept(w);
        return all.every(([, , , words], k) => words || k === 3) && all;
      }, "the words of each version"),
      [
        ["agent", "A wider pass device", asked, "ldo: MPASS W 50 → 60 µm"],
        ["agent", "More is enough", asked, "ldo: R1 R 60 → 80 kΩ"],
        ["agent", "Half the upper resistor", asked, "ldo: R1 R 120 → 60 kΩ"],
        ["first", "First version here", undefined],
      ],
    );
    // an answer that changes nothing ends as it always did
    says("And now?");
    await shows("Nothing to do.");
    await isBusy(false);
    await pause(300);
    assert.equal(text().split("In the circuit").length, 2);
  },
);

test(
  "a new netlist that it may write without a question is opened when it is done, with the way back",
  { skip },
  async (t) => {
    const RC = "* a filter\nR1 in out 1k\nC1 out 0 1p\nV1 in 0 1\n.op\n.end\n";
    const write = (path, text, reason) => ({
      name: "write_file",
      input: { path, text, ...(reason && { reason }) },
    });
    const model = await serve(
      t,
      [write("rc.sp", RC, "A filter of first order")],
      [edit("1k", "2k", "Half the bandwidth", "rc.sp")],
      ["The filter is there."],
      [
        write("tb.sp", "* its testbench\n.include 'rc.sp'\nRL out 0 1Meg\n"),
        write("sizes.py", `NETLIST = """\n${RC}"""\n`),
      ],
      ["The testbench is there."],
      [edit("1p", "2p", "Half of it again", "rc.sp"), write("try.sp", RC)],
      ["It is tried."],
    );
    const { w, drawing, at, shows, says, isBusy } = await start(t, {
      settings: { "agent.baseUrl": model.url, "agent.approval": "edit" },
    });
    const asked = "Write a filter of first order";
    const now = () => path.basename(w.circuit.state().deck);
    const seen = drawing.all("level").length;
    await shows("Circuit Agent");
    says(asked);
    await shows(
      "• Added rc.sp (+6 -0): A filter of first order",
      "• Edited rc.sp (+1 -1): Half the bandwidth",
      "The filter is there.",
    );
    await until(() => now() === "rc.sp" && drawing.all("level").length > seen, "the new netlist");
    // nothing of it was drawn on the way, and all of it is new: so nothing is marked in it. Its
    // history has the steps
    const [level, ...more] = drawing.all("level").slice(seen);
    assert.deepEqual(
      [
        level.deck,
        level.level.elements[0].params.r,
        more,
        (await drawing.gets("from")).from,
        w.circuit.state().changes,
      ],
      ["rc.sp", 2000, [], "ldo.sp", undefined],
    );
    assert.deepEqual(
      (
        await until(async () => {
          const all = await kept(w);
          return all.length === 2 && all;
        }, "its history")
      ).map(([by, title, asked]) => [by, title, asked]),
      [
        ["agent", "Half the bandwidth", asked],
        ["agent", "A filter of first order", asked],
      ],
    );
    // a testbench for it, and a script, are no other circuit
    says("Now a testbench");
    await shows("The testbench is there.");
    await isBusy(false);
    await pause(300);
    assert.deepEqual(
      [now(), drawing.all("level").length, fs.existsSync(at("tb.sp"))],
      ["rc.sp", seen + 1, true],
    );
    // it has changed this one, and written another one to try something: this one is what the
    // person wants to see
    says("Slower");
    await shows("It is tried.", "In the circuit:", "C1 C 1 → 2 pF");
    const { since } = await drawing.gets("changes", ({ since }) => since && !since.isWork);
    await pause(300);
    assert.deepEqual([now(), since.steps.length, fs.existsSync(at("try.sp"))], ["rc.sp", 1, true]);
    drawing.tells("goBack");
    await until(() => now() === "ldo.sp", "the netlist that was open before");
  },
);

test(
  "the question about a change says what it does in the circuit, and at the end it is shown with what a command has changed",
  { skip },
  async (t) => {
    const model = await serve(
      t,
      [run("sed -i s/120k/90k/ ldo.sp", "Both resistors smaller")],
      [READ],
      [edit(MPASS, MPASS.replace("50u", "60u").replace("m=16", "m=20"), "A wider pass device")],
      ["Done."],
    );
    const { w, shows, says, type, isBusy } = await start(t, {
      settings: { "agent.baseUrl": model.url },
    });
    const asked = "Make it stronger";
    await shows("Circuit Agent");
    says(asked);
    await shows("Both resistors smaller", "$ sed");
    type("y");
    await shows(
      "Reason: A wider pass device",
      "In the circuit: ldo: MPASS W 50 → 60 µm, M 16 → 20",
      "Proposed Change ldo.sp (+1 -1)",
    );
    type("y");
    await shows(
      "• Edited ldo.sp (+1 -1): A wider pass device",
      "Done.",
      "• Edited ldo.sp (+3 -3)",
      "• In the circuit:",
      "ldo: R1 R 120 → 90 kΩ",
      "ldo: R2 R 120 → 90 kΩ",
      "ldo: MPASS W 50 → 60 µm, M 16 → 20",
    );
    await isBusy(false);
    const all = await kept(w);
    const [, command] = await w.circuit.history.list(20);
    assert.deepEqual(
      all.map(([by, title, asked]) => [by, title, asked]),
      [
        ["agent", "A wider pass device", asked],
        ["agent", "Both resistors smaller", asked],
        ["first", "First version here", undefined],
      ],
    );
    assert.equal(command.text, "$ sed -i s/120k/90k/ ldo.sp");
  },
);

test(
  "the agent has changed a netlist so that nobody can read it, and one that is not open",
  { skip },
  async (t) => {
    const model = await serve(
      t,
      [run("printf '\\0\\0' > ldo.sp"), readFile("tb.sp")],
      [edit("1k", "2k", "A lighter load", "tb.sp")],
      ["Done."],
      [run("cp old.sp ldo.sp")],
      ["It is back."],
    );
    const { w, at, shows, says, type, isBusy } = await start(t, {
      files: { "ldo.sp": LDO, "old.sp": LDO, "tb.sp": "* tb\nr1 a 0 1k\n.end\n" },
      settings: { "agent.baseUrl": model.url, "agent.approval": "edit" },
    });
    await shows("Circuit Agent");
    says("Break it");
    await shows("$ printf");
    type("y");
    await shows(
      "• Edited tb.sp (+1 -1): A lighter load",
      "Done.",
      "• Edited 2 files",
      "tb.sp (+1 -1)",
      "+r1 a 0 2k",
      "⚠ The netlist cannot be read now: it is not a text",
    );
    await isBusy(false);
    says("Put it back");
    await shows("$ cp");
    type("y");
    await shows("It is back.");
    await isBusy(false);
    await until(() => w.circuit.state().since === undefined, "the netlist is as it was");
    assert.equal(fs.readFileSync(at("ldo.sp"), "utf8"), LDO);
    assert.deepEqual(
      await until(async () => {
        const all = await kept(w);
        return all[0].length > 3 && all;
      }, "its words"),
      [
        ["agent", "With a command", "Put it back", "The circuit is the same"],
        ["agent", "With a command", "Break it", "The netlist cannot be read: it is not a text"],
        ["first", "First version here", undefined],
      ],
    );
    // the other one has its history, too: when it is opened, the drawing shows what was changed
    await w.circuit.open(at("tb.sp"));
    const { since, changes } = await until(
      () => w.circuit.state().changes && w.circuit.state(),
      "what has happened to it",
    );
    assert.deepEqual(
      [
        since.steps.map(({ by, title, asked }) => [by, title, asked]),
        changes.cells[0].rows.map(({ element }) => element),
        (await kept(w)).length,
      ],
      [[["agent", "A lighter load", "Break it"]], ["r1"], 2],
    );
  },
);

test(
  "the agent can look up what has happened to the netlist, and hears what others have changed since it was there",
  { skip },
  async (t) => {
    const model = await serve(
      t,
      [READ],
      [edit("R1 vout vfb 120k", "R1 vout vfb 60k", "Half the upper resistor")],
      [edit(MPASS, MPASS.replace("50u", "60u"), "A wider pass device")],
      ["Done."],
    );
    const { w, at, folder, shows, says, isBusy } = await start(t, {
      settings: { "agent.baseUrl": model.url, "agent.approval": "edit" },
    });
    const history = (name, input) => ({ name: `circuit_${name}`, input });
    await shows("Circuit Agent");
    says("Make it stronger");
    await shows("• In the circuit:");
    await isBusy(false);
    assert.ok(!JSON.stringify(model.asked[0].messages).includes("Changed since"));
    fs.writeFileSync(
      at("ldo.sp"),
      fs.readFileSync(at("ldo.sp"), "utf8").replace("R1 vout vfb 60k", "R1 vout vfb 70k"),
    );
    const all = await until(async () => {
      const all = await w.circuit.history.list(9);
      return all.length === 4 && all.every(({ words }, k) => words || k === 3) && all;
    }, "the version of the other program");
    const [by, wider, half, first] = all.map(({ id }) => id.slice(0, 8));
    model.answers.push(
      [history("history", {})],
      [history("history", { name: "XLDO.R1" }), history("history", { version: wider })],
      [history("compare", { version: first }), history("history", { version: "feedbeef" })],
      ["I have seen it."],
    );
    says("What did you do?");
    await shows("I have seen it.");
    await isBusy(false);
    assert.match(
      JSON.stringify(model.asked[4].messages.slice(model.asked[3].messages.length)),
      /\\nChanged since the agent has changed it last:\\n- \w{8} \d\d:\d\d, Changed by another program; ldo: R1 R 60 → 70 kΩ\\n/,
    );
    const told = (k) =>
      model.asked[k].messages
        .slice(model.asked[k - 1].messages.length)
        .filter(({ role }) => role === "tool")
        .map(({ content }) =>
          String(content)
            .replace(/\d\d:\d\d/g, "TIME")
            .replaceAll(`${folder}/`, ""),
        );
    const [list] = told(5);
    const [device, one] = told(6);
    const [different, none] = told(7);
    assert.equal(
      list,
      `The versions of ldo.sp, the newest first, each with what it has changed in the circuit:
${by} TIME, Changed by another program\n  ldo: R1 R 60 → 70 kΩ
${wider} TIME, the agent: A wider pass device\n  for “Make it stronger”\n  ldo: MPASS W 50 → 60 µm
${half} TIME, the agent: Half the upper resistor\n  ldo: R1 R 120 → 60 kΩ
${first} TIME, First version here`,
    );
    assert.equal(
      device,
      `What has happened to R1 in the cell ldo, the newest first:\n${by} TIME, Changed by another program: R 60 → 70 kΩ\n${half} TIME, the agent: Half the upper resistor: R 120 → 60 kΩ`,
    );
    assert.ok(
      one.startsWith(
        `${wider} TIME, the agent: A wider pass device\nThe person had asked: “Make it stronger”\nIn the circuit: ldo: MPASS W 50 → 60 µm\n\nldo.sp, was → now:\n@@ `,
      ) && one.includes(`\n-${MPASS}\n+${MPASS.replace("50u", "60u")}\n`),
      one,
    );
    assert.equal(
      different,
      `ldo.sp, compared with the version of TIME (${first}) (was → now):\nCell ldo (XLDO): 2 differences\n  changed R1 (line 74): r 120k → 70k\n  changed MPASS (line 73): w 50u → 60u\nThe checks find nothing new.`,
    );
    assert.match(none, /No version of this netlist begins with feedbeef/);
  },
);

// ------------------------------------------------------------------------ the way to the model

const [WHERE, KEY, WHICH, NAME] = [
  /^Where Is the Model/,
  /^The Key for /,
  /^Which Model Answers/,
  /^The Name of the Model/,
]; // what the person is asked for

test(
  "a model is connected with the button on the page, and the conversation goes on with it",
  { skip },
  async (t) => {
    const model = await serve(t, ["Hello."], ["And again."], ["There."]);
    const server = new URL(model.url).host;
    const { w, page, shows, says, isBusy, secrets } = await start(t, { settings: {} });
    model.wants = "the-right-key";
    const notice = await page.gets("notice", ({ text }) => text);
    assert.deepEqual(
      [notice.text, notice.acts.map(([, act]) => act)],
      ["The agent does not know yet where its model is.", ["connect", "settings"]],
    );
    await shows("Circuit Agent", "does not know yet where its model is");
    says("hello");
    await shows("does not know yet where its model is");
    await isBusy(false);
    const heard = [];
    const begun = page.all("clear").length;
    w.answers.push(
      [WHERE, server],
      [KEY, ({ detail }) => (heard.push(detail), "a-wrong-key")],
      [KEY, ({ detail }) => (heard.push(detail), " the-right-key\n")],
      [WHICH, ({ rows }) => (heard.push(rows), rows[1])],
    );
    page.tells("act", { act: "connect" });
    await until(
      () => w.boxes.some(({ text }) => text === `${MODELS[1]} at ${server} answers from now on.`),
      "the model",
    );
    assert.deepEqual(heard, [
      "It is kept in a folder that only you can open. Leave this empty if the server wants none.",
      "The server does not accept the key: This is not the key.",
      MODELS,
    ]);
    assert.deepEqual(
      [secrets, w.settings["agent.baseUrl"], w.settings["agent.model"], page.last("notice").text],
      [{ [`key for ${server}`]: "the-right-key" }, `${model.url}/v1`, MODELS[1], undefined],
    );
    await shows("› hello"); // (something was said in it, so it is the same one)
    says("hello again");
    await shows("Hello.");
    await isBusy(false);
    assert.deepEqual(
      [page.all("clear").length, model.asked[0].key, model.asked[0].model],
      [begun + 1, "the-right-key", MODELS[1]],
    );
    assert.match(JSON.stringify(model.asked[0].messages), /hello[^]*hello again/);
    // asked again, they can leave the key as it is; and the conversation goes on with the other
    // model
    w.answers.push(
      [WHERE, server],
      [KEY, ({ detail }) => (assert.match(detail, /^There is one already/), "")],
      [WHICH, MODELS[0]],
    );
    await w.run("agent.connect");
    assert.deepEqual(
      [w.answers, w.settings["agent.model"], secrets],
      [[], MODELS[0], { [`key for ${server}`]: "the-right-key" }],
    );
    await shows("Hello.");
    says("who is there?");
    await shows("And again.");
    await isBusy(false);
    assert.equal(model.asked.at(-1).model, MODELS[0]);
    // where there is one model, nobody has to choose
    model.models = [MODELS[1]];
    w.answers.push([WHERE, server], [KEY, ""]);
    await w.run("agent.connect");
    assert.deepEqual(
      [w.answers, w.boxes.at(-1).text, "agent.model" in w.settings],
      [[], `${MODELS[1]} at ${server} answers from now on.`, false],
    );
    await shows("And again.");
    // without the key, the server says no, and the page shows the way again
    await w.run("agent.removeKey");
    assert.deepEqual(secrets, {});
    await page.gets(
      "notice",
      ({ text }) => text === "The server wants a key: This is not the key.",
    );
    model.wants = ""; // (somebody has changed that: the next question gets through)
    await shows("And again.");
    says("and now?");
    await shows("There.");
    assert.equal(page.last("notice").text, undefined);
  },
);

test("the way to the model goes through the proxy of the settings", { skip }, async (t) => {
  const ways = [];
  const proxy = http.createServer((question, to) => {
    ways.push(`${question.method} ${question.url}`);
    to.writeHead(502).end();
  });
  await new Promise((done) => proxy.listen(0, "127.0.0.1", done));
  t.after(() => proxy.close());
  const { page } = await start(t, {
    settings: {
      "agent.baseUrl": "model.example:8000",
      "http.proxy": `http://127.0.0.1:${proxy.address().port}`,
    },
  });
  await page.gets("clear");
  await until(() => ways.length, "a question at the proxy");
  assert.equal(ways[0], "GET http://model.example:8000/v1/models");
});

test(
  "a server that does not answer: nothing changes, or it is taken all the same",
  { skip },
  async (t) => {
    const { w, page } = await start(t, { settings: {} });
    const kept = () => ["agent.baseUrl", "agent.model"].map((name) => w.settings[name]);
    const nobody = "127.0.0.1:1";
    w.answers.push(
      [WHERE, `http://me:secret@${nobody}/v1`],
      [/^The Key for 127\.0\.0\.1:1$/, ""],
      [/^127\.0\.0\.1:1 cannot be reached: connection refused\.$/, "Another Address"],
      [WHERE, undefined],
    );
    await w.run("agent.connect");
    assert.deepEqual([w.answers, kept()], [[], [undefined, undefined]]);
    w.answers.push(
      [WHERE, nobody],
      [KEY, ""],
      [
        /cannot be reached/,
        ({ detail }) => (
          assert.match(detail, /^Is this the right address\? .*http.proxy/),
          "Use It Anyway"
        ),
      ],
      [NAME, " its-name "],
    );
    await w.run("agent.connect");
    assert.deepEqual([w.answers, kept()], [[], [`http://${nobody}/v1`, "its-name"]]);
    await page.gets("notice", ({ text }) => /^127.0.0.1:1 cannot be reached/.test(text));
    // an agent of the person's own is not asked for its model
    w.set(OWN);
    await w.run("agent.connect");
    assert.match(w.boxes.at(-1).text, /^Your own agent answers here/);
  },
);

test("a key goes to its own server only", { skip }, async (t) => {
  const model = await serve(t, ["1."], ["2."], ["3."], ["4."]);
  const server = new URL(model.url).host;
  const { env } = process;
  t.after(() => {
    for (const name of ["OPENAI_BASE_URL", "OPENAI_API_KEY"]) delete env[name];
  });
  async function keyWith(settings, secrets) {
    const { w, says, shows } = await start(t, { settings, secrets });
    await shows("Circuit Agent");
    says("hello");
    await until(() => model.asked.length, "the question");
    w.close();
    return model.asked.pop().key;
  }
  Object.assign(env, { OPENAI_BASE_URL: `${model.url}/v1`, OPENAI_API_KEY: "of the environment" });
  assert.equal(await keyWith({}, {}), "of the environment");
  assert.equal(
    await keyWith({ "agent.baseUrl": server }, { [`key for ${server}`]: "of the person" }),
    "of the person",
  );
  env.OPENAI_BASE_URL = "http://elsewhere/v1";
  assert.equal(
    await keyWith({ "agent.baseUrl": model.url }, { "key for elsewhere": "for elsewhere" }),
    "",
  );
  delete env.OPENAI_BASE_URL; // (then the key is one for OpenAI)
  assert.equal(await keyWith({ "agent.baseUrl": model.url }, {}), "");
});

// The person chooses another server just when the key for the last one is looked up
async function twoServers(t) {
  const [first, other] = [await serve(t), await serve(t)];
  const hostOf = ({ url }) => new URL(url).host;
  let w;
  const secrets = {
    get [`key for ${hostOf(first)}`]() {
      w.set({ "agent.baseUrl": other.url });
      return "for the first";
    },
    [`key for ${hostOf(other)}`]: "for the other",
  };
  return {
    first,
    other,
    options: { settings: { "agent.baseUrl": first.url }, secrets, before: (one) => void (w = one) },
  };
}

test(
  "another server while a conversation is on its way: it begins there, with the key for it",
  { skip },
  async (t) => {
    const { first, other, options } = await twoServers(t);
    const { shows, says } = await start(t, options);
    other.answers.push(["Here."]);
    await shows("Circuit Agent");
    says("hello");
    await shows("Here.");
    assert.deepEqual([first.asked, other.asked.map(({ key }) => key)], [[], ["for the other"]]);
  },
);

test(
  "another server while a completion is on its way: the next one comes from there",
  { skip },
  async (t) => {
    const { first, other, options } = await twoServers(t);
    const { w, at } = await start(t, { ...options, isShown: false });
    const { document } = await w.show(at("ldo.sp"));
    const end = document.positionAt(document.getText().length);
    first.answers.push(["<insert>a</insert>"]);
    other.answers.push(["<insert>b</insert>"]);
    const complete = async () =>
      (
        await w.providers.completion.provideInlineCompletionItems(
          document,
          end,
          { triggerKind: 0 },
          { isCancellationRequested: false, onCancellationRequested() {} },
        )
      )?.[0].insertText;
    assert.deepEqual([await complete(), await complete()], ["a", "b"]);
    assert.deepEqual([first.asked[0].key, other.asked[0].key], ["for the first", "for the other"]);
  },
);

test(
  "completion without a model: it says so with a button, but not while somebody types",
  { skip },
  async (t) => {
    const { w, at } = await start(t, { settings: { "agent.complete": "typing" }, isShown: false });
    const { document } = await w.show(at("ldo.sp"));
    const line = lineOf("R1 vout") - 1;
    const began = Date.now();
    const ask = (triggerKind) =>
      w.providers.completion.provideInlineCompletionItems(
        document,
        new w.vscode.Position(line, document.lineAt(line).text.length),
        { triggerKind },
        { isCancellationRequested: false, onCancellationRequested() {} },
      );
    // (it does not even wait for the pause)
    assert.deepEqual([await ask(1), w.boxes, Date.now() - began < 300], [undefined, [], true]);
    w.answers.push([
      /^The netlist was not completed: The agent does not know yet where its model is/,
      "Connect a Model",
    ]);
    await ask(0);
    await until(() => w.boxes.some(({ text }) => WHERE.test(text)), "the question for the model");
  },
);

// ------------------------------------------------------------------------ the real agent, with a
// stand-in for its model

test(
  "settings count for the next conversation, and at once where nothing was said yet",
  { skip },
  async (t) => {
    const model = await serve(t, ["One."]);
    const { w, page, shows, says, isBusy } = await start(t, {
      settings: { "agent.baseUrl": model.url },
    });
    const begun = () => page.all("clear").length;
    await shows(`model:     ${MODELS[0]}`);
    w.set({ "agent.model": MODELS[1] });
    await shows(`model:     ${MODELS[1]}`);
    says("one");
    await shows("One.");
    await isBusy(false);
    const before = begun();
    w.set({ "agent.model": "" });
    await pause(200);
    assert.equal(begun(), before); // (the conversation is still there)
    await w.run("agent.new");
    await shows(`model:     ${MODELS[0]}`);
    await w.run("agent.new"); // nothing was said in this one: it is new already
    await pause(200);
    assert.equal(begun(), before + 1);
  },
);

test(
  "in a folder that is not trusted the agent asks before each change, until the person trusts it",
  { skip },
  async (t) => {
    const write = { name: "write_file", input: { path: "note.txt", text: "one" } };
    const model = await serve(t, [write], ["Not done."], [write], ["Done."]);
    const { w, at, shows, says, type, text } = await start(t, {
      settings: { "agent.baseUrl": model.url, "agent.approval": "edit" },
      before: (w) => void (w.isTrusted = false),
    });
    const asked = () => text().split("Would you like to make the following edits?").length - 1;
    await shows("Circuit Agent");
    says("Write a note");
    await shows("Would you like to make the following edits?");
    w.trust(); // (while the agent works: that is not cut off)
    await pause(200);
    type("d");
    await shows("Not done.");
    assert.ok(!fs.existsSync(at("note.txt")));
    await shows("› Write a note"); // the same conversation goes on
    const before = asked();
    says("Write it now");
    await shows("Done.");
    assert.deepEqual([fs.readFileSync(at("note.txt"), "utf8"), asked()], ["one", before]);
  },
);

test("an earlier conversation is opened again", { skip }, async (t) => {
  const model = await serve(t, ["One."], ["Two."]);
  const { w, page, shows, says, type, isBusy } = await start(t, {
    settings: { "agent.baseUrl": model.url },
  });
  await shows("Circuit Agent");
  says("the first question");
  await shows("One.");
  await isBusy(false);
  await w.run("agent.new");
  await page.gets("clear", () => page.all("clear").length > 1);
  await shows("Circuit Agent");
  await w.run("agent.earlier");
  await shows("the first question");
  type("\r");
  await shows("› the first question", "One.");
  says("the second one");
  await shows("Two.");
  assert.match(
    JSON.stringify(model.asked[1].messages),
    /the first question[^]*One\.[^]*the second one/,
  );
});

// ------------------------------------------------------------------------ completion

test("completion at the cursor: asked for, on its own, and off", { skip }, async (t) => {
  const model = await serve(
    t,
    ["<insert>vss vss nch w=1u l=0.1u</insert>"],
    ["<insert>vss vss nch</insert>"],
  );
  const files = { "a.sp": ".subckt half a y vdd vss\nMN y a \n.ends\nX1 in out vdd 0 half\n" };
  const { w, at } = await start(t, {
    files,
    first: "a.sp",
    settings: { "agent.baseUrl": model.url },
  });
  const { document } = await w.show(at("a.sp"));
  const { Position } = w.vscode;
  const token = { isCancellationRequested: false, onCancellationRequested() {} };
  const ask = (triggerKind) =>
    w.providers.completion.provideInlineCompletionItems(
      document,
      new Position(1, 7),
      { triggerKind },
      token,
    );
  const [byKey, byTyping] = [0, 1];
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
  assert.match(
    w.boxes.at(-1).text,
    /^The netlist was not completed: .*the test has no answer for this/,
  );
  // with an agent of the person's own there is none
  w.set(OWN);
  assert.equal(await ask(byKey), undefined);
  assert.match(w.boxes.at(-1).text, /^Your own agent \(agent.command\) does not complete/);
  assert.equal(model.asked.length, 3);
});

test(
  "completions that come close together all know the cells of the netlist",
  { skip },
  async (t) => {
    const model = await serve(t, ["<insert>a</insert>"], ["<insert>b</insert>"]);
    const { w, at } = await start(t, {
      files: { "ldo.sp": LDO, "more.sp": "* more\nX1 in \n" },
      settings: { "agent.baseUrl": model.url },
    });
    const { document } = await w.show(at("more.sp"));
    const ask = () =>
      w.providers.completion.provideInlineCompletionItems(
        document,
        new w.vscode.Position(1, 6),
        { triggerKind: 0 },
        { isCancellationRequested: false, onCancellationRequested() {} },
      );
    await Promise.all([ask(), ask()]);
    for (const question of model.asked) {
      assert.match(
        JSON.stringify(question),
        /Cells of the netlist[^"]*error_amp[^]*Models in use: [^"]*nch \(nmos\)/,
      );
    }
    assert.equal(model.asked.length, 2);
  },
);
