// The two lists on the left: the blocks of the netlist, one inside the other, and its cells.
const vscode = require("vscode");
const { whole, some, short } = require("./media/words");

const join = (above, name) => (above ? `${above}.${name}` : name);
const { None, Collapsed } = vscode.TreeItemCollapsibleState;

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
    const level = await this.engine.ask("children", node ? node.path : "");
    if (level.error) return [];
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
      one.name = `${first.replace(/\d+$/, "")}<${/\d+$/.exec(first)[0]}:${/\d+$/.exec(last)[0]}>`;
      for (const row of one.group) row.parent = one;
    }
    for (const row of rows) this.nodes.set(row.path.toLowerCase(), row);
    return shown;
  }
  getParent(node) {
    return node.parent;
  }
  getTreeItem(node) {
    const item = new vscode.TreeItem(node.name, node.group || node.inside ? Collapsed : None), times = node.group ? node.group.length : 1;
    const of = node.group ? node.group[0] : node, isTop = node.path === node.cell; // a top cell has no instance name
    item.id = (node.group ? "group " : "") + of.path;
    if (!of.cell) {
      item.description = `${of.model || "its cell"} is missing`;
      item.tooltip = `The netlist does not have the cell ${of.model || "of this block"}`;
      item.iconPath = new vscode.ThemeIcon("warning", new vscode.ThemeColor("list.warningForeground"));
      return item;
    }
    item.description = [isTop ? "" : of.cell + (node.group ? ` ×${times}` : ""), of.mosfets ? `${short(of.mosfets * times)} MOS` : ""].filter(Boolean).join(" · ");
    item.tooltip = `${of.path}\n${isTop ? "top cell" : `cell ${of.cell}`}, ${some(of.mosfets, "transistor")}`;
    item.iconPath = new vscode.ThemeIcon(node.group ? "layers" : "chip");
    if (!node.group) item.command = { command: "circuit.go", title: "Show", arguments: [node.path] };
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

// `rows`: the answer to `cells`. A click goes to the first instance of the cell
class Cells {
  constructor() {
    this.changed = new vscode.EventEmitter();
    this.onDidChangeTreeData = this.changed.event;
    this.rows = [];
  }
  show(rows) {
    const used = new Map(); // the engine tells a cell with other parameters apart, the list does not
    for (const c of rows) {
      if (!c.copies || !c.mosfets || !c.first) continue;
      if (used.has(c.cell)) used.get(c.cell).copies += c.copies;
      else used.set(c.cell, { ...c });
    }
    this.rows = [...used.values()].sort((a, b) => b.copies - a.copies);
    this.changed.fire();
  }
  getChildren(row) {
    return row ? [] : this.rows;
  }
  getTreeItem(row) {
    const item = new vscode.TreeItem(row.cell, None);
    item.description = `×${short(row.copies)} · ${short(row.mosfets)} MOS`;
    item.tooltip = `${row.cell}: used ${row.copies === 1 ? "once" : `${whole(row.copies)} times`}, ${some(row.mosfets, "transistor")} in each\nClick: show ${row.first}`;
    item.iconPath = new vscode.ThemeIcon("library");
    item.command = { command: "circuit.go", title: "Show", arguments: [row.first] };
    return item;
  }
}

module.exports = { Hierarchy, Cells, join };
