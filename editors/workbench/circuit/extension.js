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

function activate(context) {
  const settings = vscode.workspace.getConfiguration("circuit");
  const tool = settings.get("engine") || context.asAbsolutePath("bin/circuit-engine");
  let deck; // the netlist that is open, and the engine that has read it
  let engine;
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

  async function showSource(line) {
    const file = level.file || deck;
    probing = true;
    const document = await vscode.workspace.openTextDocument(file);
    const editor = await vscode.window.showTextDocument(document, { viewColumn: vscode.ViewColumn.Two, preserveFocus: true, preview: false });
    const at = document.lineAt((line || 1) - 1).range;
    editor.selection = new vscode.Selection(at.start, at.start);
    editor.setDecorations(mark, line ? [at] : []);
    editor.revealRange(at, vscode.TextEditorRevealType.InCenter);
    setTimeout(() => (probing = false), 150);
  }

  function open() {
    if (panel) return panel.reveal(vscode.ViewColumn.One, true);
    const media = vscode.Uri.joinPath(context.extensionUri, "media");
    panel = vscode.window.createWebviewPanel("circuit.schematic", "Schematic", { viewColumn: vscode.ViewColumn.One, preserveFocus: true }, { enableScripts: true, retainContextWhenHidden: true, localResourceRoots: [media] });
    const uri = (name) => panel.webview.asWebviewUri(vscode.Uri.joinPath(media, name));
    panel.iconPath = vscode.Uri.joinPath(media, "circuit.svg");
    panel.webview.html = `<!doctype html><html><head><meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${panel.webview.cspSource} 'unsafe-inline'; script-src ${panel.webview.cspSource} 'unsafe-eval';">
<link rel="stylesheet" href="${uri("canvas.css")}"></head><body><nav id="crumbs"></nav><svg id="sheet" tabindex="0"></svg><footer id="note"></footer>
<script src="${uri("elk.bundled.js")}"></script><script src="${uri("canvas.js")}"></script></body></html>`;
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
    panel.webview.postMessage({ type: "level", level: count > 100000 ? { ...level, elements: [], count } : { ...level, count }, deck: path.basename(deck) });
  }

  async function go(at) {
    if (!at && home) at = level ? level.top : home; // above a top cell there is nothing
    const answer = await engine.ask("children", at);
    if (answer.error) return vscode.window.showWarningMessage(`${at}: ${answer.error}`);
    level = answer;
    open();
    const cell = level.path === level.top ? "" : level.cell;
    panel.title = level.path ? `${level.path.split(".").pop()}${cell ? " : " + cell : ""}` : path.basename(deck);
    send();
    inspect();
    where.text = `$(circuit-board) ${level.path || "top level"}${cell ? "  :  " + cell : ""}`;
    where.command = "circuit.go";
    where.show();
    if (level.path) {
      const node = await hierarchy.find(level.path);
      if (node && tree.visible) await tree.reveal(node, { select: true, focus: false, expand: false });
    }
    await showSource(level.line);
  }

  // Opens a netlist: the hierarchy left, the inspector right, the drawing and its source between them
  async function openNetlist(file, at = "") {
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: "Open Netlist", filters: { Netlists: ["sp", "spi", "spice", "hsp", "cir", "ckt", "cdl", "net", "netlist", "spf", "dspf"], "All files": ["*"] } })) || [];
      if (!picked) return;
      file = picked;
    }
    const next = new Engine(tool, typeof file === "string" ? file : file.fsPath);
    const all = await vscode.window.withProgress({ location: vscode.ProgressLocation.Notification, title: `Reading ${path.basename(next.process.spawnargs[1])}` }, () => next.ask("cells"));
    if (all.error) return void vscode.window.showErrorMessage(`The netlist was not opened: ${all.error}`);
    const top = await next.ask("children", "");
    if (engine) engine.dispose();
    engine = next;
    deck = next.process.spawnargs[1];
    level = undefined;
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
    await vscode.commands.executeCommand("workbench.view.extension.circuit");
    await vscode.commands.executeCommand("workbench.view.extension.circuitInspector");
    await go(at);
  }

  context.subscriptions.push(
    vscode.commands.registerCommand("circuit.openNetlist", (file) => openNetlist(file)),
    vscode.commands.registerCommand("circuit.open", () => go(level ? level.path : "")),
    vscode.commands.registerCommand("circuit.up", () => level && go(above(level.path))),
    vscode.commands.registerCommand("circuit.go", async (at) => {
      if (at === undefined) at = await vscode.window.showInputBox({ prompt: "Instance path", value: level && level.path });
      if (at !== undefined) await go(at);
    }),
    tree.onDidChangeSelection(({ selection: [node] }) => {
      if (node && node.cell && (!level || node.path !== level.path)) go(node.path);
    }),
    // A cursor on a line of the open level selects its element on the canvas
    vscode.window.onDidChangeTextEditorSelection(({ textEditor, selections }) => {
      if (probing || !panel || !level || textEditor.document.uri.fsPath !== (level.file || deck)) return;
      const element = level.elements.find((e) => e.line === selections[0].active.line + 1);
      if (!element) return;
      inspect(element);
      panel.webview.postMessage({ type: "select", name: element.name });
    }));

  const first = settings.get("netlist") || process.env.CIRCUIT_NETLIST;
  if (first) openNetlist(first, process.env.CIRCUIT_AT);
}

module.exports = { activate };
