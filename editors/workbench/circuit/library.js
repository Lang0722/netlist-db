// The schematic in this Virtuoso for a cell of the netlist. The netlister writes above each cell
// from which one it is (origin.js). But the netlist can come from a colleague, whose libraries have
// other names: then the person says which one it is here.
const vscode = require("vscode");
const fs = require("fs");

// Why there is no such schematic: `{ what, views }` is what virtuoso.il has found out about it.
// `name`: the cell in the netlist
const missingIn = ({ lib, cell, view = "schematic" }, name, { what, views }) =>
  !lib
    ? `The netlist does not say from which library ${name} is, and Virtuoso has no schematic of that name. Is it a cell of the PDK?`
    : what === "library"
      ? `This Virtuoso does not know the library ${lib}, and no other one has a cell ${cell}. Was it started in another folder?`
      : what === "cell"
        ? `The library ${lib} has no cell ${cell}.`
        : `The cell ${cell} in ${lib} has no view ${view}.${views ? ` It has: ${views.join(", ")}.` : ""}`;

// The same when other libraries have a cell of that name
const elsewhere = ({ lib, cell }, { what }) =>
  !lib
    ? `The netlist does not say from which library ${cell} is`
    : what === "library"
      ? `This Virtuoso does not know the library ${lib}`
      : `The library ${lib} does not have it`;

// `base`: the netlists as Virtuoso wrote them (base.js); `origins`: what they say (origin.js)
function libraryOf({ now, base, origins }) {
  // the library that the netlist names (or "") → the one that it is here, for all cells of it
  const chosen = new Map();

  // The schematic of a level, `{ lib, cell, view }`; undefined: the netlist does not say it, not
  // even its name. `said`: the library in the netlist. In what somebody proposes the lines have
  // moved: there its name tells it
  async function schematicOf({ file = now.deck, line, cell }) {
    const { cells, top } = await origins.of(file).catch(() => ({ cells: [] }));
    const one = line
      ? cells.find((other) => other.line === line) || cells.find(({ name }) => name === cell)
      : top;
    const { lib = "", view } = one || {};
    return one || line
      ? { lib: chosen.get(lib) || lib, cell: one ? one.cell : cell, view, said: lib }
      : undefined;
  }
  // The person picks one of these. `keep`: then it is that one from now on
  async function choose(from, answer) {
    const picked = await vscode.window.showQuickPick(
      answer.libs.map((label) => ({ label, description: `has a cell ${from.cell}` })),
      { title: elsewhere(from, answer), placeHolder: "Show the one of another library?" },
    );
    return picked && picked.label;
  }
  const keep = ({ said }, lib) => void chosen.set(said, lib);
  const forget = ({ said }) => void chosen.delete(said);
  // When what the netlist says of a cell was written, in seconds. `file`: the one that has the
  // cell. When that does not say it, the netlist to which it belongs can
  async function writtenAt(file) {
    const [own, whole, { mtimeMs }] = await Promise.all([
      base.writtenAt(file),
      base.writtenAt(now.deck),
      fs.promises.stat(file).catch(() => ({ mtimeMs: Infinity })),
    ]);
    return own ?? Math.min(mtimeMs / 1000, whole ?? Infinity);
  }
  return { schematicOf, choose, keep, forget, writtenAt };
}

module.exports = { libraryOf, missingIn, elsewhere };
