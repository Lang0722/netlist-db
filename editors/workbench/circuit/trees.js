// The two lists on the left: the blocks of the netlist, one inside the other, and its cells.
const vscode = require("vscode");
const { some, short, used, amperes } = require("./media/words");
const { currentsOf } = require("./media/schematic");

const join = (above, name) => (above ? `${above}.${name}` : name);
// (not a transistor of a PDK, `X1 d g s b nch_mac`)
const isBlock = (e) => e.kind === "instance" && !e.device;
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

// What is said of a cell, by its name in lower case, when the netlist is compared with another
// version
const DIFFERENT = new vscode.ThemeColor("charts.yellow");
const NEW = new vscode.ThemeColor("charts.green");
const marksOf = (changes) =>
  new Map(
    changes
      ? [
          ...changes.cells.map((c) => [c.cell.toLowerCase(), ["different", DIFFERENT]]),
          ...changes.new.map((c) => [c.cell.toLowerCase(), ["new", NEW]]),
        ]
      : [],
  );

class Hierarchy {
  constructor() {
    this.changed = new vscode.EventEmitter();
    this.onDidChangeTreeData = this.changed.event;
    this.nodes = new Map(); // by lower-case path: the tree wants the same objects again
    this.marks = new Map();
  }
  compare(changes) {
    this.marks = marksOf(changes);
    this.changed.fire();
  }
  // `engine`: also the same one again, when it has read an operating point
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
    const rows = level.elements.filter(isBlock);
    for (const row of rows) {
      row.path = join(level.path, row.name);
      row.parent = node;
    }
    const shown = grouped(rows, 12);
    const currents = level.volts ? currentsOf(level) : () => undefined;
    for (const one of shown) {
      one.current = currents(one.group || [one]);
      if (!one.group) continue;
      one.parent = node;
      const [first, last] = [one.group[0].name, one.group[one.group.length - 1].name];
      one.name = `${first.replace(/\d+$/, "")}<${/\d+$/.exec(first)[0]}:${/\d+$/.exec(last)[0]}>`;
      for (const row of one.group) row.parent = one;
    }
    for (const row of rows) this.nodes.set(row.path.toLowerCase(), row);
    return level.blocks > rows.length
      ? [...shown, { more: level.blocks - rows.length, parent: node }]
      : shown; // (src/view/navigator.h)
  }
  getParent(node) {
    return node.parent;
  }
  getTreeItem(node) {
    if (node.more) {
      return Object.assign(new vscode.TreeItem(`… ${some(node.more, "more block")}`, None), {
        tooltip: "Too many for this list. Find one by its name in the drawing (Ctrl+F)",
      });
    }
    const item = new vscode.TreeItem(node.name, node.group || node.inside ? Collapsed : None);
    const times = node.group ? node.group.length : 1;
    const of = node.group ? node.group[0] : node;
    const isTop = of.path === of.cell; // a top cell has no instance name
    item.id = (node.group ? "group " : "") + of.path;
    item.contextValue = node.group ? "group" : of.cell ? "cell" : "missing";
    if (!of.cell) {
      item.description = `${of.model || "its cell"} is missing`;
      item.tooltip = `The netlist does not have the cell ${of.model || "of this block"}`;
      item.iconPath = new vscode.ThemeIcon(
        "warning",
        new vscode.ThemeColor("list.warningForeground"),
      );
      return item;
    }
    const current = node.current === undefined ? "" : amperes(node.current, 3);
    const [words, color] = this.marks.get(of.cell.toLowerCase()) || [];
    item.description = [isTop ? "" : of.cell + (node.group ? ` ×${times}` : ""), words]
      .filter(Boolean)
      .join(" · "); // (the rest is in the tip: the names are what one looks for)
    item.tooltip = `${of.path}\n${isTop ? "top cell" : `cell ${of.cell}`}, ${some(of.mosfets, "transistor")}${current ? `\nSupply current at the operating point: ${current}` : ""}`;
    if (node.group || color) {
      item.iconPath = new vscode.ThemeIcon(node.group ? "layers" : "chip", color);
    }
    if (!node.group) {
      item.command = { command: "circuit.go", title: "Show", arguments: [node.path] };
    }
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

// `rows`: the answer to `cells`. A click goes to the first instance of the cell. Those that nothing
// uses, and those that stand for a device of the PDK, are in a group of their own at the end
const names = new Intl.Collator("en", { numeric: true, sensitivity: "base" });
class Cells {
  constructor() {
    this.changed = new vscode.EventEmitter();
    this.onDidChangeTreeData = this.changed.event;
    this.rows = [];
    this.marks = new Map();
  }
  compare(changes) {
    this.marks = marksOf(changes);
    this.changed.fire();
  }
  show(rows) {
    this.byName = [new Map(), new Map()]; // not used, used; by the name in lower case
    for (const c of rows) {
      const all = this.byName[c.copies ? 1 : 0];
      const key = c.cell.toLowerCase();
      if (all.has(key)) {
        all.get(key).copies += c.copies;
      } // (the same name can stand in several cells)
      else all.set(key, { ...c });
    }
    const [unused, inUse] = this.byName.map((all) =>
      [...all.values()].sort((a, b) => names.compare(a.cell, b.cell)),
    );
    const group = (name, icon, tooltip, inside) => {
      const one = { group: name, icon, tooltip, rows: inside };
      for (const row of inside) row.parent = one;
      return inside.length ? [one] : [];
    };
    this.rows = [
      ...inUse.filter((c) => !c.device),
      ...group(
        "Devices",
        "circuit-board",
        "Cells that stand for one device of the process",
        inUse.filter((c) => c.device),
      ),
      ...group(
        "Not used",
        "circle-slash",
        "The netlist defines these cells, but no block uses them",
        unused,
      ),
    ];
    this.changed.fire();
  }
  // The row of a cell. `isUsed`: whether the one that is used is meant, if there are two;
  // undefined: any
  find(name, isUsed) {
    const [unused, inUse] = this.byName || [];
    const key = name.toLowerCase();
    return (
      inUse &&
      ((isUsed !== false && inUse.get(key)) || (isUsed !== true && unused.get(key)) || undefined)
    );
  }
  getChildren(row) {
    return row ? row.rows || [] : this.rows;
  }
  getParent(row) {
    return row.parent;
  }
  getTreeItem(row) {
    if (row.group) {
      const item = new vscode.TreeItem(row.group, Collapsed);
      return Object.assign(item, {
        id: `group ${row.group}`,
        description: String(row.rows.length),
        tooltip: row.tooltip,
        iconPath: new vscode.ThemeIcon(row.icon),
      });
    }
    const item = new vscode.TreeItem(row.cell, None);
    const [words, color] = this.marks.get(row.cell.toLowerCase()) || [];
    item.description = [
      row.copies ? `×${short(row.copies)}` : "",
      row.mosfets ? `${short(row.mosfets)} MOS` : "",
      words,
    ]
      .filter(Boolean)
      .join(" · ");
    item.tooltip = `${row.cell}: ${used(row.copies)}, ${row.mosfets ? some(row.mosfets, "transistor") : "no transistors"}${row.copies > 1 ? " in each" : ""}\nClick: show its schematic`;
    item.iconPath = new vscode.ThemeIcon("library", color);
    item.contextValue = "cell";
    item.command = { command: "circuit.go", title: "Show", arguments: [row.first] };
    return item;
  }
}

module.exports = { Hierarchy, Cells, join };
