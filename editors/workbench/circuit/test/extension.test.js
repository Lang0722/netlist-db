// The plugin as a whole, in a window without a screen (window.js) and with the real engine: what a
// person does there, and what the page is told then. The page itself is not here: `page.tells` is
// what it sends.
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Fault } = require("../bridge");
const { windowOf, until, Document } = require("./window");
const { Direct } = require("./desk");
const { Cadence } = require("./cadence");
const { samples, nested, calls } = require("./library");
const { netlist } = require("./netlister");
const { SkillError } = require("./skill");

const tool = process.env.CIRCUIT_ENGINE;
const LDO = fs.readFileSync(path.join(__dirname, "../example/ldo.sp"), "utf8");
const LISTING = fs.readFileSync(path.join(__dirname, "../example/ldo.lis"), "utf8");
const names = (all) => all.map(({ name }) => name);
const lineOf = (start, text = LDO) =>
  text.split("\n").findIndex((one) => one.startsWith(start)) + 1;
const pause = (time) => new Promise((done) => setTimeout(done, time));

// A window, and a folder with these files: `{ name: text }`. `first`: what is opened, `[name,
// level]`. `bridge`: the way to the stand-in for Virtuoso (desk.js). `before(w, at)`: what is there
// when the plugin starts
async function start(
  t,
  {
    files = { "ldo.sp": LDO },
    first = Object.keys(files).slice(0, 1),
    isFolder,
    settings,
    bridge,
    before = () => {},
    ...more
  } = {},
) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "desk-"));
  const at = (name) => path.join(folder, name);
  t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
  for (const [name, text] of Object.entries(files)) fs.writeFileSync(at(name), text);
  const w = windowOf(t, {
    ...more,
    folder: isFolder ? folder : undefined,
    settings: { "circuit.engine": tool, ...settings },
  });
  if (bridge) {
    Object.assign(require("../virtuoso").Virtuoso.prototype, { near: () => bridge.near() });
  }
  await before(w, at);
  await w.start("circuit");
  if (first.length) await w.circuit.open(at(first[0]), first[1]);
  const page = w.pages["circuit.schematic"];
  const opened = first.length && page.last("level") && (await page.gets("level"));
  const own = {
    w,
    page,
    at,
    opened,
    folder,
    // The person writes something else into a file, as the editor shows it, and saves it
    async edit(name, ...changes) {
      const document = await w.workspace.openTextDocument(at(name));
      document.text = changes.reduce((text, [from, to]) => {
        assert.ok(text.includes(from), `not in ${name}: ${from}`);
        return text.replace(from, to);
      }, document.getText());
      await document.save();
    },
    // The text below the drawing, with the cursor on the line that has `text`
    async text(name = first[0]) {
      await page.tells("text", {});
      return until(
        () => w.window.visibleTextEditors.find(({ document }) => document.uri.fsPath === at(name)),
        "the text",
      );
    },
    put(editor, text, word) {
      const line = lineOf(text, editor.document.getText());
      assert.ok(line, `no line begins with ${text}`);
      w.put(editor, line, word);
      return line;
    },
    said: () => page.all("say").map(({ text }) => text),
    last: () => page.last("level").level.path,
  };
  return own;
}

// Another netlist takes the place of the one that is open, and nothing of it is drawn yet: `act`
// comes in that moment
async function whileItOpens(w, open, act) {
  let isThere;
  let end;
  const held = new Promise((done) => (end = done));
  w.commands.set("setContext", async (name, value) => {
    w.contexts[name] = value;
    if (name === "circuit.isOpen") {
      isThere = true;
      await held;
    }
  }); // (the plugin waits for the window right then)
  const opening = open();
  await until(() => isThere, "that moment");
  const answer = await act();
  end();
  await opening;
  w.commands.delete("setContext");
  return answer;
}

// ------------------------------------------------------------------------ a netlist is opened

test("a netlist is opened: the page, the lists and the title show it", async (t) => {
  const { w, opened, page, at } = await start(t);
  assert.deepEqual(
    [
      opened.deck,
      opened.file,
      opened.version,
      opened.level.path,
      names(opened.level.elements).slice(0, 4),
    ],
    ["ldo.sp", at("ldo.sp"), 1, "", ["XLDO", "XOSC", "XDIV", "COUT"]],
  );
  assert.deepEqual(
    [
      page.panel.title,
      w.contexts["circuit.isOpen"],
      w.contexts["circuit.hasPoint"],
      w.circuit.state().level.path,
      w.boxes,
    ],
    ["ldo.sp", true, false, "", []],
  );
  const { rows } = w.views["circuit.hierarchy"];
  const blocks = await rows.getChildren();
  const [first] = blocks.map((one) => rows.getTreeItem(one));
  const { rows: cells } = w.views["circuit.cells"];
  assert.deepEqual(
    [
      blocks.length,
      first.label,
      first.description,
      cells.getTreeItem((await cells.getChildren())[0]).label,
    ],
    [3, "XLDO", "ldo", "bias_gen"],
  );
  assert.deepEqual(w.circuitContext.globalState.values.recent, [at("ldo.sp")]);
  // a block, from the list and from the page; and the tree goes along
  await w.run("circuit.go", "XLDO.XAMP");
  assert.deepEqual(
    [(await page.gets("level")).level.cell, page.panel.title],
    ["error_amp", "XAMP : error_amp"],
  );
  await until(
    () => (w.views["circuit.hierarchy"].shown || {}).path === "XLDO.XAMP",
    "its row in the tree",
  );
  page.tells("go", { path: "" });
  assert.equal((await page.gets("level")).level.path, "");
});

test("a level that the netlist does not have: its start is shown, and the page says why", async (t) => {
  const { opened, page, said } = await start(t, { first: ["ldo.sp", "XNONE.X1"] });
  assert.deepEqual([opened.level.path, said()], ["", ["XNONE.X1: no instance has this path"]]);
  assert.ok(
    page.says.findIndex(({ type }) => type === "level") <
      page.says.findIndex(({ type }) => type === "say"),
  ); // (or the drawing would write over it)
  page.tells("go", { path: "XNONE" }); // while a level is open that one stays
  await until(() => said().length === 2, "the second answer");
  assert.equal(page.all("level").length, 1);
});

test("cells alone: the largest one is the start, and there is nothing above it", async (t) => {
  const { opened, w, page } = await start(t, {
    files: { "cells.cdl": LDO.split("* -").slice(0, 3).join("* -") },
  });
  assert.deepEqual(
    [opened.level.path, opened.level.cell, page.panel.title],
    ["div2", "div2", "div2"],
  );
  await w.run("circuit.go", "");
  assert.equal(page.last("level").level.path, "div2");
});

test("what is not a netlist is not opened, and the start page says what it is", async (t) => {
  const files = {
    spectre: "simulator lang=spectre\nM0 (d g s b) nch w=1u\n",
    "cell.v": "module inv(a, y);\nendmodule\n",
    "packed.sp": "PK\x03\x04 more",
    "picture.sp": "\x00\x01\x02\x03".repeat(100),
  };
  for (const [name, why] of [
    ["spectre", "it is a Spectre netlist"],
    ["cell.v", "it is Verilog"],
    ["packed.sp", "it is packed"],
    ["picture.sp", "it is not a text"],
    ["gone.sp", /cannot|no such/i],
  ]) {
    const { page, opened } = await start(t, { files, first: [name] });
    const { fault, isOpening } = page.last("start");
    assert.deepEqual([opened, isOpening], [undefined, false]);
    if (why instanceof RegExp) assert.match(fault, why);
    else assert.equal(fault, `${name} was not opened: ${why}`);
  }
});

test("the start page: the last netlists, and those of the folder, the newest first", async (t) => {
  const { w, page, at } = await start(t, {
    files: { "a.sp": LDO, "b.cdl": LDO, "notes.txt": "x", netlist: LDO },
    first: [],
    isFolder: true,
    state: { circuit: { recent: ["/gone/x.sp"] } },
  });
  fs.utimesSync(at("a.sp"), new Date(), new Date(Date.now() + 5000));
  const start_ = await page.gets("start", ({ here }) => here.length === 3);
  assert.deepEqual(
    [names(start_.recent), start_.recent[0].place, start_.folder, start_.isOpening],
    [["x.sp"], "/gone", path.basename(path.dirname(at("a.sp"))), false],
  );
  assert.equal(page.panel.title, "Circuit");
  page.tells("open", { path: start_.here[0].path });
  await page.gets("level");
  assert.equal(w.circuit.state().deck, start_.here[0].path);
});

test("a netlist that VS Code was started with is shown as a circuit, and one that does not exist is told of", async (t) => {
  const { w, at } = await start(t, {
    files: { ldo_top: LDO },
    first: [],
    before: (w, at) => w.show(at("ldo_top")),
  }); // (no ending: it is known by what is in it)
  await until(() => w.circuit.state(), "the netlist");
  await until(() => w.groups.flatMap(({ tabs }) => tabs).length === 1, "the end of the text");
  assert.equal(w.circuit.state().deck, at("ldo_top"));
  // with a line (`-g ldo.sp:40`) its text stays, and the drawing goes to what is there
  const line = LDO.split("\n").findIndex((one) => one.startsWith("MNK s ckb")) + 1;
  const both = await start(t, {
    first: [],
    before: async (w, at) => {
      await w.show(at("ldo.sp"));
      w.put(w.window.activeTextEditor, line);
    },
  });
  const shown = await until(() => {
    const page = both.w.pages["circuit.schematic"];
    const one = page && page.last("level");
    return one && one.what && one;
  }, "the drawing of the line");
  assert.deepEqual(
    [
      shown.level.cell,
      shown.what,
      both.w.window.visibleTextEditors.map((editor) => [
        editor.document.uri.fsPath,
        editor.viewColumn,
        editor.selection.active.line + 1,
      ]),
    ],
    ["latch", { part: "MNK" }, [[both.at("ldo.sp"), 2, line]]],
  );
  const other = await start(t, {
    files: { "notes.txt": "hello\n" },
    first: [],
    before: (w, at) => w.show(at("notes.txt")),
  });
  await pause(50);
  assert.deepEqual([other.page, other.w.circuit.state()], [undefined, undefined]);
  const gone = await start(t, {
    files: {},
    first: [],
    before: async (w, at) => {
      const uri = new w.vscode.Uri({ scheme: "untitled", path: at("none.sp") });
      w.documents.push(new Document(uri, "", "plaintext", () => {}));
      await w.show(uri);
    },
  });
  await until(() => gone.w.pages["circuit.schematic"], "the start page");
  assert.match(
    (await gone.w.pages["circuit.schematic"].gets("start", ({ fault }) => fault)).fault,
    /^none\.sp was not opened: there is no such file in /,
  );
});

// Our VS Code shows the tab of a large file at the start without its text (cut/cut.patch)
test("a large file that VS Code was started with: the text is loaded only if it is no netlist, or if nobody wants a circuit", async (t) => {
  const files = { "ldo.sp": LDO, "run.log": "hello\n" };
  const unread = (name) => async (w, at) => {
    w.large.add(at(name));
    await w.vscode.commands.executeCommand("vscode.open", w.vscode.Uri.file(at(name)));
    w.large.clear();
  };
  const { w, at } = await start(t, { files, first: [], before: unread("ldo.sp") });
  await until(
    () => w.circuit.state() && w.groups.flatMap(({ tabs }) => tabs).length === 1,
    "the netlist alone",
  );
  assert.deepEqual([w.circuit.state().deck, w.documents], [at("ldo.sp"), []]);
  for (const [name, settings] of [
    ["run.log", {}],
    ["ldo.sp", { "circuit.startPage": false }],
  ]) {
    const other = await start(t, { files, first: [], settings, before: unread(name) });
    const editor = await until(() => other.w.window.activeTextEditor, "the text");
    assert.deepEqual(
      [editor.document.uri.fsPath, other.page, other.w.circuit.state()],
      [other.at(name), undefined, undefined],
    );
  }
});

test("the drawing of the last session comes back", async (t) => {
  const { w, at } = await start(t, { first: [], settings: { "circuit.startPage": false } });
  const { window, ViewColumn } = w.vscode;
  const restore = async (state) => {
    w.isLost = false;
    const panel = window.createWebviewPanel("circuit.schematic", "Circuit", {
      viewColumn: ViewColumn.One,
    });
    await w.providers["circuit.schematic"].deserializeWebviewPanel(panel, state);
    return w.pages["circuit.schematic"];
  };
  const page = await restore({ deck: at("ldo.sp"), at: "XLDO.XAMP" });
  assert.equal((await page.gets("level")).level.path, "XLDO.XAMP");
  const other = await start(t, { first: [], settings: { "circuit.startPage": false } });
  const panel = other.w.vscode.window.createWebviewPanel("circuit.schematic", "Circuit", {
    viewColumn: 1,
  });
  await other.w.providers["circuit.schematic"].deserializeWebviewPanel(panel, {
    deck: at("gone.sp"),
    at: "",
  });
  assert.equal(
    (await other.w.pages["circuit.schematic"].gets("start", ({ fault }) => fault)).fault,
    "gone.sp was not opened: it is not there any more",
  );
});

test("the netlist of the command line goes before the one of the last session", async (t) => {
  const { w, at } = await start(t, {
    files: { "ldo.sp": LDO, "old.sp": "* old\nR1 a 0 1k\n.end\n" },
    first: [],
    settings: { "circuit.startPage": false },
  });
  const { window, ViewColumn } = w.vscode;
  let restored;
  await whileItOpens(
    w,
    () => w.circuit.open(at("ldo.sp")),
    async () => {
      const panel = window.createWebviewPanel("circuit.schematic", "Circuit", {
        viewColumn: ViewColumn.One,
      });
      restored = w.providers["circuit.schematic"].deserializeWebviewPanel(panel, {
        deck: at("old.sp"),
        at: "",
      });
      await Promise.race([restored, pause(500)]);
    },
  );
  await restored;
  assert.equal(w.circuit.state().deck, at("ldo.sp"));
});

test("a page that does not load is replaced by another one", async (t) => {
  const { w, at } = await start(t, { first: [] });
  const first = w.pages["circuit.schematic"];
  await w.circuit.open(at("ldo.sp"), "XOSC");
  first.tells("broken");
  await until(() => w.pages["circuit.schematic"] !== first, "another page");
  const page = w.pages["circuit.schematic"];
  assert.deepEqual(
    [
      (await page.gets("level")).level.path,
      page.panel.title,
      w.groups.flatMap(({ tabs }) => tabs).length,
    ],
    ["XOSC", "XOSC : ring_osc", 1],
  );
});

// ------------------------------------------------------------------- the drawing and the text

test("the text goes along with the drawing, and the drawing with the cursor in the text", async (t) => {
  const { w, page, at, put, last } = await start(t);
  page.tells("look", { look: { isText: true } });
  page.tells("text", { what: { part: "XOSC" } });
  const editor = await until(() => w.window.visibleTextEditors[0], "the text");
  assert.deepEqual(
    [editor.document.uri.fsPath, editor.viewColumn, editor.marks, w.groups.length],
    [at("ldo.sp"), 2, [lineOf("XOSC")], 2],
  );
  await pause(200); // (the page has moved the cursor)
  put(editor, "MNB mid"); // another cell
  const { level, what, isFromText } = await page.gets("level");
  assert.deepEqual(
    [level.path, level.cell, what, isFromText, editor.marks],
    ["XOSC.XEN", "nand2", { part: "MNB" }, true, []],
  );
  put(editor, "MPA y");
  assert.deepEqual((await page.gets("select")).what, { part: "MPA" });
  put(editor, "CLOAD"); // the top level
  await until(() => last() === "", "the top level");
  // the person closes the text: then it stays closed
  await w.window.tabGroups.close(w.groups[1].tabs[0]);
  await page.gets("look", ({ look }) => look.isText === false);
});

test("the text is as high as the person has made it, and a picture has more room", async (t) => {
  const { w, page, at, text } = await start(t, { files: { "ldo.sp": LDO, "plot.png": "" } });
  const heights = () => w.sizes.map((size) => Math.round(size * 100));
  const hide = async () => {
    page.tells("noText");
    await until(() => w.groups.length < 2 || w.groups[1].tabs.length < 2, "the text is closed");
  };
  await text();
  assert.deepEqual(heights(), [58, 42]);
  w.sizes = [0.75, 0.25]; // the person moves the edge between them
  await hide();
  await text();
  assert.deepEqual(heights(), [75, 25]);
  await w.circuit.columnOfText(); // (another text)
  assert.deepEqual(heights(), [75, 25]);
  await w.run("vscode.open", w.vscode.Uri.file(at("plot.png")), {
    viewColumn: await w.circuit.columnOfText(0.5),
  });
  assert.deepEqual(heights(), [50, 50]);
  w.sizes = [0.3, 0.7];
  await w.circuit.columnOfText(0.5); // (it has enough)
  assert.deepEqual(heights(), [30, 70]);
  // that was for the picture: a text alone is as high as before
  await hide();
  await w.window.tabGroups.close(w.groups[1].tabs);
  await text();
  assert.deepEqual(heights(), [75, 25]);
});

test("the text beside the drawing: for as long as the person likes it there, and each way has its own size", async (t) => {
  const { w, page, text } = await start(t);
  const sizes = () => [w.orientation, ...w.sizes.map((size) => Math.round(size * 100))];
  const turn = (isBeside) => {
    page.tells("look", { look: { isBeside } });
    page.tells("text", { isTurned: true });
    return until(() => w.orientation === (isBeside ? 0 : 1), "the other way");
  };
  await text();
  assert.deepEqual(sizes(), [1, 58, 42]);
  w.sizes = [0.7, 0.3];
  await turn(true);
  assert.deepEqual(sizes(), [0, 57, 43]);
  w.sizes = [0.5, 0.5];
  await turn(false);
  assert.deepEqual(sizes(), [1, 70, 30]);
  await turn(true);
  assert.deepEqual(sizes(), [0, 50, 50]);
  // it is opened again like that
  page.tells("noText");
  await until(() => w.groups.length < 2, "the text is closed");
  await text();
  assert.deepEqual(sizes(), [0, 50, 50]);
});

test("the text that the person closes by its tab has the same size when it is there again", async (t) => {
  const { w, page, text } = await start(t);
  const sizes = () => w.sizes.map((size) => Math.round(size * 100));
  const close = async () => {
    await w.window.tabGroups.close(w.groups[1].tabs[0]);
    await page.gets("look", ({ look }) => look.isText === false);
  };
  page.tells("look", { look: { isText: true } });
  await text();
  w.sizes = [0.7, 0.3]; // the person moves the edge: the page tells that it has another size
  page.tells("width", { width: 900 });
  await pause(20);
  await close();
  page.tells("width", { width: 901 }); // (now it has all the room. That is no size of the text)
  await pause(20);
  await text();
  assert.deepEqual(sizes(), [70, 30]);
});

test("the text goes to the other side of the drawing while there are more editors, and these stay", async (t) => {
  const { turned } = require("../editors");
  const layout = (orientation, ...groups) => ({ orientation, groups });
  const round = ({ size, groups }) =>
    groups ? [Math.round(size * 100), groups.map(round)] : Math.round(size * 100);
  const turn = (from, drawing, text, orientation, part = 0.4) => {
    const to = turned(from, { drawing, text, orientation, part });
    return to && [to.orientation, to.groups.map(round)];
  };
  const one = (size, ...groups) => ({ size, ...(groups.length && { groups }) });
  // the text below the drawing, and something beside both: and to and fro
  const below = layout(0, one(0.6, one(0.6), one(0.4)), one(0.4));
  assert.deepEqual(turn(below, 0, 1, 0), [0, [36, 24, 40]]);
  assert.deepEqual(turn(layout(0, one(0.36), one(0.24), one(0.4)), 0, 1, 1), [
    0,
    [[60, [60, 40]], 40],
  ]);
  // three in a row below each other: two of them are beside each other then, above the third one
  assert.deepEqual(turn(layout(1, one(0.3), one(0.3), one(0.4)), 0, 1, 0), [
    1,
    [[60, [60, 40]], 40],
  ]);
  // the text shares a column with another one, which has it alone then
  assert.deepEqual(turn(layout(0, one(0.5), one(0.5, one(0.5), one(0.5))), 0, 1, 1), [
    0,
    [[50, [60, 40]], 50],
  ]);
  // the text is before the drawing: it stays there
  assert.deepEqual(turn(layout(1, one(0.3), one(0.3), one(0.4)), 1, 0, 0), [
    1,
    [[60, [40, 60]], 40],
  ]);
  // something is between them, or they are in another window
  assert.deepEqual(
    [
      turn(layout(0, one(0.3), one(0.3), one(0.4)), 0, 2, 1),
      turn(layout(0, one(0.5), one(0.5)), 1, 2, 1),
    ],
    [undefined, undefined],
  );

  const { w, page, at, text } = await start(t, { files: { "ldo.sp": LDO, "notes.txt": "one" } });
  await text();
  await w.show(at("notes.txt"), { viewColumn: 3 });
  const asked = [];
  const run = w.vscode.commands.executeCommand;
  w.vscode.commands.executeCommand = async (name, ...more) =>
    name === "vscode.getEditorLayout"
      ? below
      : name === "vscode.setEditorLayout"
        ? void asked.push(more[0])
        : run(name, ...more);
  page.tells("look", { look: { isBeside: true } });
  page.tells("text", { isTurned: true });
  await until(() => asked.length, "the other way");
  assert.deepEqual(
    [asked[0].orientation, asked[0].groups.length, w.groups.map(({ tabs }) => tabs.length)],
    [0, 3, [1, 1, 1]],
  );
});

test("the page hears which files of the netlist are not saved", async (t) => {
  const { w, page, at } = await start(t);
  const editor = await w.show(at("ldo.sp"), { viewColumn: 2 });
  w.write(editor, 1, "* more");
  assert.deepEqual((await page.gets("unsaved", ({ names }) => names.length > 0)).names, ["ldo.sp"]);
});

// The lists on the left, as VS Code opens and closes them. `side.is`: what is open there;
// `side.keys`: a command has taken the keyboard there
function sideOf(w) {
  const tree = w.views["circuit.hierarchy"];
  const side = { is: tree.visible ? "lists" : "", keys: 0 };
  const run = w.vscode.commands.executeCommand;
  const { reveal } = tree;
  side.show = (is) => {
    side.is = is;
    tree.show(is === "lists");
  };
  tree.reveal = async (row, how = {}) => {
    if (how.focus) side.keys++;
    side.show("lists");
    return reveal(row, how);
  };
  w.vscode.commands.executeCommand = async (name, ...more) => {
    if (name === "workbench.action.closeSidebar") return side.show("");
    if (name === "workbench.view.extension.circuit") {
      side.keys++;
      return side.show("lists");
    }
    return name === "_circuit.isSideBarOpen" ? side.is !== "" : run(name, ...more);
  };
  side.show("lists");
  return side;
}

test("in a small window the lists are closed while the agent is beside the drawing", async (t) => {
  const { w, page, at } = await start(t, {
    files: { "ldo.sp": LDO, "other.sp": "x1 a b inv\n.subckt inv a b\nr1 a b 1k\n.ends\n" },
  });
  const side = sideOf(w);
  const { makeRoom } = w.circuit;
  page.tells("width", { width: 1200 });
  await makeRoom(true);
  assert.equal(side.is, "lists");
  await makeRoom(false);
  page.tells("width", { width: 600 });
  await makeRoom(true);
  assert.equal(side.is, "");
  // another netlist does not bring them back there
  await w.circuit.open(at("other.sp"));
  assert.equal(side.is, "");
  // they come back with the agent gone, and the keyboard stays where it is
  await makeRoom(false);
  assert.deepEqual([side.is, side.keys], ["lists", 0]);
  // who has opened the files meanwhile keeps them; and who has opened the lists, too
  await makeRoom(true);
  side.show("files");
  await makeRoom(false);
  assert.equal(side.is, "files");
  side.show("lists");
  await makeRoom(true);
  side.show("lists");
  page.tells("width", { width: 400 });
  assert.equal(side.is, "lists");
});

test("the lists are closed for the agent also if the page tells only later how wide it is", async (t) => {
  const { w, page } = await start(t);
  const side = sideOf(w);
  await w.circuit.makeRoom(true);
  assert.equal(side.is, "lists");
  page.tells("width", { width: 600 });
  await until(() => side.is === "", "they are closed");
});

test("the page hears that the agent waits for an answer, also a page that begins later", async (t) => {
  const { w, page } = await start(t);
  w.circuit.setWaiting(1);
  assert.deepEqual(page.last("waiting"), { type: "waiting", count: 1 });
  page.tells("ready");
  assert.equal(page.all("waiting").length > 1 && page.last("waiting").count, 1);
  w.circuit.setWaiting(0);
  assert.equal(page.last("waiting").count, 0);
});

test("several devices and nets: the text marks all of them, and goes to the one that was picked last", async (t) => {
  const { w, page } = await start(t, { first: ["ldo.sp", "XLDO.XAMP"] });
  const words = (net, ...starts) => starts.map((one) => [lineOf(one), net]);
  page.tells("look", { look: { isText: true } });
  page.tells("text", { what: { parts: ["MP4", "MN1"], nets: ["tail"] } });
  const editor = await until(() => w.window.visibleTextEditors[0], "the text");
  const next = async (what, is) => {
    page.tells("text", { what });
    await until(is, "the next marks");
    return [editor.marks, editor.named, editor.shown.splice(0)];
  };
  await until(() => editor.named.length, "the marks");
  assert.deepEqual(
    [editor.marks, editor.named, editor.shown.splice(0)],
    [
      [lineOf("MN1 mirror"), lineOf("MP4")],
      words("tail", "MN0 tail", "MN1 mirror", "MN2 out"),
      [lineOf("MP4")],
    ],
  );
  // one more is picked. Its line is seen already, so the text stays where it is
  assert.deepEqual(
    await next({ parts: ["MP3", "MP4", "MN1"], nets: [] }, () => editor.marks.length === 3),
    [[lineOf("MN1 mirror"), lineOf("MP3"), lineOf("MP4")], [], []],
  );
  // a net alone: in the line of the cell, too, when it is a pin of it
  assert.deepEqual(await next({ net: "vbn" }, () => editor.named.length), [
    [],
    words("vbn", ".subckt error_amp", "MN0 tail"),
    [],
  ]);
  // a source has numbers that look like the ground
  page.tells("go", { path: "" });
  await until(() => page.last("level").level.path === "", "the top level");
  const [, ground] = await next({ net: "0" }, () => editor.named.length > 5);
  assert.deepEqual(
    ground,
    words("0", "VSUP", "VREF", "VPD", "VEN", "XLDO vin", "COUT", "XOSC", "XDIV", "CLOAD"),
  );
});

test("lines that are selected in the text: their devices are selected in the drawing", async (t) => {
  const { w, page, text, last } = await start(t);
  const editor = await text();
  const next = () => page.gets("select").then(({ what }) => what);
  await pause(200); // (the text was opened just now)
  w.select(editor, [lineOf("MN2 out"), lineOf("XPDB")]); // the cursor is at the end
  const { level, what } = await page.gets("level");
  assert.deepEqual(
    [level.path, what],
    ["XLDO.XAMP", { parts: ["XPDB", "MN2", "MP3", "MP4"], nets: [] }],
  );
  // two cursors
  w.select(editor, [lineOf("MPD2"), lineOf("MPD2")], [lineOf("MN1 mirror"), lineOf("MN1 mirror")]);
  assert.deepEqual(await next(), { parts: ["MPD2", "MN1"], nets: [] });
  // over the end of the cell: MN1 and MN2 of the other one are not meant
  w.select(editor, [lineOf("MN1 vbn"), lineOf("MN0 tail")]);
  assert.deepEqual([await next(), last()], [{ part: "MN0" }, "XLDO.XAMP"]);
  // the same with F9, for a netlist that is not open; and the line below is only touched
  const other = await start(t, { first: [] });
  const shown = await other.w.show(other.at("ldo.sp"));
  shown.selections = [new other.w.vscode.Selection(lineOf("R1 vout") - 1, 3, lineOf("CFF") - 1, 0)];
  await other.w.run("circuit.schematic", shown.document.uri);
  const first = await other.w.pages["circuit.schematic"].gets("level");
  assert.deepEqual([first.level.path, first.what], ["XLDO", { parts: ["R1", "R2"], nets: [] }]);
});

test("what a program does in the text: the person is still where they were, and what is selected stays", async (t) => {
  const { w, page, at, text, put } = await start(t, {
    files: { "ldo.sp": LDO, "old.sp": LDO },
    first: ["ldo.sp", "XLDO.XAMP"],
  });
  const { cursor } = w.circuit;
  const { Range, Uri } = w.vscode;
  const moves = () => page.all("select").length + page.all("level").length;
  const seen = moves();
  // it shows what is selected in the drawing
  const editor = await text();
  page.tells("text", { what: { parts: ["MN0", "MN1", "MN2"], nets: [] } });
  await until(() => editor.marks.length === 3, "the marks");
  assert.deepEqual(
    [page.panel.active, w.window.activeTextEditor, cursor.text, cursor.last],
    [true, undefined, undefined, undefined],
  );
  // it shows a difference: VS Code makes that the active editor
  const compare = (line) =>
    cursor.quietly(() =>
      w.run("vscode.diff", Uri.file(at("old.sp")), Uri.file(at("ldo.sp")), "Both", {
        viewColumn: 2,
        preserveFocus: true,
        selection: new Range(line, 0, line, 0),
      }),
    );
  await compare(lineOf("R1 vout"));
  assert.deepEqual(
    [page.panel.active, w.window.activeTextEditor.document.uri.fsPath, cursor.text],
    [false, at("ldo.sp"), undefined],
  );
  page.tells("keys", { has: true });
  await compare(lineOf("R2 vfb"));
  // (the keys of the drawing work only then)
  assert.deepEqual([page.panel.active, w.window.activeTextEditor], [true, undefined]);
  await cursor.quietly(() => w.window.tabGroups.close(w.groups[1].tabs.slice(1)));
  // it writes
  await pause(200);
  const edit = new w.vscode.WorkspaceEdit();
  edit.replace(editor.document.uri, new Range(0, 0, 0, 0), "* a line more\n");
  await cursor.quietly(() => w.workspace.applyEdit(edit));
  await pause(300);
  assert.deepEqual([moves(), cursor.text], [seen, undefined]);
  // and now the person goes there
  put(editor, "MN1 mirror");
  assert.deepEqual([cursor.text, (await page.gets("select")).what], [editor, { part: "MN1" }]);
  // the program writes there again, and the cursor goes along with the text
  const { line } = editor.selection.active;
  await cursor.quietly(() => w.workspace.applyEdit(edit));
  assert.deepEqual(
    [editor.selection.active.line, cursor.text, cursor.last],
    [line + 1, undefined, editor],
  );
  // it goes elsewhere in the text: that is not where the person is
  await w.circuit.showText({ file: at("ldo.sp"), line: 3 });
  assert.deepEqual(
    [editor.selection.active.line, cursor.text, cursor.last],
    [2, undefined, undefined],
  );
  await pause(300);
  assert.equal(moves(), seen + 1);
});

test("the netlist is written anew: what is selected stays, and the person who writes gets the new element", async (t) => {
  const { w, page, at, text, put } = await start(t, { first: ["ldo.sp", "XLDO.XAMP"] });
  const editor = await text();
  const seen = page.all("level").length;
  const moves = () => [page.all("select").length, page.all("level").length - seen];
  await pause(200); // (the page has moved the cursor)
  w.follow(30);
  await pause(50);
  // Virtuoso writes it, for example: with other sizes everywhere, so VS Code puts the cursor behind
  // the last of these lines
  const writes = async (more) => {
    const { line } = editor.selection.active;
    fs.writeFileSync(at("ldo.sp"), `* once more\n${LDO.replaceAll("u l=", `.${more}u l=`)}`);
    await w.circuit.read();
    await until(() => editor.selection.active.line !== line, "the new text");
    await pause(300);
  };
  await writes(5);
  assert.deepEqual(
    [
      moves(),
      page.last("level").what,
      editor.document.lineAt(editor.selection.active.line).text.split(" ")[0],
    ],
    [[0, 1], undefined, "R1"],
  );
  put(editor, "MN1 mirror"); // the same while the person is in the text
  assert.deepEqual(
    [(await page.gets("select")).what, w.circuit.cursor.text],
    [{ part: "MN1" }, editor],
  );
  await writes(7);
  assert.deepEqual(
    [moves(), page.last("level").what, w.circuit.cursor.text],
    [[1, 2], undefined, undefined],
  );
  // the person writes a device, and saves it
  const line = lineOf("MN2 out", editor.document.getText());
  w.write(editor, line, "MNEW out inn tail vss nch w=2u l=0.5u");
  await page.gets("select");
  await editor.document.save();
  await page.gets("level", ({ level }) => level.elements.some(({ name }) => name === "MNEW"));
  assert.deepEqual((await page.gets("select")).what, { part: "MNEW" });
});

test("the lists mark the level that is open, however quickly the person goes on", async (t) => {
  const { w, page } = await start(t);
  const { "circuit.hierarchy": tree, "circuit.cells": list } = w.views;
  // (the way to a deeper level takes VS Code longer)
  const { reveal } = tree;
  tree.reveal = async (row) => {
    await pause(row.path.includes(".") ? 150 : 5);
    await reveal(row);
  };
  for (const at of ["XLDO.XAMP", "XLDO"]) {
    page.tells("go", { path: at });
    await until(() => page.last("level").level.path === at, "the level");
  }
  await pause(400);
  assert.deepEqual([tree.shown.path, list.shown.cell], ["XLDO", "ldo"]);
});

test("a text with changes that are not saved: the cursor still finds its element", async (t) => {
  const { page, text, put } = await start(t);
  const editor = await text();
  const { document } = editor;
  await pause(200);
  document.text = `* a line more\n* and another\n${document.getText()}`;
  document.isDirty = true;
  put(editor, "XBIAS");
  const { level, what } = await page.gets("level");
  assert.deepEqual([level.path, what], ["XLDO", { part: "XBIAS" }]);
});

test("a text that VS Code does not open: the drawing goes along with the cursor after that, too", async (t) => {
  const { w, page, text, put, last } = await start(t);
  const editor = await text();
  const { workspace } = w;
  const { openTextDocument } = workspace;
  await pause(200); // (the page has moved the cursor)
  workspace.openTextDocument = async () => {
    throw new Error("File seems to be binary and cannot be opened as text");
  };
  page.tells("text", { what: { part: "XOSC" } });
  await until(() => w.boxes.some(({ text }) => /binary/.test(text)), "the message");
  workspace.openTextDocument = openTextDocument;
  await pause(200);
  put(editor, "MNB mid");
  await until(() => last() === "XOSC.XEN", "the cell of the cursor");
});

test("F9 in a text: the schematic of what the cursor is on", async (t) => {
  const { w, at, put } = await start(t, { first: [] });
  const editor = await w.show(at("ldo.sp"));
  // a netlist that is not open yet. The text was where the drawing is now: it goes below
  put(editor, "MP y a");
  await w.run("circuit.schematic", editor.document.uri);
  const page = w.pages["circuit.schematic"];
  const { level, what } = await page.gets("level");
  assert.deepEqual(
    [level.cell, what, w.groups.map(({ tabs }) => tabs.length), page.last("look").look.isText],
    ["inv", { part: "MP" }, [1, 1], true],
  );
  // on a block it goes into it, and from the word above a cell to that cell
  const below = w.window.visibleTextEditors[0];
  put(below, "XAMP");
  await w.run("circuit.schematic", below.document.uri);
  assert.equal(
    (await page.gets("level", (m) => m.level.cell === "error_amp")).level.path,
    "XLDO.XAMP",
  );
  const line = put(below, ".subckt latch");
  await w.run("circuit.schematic", below.document.uri, line);
  assert.equal(page.last("level").level.cell, "latch");
  // the net under the cursor
  put(below, "MNS d ck", "ck");
  await w.run("circuit.showNet");
  await until(() => page.last("select"), "the net is selected");
  assert.deepEqual(page.last("select").what, { net: "ck" });
  // a cell that is not in the netlist
  await w.workspace.openTextDocument(below.document.uri);
  below.document.text = `${LDO.replace(".end\n", "")}.subckt more a\nR1 a 0 1\n.ends\n`;
  below.document.isDirty = true;
  put(below, "R1 a");
  await w.run("circuit.schematic");
  assert.match(w.boxes.at(-1).text, /^The netlist has no cell more/);
  // and a device at the top level that is not saved yet
  below.document.text = LDO.replace("COUT ", "RNEW vout 0 1k\nCOUT ");
  put(below, "RNEW");
  await w.run("circuit.schematic");
  assert.match(w.boxes.at(-1).text, /^The netlist has no RNEW: .* not saved yet/);
});

test("a cell that is defined in another one is found from the text, too", async (t) => {
  const NESTED = `* a cell in a cell
.subckt outer a y vdd vss
x1 a y vdd vss inner
.subckt inner a y vdd vss
MP y a vdd vdd pch w=2u l=30n
MN y a vss vss nch w=1u l=30n
.ends
.ends
X9 a y vdd 0 outer
VDD vdd 0 1
VIN a 0 0
.model nch nmos
.model pch pmos
.end
`;
  const { w, page, text, put } = await start(t, {
    files: { "nested.sp": NESTED },
    first: ["nested.sp"],
  });
  const { document } = await text();
  const { lens, hover } = w.providers;
  assert.deepEqual(
    lens
      .provideCodeLenses(document)
      .filter(({ command }) => command.command === "circuit.whereUsed")
      .map(({ range, command }) => [range.start.line + 1, command.title]),
    [
      [2, "used once · 2 transistors"],
      [4, "used once · 2 transistors"],
    ],
  );
  put(await text(), "MN y");
  await w.run("circuit.schematic");
  assert.deepEqual(
    [page.last("level").level.path, page.last("level").what],
    ["X9.x1", { part: "MN" }],
  );
  for (const start of ["x1 a", ".subckt inner"]) {
    const line = put(await text(), start, "inner") - 1;
    assert.match(
      (
        await hover.provideHover(document, {
          line,
          character: document.lineAt(line).text.indexOf("inner") + 1,
        })
      ).contents.value,
      /inner: 2 transistors/,
    );
  }
  await w.run("circuit.whereUsed", "outer>inner", document.uri.fsPath, 4);
  assert.deepEqual(
    [page.last("level").level.path, page.last("level").what],
    ["X9", { part: "x1" }],
  );
});

test("a text that VS Code hands to no plugin, because it is too large, is shown at its line all the same", async (t) => {
  const { w, page, at, said } = await start(t);
  const uri = w.vscode.Uri.file(at("ldo.sp"));
  w.large.add(at("ldo.sp"));
  page.tells("text", { what: { part: "XOSC" } });
  const tab = await until(() => w.groups[1] && w.groups[1].activeTab, "the text");
  assert.deepEqual(
    [String(tab.input.uri), tab.line, w.window.visibleTextEditors.length, w.boxes, said()],
    [String(uri), lineOf("XOSC"), 0, [], []],
  );
  // where its cursor is nobody knows
  w.groups[0].isActive = !(w.groups[1].isActive = true);
  for (const given of [[uri], []]) {
    await w.run("circuit.schematic", ...given);
    assert.match(w.boxes.at(-1).text, /^This text is too large/);
  }
});

test("a level with more blocks than a list can have", async (t) => {
  const { w, page } = await start(t, {
    files: {
      "many.sp": `.subckt inv a y vdd vss\nm1 y a vss vss nch w=1u l=30n\n.ends\n${Array.from({ length: 100003 }, (_, k) => `x${k} n${k} n${k + 1} vdd 0 inv`).join("\n")}\nr1 n0 0 1k\n.end\n`,
    },
  });
  const { rows } = w.views["circuit.hierarchy"];
  const { level } = page.last("level");
  const all = await rows.getChildren();
  const items = all.map((one) => rows.getTreeItem(one));
  // (it is not drawn, so the page does not get what it cannot use)
  assert.deepEqual([level.count, level.blocks, level.elements], [100004, 100003, []]);
  assert.deepEqual(
    items.map(({ label, description }) => [label, description]),
    [
      ["x<0:99999>", "inv ×100000"],
      ["… 3 more blocks", undefined],
    ],
  );
  assert.deepEqual([rows.getParent(all[1]), items[1].command], [undefined, undefined]);
  page.tells("go", { path: "x100002" }); // (one that is not in the list can be opened all the same)
  await until(() => page.last("level").level.path === "x100002", "the block");
});

test("the text of a cell from the lists, and a netlist from the list of files", async (t) => {
  const { w, page, at } = await start(t);
  const { rows } = w.views["circuit.cells"];
  const cells = await rows.getChildren();
  await w.run(
    "circuit.cellText",
    cells.find(({ cell }) => cell === "latch"),
  );
  assert.deepEqual(
    [w.window.visibleTextEditors[0].marks, page.last("look").look.isText],
    [[lineOf(".subckt latch")], true],
  );
  await w.run("circuit.show", w.vscode.Uri.file(at("ldo.sp"))); // (it is open: all stays)
  assert.equal(page.all("level").length, 1);
  page.tells("noText");
  await until(() => !w.window.visibleTextEditors.length, "the end of the text");
  fs.writeFileSync(at("other.sp"), LDO);
  w.answers.push([/^Open a Netlist$/, [w.vscode.Uri.file(at("other.sp"))]]);
  await w.run("circuit.openNetlist");
  assert.deepEqual(
    [w.circuit.state().deck, w.circuitContext.globalState.values.recent],
    [at("other.sp"), [at("other.sp"), at("ldo.sp")]],
  );
});

test("while the person types in the page of another plugin, the keyboard stays there, and the list on the left stays closed", async (t) => {
  const { w, page, at } = await start(t);
  const list = w.views["circuit.hierarchy"];
  w.circuit.leaveKeys(Infinity);
  t.after(() => w.circuit.leaveKeys(0));
  const reveals = page.reveals;
  Object.assign(list, { visible: false, shown: undefined }); // (the person has closed it)
  await w.circuit.open(at("ldo.sp"), "XOSC");
  assert.deepEqual(
    [
      page.last("level").level.path,
      page.reveals - reveals,
      w.done.filter((name) => name === "workbench.view.extension.circuit").length,
      list.shown,
    ],
    ["XOSC", 2, 1, undefined],
  ); // (it is shown, but without the keyboard)
});

test("above each cell in the text, and over its name", async (t) => {
  const { w, text, put } = await start(t);
  const { document } = await text();
  const { lens, hover } = w.providers;
  const above = lens
    .provideCodeLenses(document)
    .filter(({ range }) => document.lineAt(range.start.line).text.startsWith(".subckt inv"))
    .map(({ command }) => [command.title.replace(/\$\(.*?\) /, ""), command.command]);
  assert.deepEqual(above, [
    ["Show schematic", "circuit.schematic"],
    ["used 13 times · 2 transistors", "circuit.whereUsed"],
  ]);
  const over = async (from, word) => {
    const line = put(await text(), from, word) - 1;
    const tip = await hover.provideHover(document, {
      line,
      character: document.lineAt(line).text.indexOf(word) + 1,
    });
    return tip && tip.contents.value;
  };
  assert.match(
    await over("XOSC", "ring_osc"),
    /^ring_osc: 14 transistors {2}\[Show schematic\]\(command:circuit\.schematic\?/,
  ); // (its picture needs a file of the build)
  assert.match(await over(".subckt latch", "latch"), /^latch: 8 transistors/);
  assert.equal(await over("XOSC", "clk"), undefined); // (a net)
});

test("where a cell is used: the only place is opened, and of several the person chooses", async (t) => {
  const { w, at, page } = await start(t);
  await w.run("circuit.whereUsed", "ring_osc", at("ldo.sp"), lineOf(".subckt ring_osc"));
  assert.deepEqual(
    [page.last("level").level.path, page.last("level").what],
    ["", { part: "XOSC" }],
  );
  w.answers.push([/^Where latch is used$/, ({ rows }) => rows[1]]);
  await w.run("circuit.whereUsed", "latch", at("ldo.sp"), lineOf(".subckt latch"));
  assert.deepEqual(
    [page.last("level").level.path, page.last("level").what],
    ["XDIV", { part: "XS" }],
  );
});

// ------------------------------------------------------------------- the netlist changes

test("the netlist is saved: it is read again, and the place stays", async (t) => {
  const { w, page, edit } = await start(t);
  const at = async (version) => (await page.gets("level", (m) => m.version === version)).level.path;
  await w.circuit.show("XOSC.XEN", { part: "MNB" });
  await edit("ldo.sp", ["MNB mid b vss vss nch w=2u", "MNB mid b vss vss nch w=3u"]);
  const again = await page.gets("level", ({ version }) => version === 2);
  assert.deepEqual(
    [
      again.level.path,
      again.level.elements.find(({ name }) => name === "MNB").params.w,
      again.what,
    ],
    ["XOSC.XEN", 3e-6, undefined],
  );
  // the instance has another name, or is gone: the same cell. And it is there again
  await edit("ldo.sp", ["XEN en s5 s1 vdd vss nand2", "XNEW en s5 s1 vdd vss nand2"]);
  assert.equal(await at(3), "XOSC.XNEW");
  await edit("ldo.sp", ["XNEW en s5 s1 vdd vss nand2\n", ""]);
  assert.equal(await at(4), "(nand2)");
  await edit("ldo.sp", ["XI2 s1", "XEN en s5 s1 vdd vss nand2\nXI2 s1"]);
  assert.equal(await at(5), "XOSC.XEN");
  // the cell is gone, too: the level above, until it is back
  await edit(
    "ldo.sp",
    [".subckt nand2", ".subckt nand3"],
    ["s1 vdd vss nand2", "s1 vdd vss nand4"],
  );
  assert.equal(await at(6), "XOSC");
  await edit(
    "ldo.sp",
    [".subckt nand3", ".subckt nand2"],
    ["s1 vdd vss nand4", "s1 vdd vss nand2"],
  );
  assert.equal(await at(7), "XOSC.XEN");
});

test("a change that was read when it was saved is not read once more when the disk tells of it", async (t) => {
  const seen = new Map();
  const { watchFile, unwatchFile } = fs;
  t.after(() => Object.assign(fs, { watchFile, unwatchFile }));
  Object.assign(fs, {
    watchFile: (file, _, act) => seen.set(file, act),
    unwatchFile: (file) => seen.delete(file),
  });
  const { w, at, edit } = await start(t, {
    files: {
      "top.sp": ".include 'inv.sp'\nx1 a b vdd 0 inv\n.end\n",
      "inv.sp": ".subckt inv a y vdd vss\nm1 y a vss vss nch w=1u l=30n\n.ends\n",
    },
  });
  const version = () => w.circuit.state().version;
  const tell = (name) => seen.get(at(name))(fs.statSync(at(name)));
  assert.equal(version(), 1);
  await edit("inv.sp", ["w=1u", "w=2u"]);
  await until(() => version() === 2, "the change");
  tell("inv.sp");
  await pause(1300);
  assert.equal(version(), 2);
  // the disk tells of it while it is still read
  const { size } = fs.statSync(at("top.sp"));
  await edit("top.sp", ["x1 a b", "x1 b a"]);
  tell("top.sp");
  await until(() => version() === 3, "the next change");
  await pause(1300);
  assert.deepEqual([version(), fs.statSync(at("top.sp")).size], [3, size]);
  // somebody else changes it
  fs.writeFileSync(at("inv.sp"), fs.readFileSync(at("inv.sp"), "utf8").replace("w=2u", "w=3u"));
  tell("inv.sp");
  await until(() => version() === 4, "what somebody else has changed");
});

test("the netlist cannot be read again: what is shown stays, and it is said why", async (t) => {
  const { w, page, edit, said, at } = await start(t);
  await edit("ldo.sp", [LDO, "simulator lang=spectre\n"]);
  await until(() => said().length, "the answer");
  assert.deepEqual(
    [said(), w.boxes.map(({ text }) => text), page.all("level").length, w.circuit.state().version],
    [
      ["ldo.sp was not read again"],
      [
        "ldo.sp was not read again: it is a Spectre netlist. This program reads HSPICE, SPICE and CDL. From Virtuoso: the button “HSPICE Netlist” in the toolbar of a schematic (menu Circuit, “Connect to Virtuoso”), File → Export → CDL in its main window, or the simulator hspiceD in ADE.",
      ],
      1,
      1,
    ],
  );
  assert.equal(await w.circuit.read(), "it is a Spectre netlist"); // (what the agent hears)
  fs.writeFileSync(at("ldo.sp"), LDO);
  assert.equal(await w.circuit.read(), undefined);
  // another one that cannot be opened leaves the netlist open
  fs.writeFileSync(at("x.v"), "module x(a);\nendmodule\n");
  await w.circuit.open(at("x.v"));
  assert.deepEqual([w.circuit.state().deck, said().at(-1)], [at("ldo.sp"), "x.v was not opened"]);
});

test("the program that reads the netlist stops: the person can have it read again", async (t) => {
  const { w, page } = await start(t);
  const { Engine } = require("../client");
  w.answers.push([/^The program that reads the netlist stopped/, "Read It Again"]);
  const asked = Engine.prototype.ask;
  let own; // (the test finds the program through a question to it)
  Engine.prototype.ask = function (...question) {
    own = this;
    return asked.apply(this, question);
  };
  await w.circuit.ask("files");
  own.program.process.kill();
  assert.equal((await page.gets("level", ({ version }) => version === 2)).level.path, "");
});

test("the window is closed while a netlist is read: the program that reads it stops, too", async (t) => {
  const { w, at } = await start(t, { first: [] });
  const { Engine } = require("../client");
  const asked = Engine.prototype.ask;
  let own;
  Engine.prototype.ask = function (...question) {
    own = this;
    return asked.apply(this, question);
  };
  const opening = w.circuit.open(at("ldo.sp"));
  w.close();
  assert.equal(own.program.process.killed, true);
  await opening; // (nobody hears of it)
  assert.deepEqual(w.boxes, []);
});

test("a file with the cells that are missing is read with the netlist from then on", async (t) => {
  const [cells, bench] = [
    `${LDO.split("* -").slice(0, 3).join("* -")}\n.subckt pair a b\nX1 a b core\nX2 b a core\n.ends\n`,
    "* a bench\nX1 a b vdd 0 div2\nX2 a c other\nX3 c a other\nX4 a c pair\nV1 vdd 0 1\n.op\n.end\n",
  ];
  const { w, page, at } = await start(t, {
    files: {
      "bench.sp": bench,
      "cells.cdl": cells,
      "nothing.cdl": ".subckt x a\nR1 a 0 1\n.ends\n",
    },
  });
  w.answers.push([/^Choose the File/, () => [w.vscode.Uri.file(at("cells.cdl"))]]);
  page.tells("addFile");
  await until(() => w.boxes.some(({ text }) => /are in cells\.cdl/.test(text)), "the answer");
  assert.deepEqual(
    [
      w.boxes.at(-1).text,
      page.last("level").extra.length,
      page.last("level").level.elements[0].cell,
    ],
    ["2 of 3 missing cells are in cells.cdl. Still missing: core, other", 1, "div2"],
  ); // (`core` was not known to be missing before)
  // one that has nothing of it is not kept
  w.answers.push([/^Choose the File/, () => [w.vscode.Uri.file(at("nothing.cdl"))]]);
  await w.run("circuit.addFile");
  assert.match(w.boxes.at(-1).text, /^nothing\.cdl has nothing that this netlist lacks/);
  assert.deepEqual(w.circuitContext.globalState.values.more, {
    [at("bench.sp")]: [at("cells.cdl")],
  });
  page.tells("leaveFile", { path: at("cells.cdl") });
  await until(() => page.last("level").extra.length === 0, "the netlist without it");
});

test("compared with another version, and with what is not one", async (t) => {
  const { w, page, at, said } = await start(t, {
    files: {
      "ldo.sp": LDO,
      "old.sp": LDO.replace("R2 vfb vss 120k", "R2 vfb vss 100k").replace("CFF vout vfb 2p\n", ""),
      "x.v": "module x(a);\nendmodule\n",
    },
  });
  await w.run("circuit.compareWith", w.vscode.Uri.file(at("old.sp")));
  const { changes, isNew } = await page.gets("changes", (m) => m.changes);
  assert.deepEqual(
    [
      changes.name,
      isNew,
      changes.cells.map(({ rows }) => rows.map(({ element, is }) => `${element} ${is}`)),
      w.contexts["circuit.isCompared"],
    ],
    ["old.sp", true, [["R2 changed", "CFF new"]], true],
  );
  await w.run("circuit.compareWith", w.vscode.Uri.file(at("ldo.sp")));
  await w.run("circuit.compareWith", w.vscode.Uri.file(at("x.v")));
  assert.deepEqual(
    w.boxes.map(({ text }) => text.slice(0, 75)),
    [
      "ldo.sp was not compared with ldo.sp: it is the netlist that is open",
      "ldo.sp was not compared with x.v: it is Verilog. This program reads HSPICE,",
    ],
  );
  assert.deepEqual(said().slice(0, 1), ["Comparing with old.sp …"]);
  // it is read again: the comparison goes along
  await w.circuit.read();
  assert.deepEqual(
    [page.last("level").changes.version, page.all("changes").filter((one) => one.isNew).length],
    [2, 1],
  ); // (it comes with the level, and the tab stays as it is)
  await w.run("circuit.noCompare");
  assert.deepEqual(
    [page.last("changes").changes, w.contexts["circuit.isCompared"]],
    [undefined, false],
  );
});

// ------------------------------------------------------------------- what somebody proposes

const WIDER = ["MPASS vout gate vin vin pch w=50u", "MPASS vout gate vin vin pch w=60u"];
const changed = (text, ...all) => all.reduce((one, [from, to]) => one.replace(from, to), text);

test("what was written just before a proposal is read first, also when no date tells of it", async (t) => {
  const { w, at } = await start(t, { files: { "ldo.sp": LDO, "old.sp": LDO } });
  const file = at("ldo.sp");
  const date = new Date();
  const write = (text) => {
    fs.writeFileSync(file, text);
    fs.utimesSync(file, date, date);
  };
  // the words of a proposal, and how often the netlist was read for it
  const propose = async () => {
    const { version } = w.circuit.state();
    const text = changed(fs.readFileSync(file, "utf8"), WIDER);
    const { words } = await w.circuit.propose({ id: "p", texts: () => ({ [file]: text }) });
    await w.circuit.endProposal("p");
    return [words, w.circuit.state().version - version];
  };
  const own = ["ldo: MPASS W 50 → 60 µm"]; // (and nothing of what others have written)
  write(LDO);
  await w.circuit.read();
  assert.deepEqual(await propose(), [own, 0]);
  const other = changed(LDO, ["R2 vfb vss 120k", "R2 vfb vss 100k"]);
  write(other); // (the same size)
  assert.deepEqual(await propose(), [own, 1]);
  assert.deepEqual(await propose(), [own, 0]);
  // the version that it is compared with counts, too
  await w.circuit.compare(at("old.sp"));
  assert.deepEqual(await propose(), [own, 0]);
  fs.writeFileSync(at("old.sp"), other);
  assert.deepEqual(await propose(), [own, 1]);
  // it is back after nobody could read it: with the text of the one that is still open
  write("\x00\x01\x02\x03".repeat(100));
  assert.match(await w.circuit.read(), /it is not a text/);
  write(other);
  assert.deepEqual(await propose(), [own, 1]);
});

test("a change that is proposed is drawn in place of the netlist until it is decided", async (t) => {
  const { w, page, at } = await start(t);
  const told = [];
  const by = {
    id: "p1",
    texts: () => ({ [at("ldo.sp")]: changed(LDO, WIDER) }),
    decide: (is) => told.push(is),
    showText: (file, line) => told.push([path.basename(file), line]),
    hideText: () => told.push("hidden"),
  };
  assert.deepEqual(await w.circuit.propose(by), { words: ["ldo: MPASS W 50 → 60 µm"] });
  const { level, draft, what, inView, changes, checks } = await page.gets("level", (m) => m.draft);
  assert.deepEqual(
    [
      changes.cells.map(({ cell, rows }) => [cell, ...rows.map(({ element }) => element)]),
      checks.errors,
    ],
    [[["ldo", "MPASS"]], 0],
  );
  assert.deepEqual(
    [level.path, draft, level.elements.find(({ name }) => name === "MPASS").params.w],
    [
      "XLDO",
      {
        id: "p1",
        isNew: undefined,
        isDone: undefined,
        isSaved: undefined,
        past: undefined,
        reason: undefined,
      },
      6e-5,
    ],
  );
  // (it is shown, and the page keeps what the person has selected)
  assert.deepEqual([inView, what], [{ part: "MPASS" }, undefined]);
  assert.equal(w.circuit.state().level.path, ""); // (the netlist itself, for all others)
  page.tells("text", { what: { part: "MPASS" } });
  await until(() => told.length, "the text");
  page.tells("decide", { id: "p1", is: true });
  assert.deepEqual(told, [["ldo.sp", lineOf("MPASS")], true]);
  // it is wanted: the drawing stays until the netlist has it
  await w.circuit.endProposal("p1", true);
  assert.deepEqual(page.last("draft").draft.isDone, true);
  fs.writeFileSync(at("ldo.sp"), changed(LDO, WIDER));
  await w.circuit.read();
  const now = page.last("level");
  assert.deepEqual([now.draft, now.level.path, now.version], [undefined, "XLDO", 2]);
});

test("a proposal that only changes a parameter is drawn with it, at the level that is open", async (t) => {
  const { w, page, at } = await start(t);
  const by = {
    id: "p1",
    texts: () => ({ [at("ldo.sp")]: changed(LDO, ["vref=0.6", "vref=0.7"]) }),
    decide() {},
    showText() {},
    hideText() {},
  };
  assert.deepEqual(await w.circuit.propose(by), { words: ["parameter vref 0.6 → 0.7"] });
  const { level, draft, changes } = page.last("level");
  assert.deepEqual(
    [level.path, draft.id, changes.cells, changes.params],
    ["", "p1", [], [["vref", "0.6", "0.7"]]],
  );
  // (what is calculated with it is that)
  assert.match(JSON.stringify(level.elements.find(({ name }) => name === "VREF")), /0\.7/);
  await w.circuit.endProposal("p1");
  assert.equal(page.last("level").draft, undefined);
});

test("a proposal that is not wanted, that changes nothing, or that cannot be drawn", async (t) => {
  const { w, page, at } = await start(t);
  const by = (id, texts) => ({ id, texts: () => texts, decide() {}, showText() {}, hideText() {} });
  await w.circuit.propose(by("p1", { [at("ldo.sp")]: changed(LDO, WIDER) }));
  await w.circuit.endProposal("other");
  assert.equal(page.last("level").draft.id, "p1");
  await w.circuit.endProposal("p1");
  // (where it was seen)
  assert.deepEqual([page.last("level").draft, page.last("level").level.path], [undefined, "XLDO"]);
  const others = [
    ["p2", { [at("ldo.sp")]: `* another first line\n${LDO}` }],
    ["p3", {}],
    ["p4", { [at("notes.txt")]: "x" }],
  ];
  const why = [];
  for (const one of others) why.push((await w.circuit.propose(by(...one))).why);
  assert.deepEqual(
    [why, page.last("level").draft],
    [
      [
        "the circuit is the same",
        "it does not fit the text",
        "it is not in the netlist that is open",
      ],
      undefined,
    ],
  );
  // the netlist is read again while it is drawn: it is drawn again on that, and it is over when the
  // netlist has it
  await w.circuit.propose(by("p5", { [at("ldo.sp")]: changed(LDO, WIDER) }));
  fs.writeFileSync(at("ldo.sp"), changed(LDO, ["CLOAD clk_div 0 50f", "CLOAD clk_div 0 60f"]));
  await w.circuit.read();
  assert.equal(page.last("level").draft.id, "p5");
  fs.writeFileSync(at("ldo.sp"), changed(LDO, WIDER));
  await w.circuit.read();
  assert.equal(page.last("level").draft, undefined);
});

test("others ask what is open, and propose a change, in the moment when another netlist is opened", async (t) => {
  const OTHER = "* two\nR1 in out 1k\nR2 out 0 1k\nC1 out 0 1p\nV1 in 0 1\n.op\n.end\n";
  const { w, page, at } = await start(t, { files: { "ldo.sp": LDO, "two.sp": OTHER } });
  page.tells("picked", { at: "", parts: ["COUT"], nets: [] });
  await until(() => w.circuit.state().selected.parts.length, "the selection");
  const by = {
    id: "n1",
    texts: () => ({ [at("two.sp")]: OTHER.replace("R2 out 0 1k", "R2 out 0 3k") }),
    decide() {},
    showText() {},
    hideText() {},
  };
  const [now, why] = await whileItOpens(
    w,
    () => w.circuit.open(at("two.sp")),
    async () => [w.circuit.state(), await w.circuit.propose(by)],
  );
  assert.deepEqual(
    [now.deck, now.level.path, names(now.level.elements), now.selected.parts],
    [at("two.sp"), "", ["R1", "R2", "C1", "V1"], []],
  );
  // what is proposed stays in front, and the netlist is there when that is over
  const { changes, draft } = page.last("level");
  assert.deepEqual(
    [
      why.words,
      changes.cells[0].rows.map(({ element }) => element),
      draft.id,
      w.circuit.state().level.elements[1].params.r,
    ],
    [["the top level: R2 R 1 → 3 kΩ"], ["R2"], "n1", 1000],
  );
  await w.circuit.endProposal("n1");
  assert.deepEqual(
    [
      page.last("level").deck,
      page.last("level").draft,
      page.last("level").level.elements[1].params.r,
    ],
    ["two.sp", undefined, 1000],
  );
});

test("a new netlist that is proposed is drawn, and opened when it is there", async (t) => {
  const { w, page, at } = await start(t);
  const text = "* a filter\nR1 in out 1k\nC1 out 0 1p\nV1 in 0 1\n.op\n.end\n";
  const by = {
    id: "n1",
    texts: () => ({ [at("rc.sp")]: text }),
    decide() {},
    showText() {},
    hideText() {},
  };
  await w.circuit.propose(by);
  const { level, from, draft } = page.last("level");
  assert.deepEqual(
    [names(level.elements), from, draft.isNew],
    [["R1", "C1", "V1"], "ldo.sp", true],
  );
  fs.writeFileSync(at("rc.sp"), text);
  await w.circuit.openDraft(false); // (the agent is still at work)
  assert.deepEqual(
    [page.last("draft").draft.isSaved, w.circuit.state().deck],
    [true, at("ldo.sp")],
  );
  await w.circuit.openDraft(true);
  assert.deepEqual([w.circuit.state().deck, page.last("from").from], [at("rc.sp"), "ldo.sp"]);
  page.tells("goBack");
  await until(() => w.circuit.state().deck === at("ldo.sp"), "the netlist that was open before");
  // and one that is not wanted
  await w.circuit.propose({ ...by, id: "n2", texts: () => ({ [at("rc2.sp")]: text }) });
  page.tells("goBack");
  await page.gets(
    "level",
    (m) =>
      m.deck === "ldo.sp" &&
      !m.draft &&
      m.level.path === "" &&
      page.says.indexOf(m) > page.says.findLastIndex((one) => one.draft && one.draft.id === "n2"),
  );
});

test("a new netlist that nobody was asked about is opened when whoever has written it is done", async (t) => {
  const FILTER = "* a filter\nR1 in out 1k\nC1 out 0 1p\nV1 in 0 1\n.op\n.end\n";
  const BENCH = "* a testbench\n.include 'ldo.sp'\nrload vcore 0 1k\n.end\n";
  const SCRIPT = `import os\nNETLIST = """\n${FILTER}"""\n`;
  const { w, page, at } = await start(t);
  const { circuit } = w;
  const seen = page.all("level").length;
  const now = () => path.basename(circuit.state().deck);
  const written = (all) => {
    for (const [name, text] of Object.entries(all)) fs.writeFileSync(at(name), text);
    return circuit.openNew([...Object.keys(all), "gone.sp"].map(at));
  };
  // a testbench for the one that is open, and a script that has a netlist in it
  await written({ "tb.sp": BENCH, "sizes.py": SCRIPT });
  assert.deepEqual([now(), page.all("level").length], ["ldo.sp", seen]);
  assert.match(
    (
      await circuit.propose({
        id: "n1",
        texts: () => ({ [at("more.py")]: SCRIPT }),
        decide() {},
        showText() {},
        hideText() {},
      })
    ).why,
    /not in the netlist/,
  );
  // the last one that is a circuit of its own, with the way back
  await written({ "rc.sp": FILTER, "rc2.sp": FILTER.replace("1k", "2k"), "tb.sp": BENCH });
  assert.deepEqual(
    [
      now(),
      page.last("from").from,
      page.last("level").level.elements[0].params.r,
      page.all("level").length,
    ],
    ["rc2.sp", "ldo.sp", 2000, seen + 1],
  );
  await circuit.openNew([at("rc.sp"), at("rc2.sp")]); // (it is open)
  assert.deepEqual([now(), page.all("level").length], ["rc2.sp", seen + 1]);
  page.tells("goBack");
  await until(() => now() === "ldo.sp", "the netlist that was open before");
  // one that has the others in it, in whatever order they were written
  await written({
    "top.sp": "* top\n.include 'amp.sp'\nx1 a b 0 amp\nr1 b 0 1k\n.end\n",
    "amp.sp": "* amp\n.subckt amp in out vss\nm1 out in vss vss nch w=1u l=0.1u\n.ends\n",
  });
  assert.equal(now(), "top.sp");
  await circuit.open(at("ldo.sp"));
  // the person opens another one just then
  await Promise.all([circuit.openNew([at("rc2.sp")]), circuit.open(at("rc.sp"))]);
  assert.equal(now(), "rc.sp");
});

test("a new netlist is opened where none was open", async (t) => {
  const { w, page, at } = await start(t, {
    first: [],
    files: {
      "amp.sp": "* amp\n.subckt amp in out vss\nm1 out in vss vss nch w=1u l=0.1u\n.ends\n",
    },
  });
  await w.circuit.openNew([at("amp.sp")]);
  assert.deepEqual(
    [path.basename(w.circuit.state().deck), page.last("level").from, page.all("from")],
    ["amp.sp", undefined, []],
  );
});

test("a testbench for the netlist that is open is only drawn while it is asked for", async (t) => {
  const { w, page, at } = await start(t);
  const { circuit } = w;
  const own = LDO.slice(LDO.search(/^\.subckt ldo /im));
  const version = own.slice(0, own.search(/^\.ends/im) + 5);
  fs.mkdirSync(at("verify"));
  await circuit.ask("write", at("verify/ldo.sp"), "XLDO");
  page.tells("go", { path: "XLDO" });
  await page.gets("level", ({ level }) => level.path === "XLDO");
  const bench = (first) =>
    `* a testbench\n${first}\nvin vin 0 1.8\nxdut vin vout vref pd 0 ldo\n.tran 1n 1u\n.end\n`;
  const written = async (name, text) => {
    // what is drawn meanwhile, and what is open when it is there
    await circuit.propose({
      id: name,
      texts: () => ({ [at(name)]: text }),
      decide() {},
      showText() {},
      hideText() {},
    });
    const { deck, draft } = page.last("level");
    fs.writeFileSync(at(name), text);
    await circuit.openDraft(false);
    const now = page.last("level");
    const { deck: file, level } = circuit.state();
    return [deck, draft.isNew, now.draft && now.draft.isNew, path.basename(file), level.path];
  };
  assert.deepEqual(await written("verify/tb_ldo.sp", bench(".include 'ldo.sp'")), [
    "tb_ldo.sp",
    true,
    undefined,
    "ldo.sp",
    "XLDO",
  ]);
  assert.deepEqual(await written("verify/whole.sp", "* all of it\n.include '../ldo.sp'\n.end\n"), [
    "whole.sp",
    true,
    undefined,
    "ldo.sp",
    "XLDO",
  ]);
  await circuit.openDraft(true); // (the turn of the agent has ended)
  assert.equal(circuit.state().deck, at("ldo.sp"));
  // the cell is still to come, or it is in a cell of the testbench
  assert.deepEqual(await written("verify/early.sp", bench(".include 'later.sp'")), [
    "early.sp",
    true,
    undefined,
    "ldo.sp",
    "XLDO",
  ]);
  assert.deepEqual(
    await written(
      "verify/in_cell.sp",
      "* tb\n.include 'ldo.sp'\n.subckt loop in out\nr1 out fb 1k\nxi in out fb pd 0 ldo\n.ends\nvin vin 0 1.8\nx1 vin vout loop\n.tran 1n 1u\n.end\n",
    ),
    ["in_cell.sp", true, undefined, "ldo.sp", "XLDO"],
  );
  // one with the cell in its own text is another version of the circuit: it is opened
  assert.deepEqual(await written("other.sp", bench(`.include 'verify/ldo.sp'\n${version}`)), [
    "other.sp",
    true,
    true,
    "ldo.sp",
    "XLDO",
  ]);
  await circuit.openDraft(true);
  assert.equal(circuit.state().deck, at("other.sp"));
});

test("a new circuit that is built from the library of the netlist that is open is no testbench for that", async (t) => {
  const LIBRARY =
    ".subckt inv a y vdd vss\nmp y a vdd vdd pch w=2u l=0.1u\nmn y a vss vss nch w=1u l=0.1u\n.ends\n.model nch nmos\n.model pch pmos\n";
  const { w, at } = await start(t, {
    files: {
      "chip.sp": "* chip\n.include 'cells.inc'\nx1 a b vdd 0 inv\nv1 vdd 0 1\n.end\n",
      "cells.inc": LIBRARY,
    },
  });
  const RING = "x1 out n1 vdd 0 inv\nx2 n1 n2 vdd 0 inv\nx3 n2 out vdd 0 inv\n";
  const CELL = `.subckt ring out vdd\n${RING}.ends\nxr out vdd ring\n`;
  const opened = async (name, body) => {
    // what is open when it is there
    const text = `* ${name}\n.include 'cells.inc'\n${body}v1 vdd 0 1\n.end\n`;
    await w.circuit.open(at("chip.sp"));
    await w.circuit.propose({
      id: name,
      texts: () => ({ [at(name)]: text }),
      decide() {},
      showText() {},
      hideText() {},
    });
    fs.writeFileSync(at(name), text);
    await w.circuit.openDraft(true);
    return path.basename(w.circuit.state().deck);
  };
  assert.deepEqual(
    [
      await opened("ring.sp", CELL),
      await opened("flat.sp", RING),
      await opened("beside.sp", `${CELL}xb out buffered vdd 0 inv\n`),
    ],
    ["ring.sp", "flat.sp", "beside.sp"],
  );
  assert.equal(
    await opened(
      "tb_inv.sp",
      "vin in 0 pulse 0 1 0 1n 1n 5n 10n\nxdut in out vdd 0 inv\nc1 out 0 1f\n",
    ),
    "chip.sp",
  ); // (and this is one)
});

// The lists and the page show what is proposed: so the text that is asked for there is the one that
// has it
test("the text of a new netlist that is proposed, from the list and from the page", async (t) => {
  const { w, at } = await start(t, { first: [] });
  const told = [];
  const by = (id) => ({
    id,
    texts: () => ({ [at("rc.sp")]: text }),
    decide() {},
    showText: (file, line) => told.push([path.basename(file), line]),
    hideText() {},
  });
  const text =
    "* a filter\n.subckt low in out\nR1 in out 1k\nC1 out 0 1p\n.ends\nXLDO in out low\nV1 in 0 1\n.op\n.end\n";
  const both = async () => {
    const [block] = await w.views["circuit.hierarchy"].rows.getChildren();
    await w.run("circuit.cellText", block);
    w.pages["circuit.schematic"].tells("text", {});
    await until(() => told.length === 2, "both texts");
    assert.deepEqual(
      [block.path, told.splice(0), w.window.visibleTextEditors],
      [
        "XLDO",
        [
          ["rc.sp", 2],
          ["rc.sp", 1],
        ],
        [],
      ],
    );
  };
  await w.circuit.propose(by("n1")); // (nothing is open)
  await both();
  await w.circuit.endProposal("n1");
  await w.circuit.open(at("ldo.sp")); // (it has a block of the same name)
  await w.circuit.propose(by("n2"));
  await both();
});

test("the text of a change that is proposed: of a new cell, and of a file that stays as it is", async (t) => {
  const top = '* two files\n.include "cells.inc"\nX1 in out low\nV1 in 0 1\n.end\n';
  const cells = "* cells\n.subckt low in out\nR1 in out 1k\nC1 out 0 1p\n.ends\n";
  const more = top.replace(
    "V1",
    ".subckt high in out\nR1 out 0 1k\nC1 in out 1p\n.ends\nX2 out end high\nV1",
  );
  const { w, page, at } = await start(t, { files: { "top.sp": top, "cells.inc": cells } });
  const told = [];
  await w.circuit.propose({
    id: "p1",
    texts: () => ({ [at("top.sp")]: more }),
    decide() {},
    showText: (file, line) => told.push([path.basename(file), line]),
    hideText() {},
  });
  const { rows } = w.views["circuit.cells"];
  const [high, low] = await rows.getChildren();
  const seen = () =>
    w.window.visibleTextEditors.map(({ document, selection }) => [
      path.basename(document.uri.fsPath),
      selection.active.line + 1,
    ]);
  await w.run("circuit.cellText", high);
  assert.deepEqual([high.cell, told.splice(0), seen()], ["high", [["top.sp", 4]], []]);
  await w.run("circuit.cellText", low);
  assert.deepEqual([low.cell, told, seen()], ["low", [], [["cells.inc", 2]]]);
  // the same from the page
  await w.run("circuit.go", "X1");
  page.tells("text", { what: { part: "C1" } });
  await until(() => seen()[0][1] === 4, "the line of C1");
  await w.run("circuit.go", "X2");
  page.tells("text", { what: { part: "C1" } });
  await until(() => told.length, "the text that is proposed");
  assert.deepEqual(told, [["top.sp", 6]]);
});

// ------------------------------------------------------------------- the values of a simulation

test("the listing beside the netlist, another one, and none", async (t) => {
  const { w, opened, page, at, said } = await start(t, {
    files: {
      "ldo.sp": LDO,
      "ldo.lis": LISTING,
      "again.lis": LISTING,
      "other.lis": "hspice\nno operating point here\n",
    },
  });
  assert.deepEqual(
    [
      opened.result.name,
      opened.result.isOld,
      w.contexts["circuit.hasPoint"],
      opened.level.volts.vref,
    ],
    ["ldo.lis", false, true, 0.6],
  );
  page.tells("noListing");
  await page.gets("level", ({ result }) => !result);
  assert.equal(w.contexts["circuit.hasPoint"], false);
  page.tells("showListing");
  await page.gets("level", ({ result }) => result);
  w.answers.push([/^Choose the Listing/, [w.vscode.Uri.file(at("again.lis"))]]);
  await w.run("circuit.listing");
  assert.deepEqual(
    [page.last("level").result.name, said().at(-1)],
    ["again.lis", "The operating point of again.lis is shown: 25 °C"],
  );
  page.tells("point", { number: 0 });
  await page.gets(
    "level",
    ({ result }) => result.name === "again.lis" && result.id > page.all("level").at(-2).result.id,
  );
  // one without a point: what is shown stays
  w.answers.push([/^Choose the Listing/, [w.vscode.Uri.file(at("other.lis"))]]);
  await w.run("circuit.listing");
  assert.deepEqual(
    [w.boxes.at(-1).text, w.circuit.state().result.name],
    [
      "other.lis has nothing to show: it has no operating point. Write the command .op into the netlist, and simulate it again.",
      "again.lis",
    ],
  );
});

test("a listing that is opened brings its netlist", async (t) => {
  const { w, page, at } = await start(t, {
    files: { "ldo.sp": LDO, "ldo.lis": LISTING },
    first: ["ldo.lis"],
  });
  assert.deepEqual(
    [page.last("level").deck, page.last("level").result.name, w.circuit.state().deck],
    ["ldo.sp", "ldo.lis", at("ldo.sp")],
  );
});

// ------------------------------------------------------------------- pictures, documents, the
// example

test("a picture, a table and all schematics are saved", async (t) => {
  const { w, page, at, said } = await start(t);
  const into = (name) => w.answers.push([/^Save the/, () => w.vscode.Uri.file(at(name))]);
  into("a.csv");
  page.tells("save", { name: "a.csv", text: "a,b\n" });
  await until(() => fs.existsSync(at("a.csv")), "the table");
  into("a.png");
  page.tells("save", { name: "a.png", data: Buffer.from("picture").toString("base64") });
  await until(() => said().length === 2, "the picture");
  assert.deepEqual(
    [fs.readFileSync(at("a.csv"), "utf8"), fs.readFileSync(at("a.png"), "utf8"), said()],
    [
      "a,b\n",
      "picture",
      [`The table is saved: ${at("a.csv")}`, `The picture is saved: ${at("a.png")}`],
    ],
  );
  await w.run("circuit.go", "XOSC");
  w.answers.push([/^Save the Schematics/, ({ rows }) => rows[1]]); // the whole netlist
  into("all.html");
  await w.run("circuit.document");
  assert.deepEqual(
    [
      said().at(-1),
      [...fs.readFileSync(at("all.html"), "utf8").matchAll(/<h2>([^<]*)/g)].map(
        ([, title]) => title,
      ),
    ],
    [
      `The 9 schematics are saved: ${at("all.html")}`,
      ["Top level", "ldo", "bias_gen", "error_amp", "inv", "ring_osc", "nand2", "div2", "latch"],
    ],
  ); // (the drawings themselves need a file of the build)
});

test("the example is a copy of one's own", async (t) => {
  const { w, page } = await start(t, { first: [] });
  await w.run("circuit.example");
  const { deck } = w.circuit.state();
  assert.ok(deck.startsWith(w.circuitContext.globalStorageUri.fsPath));
  fs.writeFileSync(deck, changed(LDO, WIDER));
  page?.tells("example");
  await w.run("circuit.example");
  // (what the person has changed stays)
  assert.equal(fs.readFileSync(deck, "utf8"), changed(LDO, WIDER));
});

// ------------------------------------------------------------------- Virtuoso

function virtuoso(libraries = samples(), cell = "tb_comp") {
  const v = calls(new Cadence(libraries));
  const bridge = new Direct(v);
  return { v, bridge, text: netlist(v, "comp_lib", cell) };
}
const shownIn = (v) => {
  const [{ cv, chosen }] = v.windows;
  return [
    cv.cell,
    chosen.map((one) =>
      one.inst ? one.inst.name : one.shape && one.shape.net && one.shape.net.name,
    ),
  ];
};

test("the schematic in Virtuoso, from the drawing and from the text, and the way back", async (t) => {
  const { v, bridge, text: deck } = virtuoso();
  const { w, page, said, text, put } = await start(t, { files: { netlist: deck }, bridge });
  page.tells("virtuoso", { at: "xi0", what: { part: "mm7" } }); // the person says no
  await until(() => w.boxes.length, "the question");
  assert.deepEqual([w.boxes[0].text, v.windows.length], ["Show schematics in Virtuoso?", 0]);
  w.answers.push([/^Show schematics in Virtuoso/, "Connect"]);
  page.tells("virtuoso", { at: "xi0", what: { part: "mm7" } });
  await until(() => said().some((one) => /^Virtuoso shows/.test(one)), "the answer of Virtuoso");
  assert.deepEqual(
    [shownIn(v)[0], shownIn(v)[1], said().at(-1)],
    [
      "strongarm",
      ["M7"],
      "Virtuoso shows strongarm of comp_lib, M7 selected · it was saved after this netlist was written",
    ],
  );
  // the net under the cursor
  const editor = await text();
  put(editor, "mm3 outn", "net3");
  await w.run("circuit.virtuoso", editor.document.uri);
  assert.match(said().at(-1), /^Virtuoso shows strongarm of comp_lib, net3 selected/);
  // the way back: the designer has selected a device there
  v.ask(
    'geDeselectAllFig() geSelectFig(car(setof(i hiGetCurrentWindow()~>cellView~>instances i~>name == "M9")))',
  );
  await w.run("circuit.fromVirtuoso");
  assert.deepEqual(
    [page.last("level").level.path, page.last("level").what],
    ["xi0", { part: "mm9" }],
  );
  // several devices and nets, both ways. What the netlist does not have is said
  page.tells("virtuoso", { at: "xi0", what: { parts: ["mm9", "mm8"], nets: ["net3"] } });
  await until(() => /M9, M8 and net3 selected/.test(said().at(-1)), "the answer of Virtuoso");
  assert.deepEqual(shownIn(v), ["strongarm", ["net3", "M8", "M9"]]);
  v.select("M7", "M1.G", "net4", "M0");
  page.tells("look", { look: { isText: true } });
  await w.run("circuit.fromVirtuoso");
  assert.deepEqual(
    [
      page.last("select").what,
      editor.marked.map((line) => line.split(" ")[0]),
      editor.named.map(([, word]) => word),
    ],
    [{ parts: ["mm7", "mm1", "mm0"], nets: ["net4"] }, ["mm7", "mm1", "mm0"], ["net4", "net4"]],
  );
  v.select("M7", "VDD", "GND"); // (the symbols of supplies are nets)
  await w.run("circuit.fromVirtuoso");
  assert.deepEqual(page.last("select").what, { parts: ["mm7"], nets: ["vdd!", "0"] });
  v.ask(
    'dbReopen(hiGetCurrentWindow()~>cellView "a") foreach(name list("M7" "M8") car(setof(i hiGetCurrentWindow()~>cellView~>instances i~>name == name))~>name = strcat(name "_new"))',
  );
  v.select("M7_new", "M8_new", "M9");
  await w.run("circuit.fromVirtuoso");
  assert.deepEqual(
    [page.last("select").what, said().at(-1)],
    [{ part: "mm9" }, "m7_new and m8_new are not in the netlist of strongarm"],
  );
  // the lines that are selected in the text
  w.select(editor, [lineOf("mm3 outn", deck), lineOf("mm3 outn", deck) + 1]);
  await w.run("circuit.virtuoso", editor.document.uri);
  assert.equal(shownIn(v)[1].length, 2);
  // it is not there
  bridge.fault = "off";
  w.answers.push([/^Virtuoso is not connected/, "Copy a Line for Virtuoso"]);
  page.tells("virtuoso", { at: "xi0" });
  await until(() => w.clipboard, "the line to paste");
  assert.match(
    w.clipboard,
    /^load\("[^"]*virtuoso\.il"\) CwbEnter\("[^"]*wanted" ""\) CwbJump\("comp_lib" "strongarm" "schematic" nil nil\)$/,
  );
});

test("the netlist is read again while its engine looks for something: the new one is asked", async (t) => {
  const more = Array.from({ length: 100001 }, (_, k) => `r${k} n${k} n${k + 1} 10\n`).join("");
  const { v, bridge, text: deck } = virtuoso();
  const { w, page, said, text } = await start(t, {
    files: { netlist: deck.replace("mm7 ", `${more}mm7 `) },
    bridge,
    state: { circuit: { virtuoso: true } },
  });
  const { Engine } = require("../client");
  const { ask } = Engine.prototype;
  let held;
  Engine.prototype.ask = async function (...question) {
    if (held === question[0]) {
      held = undefined;
      await w.circuit.read();
    }
    return ask.apply(this, question);
  };
  const during = (question, act) => {
    held = question;
    return act();
  };
  const version = () => [held, w.circuit.state().version];
  const shown = () => [
    page.last("level").level.path,
    page.says.findLast(({ type }) => /^(level|select)$/.test(type)).what,
  ];
  // from the drawing
  await during("around", () =>
    page.tells("virtuoso", { at: "xi0", what: { parts: ["mm7", "mm8"] } }),
  );
  await until(
    () => said().length && /^Virtuoso shows/.test(said().at(-1)),
    "the answer of Virtuoso",
  );
  assert.deepEqual(
    [shownIn(v), version()],
    [
      ["strongarm", ["M8", "M7"]],
      [undefined, 2],
    ],
  );
  // from several lines of the text
  const editor = await text();
  const line = lineOf("mm3 outn", editor.document.getText());
  w.select(editor, [line, line + 1]);
  await until(() => {
    const [, { parts = [] } = {}] = shown();
    return parts.length === 2;
  }, "the same two in the drawing");
  await during("around", () => w.run("circuit.virtuoso", editor.document.uri));
  assert.deepEqual([shownIn(v)[1].length, version()], [2, [undefined, 3]]);
  // and back, into a level that has so many elements that the engine has to look for them
  v.select("M7", "M1", "net3");
  await during("around", () => w.run("circuit.fromVirtuoso"));
  assert.deepEqual(
    [shown(), version(), w.boxes],
    [["xi0", { parts: ["mm7", "mm1"], nets: ["net3"] }], [undefined, 4], []],
  );
  // where a cell is used
  await during("uses", () =>
    w.run(
      "circuit.whereUsed",
      "strongarm",
      editor.document.uri.fsPath,
      lineOf(".subckt strongarm", editor.document.getText()),
    ),
  );
  assert.deepEqual(
    [shown(), version()],
    [
      ["", { part: "xi0" }],
      [undefined, 5],
    ],
  );
});

// A right click in Virtuoso, in a schematic of four inverters that are on two levels (library.js):
// `click(way, name)` goes down on the way, and clicks on what has that name. Of several names,
// `[name]`, all are selected, and the click is on the last one
async function startBack(t, { change = (text) => text, prepare = () => {}, ...more } = {}) {
  const ENTRY = "Show in Circuit Workbench";
  const { v, bridge, text } = virtuoso(nested(), "tb_chain");
  const open = (cell) => v.ask(`CwbJump("comp_lib" "${cell}" "schematic" nil nil)`);
  prepare(v, bridge);
  const own = await start(t, {
    files: { netlist: change(text) },
    bridge,
    state: { circuit: { virtuoso: true } },
    ...more,
  });
  return {
    ...own,
    v,
    bridge,
    open,
    ENTRY,
    entries: () =>
      v.menus
        ? [...v.menus.read.values()].filter(({ items }) =>
            items.some((item) => item.text === ENTRY),
          ).length
        : 0,
    click(way, name, first = "tb_chain") {
      open(first);
      for (const one of way) v.descend(one);
      if (Array.isArray(name)) v.select(...name);
      v.rightClick([name].flat().at(-1), ENTRY);
    },
    shown: () => {
      const { level, what } = own.page.last("level");
      return [level.path, what];
    },
  };
}

test("a right click on a symbol in Virtuoso, and it is shown here", async (t) => {
  const { w, v, page, said, text, open, entries, click, shown } = await startBack(t);
  await until(() => v.triggers.length, "that Virtuoso knows of us");
  open("tb_chain");
  assert.ok(entries() > 0);
  assert.deepEqual([w.boxes, said()], [[], []]); // (nobody is disturbed with that)
  // it is the inverter to which the designer went down, and not the nearest one
  click(["I1", "I3"], "M1");
  await until(() => shown()[0] === "xi1.xi3", "the drawing");
  assert.deepEqual(
    [shown(), w.window.activeTextEditor, page.panel.active],
    [["xi1.xi3", { part: "mm1" }], undefined, true],
  );
  // the text of the netlist opens for it below the drawing. When the person closes that, it stays
  // closed
  const { marked } = await until(
    () => w.window.visibleTextEditors.find((one) => one.marked.length),
    "the text",
  );
  assert.deepEqual(
    [marked, w.groups.length, page.last("look").look.isText, page.panel.active],
    [["mm1 y a vdd! vdd! pch l=30e-9 w=600e-9 m=1"], 2, true, true],
  );
  await w.window.tabGroups.close(w.groups[1].tabs[0]);
  click([], "M1", "inv");
  await until(() => page.last("select"), "the device");
  await pause(100);
  assert.deepEqual([w.window.visibleTextEditors.length, page.last("look").look.isText], [0, false]);
  // the open level is the nearest one, when it was opened there from nowhere. The text below the
  // drawing goes along
  page.tells("look", { look: { isText: true } });
  const editor = await text();
  click([], "M0", "inv");
  await until(() => page.last("select").what.part === "mm0", "the device");
  await until(
    () => editor.document.lineAt(editor.selection.active.line).text.startsWith("mm0 y a"),
    "its line in the text",
  );
  assert.deepEqual(
    [shown()[0], page.last("select").what, page.panel.active],
    ["xi1.xi3", { part: "mm0" }, true],
  );
  // a pin, a net, and nothing
  click(["I0"], "PIN_A");
  await until(() => shown()[0] === "xi0", "the drawing");
  assert.deepEqual(shown()[1], { net: "a" });
  click([], "between");
  await until(() => shown()[0] === "", "the drawing");
  assert.deepEqual([shown()[1], said()], [{ net: "between" }, []]);
  // several of them
  click(["I1"], ["I3", "mid", "I2"]);
  await until(
    () => shown()[0] === "xi1" && editor.marked.length === 2,
    "the drawing, and the text",
  );
  assert.deepEqual(
    [shown()[1], editor.marked, editor.named.map(([, word]) => word), said()],
    [
      { parts: ["xi3", "xi2"], nets: ["mid"] },
      ["xi2 a mid inv", "xi3 mid y inv"],
      ["mid", "mid"],
      [],
    ],
  );
  click(["I0"], undefined);
  await until(() => said().length, "the answer");
  assert.deepEqual(
    [shown(), said()],
    [["xi0", undefined], ["Nothing is selected in chain in Virtuoso"]],
  );
  // this netlist has no such schematic: Virtuoso says it
  click([], "M9", "strongarm");
  await pause(700);
  v.pass(6);
  assert.deepEqual(
    [shown()[0], v.boxes, w.boxes],
    [
      "xi0",
      [
        'No answer. Open the netlist that has this schematic there, and try again. The button "HSPICE Netlist" in the toolbar writes one.',
      ],
      [],
    ],
  );
});

test("a level with more elements than the page gets: from Virtuoso, to it, and from the text", async (t) => {
  const more = Array.from({ length: 100001 }, (_, k) => `r${k} n${k} n${k + 1} 10\n`).join("");
  const { w, v, at, page, click, shown, text, put } = await startBack(t, {
    change: (deck) => {
      assert.ok(deck.includes("xi3 mid y inv\n"));
      return deck.replace("xi3 mid y inv\n", `xi3 mid y inv\n${more}`);
    },
    prepare(v) {
      // (the schematic has some of them, too)
      const {
        what: { parts, wires, labels },
      } = v.file("comp_lib", "chain", "schematic");
      Object.assign(parts, { R5: ["analogLib", "res", [240, 200]] });
      labels.push([
        "n70000",
        [510, 7],
        wires.push([
          [500, 0],
          [600, 0],
        ]) - 1,
      ]);
    },
  });
  await until(() => v.triggers.length, "that Virtuoso knows of us");
  for (const [name, what] of [
    ["I3", { part: "xi3" }],
    ["R5", { part: "r5" }],
    ["n70000", { net: "n70000" }],
    ["mid", { net: "mid" }],
  ]) {
    click(["I1"], name);
    await until(
      () =>
        shown()[0] === "xi1" &&
        JSON.stringify([shown()[1], (page.last("select") || {}).what]).includes(
          JSON.stringify(what),
        ),
      `${name}`,
    );
  }
  assert.deepEqual(
    [page.last("level").level.count, page.last("level").level.elements],
    [100003, []],
  );
  // the cursor in the text, and from there to Virtuoso
  const editor = await text();
  await pause(200); // (the text was opened just now)
  put(editor, "r5 n5 ");
  await until(() => page.last("select").what.part === "r5", "the device of the cursor");
  await w.run("circuit.virtuoso", w.vscode.Uri.file(at("netlist")));
  assert.deepEqual([shownIn(v), w.boxes], [["chain", ["R5"]], []]);
  // several of them at once: from there, in the text, and back
  page.tells("look", { look: { isText: true } });
  v.select("R5", "I3", "n70000");
  await w.run("circuit.fromVirtuoso");
  assert.deepEqual(
    [page.last("select").what, editor.marked, editor.named.map(([, word]) => word)],
    [
      { parts: ["r5", "xi3"], nets: ["n70000"] },
      ["xi3 mid y inv", "r5 n5 n6 10"],
      ["n70000", "n70000"],
    ],
  );
  await pause(200);
  w.select(editor, [editor.marks[0], editor.marks[0] + 1], [editor.marks[1], editor.marks[1]]);
  await until(() => page.last("select").what.parts.length === 3, "the devices of the lines");
  // (that at the cursor first)
  assert.deepEqual(page.last("select").what, { parts: ["r0", "xi3", "r5"], nets: [] });
  v.select();
  await w.run("circuit.virtuoso", w.vscode.Uri.file(at("netlist")));
  assert.deepEqual([shownIn(v)[1].sort(), w.boxes], [["I3", "R5"], []]);
});

test("the window comes to the front when it is asked for in Virtuoso", async (t) => {
  const { w, v, page, click, shown } = await startBack(t);
  await until(() => v.triggers.length, "that Virtuoso knows of us");
  assert.ok(w.window.state.focused); // (VS Code can have missed that the focus is gone)
  click(["I1"], "I2");
  await until(() => shown()[0] === "xi1" && w.web.length, "the drawing, and the window");
  assert.deepEqual(
    [shown()[1], w.web, page.panel.active],
    [{ part: "xi2" }, ["circuit-workbench://netlist-db.circuit/front?windowId%3D1"], true],
  );
  w.vscode.env.uriScheme = "vscode"; // (it would ask whether it may open that)
  click([], "I0");
  await until(() => shown()[0] === "", "the drawing");
  assert.equal(w.web.length, 1);
});

test("a schematic from another library, or from a netlist that does not say from where it is", async (t) => {
  const other = await startBack(t, { change: (text) => text.replaceAll("comp_lib", "old_lib") });
  await until(() => other.v.triggers.length, "that Virtuoso knows of us");
  other.click(["I1", "I3"], "M1");
  await until(() => other.said().length, "the answer");
  assert.deepEqual(
    [other.shown(), other.said()],
    [["xi1.xi3", { part: "mm1" }], ["This netlist has inv from the library old_lib"]],
  );
  const silent = await startBack(t, {
    change: (text) => text.replace(/^\*\* (Library|Cell|View|Design).*\n/gm, ""),
  });
  await until(() => silent.v.triggers.length, "that Virtuoso knows of us");
  silent.click(["I1", "I3"], "M1");
  await until(() => silent.shown()[0], "the drawing");
  await until(() => silent.w.window.visibleTextEditors.length, "the text"); // (it comes last)
  assert.deepEqual([silent.shown(), silent.said()], [["xi1.xi3", { part: "mm1" }], []]);
});

test("Virtuoso is on another machine: what was clicked there is shown when the user comes here", async (t) => {
  const { w, v, bridge, click, shown } = await startBack(t, {
    prepare: (_, one) => (one.far = "ws7"),
  });
  await until(() => v.triggers.length, "that Virtuoso knows of us");
  assert.ok(bridge.lines.some((line) => / CwbEnter\("" ""\) 'define\)$/.test(line)));
  w.focus(false);
  click(["I1", "I3"], "M1");
  assert.deepEqual(
    [v.told.at(-1), shown()[0]],
    ["Circuit Workbench: click into its window now.\n", ""],
  );
  w.focus(true);
  await until(() => shown()[0] === "xi1.xi3", "the drawing");
  assert.deepEqual(shown()[1], { part: "mm1" });
  w.focus(false);
  click([], "M9", "strongarm");
  w.focus(true);
  await until(() => w.boxes.length, "the answer");
  assert.deepEqual(
    [shown()[0], w.boxes.map(({ text }) => text)],
    ["xi1.xi3", ["The schematic strongarm of comp_lib is not in this netlist."]],
  );
});

test("the entry in the menus of Virtuoso: a Virtuoso that is busy gets it later, and one that does not take it is told of once", async (t) => {
  const busy = await startBack(t, { prepare: (_, bridge) => (bridge.fault = "off") });
  assert.equal(busy.v.triggers.length, 0);
  busy.w.focus(true);
  await until(() => busy.v.triggers.length, "the next time");
  assert.deepEqual(busy.w.boxes, []);
  const other = await startBack(t, {
    prepare(v) {
      v.functions.hiInsertMenuItem = [
        null,
        () => {
          throw new SkillError("hiInsertMenuItem", "this menu is full");
        },
      ];
      v.ask(fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8"));
      v.ask('CwbJump("comp_lib" "inv" "schematic" nil nil)');
    },
  });
  await until(() => other.w.boxes.length, "the answer");
  other.w.focus(true);
  await pause(100);
  assert.deepEqual(
    other.w.boxes.map(({ text }) => text),
    [
      'Virtuoso did not take the entry "Show in Circuit Workbench" into its menu of a right click. The command "Show What Is Selected in Virtuoso" does the same. hiInsertMenuItem: this menu is full',
    ],
  );
});

// The button in the toolbar of a schematic there: `press(way, name)` goes down on the way, selects
// what has that name or these names, and clicks on the button. `written(k)`: the name that its
// netlist has here
async function startButton(t, more) {
  const own = await startBack(t, { first: [], ...more });
  const { v, folder, open, page } = own;
  v.home = folder;
  await until(() => v.triggers.length, "that Virtuoso knows of us");
  return {
    ...own,
    deck: () => (own.w.circuit.state() || {}).deck,
    written: (k, cell = "tb_chain") =>
      path.join(folder, "simulation/circuit-workbench/comp_lib", `${cell}${k ? `-${k}` : ""}.sp`),
    press(way = [], name, first = "tb_chain") {
      open(first);
      for (const one of way) v.descend(one);
      v.select(...[name || []].flat());
      v.press("HSPICE Netlist");
    },
    comes: (is) => until(() => page.last("level") && is(page.last("level")), "the netlist"),
  };
}

test("the button in Virtuoso: its netlist is opened here, at the schematic that is in front there", async (t) => {
  const { w, v, page, said, press, comes, shown, deck, written } = await startButton(t);
  assert.equal(page.last("start").isConnected, true);
  press(["I1", "I3"], "M1");
  await comes(({ level }) => level.path === "xi1.xi3");
  assert.deepEqual(
    [deck(), shown()[1], page.last("level").deck],
    [written(), { part: "mm1" }, "tb_chain.sp"],
  );
  await until(() => said().length, "where it is");
  assert.deepEqual(
    [said(), page.panel.active, w.web.length, v.boxes, w.boxes, page.last("start").recent[0].path],
    [[`The netlist that Virtuoso has written is ${written()}`], true, 1, [], [], written()],
  );
  // the text comes with it, below the drawing
  const [below] = w.window.visibleTextEditors;
  const { version } = w.circuit.state();
  assert.deepEqual(
    [below.document.uri.fsPath, below.marked, page.last("look").look.isText],
    [written(), ["mm1 y a vdd! vdd! pch l=30e-9 w=600e-9 m=1"], true],
  );
  // the schematic is changed, and the button is pressed again: the same file has the new netlist,
  // and the text goes along
  w.follow(200);
  await pause(50);
  v.ask(
    'dbReopen(hiGetCurrentWindow()~>cellView "a") dbDeleteObject(car(setof(i hiGetCurrentWindow()~>cellView~>instances i~>name == "M1")))',
  );
  v.answers = [true]; // (check and save it)
  press(["I0"], "I3");
  await comes(({ level, what }) => level.path === "xi0" && what.part === "xi3");
  await until(() => said().length > 1, "the answer");
  assert.deepEqual(
    [deck(), w.circuit.state().version > version, shown(), v.questions.length],
    [written(), true, ["xi0", { part: "xi3" }], 1],
  );
  assert.deepEqual(fs.readFileSync(written(), "utf8").match(/^mm\d/gm), ["mm0"]);
  // (the line is another one now, and the text in the editor is as old as before for a moment)
  assert.deepEqual(below.marked, ["xi3 mid y inv"]);
  // with several of its symbols
  press(["I1"], ["I2", "mid", "I3"]);
  await comes(({ level, what }) => level.path === "xi1" && what.parts);
  await until(() => said().length > 2, "the answer");
  assert.deepEqual(
    [shown()[1], below.marked],
    [{ parts: ["xi2", "xi3"], nets: ["mid"] }, ["xi2 a mid inv", "xi3 mid y inv"]],
  );
  // another design, from its top
  press([], undefined, "strongarm");
  await comes(({ level }) => level.cell === "strongarm");
  await until(
    () =>
      w.window.visibleTextEditors.some(
        ({ document }) => document.uri.fsPath === written(0, "strongarm"),
      ),
    "its text",
  );
  assert.equal(deck(), written(0, "strongarm"));
});

test("a netlist from the button that was changed here stays, and the next one gets a name of its own", async (t) => {
  const { w, v, page, said, press, comes, deck, written } = await startButton(t);
  const change = async (file, isSaved) => {
    const document = await w.workspace.openTextDocument(file);
    await w.show(file);
    document.text = `${document.getText()}* mine\n`;
    if (isSaved) await document.save();
    else document.isDirty = true;
  };
  const again = async (k) => {
    const count = page.all("say").length;
    press();
    await until(
      () => page.all("say").length > count && !page.all("say").at(-1).text.startsWith("Virtuoso"),
      "the answer",
    );
    assert.deepEqual([deck(), v.boxes, w.boxes], [written(k), [], []]);
    return said().at(-1);
  };
  press();
  await comes(() => true);
  await until(() => said().length, "the answer");
  await change(written(), true);
  assert.equal(
    await again(1),
    `tb_chain.sp was changed here, so it stays. The new netlist is ${written(1)}`,
  );
  assert.match(fs.readFileSync(written(), "utf8"), /^\* mine$/m);
  assert.equal(
    await again(1),
    `tb_chain.sp was changed here, so it stays. The new netlist is ${written(1)}`,
  ); // (this one was not changed)
  await change(written(1), false); // (in an editor, and not saved)
  assert.equal(
    await again(2),
    `tb_chain-1.sp was changed here, so it stays. The new netlist is ${written(2)}`,
  );
  // it cannot be written
  press();
  fs.rmSync(path.join(path.dirname(written()), "tb_chain/hspiceD/schematic/netlist/input.ckt"));
  await until(() => w.boxes.length, "why");
  assert.match(w.boxes[0].text, /^The netlist of tb_chain was not opened: ENOENT/);
  assert.deepEqual(fs.readdirSync(path.dirname(written())).sort(), [
    "tb_chain",
    "tb_chain-1.sp",
    "tb_chain-2.sp",
    "tb_chain.sp",
  ]);
});

test("the button in a Virtuoso on another machine: the netlist comes from there when the user comes here", async (t) => {
  const home = process.env.HOME;
  const { w, v, bridge, folder, said, press, comes, deck, written } = await startButton(t, {
    prepare: (_, one) => (one.far = "ws7"),
  });
  const own = path.join(folder, "here");
  process.env.HOME = own;
  t.after(() => (process.env.HOME = home));
  w.focus(false);
  press(["I1"], "I2");
  assert.equal(v.told.at(-1), "Circuit Workbench: click into its window now.\n");
  w.focus(true);
  await comes(({ level, what }) => level.path === "xi1" && what.part === "xi2");
  await until(() => said().length, "the answer");
  assert.deepEqual(
    [deck(), bridge.lines.some((line) => / CwbPart\("/.test(line))],
    [written(), false],
  ); // (both machines have the same disk)
  // they have not, and what is here is another file of that name
  const {
    fileTimeModified: [types, time],
  } = v.functions;
  v.functions.fileTimeModified = [types, (name) => time(name) + 60];
  w.focus(false);
  press(["I0"]);
  const there = fs.readFileSync(
    path.join(
      folder,
      "simulation/circuit-workbench/comp_lib/tb_chain/hspiceD/schematic/netlist/input.ckt",
    ),
    "utf8",
  );
  w.focus(true);
  await comes(({ level }) => level.path === "xi0");
  await until(() => said().length > 1, "the answer");
  assert.deepEqual(
    [deck(), fs.readFileSync(deck(), "utf8") === there],
    [path.join(own, "simulation/circuit-workbench/comp_lib/tb_chain.sp"), true],
  );
  assert.equal(
    said().at(-1),
    "The netlist that Virtuoso has written is ~/simulation/circuit-workbench/comp_lib/tb_chain.sp",
  );
  // the button is pressed once more while it comes
  let more = 0;
  v.functions.fileTimeModified = [types, (name) => time(name) + 60 + more++];
  w.focus(false);
  press();
  w.focus(true);
  await until(() => w.boxes.length, "why");
  assert.deepEqual(
    [w.boxes[0].text, fs.readdirSync(path.dirname(deck()))],
    [
      "The netlist of tb_chain was not opened: it was written anew in the meantime. Press the button in Virtuoso again",
      ["tb_chain.sp"],
    ],
  );
});

test("the button in a Virtuoso on another machine, in another time zone", async (t) => {
  const home = process.env.HOME;
  const { w, v, page, folder, said, press, comes, deck } = await startButton(t, {
    prepare: (one, bridge) => {
      one.zone = -8;
      bridge.far = "ws7";
    },
  });
  const {
    fileTimeModified: [types, time],
  } = v.functions;
  const ahead = () => (page.last("ahead") || {}).ahead;
  process.env.HOME = path.join(folder, "here");
  t.after(() => (process.env.HOME = home));
  // (it was saved an hour ago)
  v.file("comp_lib", "tb_chain", "schematic").time = Date.now() / 1000 - 3600;
  // (its disk is not one of ours)
  v.functions.fileTimeModified = [types, (name) => time(name) + 60];
  const get = async (count) => {
    w.focus(false);
    press();
    w.focus(true);
    await comes(() => said().length === count);
    await until(() => ahead() && ahead().isSure !== undefined, "what is known of it");
    return [path.basename(deck()), ahead().isSure, ahead().count];
  };
  assert.deepEqual(await get(1), ["tb_chain.sp", true, 0]);
  page.tells("virtuoso", { at: "", what: { part: "xi1" } });
  await until(() => /^Virtuoso shows/.test(said().at(-1)), "the answer of Virtuoso");
  // (and not: it was saved after this netlist was written)
  assert.equal(said().at(-1), "Virtuoso shows tb_chain of comp_lib, I1 selected");
  assert.deepEqual(await get(4), ["tb_chain.sp", true, 0]);
  assert.deepEqual([fs.readdirSync(path.dirname(deck())), w.boxes], [["tb_chain.sp"], []]);
});

test("no window is there: Virtuoso starts the program, which opens the netlist that waits for it", async (t) => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "program-"));
  const command = path.join(root, "bin/circuit-workbench");
  const appRoot = path.join(root, "resources/app");
  t.after(() => fs.rmSync(root, { recursive: true, force: true }));
  // (where these tests run with a library path, it would be in the line too: starter.test.js)
  const { LD_LIBRARY_PATH: libraries } = process.env;
  delete process.env.LD_LIBRARY_PATH;
  t.after(() => libraries !== undefined && (process.env.LD_LIBRARY_PATH = libraries));
  fs.mkdirSync(path.dirname(command));
  fs.writeFileSync(command, "", { mode: 0o755 });
  // Virtuoso has the line from an earlier time
  const { v } = await startBack(t, { appRoot });
  await until(() => v.triggers.length, "that Virtuoso knows of us");
  assert.equal(
    v.values.get("CwbStart"),
    `env -u LD_LIBRARY_PATH -u LD_PRELOAD ${command} --reuse-window >/dev/null 2>&1 &`,
  );
  // now it starts, and the drawing of the last session comes back at the same time
  const { v: other, text } = virtuoso(nested(), "tb_chain");
  const old = path.join(root, "old.sp");
  fs.writeFileSync(old, text);
  const { w, page, said } = await start(t, {
    files: {},
    first: [],
    before(w) {
      const file = path.join(w.own, "circuit/virtuoso/wanted");
      fs.mkdirSync(path.dirname(file), { recursive: true });
      other.home = root;
      other.ask(
        `${fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8")} CwbEnter("${file}" "") CwbJump("comp_lib" "tb_chain" "schematic" nil nil)`,
      );
      other.descend("I1");
      other.press("HSPICE Netlist");
      setTimeout(() =>
        w.providers["circuit.schematic"].deserializeWebviewPanel(
          w.window.createWebviewPanel("circuit.schematic", "", { viewColumn: 1 }),
          { deck: old, at: "xi0" },
        ),
      );
    },
  });
  await until(() => said().length, "the netlist");
  await pause(500);
  const { deck, level } = w.circuit.state();
  assert.deepEqual(
    [deck, level.path, said(), page.last("level").file, other.boxes, w.boxes],
    [
      path.join(root, "simulation/circuit-workbench/comp_lib/tb_chain.sp"),
      "xi1",
      [`The netlist that Virtuoso has written is ${deck}`],
      deck,
      [],
      [],
    ],
  );
});

test("Virtuoso is connected before any netlist is open, with the bridge or with a line", async (t) => {
  const ENTRY = "Show in Circuit Workbench";
  const { v, bridge } = virtuoso(nested(), "tb_chain");
  const { w, page, said } = await start(t, { files: {}, first: [], bridge });
  const hasBoth = () => [
    v.windows[0].bars.length,
    [...v.menus.read.values()].every(({ items }) => items.some((item) => item.text === ENTRY)),
  ];
  assert.equal((await page.gets("start")).isConnected, false);
  Object.assign(bridge, { near: async () => [[], new Fault("off", "")] });
  w.answers.push([/^Virtuoso is not connected.*Or without a bridge/, "Copy a Line for Virtuoso"]);
  page.tells("connect");
  await until(() => w.clipboard && said().length, "the line");
  assert.match(
    w.clipboard,
    /^when\(isFile\("[^"]*virtuoso\.il"\) load\("[^"]*virtuoso\.il"\) CwbEnter\("[^"]*wanted" ""\)\)$/,
  );
  v.ask(w.clipboard); // as in .cdsinit: no window is open yet
  v.ask('CwbJump("comp_lib" "tb_chain" "schematic" nil nil)');
  assert.deepEqual(hasBoth(), [1, true]);
  // with the bridge the person is asked, once
  delete bridge.near;
  await w.run("circuit.connect");
  assert.deepEqual(
    [w.boxes.at(-1).text, page.last("start").isConnected],
    ["Show schematics in Virtuoso?", false],
  );
  w.answers.push(
    [/^Show schematics in Virtuoso/, "Connect"],
    [/^Connected: Virtuoso on this machine/, "Copy This Line"],
  );
  await w.run("circuit.connect");
  assert.deepEqual(
    [w.answers, page.last("start").isConnected, said().at(-1)],
    [
      [],
      true,
      "Copied. Put it at the end of the file .cdsinit that Virtuoso reads: in the folder where you start it, or in your home.",
    ],
  );
  assert.deepEqual(hasBoth(), [1, true]);
});

test("a Virtuoso that does not take the button is told of once", async (t) => {
  const { w } = await startBack(t, {
    prepare(v) {
      v.functions.hiPlaceToolbar = [
        null,
        () => {
          throw new SkillError("hiPlaceToolbar", "no such window");
        },
      ];
      v.ask(fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8"));
      v.ask('CwbJump("comp_lib" "inv" "schematic" nil nil)');
    },
  });
  await until(() => w.boxes.length, "the answer");
  w.focus(true);
  await pause(100);
  assert.deepEqual(
    w.boxes.map(({ text }) => text),
    [
      'Virtuoso did not take the button "HSPICE Netlist" into the toolbar of a schematic. A right click beside all devices has it in its menu, as "HSPICE Netlist in Circuit Workbench". hiPlaceToolbar: no such window',
    ],
  );
});

test("a change of the netlist goes into the schematic in Virtuoso, and is saved there", async (t) => {
  const { v, bridge, text } = virtuoso();
  const { w, page, edit, at, said } = await start(t, {
    files: { netlist: text },
    first: [],
    bridge,
    state: { circuit: { virtuoso: true } },
  });
  const until_ = (is, what) =>
    until(() => {
      const m = page.last("ahead");
      return m && m.ahead && is(m.ahead) && m.ahead;
    }, what);
  const width = () => v.file("comp_lib", "strongarm", "schematic").what.parts.M7[4].w;
  // (nobody has changed it since then)
  fs.utimesSync(at("netlist"), new Date("2025-03-03T10:12:45"), new Date("2025-03-03T10:12:45"));
  await w.circuit.open(at("netlist"));
  const kept = path.join(w.circuitContext.globalStorageUri.fsPath, "netlists");
  await until(
    () => fs.existsSync(kept) && fs.readdirSync(kept).some((name) => name.endsWith(".gz")),
    "the netlist as Virtuoso wrote it",
  );
  await edit("netlist", [
    "mm7 net1 clk gnd! gnd! nch l=30e-9 w=4e-6",
    "mm7 net1 clk gnd! gnd! nch l=30e-9 w=8e-6",
  ]);
  const { sheets } = await until_((ahead) => ahead.sheets.length, "the change in the list");
  assert.deepEqual(
    sheets.map(({ name, rows }) => [name, rows.map(({ element }) => element)]),
    [["strongarm", ["mm7"]]],
  );
  page.tells("ahead", { do: "look" });
  await until_((ahead) => ahead.sheets[0].rows[0].state === "do", "the look into Virtuoso");
  w.answers.push([/^Update schematics in Virtuoso/, "Update"]);
  page.tells("ahead", { do: "change", skip: {} });
  const { unsaved } = await until_(
    (ahead) => ahead.unsaved.length && !ahead.now,
    "the change in Virtuoso",
  );
  page.tells("ahead", { do: "keep", ids: unsaved.map(({ id }) => id) });
  const {
    sheets: [sheet],
    count,
  } = await until_((ahead) => !ahead.unsaved.length && !ahead.now, "that it is saved");
  assert.deepEqual(
    [sheet.said, count, width()],
    [["good", "It is checked and saved", ""], 0, "8u"],
  );
  await until(() => said().includes("Saved in Virtuoso: strongarm"), "that it is said");
  // somebody has changed it there, and it is written over and saved in one step
  const at_ = '"comp_lib" "strongarm" "schematic"';
  v.ask(`CwbChange(${at_} '(("value" "M7" (("w" "8u" "5u")))) nil)`);
  v.ask(`CwbKeep(${at_})`);
  await edit("netlist", ["nch l=30e-9 w=8e-6 m=2", "nch l=30e-9 w=9e-6 m=2"]);
  await until_((ahead) => ahead.count === 1, "the next change");
  page.tells("ahead", { do: "look" });
  const {
    sheets: [
      {
        id,
        rows: [row],
      },
    ],
  } = await until_(
    (ahead) => ahead.sheets.length && ahead.sheets[0].rows[0].state === "other" && !ahead.atWork,
    "what somebody has changed",
  );
  assert.deepEqual(
    row.items.map(({ here, isFree }) => [here, isFree]),
    [["5u", true]],
  );
  const before = said().length;
  page.tells("ahead", { do: "change", over: { [id]: ["mm7"] }, isKept: true });
  await until(
    () => said().slice(before).includes("Saved in Virtuoso: strongarm"),
    "that it is saved, too",
  );
  assert.deepEqual([width(), w.answers], ["9u", []]);
});

test("Virtuoso writes over a change that no schematic has yet: one click brings it into the new netlist", async (t) => {
  const LATER = ["Mar  3 10:12:45 2025", "Mar  3 11:30:00 2025"];
  const WIDE = [
    "mm7 net1 clk gnd! gnd! nch l=30e-9 w=4e-6",
    "mm7 net1 clk gnd! gnd! nch l=30e-9 w=8e-6",
  ];
  const { bridge, text } = virtuoso();
  const { w, page, edit, at, said } = await start(t, {
    files: { netlist: text },
    first: [],
    bridge,
    settings: { "circuit.git": process.env.CIRCUIT_GIT },
  });
  const is = (one, what) =>
    until(() => {
      const { ahead } = page.last("ahead") || {};
      return ahead && !ahead.atWork && one(ahead) && ahead;
    }, what);
  const now = () => fs.readFileSync(at("netlist"), "utf8");
  const virtuosoWrites = async (...more) => {
    fs.writeFileSync(at("netlist"), changed(text, LATER, ...more));
    await w.circuit.read();
  };
  fs.utimesSync(at("netlist"), new Date("2025-03-03T10:12:45"), new Date("2025-03-03T10:12:45"));
  await w.circuit.open(at("netlist"));
  await is(({ count, made }) => made && count === 0, "what Virtuoso has written");
  await edit("netlist", WIDE);
  await is(({ count }) => count === 1, "the change");
  await virtuosoWrites(["c0 q<0> gnd! 5e-15", "c0 q<0> gnd! 6e-15"]);
  const { missing, count } = await is((ahead) => ahead.missing, "what is missing");
  assert.deepEqual(
    [missing, count],
    [{ count: 1, words: ["strongarm: mm7 W 4 → 8 µm"], left: [] }, 0],
  );
  // what somebody has not saved in an editor is not written over
  const document = await w.workspace.openTextDocument(at("netlist"));
  await w.show(at("netlist"));
  Object.assign(document, { text: `${now()}* mine\n`, isDirty: true });
  page.tells("ahead", { do: "bring" });
  await until(() => w.boxes.length, "why not");
  assert.deepEqual(
    [w.boxes.pop().text, now().includes(WIDE[1])],
    ["netlist has edits that are not saved. Save them first, or close it without that.", false],
  );
  Object.assign(document, { text: now(), isDirty: false });
  page.tells("ahead", { do: "bring" });
  await is((ahead) => !ahead.missing && ahead.count === 1, "that it is there");
  await until(() => said().length, "the answer");
  assert.deepEqual(
    [now(), said(), w.boxes],
    [
      changed(text, LATER, ["c0 q<0> gnd! 5e-15", "c0 q<0> gnd! 6e-15"], WIDE),
      ["Brought over strongarm: mm7 W 4 → 8 µm"],
      [],
    ],
  );
  if (process.env.CIRCUIT_GIT) {
    assert.equal(
      (
        await until(
          () =>
            ((page.last("history") || {}).versions || []).find(
              ({ title }) => title === "Brought over strongarm: mm7 W 4 → 8 µm",
            ),
          "the version",
        )
      ).by,
      "back",
    );
  }
  // the next one lacks it once more, and now nobody wants it
  fs.writeFileSync(at("netlist"), changed(text, ["Mar  3 10:12:45 2025", "Mar  3 12:00:00 2025"]));
  await w.circuit.read();
  await is((ahead) => ahead.missing, "what is missing now");
  page.tells("ahead", { do: "drop" });
  await is((ahead) => !ahead.missing, "that it is forgotten");
  assert.equal(now().includes(WIDE[1]), false);
});

test("the button in Virtuoso, and the netlist from before was changed here: that goes into the new one, too", async (t) => {
  const { w, page, said, press, comes, deck, written } = await startButton(t);
  const missing = () => ((page.last("ahead") || {}).ahead || {}).missing;
  const widthIn = (file) =>
    /^mm1 y a vdd! vdd! pch l=30e-9 (w=\S+)/m.exec(fs.readFileSync(file, "utf8"))[1];
  press();
  await comes(() => true);
  await until(() => said().length, "the answer");
  const document = await w.workspace.openTextDocument(written());
  document.text = document.getText().replace("pch l=30e-9 w=600e-9", "pch l=30e-9 w=900e-9");
  await document.save();
  press();
  await until(() => said().length > 1, "the answer");
  await until(missing, "what the new one lacks");
  assert.deepEqual(
    [deck(), missing()],
    [written(1), { count: 1, words: ["inv: mm1 W 600 → 900 nm"], left: [] }],
  );
  page.tells("ahead", { do: "bring" });
  await until(() => !missing(), "that it is there");
  assert.deepEqual([widthIn(written()), widthIn(written(1))], ["w=900e-9", "w=900e-9"]);
});

test("nobody answers, and then Virtuoso is there: the list can look without being asked", async (t) => {
  const { bridge, text } = virtuoso();
  const { w, page, edit, at } = await start(t, {
    files: { netlist: text },
    first: [],
    bridge,
    state: { circuit: { virtuoso: true } },
  });
  const is = (one, what) =>
    until(() => {
      const { ahead } = page.last("ahead") || {};
      return ahead && !ahead.atWork && one(ahead) && ahead;
    }, what);
  const near = bridge.near;
  fs.utimesSync(at("netlist"), new Date("2025-03-03T10:12:45"), new Date("2025-03-03T10:12:45"));
  await w.circuit.open(at("netlist"));
  await is(({ count, made }) => made && count === 0, "what Virtuoso has written");
  await edit("netlist", [
    "mm7 net1 clk gnd! gnd! nch l=30e-9 w=4e-6",
    "mm7 net1 clk gnd! gnd! nch l=30e-9 w=8e-6",
  ]);
  await is(({ count }) => count === 1, "the change");
  bridge.near = async () => [[], new Fault("off", "")];
  page.tells("ahead", { do: "look" });
  const { fault, ways } = await is(({ fault }) => fault, "why not");
  assert.deepEqual([fault[0], ways], ["Virtuoso is not connected", ["Another Machine..."]]);
  page.tells("ahead", { do: "way", words: ways[0] });
  await until(
    () => w.boxes.some(({ text }) => /^Virtuoso on Another Machine/.test(text)),
    "the question for its address",
  );
  w.boxes.length = 0;
  bridge.near = near;
  w.focus(false);
  w.focus(true);
  await is(({ fault }) => !fault, "that it is over");
  assert.deepEqual(w.boxes, []);
});

test("the list for Virtuoso: Virtuoso hears nothing of it before the user has said yes", async (t) => {
  const { bridge, text } = virtuoso();
  const { w, page, edit } = await start(t, { files: { netlist: text }, bridge });
  const looked = () =>
    ((page.last("ahead") || {}).ahead || { sheets: [] }).sheets.some(({ isLooked }) => isLooked);
  await edit("netlist", [
    "mm7 net1 clk gnd! gnd! nch l=30e-9 w=4e-6",
    "mm7 net1 clk gnd! gnd! nch l=30e-9 w=8e-6",
  ]);
  await w.circuit.read();
  page.tells("ahead", { do: "look" });
  await until(() => w.boxes.length, "the question");
  await pause(100);
  assert.deepEqual(
    [w.boxes.map(({ text: asked }) => asked), bridge.lines, looked()],
    [["Show schematics in Virtuoso?"], [], false],
  );
});

test("Virtuoso has another library, or does not have the cell", async (t) => {
  const { v, bridge, text } = virtuoso();
  const other = text
    .replace(/comp_lib/g, "my_lib")
    .replace("** Cell name: inv", "** Cell name: buf4");
  const { w, page, said } = await start(t, {
    files: { netlist: other },
    bridge,
    state: { circuit: { virtuoso: true } },
  });
  w.answers.push([/^This Virtuoso does not know the library my_lib/, ({ rows }) => rows[0]]);
  page.tells("virtuoso", { at: "xi0" });
  await until(
    () => said().some((one) => /^Virtuoso shows/.test(one)),
    "the schematic in the other library",
  );
  assert.deepEqual(
    [shownIn(v)[0], said().at(-1).split(" ·")[0]],
    ["strongarm", "Virtuoso shows strongarm of comp_lib"],
  );
  page.tells("virtuoso", { at: "xi1<0>" });
  await until(() => w.boxes.some(({ kind }) => kind === "showWarningMessage"), "the answer");
  assert.equal(
    w.boxes.at(-1).text,
    "This Virtuoso does not know the library my_lib, and no other one has a cell buf4. Was it started in another folder?",
  );
});

// The page asks for the schematics as they are drawn in Virtuoso: `ask(path, more)` gives the
// answer
function copyIn(page) {
  let id = 1000;
  return async (at, more) => {
    const own = ++id;
    page.tells("schematic", { id: own, path: at, ...more });
    return (
      await until(
        () => page.says.find((one) => one.type === "answer" && one.id === own),
        "the answer",
      )
    ).answer;
  };
}
const copiesOf = (bridge) =>
  bridge.lines
    .map((line) => (/^if\(.*CwbCopy\("[^"]*" "([^"]*)" "[^"]*" (nil|')/.exec(line) || []).slice(1))
    .filter((one) => one.length)
    .map(([cell, known]) => (known === "nil" ? cell : `${cell}?`)); // ("cell?": is it still the same)

test("a schematic is copied from Virtuoso, kept, and copied again when it is another one", async (t) => {
  const { v, bridge, text: deck } = virtuoso();
  const { w, page, said } = await start(t, { files: { netlist: deck }, bridge });
  const ask = copyIn(page);
  const told = () =>
    page
      .all("copied")
      .filter(({ isStill }) => !isStill)
      .map(({ at }) => at);
  page.tells("look", { look: { isCopied: true } });
  // nobody is asked anything before the person has said that they want it, and it goes no further
  // without a yes
  assert.deepEqual(
    [await ask(""), w.boxes, bridge.lines],
    [
      {
        why: [
          "It is not copied from Virtuoso yet",
          "You have not allowed this program to speak to Virtuoso.",
        ],
      },
      [],
      [],
    ],
  );
  assert.deepEqual(
    [(await ask("", { isAsked: true })).why[1], w.boxes.map(({ text }) => text), copiesOf(bridge)],
    [
      "You have not allowed this program to speak to Virtuoso.",
      ["Show schematics in Virtuoso?"],
      [],
    ],
  );
  w.answers.push([/^Show schematics in Virtuoso/, "Connect"]);
  const { copy: top } = await ask("", { isAsked: true });
  assert.deepEqual(
    [
      top.lib,
      top.cell,
      top.view,
      top.isNewer,
      top.fault,
      top.parts
        .filter(({ label }) => /^I/.test(label))
        .map(({ label, elements }) => [label, ...elements]),
    ],
    [
      "comp_lib",
      "tb_comp",
      "schematic",
      true,
      undefined,
      [
        ["I0", "xi0"],
        ["I1<0:1>", "xi1<0>", "xi1<1>"],
      ],
    ],
  );
  assert.deepEqual(
    [said().at(-1), v.windows.length],
    ["Copying the schematic tb_comp from Virtuoso …", 0],
  ); // (it is not opened in a window there)
  // the level below it: nobody has to ask for that any more. It is there the second time without
  // Virtuoso
  const { copy: inner } = await ask("xi0");
  assert.deepEqual(
    [inner.cell, inner.parts.find(({ name }) => name === "mm7").label, copiesOf(bridge)],
    ["strongarm", "M7", ["tb_comp", "strongarm"]],
  );
  assert.equal((await ask("xi0")).copy.number, inner.number);
  assert.deepEqual(copiesOf(bridge), ["tb_comp", "strongarm"]);
  bridge.fault = "off";
  assert.equal((await ask("xi0", { isAsked: true })).copy.number, inner.number);
  await until(() => told().length, "the page hears of it");
  assert.deepEqual(
    [(await ask("xi0")).copy.fault[0], w.boxes.at(-1).text.split(".")[0]],
    ["Virtuoso is not connected", "Virtuoso is not connected"],
  );
  // it is the same as before, and then it is another one
  await ask("xi0", { isAsked: true });
  await until(() => told().length === 2, "the page hears that it is not wrong any more");
  assert.deepEqual(
    [(await ask("xi0")).copy.fault, (await ask("xi0")).copy.number, copiesOf(bridge).at(-1)],
    [undefined, inner.number, "strongarm?"],
  );
  v.ask(
    'let((cv) cv = dbOpenCellViewByType("comp_lib" "strongarm" "schematic" nil "a") car(setof(i cv~>instances i~>name == "M7"))~>name = "M70")',
  );
  await ask("xi0", { isAsked: true });
  await until(() => told().length === 3, "the page hears of the change");
  const { copy: next } = await ask("xi0");
  assert.deepEqual(
    [next.isEdited, next.number === inner.number, next.differences.extra, next.differences.missing],
    [true, false, ["M70"], ["mm7"]],
  );
  await ask("xi0", { isAsked: true });
  // (one that is not saved is copied each time, and it was the same)
  await until(() => page.last("copied").isStill, "the page hears that nothing is new");
  assert.deepEqual([told().length, (await ask("xi0")).copy.number], [3, next.number]);
});

test("a copy from a Virtuoso that takes its time, from another library, and of what it cannot have", async (t) => {
  const { v, bridge, text } = virtuoso();
  const other = text
    .replace(/comp_lib/g, "my_lib")
    .replace("** Cell name: inv", "** Cell name: buf4");
  const near = bridge.near.bind(bridge);
  let held; // (what the bridge has got, and Virtuoso has not answered yet)
  bridge.near = async () => {
    const [all, fault] = await near();
    for (const one of all) {
      const { run } = one;
      one.run = async (line) => {
        if (held && /CwbCopy/.test(line)) await held.now;
        return run(line);
      };
    }
    return [all, fault];
  };
  const hold = () => {
    held = {};
    held.now = new Promise((done) => {
      held.end = () => {
        held = undefined;
        done();
      };
    });
    return held;
  };
  const { w, page, at } = await start(t, {
    files: {
      netlist: other,
      "bare.sp": "* t\nx1 a b inv\n.subckt inv a y\nm1 y a 0 0 nch\n.ends\n",
    },
    bridge,
    state: { circuit: { virtuoso: true, look: { isCopied: true } } },
  });
  const ask = copyIn(page);
  const told = () =>
    page
      .all("copied")
      .filter(({ isStill }) => !isStill)
      .map((one) => one.at);
  await until(() => page.last("light"), "that Virtuoso is there");
  // it does not know this library, and nobody is asked for another one before they want the copy
  assert.deepEqual(
    [(await ask("xi0")).why, w.boxes.filter(({ kind }) => kind === "showQuickPick")],
    [
      ["This Virtuoso does not know the library my_lib", "There is a cell strongarm in comp_lib."],
      [],
    ],
  );
  const one = hold();
  assert.deepEqual([await ask("xi0", { isAsked: true }), told()], [{ waits: true }, []]);
  w.answers.push([/^This Virtuoso does not know the library my_lib/, ({ rows }) => rows[0]]);
  one.end();
  await until(() => told().length, "the page hears that it is there");
  const { copy } = await ask("xi0");
  assert.deepEqual(
    [copy.lib, copy.said, copy.cell, told()],
    ["comp_lib", "my_lib", "strongarm", ["xi0"]],
  );
  // the one that was chosen counts for the others, too, and for the way to Virtuoso. It can be
  // chosen again
  assert.equal((await ask("")).copy.lib, "comp_lib");
  page.tells("virtuoso", { at: "xi0" });
  await until(() => v.windows.length, "the schematic in Virtuoso");
  assert.equal(
    (await ask("xi0", { isAsked: true, isOther: true })).why[1],
    "There is a cell strongarm in comp_lib.",
  );
  assert.match(
    (await ask("xi1<0>", { isAsked: true })).why[0],
    /^This Virtuoso does not know the library my_lib, and no other one has a cell buf4/,
  );
  // a netlist that nobody has written in Virtuoso, and one without the names of its schematics
  await w.circuit.open(at("bare.sp"));
  assert.deepEqual(
    [(await ask("")).why[0], (await ask("x1")).why],
    [
      "The netlist does not say which schematic this is",
      ["The netlist does not say from which library inv is", "There is a cell inv in comp_lib."],
    ],
  );
});

test("all schematics in one file, as they are in Virtuoso", async (t) => {
  const { bridge, text: deck } = virtuoso();
  const { w, page, at, said } = await start(t, {
    files: { netlist: deck.replace("mm8 outp clk", "mm8 outn clk") },
    bridge,
    state: { circuit: { virtuoso: true, look: { isCopied: true } } },
  });
  const save = async () => {
    w.answers.push([/^Save the/, () => w.vscode.Uri.file(at("all.html"))]);
    await w.run("circuit.document");
    return fs.readFileSync(at("all.html"), "utf8");
  };
  const titles = (text) =>
    [
      ...text.matchAll(/<h2>([^<]*)<small>([^<]*)<\/small>.*?<\/h2>(?:<p class="faint">([^<]*))?/g),
    ].map((found) => [found[1], found[2].split(" · ").pop(), found[3]]);
  const basis = (text) => /<p class="faint">([^<]*)/.exec(text)[1];
  await until(() => page.last("light"), "that Virtuoso is there");
  const text = await save();
  assert.deepEqual(
    [titles(text), copiesOf(bridge).sort()],
    [
      [
        ["Top level", "as comp_lib/tb_comp in Virtuoso", undefined],
        [
          "strongarm",
          "as comp_lib/strongarm in Virtuoso",
          "The schematic and the netlist are not the same: 1 pin on another net · The schematic is newer",
        ],
        ["inv", "as comp_lib/inv in Virtuoso", undefined],
      ],
      ["inv", "strongarm", "tb_comp"],
    ],
  );
  assert.match(basis(text), /^Each one is drawn as in Virtuoso/);
  assert.deepEqual(
    [
      text.match(/<svg /g).length,
      text.includes("Both are of minimum length"),
      /<a href="#c2"><g class="part block"/.test(text),
    ],
    [3, true, true],
  );
  assert.equal(said().at(-1), `The 3 schematics are saved: ${at("all.html")}`);
  // they are kept, so the next one needs no Virtuoso. In the own way it does not ask for them
  await save();
  page.tells("look", { look: { isCopied: false } });
  assert.deepEqual(
    [basis(await save()), copiesOf(bridge).length],
    [
      "Drawn from the netlist: the places of the devices are not those of the original schematic.",
      3,
    ],
  );
});

test("two versions of the netlist, both as the schematic is in Virtuoso", async (t) => {
  const { bridge, text: was } = virtuoso();
  const next = [
    ["\nmm7 ", "\nmm20 net1 clk gnd! gnd! nch w=2e-6 l=30e-9 m=1\nc20 outp gnd! 5e-15\nmm7 "],
    ["\nmm9 outn clk vdd! vdd! pch l=30e-9 w=1e-6 m=1", ""],
    ["nch l=60e-9 w=6e-6 m=1", "nch l=60e-9 w=9e-6 m=1"],
  ].reduce((text, [from, to]) => {
    assert.ok(text.includes(from), from);
    return text.replace(from, to);
  }, was);
  const { w, page, at } = await start(t, {
    files: { netlist: next, was },
    bridge,
    state: { circuit: { virtuoso: true, look: { isCopied: true } } },
  });
  const ask = copyIn(page);
  const addedIn = ({ copy }) =>
    copy.parts.filter(({ isAdded }) => isAdded).map(({ label }) => label);
  const goneIn = ({ copy }) => copy.parts.filter(({ gone }) => gone).map(({ label }) => label);
  await until(() => page.last("light"), "that Virtuoso is there");
  await w.run("circuit.compareWith", w.vscode.Uri.file(at("was")));
  await until(() => (page.last("changes") || {}).changes, "the comparison");
  const rows = [
    { element: "c20", is: "new" },
    { element: "mm20", is: "new" },
    { element: "mm9", is: "gone" },
  ];
  const [now, before] = [
    await ask("xi0", { isAsked: true, rows }),
    await ask("xi0", { isBefore: true, rows }),
  ];
  assert.deepEqual(
    [
      addedIn(now),
      goneIn(now),
      addedIn(before),
      goneIn(before),
      now.copy.number === before.copy.number,
    ],
    [["C20", "M20"], ["M9"], [], [], true],
  );
  const placesOf = ({ copy }) =>
    new Map(copy.parts.map(({ label, at: place }) => [label, String(place)]));
  const there = placesOf(before);
  assert.deepEqual(
    [...placesOf(now)]
      .filter(([label, place]) => there.get(label) !== place)
      .map(([label]) => label),
    ["C20", "M20"],
  );
  // in one file: what is new and what is gone is marked there, and it is no fault that the
  // schematic does not have it
  w.answers.push([/^Save the/, () => w.vscode.Uri.file(at("all.html"))]);
  await w.run("circuit.document");
  const text = fs.readFileSync(at("all.html"), "utf8");
  const [, inner] = /(<section id="c2".*?<\/section>)/s.exec(text);
  assert.deepEqual(
    [
      [...inner.matchAll(/class="halo ([a-z]+)"/g)].map(([, is]) => is).sort(),
      inner.match(/class="wire added"/g).length,
      inner.includes("are not the same"),
      /different from was/i.test(inner),
    ],
    [["changed", "gone", "new", "new"], 4, false, true],
  );
});

test("a file with all schematics when Virtuoso does not answer any more", async (t) => {
  const { bridge, text: deck } = virtuoso();
  const { w, page, at } = await start(t, {
    files: { netlist: deck },
    bridge,
    state: { circuit: { virtuoso: true, look: { isCopied: true } } },
  });
  await until(() => page.last("light"), "that Virtuoso is there");
  bridge.fault = "slow"; // (it has copied the first one, and nobody has heard of it)
  w.answers.push([/^Save the/, () => w.vscode.Uri.file(at("all.html"))]);
  await w.run("circuit.document");
  assert.deepEqual(
    [
      copiesOf(bridge).length,
      fs.readFileSync(at("all.html"), "utf8").includes("in Virtuoso"),
      w.boxes.filter(({ kind }) => kind === "showWarningMessage"),
    ],
    [1, false, []],
  ); // (it is not asked for each of the others)
});

test("the list for Virtuoso: forgotten, taken back, and compared with another netlist", async (t) => {
  const { bridge, text } = virtuoso();
  const wide = text.replace("nch l=30e-9 w=4e-6 m=2", "nch l=30e-9 w=8e-6 m=2");
  const { w, page, at } = await start(t, {
    files: { netlist: wide, was: text, "notes.sp": "* no schematic\nR1 a 0 1\n" },
    first: [],
    bridge,
    state: { circuit: { virtuoso: true, virtuosoUpdate: true } },
  });
  const is = (one, what) =>
    until(() => {
      const { ahead } = page.last("ahead") || {};
      return ahead && !ahead.now && !ahead.atWork && one(ahead) && ahead;
    }, what);
  const ask = (what, more) => page.tells("ahead", { do: what, ...more });
  fs.utimesSync(at("netlist"), new Date("2025-03-03T10:12:45"), new Date("2025-03-03T10:12:45"));
  await w.circuit.open(at("netlist"));
  await is((ahead) => ahead.count === 0, "that nothing is different");
  w.answers.push([/^The netlist as Virtuoso wrote it/, [w.vscode.Uri.file(at("notes.sp"))]]);
  ask("base");
  await until(
    () => w.boxes.some(({ text: said }) => /^notes\.sp was not written by Virtuoso/.test(said)),
    "the answer",
  );
  w.answers.push([/^The netlist as Virtuoso wrote it/, [w.vscode.Uri.file(at("was"))]]);
  ask("base");
  await is((ahead) => ahead.count === 1, "the change");
  ask("look");
  await is((ahead) => ahead.sheets[0].isLooked, "the look");
  ask("change", { skip: {} });
  const {
    unsaved: [{ id }],
  } = await is((ahead) => ahead.unsaved.length, "the change in Virtuoso");
  ask("back", { ids: [id] }); // (the person closes the question)
  await until(() => w.boxes.at(-1).text.startsWith("Discard all"), "the question");
  w.answers.push([/^Discard all/, "Discard Edits"]);
  ask("back", { ids: [id] });
  await is((ahead) => !ahead.unsaved.length, "that it is taken back");
  ask("show", { path: "xi0" });
  w.answers.push([/^Is the netlist right/, "Forget Them"]);
  ask("forget");
  await is((ahead) => !ahead.sheets.length, "that it is forgotten");
  w.focus(false);
  w.focus(true); // (it looks whether something was saved there: nothing is open)
});

// ------------------------------------------------------------------- for other plugins

test("what another plugin can ask and do", async (t) => {
  const { w, page, at } = await start(t);
  const { circuit } = w;
  const moves = [];
  t.after(() => circuit.leaveKeys(0));
  const moved = circuit.onDidMove(() => moves.push(circuit.state().level.path));
  assert.equal(await circuit.show("XNONE"), "no instance has this path");
  assert.equal(await circuit.show("XLDO", { net: "vfb" }), undefined);
  page.tells("picked", { at: "XLDO", parts: [], nets: [{ net: "vfb", full: "XLDO.vfb" }] });
  assert.deepEqual(
    [circuit.state().selected, moves],
    [{ parts: [], nets: [{ net: "vfb", full: "XLDO.vfb" }] }, ["XLDO", "XLDO"]],
  );
  moved.dispose();
  assert.equal(
    await circuit.show("XLDO.XAMP", { parts: ["MN1", "MN2"], nets: ["tail"] }, { isAlone: true }),
    undefined,
  );
  assert.deepEqual(
    [page.last("level").what, page.last("level").isAlone, circuit.state().selected],
    [{ parts: ["MN1", "MN2"], nets: ["tail"] }, true, { parts: [], nets: [] }],
  );
  await circuit.show("XLDO.XAMP", { parts: ["MN1"], nets: [] });
  assert.deepEqual(
    [page.last("select").what, page.last("select").isAlone],
    [{ part: "MN1" }, undefined],
  );
  const line = LDO.split("\n").findIndex((one) => one.startsWith("MNK s ckb")) + 1;
  await circuit.showLine({ file: at("ldo.sp"), line });
  assert.deepEqual(
    [page.last("level").level.cell, page.last("level").what],
    ["latch", { part: "MNK" }],
  );
  const editor = await w.show(at("ldo.sp"), { viewColumn: 2 });
  const placeOf = (...lines) => {
    w.select(editor, ...lines.map((one) => [one, one]));
    return circuit.placeOf(editor);
  };
  assert.deepEqual(
    [
      (await placeOf(line)).what,
      await placeOf(1),
      (await placeOf(lineOf("MN1 mirror"), lineOf("MN0 tail"))).what,
    ],
    [{ part: "MNK" }, undefined, { parts: ["MN1", "MN0"], nets: [] }],
  );
  circuit.glance("XLDO", { part: "R1" });
  assert.deepEqual(page.last("glance"), { type: "glance", at: "XLDO", what: { part: "R1" } });
  let runs = 0;
  const offer = circuit.offer({ title: "Ask about it", key: "I", run: () => runs++ });
  assert.deepEqual(page.last("offers").offers, [["Ask about it", "I", undefined]]);
  page.tells("offer", { number: 0 });
  assert.equal(runs, 1);
  offer.dispose();
  assert.deepEqual(page.last("offers").offers, []);
  assert.deepEqual(
    [typeof circuit.library().Words.names, (await circuit.ask("files"))[0]],
    ["function", at("ldo.sp")],
  );
});

test("the commands of the menu go to the page, which is opened for them", async (t) => {
  const { w, page } = await start(t);
  await w.run("circuit.checks");
  assert.deepEqual(page.last("do"), { type: "do", command: "checks", isOpened: false });
  await w.window.tabGroups.close(w.groups[0].tabs[0]);
  await w.run("circuit.help");
  const again = w.pages["circuit.schematic"];
  assert.notEqual(again, page);
  assert.deepEqual(
    [again.last("do"), again.last("level").deck],
    [{ type: "do", command: "help", isOpened: true }, "ldo.sp"],
  );
  const { commands, menus } = require("../package.json").contributes;
  const titles = commands.map(({ command }) => command);
  assert.deepEqual(
    [
      titles.filter((name) => !w.commands.has(name)),
      Object.values(menus)
        .flat()
        .filter(({ command }) => !titles.includes(command)),
    ],
    [[], []],
  );
});
