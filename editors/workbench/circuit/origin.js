// Which schematic a part of a netlist was written from. The netlister of Virtuoso says it in
// comments above each cell, and above the elements of the top level:
//   hspiceD  ** Library name: analog_top CDL * Library Name: analog_top ** Cell name: comp * Cell
//            Name: comp ** View name: schematic * View Name: schematic
const fs = require("fs");

const SAYS =
  /^[ \t]*(?:\*+|\$+|\/\/+)[ \t]*(design[ \t]+)?(library|cell|view)[ \t]*name[ \t]*:[ \t]*(\S+)/gim;
const KEY = { library: "lib", cell: "cell", view: "view" };
const CELL = /^[ \t]*\.(?:subckt|macro)(?:[ \t]*\r?\n[ \t]*\+[ \t]*|[ \t]+)([^\s'"=(),]+)/i;
const CELLS = new RegExp(CELL.source, "gim"); // (the name can be in the next line)

// The first statement at or behind `at`, over comments and empty lines
function statementAt(text, at) {
  for (;;) {
    const end = text.indexOf("\n", at);
    const line = text.slice(at, end < 0 ? undefined : end);
    if (end < 0 || !/^\s*([*$].*|\/\/.*)?\r?$/.test(line)) return at;
    at = end + 1;
  }
}

// { cells: [{ name, line, lib, cell, view }], top: { lib, cell, view } }; `name` and `line` are
// those of .subckt
function originsIn(text) {
  const cells = new Map();
  const design = {};
  let own = {};
  let top;
  SAYS.lastIndex = 0;
  for (let m; (m = SAYS.exec(text));) {
    const key = KEY[m[2].toLowerCase()];
    if (m[1]) {
      design[key] = m[3];
      continue;
    }
    if (key in own) own = {}; // the next one begins
    own[key] = m[3];
    if (!own.cell) continue;
    const at = statementAt(text, text.indexOf("\n", SAYS.lastIndex) + 1 || text.length);
    const cell = CELL.exec(text.slice(at, at + 2000));
    if (cell) cells.set(at, { ...own, name: cell[1] });
    else top = { ...own };
  }
  return { cells: inLines(text, cells), top: top || (design.cell ? design : undefined) };
}
// Map(place in the text: a cell) => the cells with their lines
function inLines(text, cells) {
  let line = 1;
  let counted = 0;
  return [...cells].map(([at, one]) => {
    for (let k = text.indexOf("\n", counted); k >= 0 && k < at; k = text.indexOf("\n", counted)) {
      [line, counted] = [line + 1, k + 1];
    }
    return { ...one, line };
  });
}
// The same for a text that was changed since Virtuoso wrote it as `was`, which goes before: a cell
// that somebody has put between the comments of another one and its .subckt is not that one
function originsSince(text, was) {
  const low = (one) => one.toLowerCase();
  const now = originsIn(text);
  const wrote = originsIn(was);
  const own = new Map(wrote.cells.map((one) => [low(one.name), one]));
  const all = inLines(
    text,
    new Map([...text.matchAll(CELLS)].map((m) => [m.index, { name: m[1] }])),
  );
  const names = new Set(all.map(({ name }) => low(name)));
  const isTaken = (one) =>
    wrote.cells.some(
      ({ name, lib, cell, view }) =>
        lib === one.lib && cell === one.cell && view === one.view && names.has(low(name)),
    );
  return {
    cells: all.flatMap(({ name, line }) => {
      const from =
        own.get(low(name)) || now.cells.find((one) => one.line === line && !isTaken(one));
      return from ? [{ ...from, name, line }] : [];
    }),
    top: wrote.top || now.top,
  };
}

// Remembers what it has read, while the file is the same. `base` (base.js) knows netlists as
// Virtuoso wrote them
class Origins {
  constructor(base) {
    Object.assign(this, { base, known: new Map() });
  }
  forget(file) {
    this.known.delete(file);
  }
  async of(file) {
    const { mtimeMs, size } = await fs.promises.stat(file);
    const last = this.known.get(file);
    if (last && last.mtimeMs === mtimeMs && last.size === size) return last.all;
    const text = await fs.promises.readFile(file, "latin1");
    const was = this.base && (await this.base.wrote(file, text));
    const all = was === undefined || was === text ? originsIn(text) : originsSince(text, was);
    this.known.set(file, { mtimeMs, size, all });
    return all;
  }
  // Of the cell that begins at a line of a file; without a line: of the top level of that netlist
  async at(file, line) {
    const { cells, top } = await this.of(file);
    return line ? cells.find((one) => one.line === line) : top;
  }
  // The cell of the netlist that was written from a schematic: { file, name, line, lib }, { file,
  // isTop, lib } or undefined. A netlist of a colleague can have it from another library: then it
  // is that one
  async find(files, { lib, cell, view }) {
    const found = [];
    const rank = (one) => 2 * (one.lib === lib) + (one.view === view);
    for (const file of files) {
      const { cells, top } = await this.of(file).catch(() => ({ cells: [] }));
      found.push(
        ...[...cells, ...(top ? [{ ...top, isTop: true }] : [])]
          .filter((one) => one.cell === cell)
          .map((one) => ({ ...one, file })),
      );
    }
    return found.sort((a, b) => rank(b) - rank(a))[0];
  }
}

module.exports = { originsIn, originsSince, Origins };
