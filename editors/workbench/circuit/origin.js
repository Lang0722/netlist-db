// Which schematic a part of a netlist was written from. The netlister of Virtuoso says it in comments above each cell, and
// above the elements of the top level:
//   hspiceD  ** Library name: analog_top        CDL  * Library Name: analog_top
//            ** Cell name: comp                      * Cell Name:    comp
//            ** View name: schematic                 * View Name:    schematic
const fs = require("fs");

const SAYS = /^[ \t]*(?:\*+|\$+|\/\/+)[ \t]*(design[ \t]+)?(library|cell|view)[ \t]*name[ \t]*:[ \t]*(\S+)/gim, KEY = { library: "lib", cell: "cell", view: "view" };
const CELL = /^[ \t]*\.(?:subckt|macro)[ \t]+(?:\n[ \t]*\+[ \t]*)?([^\s'"=(),]+)/i;

// The first statement at or behind `at`, over comments and empty lines
function statementAt(text, at) {
  for (;;) {
    const end = text.indexOf("\n", at), line = text.slice(at, end < 0 ? undefined : end);
    if (end < 0 || !/^\s*([*$].*|\/\/.*)?$/.test(line)) return at;
    at = end + 1;
  }
}

// { cells: [{ name, line, lib, cell, view }], top: { lib, cell, view } }; `name` and `line` are those of .subckt
function originsIn(text) {
  const cells = new Map(), design = {};
  let own = {}, top, line = 1, counted = 0;
  SAYS.lastIndex = 0;
  for (let m; (m = SAYS.exec(text)); ) {
    const key = KEY[m[2].toLowerCase()];
    if (m[1]) { design[key] = m[3]; continue; }
    if (key in own) own = {}; // the next one begins
    own[key] = m[3];
    if (!own.cell) continue;
    const at = statementAt(text, text.indexOf("\n", SAYS.lastIndex) + 1 || text.length), cell = CELL.exec(text.slice(at, at + 2000));
    if (cell) cells.set(at, { ...own, name: cell[1] });
    else top = { ...own };
  }
  for (const [at, one] of cells) {
    for (let k = text.indexOf("\n", counted); k >= 0 && k < at; k = text.indexOf("\n", counted)) [line, counted] = [line + 1, k + 1];
    one.line = line;
  }
  return { cells: [...cells.values()], top: top || (design.cell ? design : undefined) };
}

// Remembers what it has read, while the file is the same
class Origins {
  constructor() { this.known = new Map(); }
  async of(file) {
    const { mtimeMs, size } = await fs.promises.stat(file), last = this.known.get(file);
    if (last && last.mtimeMs === mtimeMs && last.size === size) return last.all;
    const all = originsIn(await fs.promises.readFile(file, "latin1"));
    this.known.set(file, { mtimeMs, size, all });
    return all;
  }
  // Of the cell that begins at a line of a file; without a line: of the top level of that netlist
  async at(file, line) {
    const { cells, top } = await this.of(file);
    return line ? cells.find((one) => one.line === line) : top;
  }
  // The cell of the netlist that was written from a schematic: { file, name, line }, { file, isTop } or undefined
  async find(files, { lib, cell, view }) {
    const is = (one) => one && one.lib === lib && one.cell === cell, found = [];
    for (const file of files) {
      const { cells, top } = await this.of(file).catch(() => ({ cells: [] }));
      found.push(...cells.filter(is).map((one) => ({ ...one, file })), ...(is(top) ? [{ ...top, file, isTop: true }] : []));
    }
    return found.find((one) => one.view === view) || found[0];
  }
}

module.exports = { originsIn, Origins };
