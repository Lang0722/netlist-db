// The hierarchy of a netlist by instance path, a drawn schematic of the level
// that is open, its netlist source, and an inspector. Only the public plugin
// API is used, so the same files also run in an unmodified VS Code.
const vscode = require("vscode");
const path = require("path");
const { spawn } = require("child_process");

// One live engine process: a question in, its JSON answer out, in order
class Engine {
  constructor(tool, deck) {
    this.waiting = [];
    this.rest = []; // the parts of an answer that has no end yet
    this.said = "";
    this.process = spawn(tool, [deck], { stdio: ["pipe", "pipe", "pipe"] });
    this.process.stderr.on("data", (text) => (this.said = (this.said + text).slice(-400)));
    this.process.stdin.on("error", () => {});
    const over = (why) => {
      this.failed = why;
      for (const done of this.waiting.splice(0)) done({ error: why });
    };
    this.process.on("error", (e) => over(e.message));
    this.process.on("close", () => over(this.said.trim() || "the engine stopped"));
    this.process.stdout.setEncoding("utf8");
    this.process.stdout.on("data", (text) => {
      const lines = text.split("\n");
      for (const end of lines.slice(0, -1)) {
        this.waiting.shift()(JSON.parse(this.rest.join("") + end));
        this.rest = [];
      }
      this.rest.push(lines[lines.length - 1]);
    });
  }
  ask(...fields) {
    if (this.failed) return Promise.resolve({ error: this.failed });
    return new Promise((done) => {
      this.waiting.push(done);
      this.process.stdin.write(fields.join("\t") + "\n");
    });
  }
  dispose() {
    this.process.kill();
  }
}

const count = (n) =>
  n >= 1e9 ? (n / 1e9).toFixed(2) + "G" : n >= 1e6 ? (n / 1e6).toFixed(n < 1e7 ? 2 : 1) + "M" : n >= 1e4 ? (n / 1e3).toFixed(0) + "k" : String(n);
const join = (above, name) => (above ? above + "." + name : name);
const above = (at) => at.slice(0, Math.max(0, at.lastIndexOf(".")));

// Neighbours of one cell whose names differ in the last number: `XPAD<0:199>`
function grouped(rows, least) {
  const groups = new Map();
  for (const row of rows) {
    const m = /^(.*?)(\d+)$/.exec(row.name);
    const key = m && row.cell ? m[1] + "\t" + row.cell : row.name;
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push(row);
  }
  return [...groups.values()].flatMap((g) => (g.length < least ? g : [{ group: g }]));
}

class Hierarchy {
  constructor() {
    this.changed = new vscode.EventEmitter();
    this.onDidChangeTreeData = this.changed.event;
    this.nodes = new Map(); // by lower-case path: the tree wants the same objects again
  }
  show(engine) {
    this.engine = engine;
    this.nodes.clear();
    this.changed.fire();
  }
  async getChildren(node) {
    if (!this.engine) return [];
    if (node && node.group) return node.group;
    const at = node ? node.path : "";
    const level = await this.engine.ask("children", at);
    const rows = level.elements.filter((e) => e.kind === "instance");
    for (const row of rows) {
      row.path = join(level.path, row.name);
      row.parent = node;
    }
    const shown = grouped(rows, 12);
    for (const one of shown) {
      if (!one.group) continue;
      one.parent = node;
      const [first, last] = [one.group[0].name, one.group[one.group.length - 1].name];
      one.name = first.replace(/\d+$/, "") + "<" + /\d+$/.exec(first)[0] + ":" + /\d+$/.exec(last)[0] + ">";
      for (const row of one.group) row.parent = one;
    }
    for (const row of rows) this.nodes.set(row.path.toLowerCase(), row);
    return shown;
  }
  getParent(node) {
    return node.parent;
  }
  getTreeItem(node) {
    const { None, Collapsed } = vscode.TreeItemCollapsibleState;
    const item = new vscode.TreeItem(node.name, node.group || node.inside ? Collapsed : None);
    const of = node.group ? node.group[0] : node;
    const isTop = node.path === node.cell; // a top cell, which has no instance name
    item.id = (node.group ? "group " : "") + (node.group ? of.path : node.path);
    if (!of.cell) {
      item.description = `${of.model || "its cell"} is not defined`;
      item.iconPath = new vscode.ThemeIcon("warning", new vscode.ThemeColor("list.warningForeground"));
      return item;
    }
    item.description = (isTop ? "" : of.cell + (node.group ? " ×" + node.group.length : "") + "  ") + count(of.mosfets * (node.group ? node.group.length : 1));
    item.tooltip = `${of.path}\n${isTop ? "top cell" : "cell " + of.cell}\n${of.mosfets.toLocaleString("en-US")} MOSFETs below`;
    item.iconPath = new vscode.ThemeIcon(node.group ? "layers" : node.inside ? "symbol-class" : "symbol-field");
    return item;
  }
  // The tree node of a path, after its levels are read
  async find(at) {
    if (!this.nodes.size) await this.getChildren();
    let node;
    const names = at.split(".");
    for (let k = 1; k <= names.length; k++) {
      const key = names.slice(0, k).join(".").toLowerCase();
      if (!this.nodes.has(key)) await this.getChildren(node);
      node = this.nodes.get(key);
      if (!node) return undefined;
    }
    return node;
  }
}

class Rows {
  constructor() {
    this.changed = new vscode.EventEmitter();
    this.onDidChangeTreeData = this.changed.event;
    this.rows = [];
  }
  show(rows) {
    this.rows = rows;
    this.changed.fire();
  }
  getChildren(row) {
    return row ? row.rows : this.rows;
  }
  getTreeItem(row) {
    const { None, Expanded } = vscode.TreeItemCollapsibleState;
    const item = new vscode.TreeItem(row.label, row.rows ? Expanded : None);
    item.description = row.text;
    item.tooltip = row.text ? `${row.label}: ${row.text}` : row.label;
    if (row.icon) item.iconPath = new vscode.ThemeIcon(row.icon, row.color && new vscode.ThemeColor(row.color));
    if (row.go !== undefined) {
      item.tooltip += `\nfirst instance: ${row.go}`;
      item.command = { command: "circuit.go", title: "Go to Instance", arguments: [row.go] };
    }
    return item;
  }
}

const engineering = (x) => {
  if (!x) return "0";
  const power = Math.floor(Math.log10(Math.abs(x)) / 3 + 1e-9);
  const unit = { "-5": "f", "-4": "p", "-3": "n", "-2": "u", "-1": "m", 0: "", 1: "k", 2: "M", 3: "G" }[power];
  return unit === undefined ? x.toPrecision(4) : +(x / 1000 ** power).toPrecision(4) + unit;
};

// VS Code knows a netlist by the ending of its name. This one can have another, or none
const asNetlist = async (document) => {
  if (document.languageId !== "plaintext") return document;
  return vscode.languages.setTextDocumentLanguage(document, "spice").then((d) => d, () => document); // (a folder without trust has no such language)
};

function activate(context) {
  const settings = vscode.workspace.getConfiguration("circuit");
  const tool = settings.get("engine") || context.asAbsolutePath("bin/circuit-engine");
  let deck; // the netlist that is open, and the engine that has read it
  let engine;
  let coming; // the engine that is reading
  let files = new Set(); // all files of the netlist
  let home; // where to start in a netlist of definitions alone (a CDL export, a library): its largest top cell
  context.subscriptions.push({ dispose: () => engine && engine.dispose() });
  const hierarchy = new Hierarchy();
  const inspector = new Rows();
  const cells = new Rows();
  const tree = vscode.window.createTreeView("circuit.hierarchy", { treeDataProvider: hierarchy, showCollapseAll: true });
  const where = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left, 100);
  const mark = vscode.window.createTextEditorDecorationType({
    isWholeLine: true,
    backgroundColor: new vscode.ThemeColor("editor.findMatchHighlightBackground"),
    overviewRulerColor: new vscode.ThemeColor("charts.yellow"),
  });
  context.subscriptions.push(tree, where, mark,
    vscode.window.createTreeView("circuit.inspector", { treeDataProvider: inspector }),
    vscode.window.createTreeView("circuit.cells", { treeDataProvider: cells }));

  let panel;
  let isReady = false; // the canvas of the panel listens
  let level; // the answer for the level that is open
  let place = ""; // where the user went: `level` is above it while the netlist does not have the instance
  let probing = false; // the source is moved by a click on the canvas

  const pins = (list) => list.map(([pin, net, way]) => ({ label: pin, text: net, icon: way === "in" ? "arrow-right" : way === "out" ? "arrow-left" : way === "supply" ? "plug" : "circle-small" }));

  function inspect(element) {
    if (!element) {
      inspector.show([
        { label: level.cell || path.basename(deck), icon: "symbol-class", text: !level.path ? "top level" : level.path === level.top ? "top cell" : level.path, rows: [
          { label: "MOSFETs below", text: level.mosfets.toLocaleString("en-US") },
          { label: `copies in the ${level.top ? "file" : "chip"}`, text: level.copies.toLocaleString("en-US") },
          { label: "elements", text: String(level.elements.length) }] },
        ...(level.ports.length ? [{ label: "Ports", icon: "plug", text: level.path === level.top ? "" : "port → net above", rows: pins(level.ports) }] : []),
      ]);
      return;
    }
    const about = [];
    if (element.cell) {
      about.push({ label: "cell", text: element.cell }, { label: "MOSFETs below", text: element.mosfets.toLocaleString("en-US") });
    }
    if (element.model) about.push({ label: "model", text: element.model });
    for (const [name, value] of Object.entries(element.params || {})) about.push({ label: name, text: engineering(value) });
    inspector.show([
      { label: element.name, icon: element.cell ? "symbol-class" : "symbol-field", text: join(level.path, element.name), rows: about },
      { label: "Pins", icon: "plug", text: "pin → net", rows: pins(element.pins) },
    ]);
  }

  // A drawing is wide, and so are the lines of a netlist: the source is below the drawing. If there are two editor
  // groups already, they stay where the user has put them.
  const makeRoom = async () => {
    if (vscode.window.tabGroups.all.length < 2) await vscode.commands.executeCommand("vscode.setEditorLayout", { orientation: 1, groups: [{ size: 0.65 }, { size: 0.35 }] });
  };

  async function showSource(line) {
    const uri = vscode.Uri.file(level.file);
    const place = { viewColumn: vscode.ViewColumn.Two, preserveFocus: true, preview: false };
    await makeRoom();
    if ((await vscode.workspace.fs.stat(uri)).size > 50 * 2 ** 20) { // VS Code shows such a file, but hands it to no plugin
      const start = new vscode.Position((line || 1) - 1, 0);
      return vscode.commands.executeCommand("vscode.open", uri, { ...place, selection: new vscode.Range(start, start) });
    }
    probing = true;
    const document = await asNetlist(await vscode.workspace.openTextDocument(uri));
    const editor = await vscode.window.showTextDocument(document, place);
    const at = document.lineAt(Math.min(line || 1, document.lineCount) - 1).range; // (it can have edits that are not saved)
    editor.selection = new vscode.Selection(at.start, at.start);
    editor.setDecorations(mark, line ? [at] : []);
    editor.revealRange(at, vscode.TextEditorRevealType.InCenter);
    setTimeout(() => (probing = false), 150);
  }

  // `restored`: the panel of the last session, in its place
  function open(restored) {
    if (panel) return restored ? restored.dispose() : panel.reveal(vscode.ViewColumn.One, true);
    const media = vscode.Uri.joinPath(context.extensionUri, "media");
    const options = { enableScripts: true, localResourceRoots: [media] };
    if (restored) restored.webview.options = options;
    panel = restored || vscode.window.createWebviewPanel("circuit.schematic", "Schematic", { viewColumn: vscode.ViewColumn.One, preserveFocus: true }, { ...options, retainContextWhenHidden: true });
    const uri = (name) => panel.webview.asWebviewUri(vscode.Uri.joinPath(media, name));
    panel.iconPath = vscode.Uri.joinPath(media, "circuit.svg");
    panel.webview.html = `<!doctype html><html><head><meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${panel.webview.cspSource} 'unsafe-inline'; script-src ${panel.webview.cspSource} 'unsafe-eval';">
<link rel="stylesheet" href="${uri("canvas.css")}"></head><body><nav id="crumbs"></nav><svg id="sheet" tabindex="0"></svg><footer id="note">Reading the netlist …</footer>
<script src="${uri("elk.bundled.js")}"></script><script src="${uri("schematic.js")}"></script><script src="${uri("canvas.js")}"></script></body></html>`;
    isReady = false;
    panel.onDidDispose(() => (panel = undefined));
    panel.webview.onDidReceiveMessage(async (m) => {
      if (m.type === "ready") isReady = true;
      if (!level) return;
      if (m.type === "ready") send();
      if (m.type === "go") go(m.path);
      if (m.type === "select") {
        const element = level.elements.find((e) => e.name === m.name);
        inspect(element);
        showSource(element ? element.line : level.line);
      }
    });
  }

  function send() {
    if (!panel || !isReady || !level) return;
    // A flat netlist has no drawing, and its elements would keep the canvas busy for half a minute
    const count = level.elements.length;
    panel.webview.postMessage({ type: "level", level: count > 100000 ? { ...level, elements: [], count } : { ...level, count }, deck: path.basename(deck), state: { deck, at: level.path } });
  }

  // The element on the line of the cursor is selected in the drawing too
  function follow(editor) {
    if (probing || !panel || !level || !editor || editor.document.uri.fsPath !== level.file) return;
    const element = level.elements.find((e) => e.line === editor.selection.active.line + 1);
    if (!element) return;
    inspect(element);
    panel.webview.postMessage({ type: "select", name: element.name });
  }

  // Opens the level `at`. `again`: the netlist was read again, and the user is at work in one of its files
  async function go(at, again) {
    if (!at && home) at = level ? level.top : home; // above a top cell there is nothing
    const answer = await engine.ask("children", at);
    if (answer.error) return vscode.window.showWarningMessage(`${at}: ${answer.error}`);
    level = { ...answer, file: answer.file || deck };
    if (!again) place = level.path;
    if (!again) {
      await makeRoom();
      open();
    }
    const cell = level.path === level.top ? "" : level.cell;
    if (panel) panel.title = level.path ? `${level.path.split(".").pop()}${cell ? " : " + cell : ""}` : path.basename(deck);
    send();
    inspect();
    where.text = `$(circuit-board) ${level.path || "top level"}${cell ? "  :  " + cell : ""}`;
    where.command = "circuit.go";
    where.show();
    if (level.path) {
      const node = await hierarchy.find(level.path);
      if (node && tree.visible) await tree.reveal(node, { select: true, focus: false, expand: false });
    }
    if (again) follow(vscode.window.activeTextEditor);
    else await showSource(level.line);
  }

  async function openNetlist(file, at = "") {
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: "Open Netlist", filters: { Netlists: ["sp", "spi", "spice", "hsp", "cir", "ckt", "cdl", "net", "netlist", "spf", "dspf"], "All files": ["*"] } })) || [];
      if (!picked) return;
      file = picked;
    }
    await read(typeof file === "string" ? path.resolve(file) : file.fsPath, at);
  }

  // Shows a netlist: the hierarchy left, the inspector right, the drawing and its source between them.
  // `again`: after a change of the one that is open; then the place stays, and so do the views and the cursor
  async function read(file, at, again) {
    if (coming && again && !coming.again) return; // another netlist is on its way
    if (coming) coming.dispose(); // (its answer is not used)
    const next = (coming = new Engine(tool, file));
    next.again = again;
    const { Notification, Window } = vscode.ProgressLocation;
    const all = await vscode.window.withProgress({ location: again ? Window : Notification, title: `Reading ${path.basename(file)}` }, () => next.ask("cells"));
    if (next !== coming) return;
    coming = undefined;
    if (all.error) return void vscode.window.showErrorMessage(`The netlist was not ${again ? "read again" : "opened"}: ${all.error}`);
    const top = await next.ask("children", "");
    files = new Set(await next.ask("files"));
    if (engine) engine.dispose();
    engine = next;
    deck = file;
    if (!again) level = undefined;
    vscode.workspace.textDocuments.filter((d) => files.has(d.uri.fsPath)).forEach(asNetlist);
    home = top.definitions && top.elements.reduce((most, cell) => (most && most.mosfets > cell.mosfets ? most : cell), undefined);
    home = home && home.name;
    tree.message = top.elements.length ? undefined : "This file has no cell and no element.";
    await vscode.commands.executeCommand("setContext", "circuit.isOpen", true);
    hierarchy.show(engine);
    const used = new Map(); // the engine tells a cell with other parameters apart, the list does not
    for (const c of all) {
      if (!c.copies || !c.mosfets || !c.first) continue;
      if (used.has(c.cell)) used.get(c.cell).copies += c.copies;
      else used.set(c.cell, { ...c });
    }
    const rows = [...used.values()].sort((a, b) => b.copies - a.copies);
    cells.show(rows.map((c) => ({ label: c.cell, text: `×${count(c.copies)}   ${count(c.mosfets)} MOS`, icon: "symbol-class", go: c.first })));
    if (again) {
      at = place;
      while (at && (await engine.ask("children", at)).error) at = above(at);
      return go(at || home || "", again);
    }
    await vscode.commands.executeCommand("workbench.view.extension.circuit");
    await vscode.commands.executeCommand("workbench.view.extension.circuitInspector");
    await go(at);
  }

  context.subscriptions.push(
    vscode.commands.registerCommand("circuit.openNetlist", (file) => openNetlist(file)),
    vscode.commands.registerCommand("circuit.readAgain", () => deck && read(deck, "", true)),
    vscode.workspace.onDidSaveTextDocument((document) => files.has(document.uri.fsPath) && read(deck, "", true)),
    vscode.workspace.onDidOpenTextDocument((document) => files.has(document.uri.fsPath) && asNetlist(document)),
    vscode.window.registerWebviewPanelSerializer("circuit.schematic", {
      async deserializeWebviewPanel(restored, state) { // the drawing was open at the end of the last session
        if (context.workspaceState.get("isInFront")) vscode.commands.executeCommand("workbench.view.extension.circuit"); // VS Code starts with the Explorer
        open(restored);
        if (state && !level) {
          place = state.at;
          await read(state.deck, "", true);
        }
        if (!level) restored.dispose(); // (its netlist is gone, or another one is on its way)
      },
    }),
    vscode.commands.registerCommand("circuit.open", () => go(level ? level.path : "")),
    vscode.commands.registerCommand("circuit.up", () => level && go(above(level.path))),
    vscode.commands.registerCommand("circuit.go", async (at) => {
      if (at === undefined) at = await vscode.window.showInputBox({ prompt: "Instance path", value: level && level.path });
      if (at !== undefined) await go(at);
    }),
    tree.onDidChangeVisibility(({ visible }) => context.workspaceState.update("isInFront", visible)),
    tree.onDidChangeSelection(({ selection: [node] }) => {
      if (node && node.cell && (!level || node.path !== level.path)) go(node.path);
    }),
    vscode.window.onDidChangeTextEditorSelection(({ textEditor }) => follow(textEditor)));

  const first = settings.get("netlist") || process.env.CIRCUIT_NETLIST;
  if (first) openNetlist(first, process.env.CIRCUIT_AT);
}

module.exports = { activate };
