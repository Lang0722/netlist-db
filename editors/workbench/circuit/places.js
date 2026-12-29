// From the text to the drawing: where a line of the netlist is in the circuit.
const vscode = require("vscode");
const fs = require("fs");
const Picked = require("./media/picked");
const { cellAt, elementAt } = require("./text");
const { join } = require("./trees");

function placesOf({ context, now, view, drawing, editors }) {
  // The element on its line in the file itself: the text has edits that are not saved, and its lines are in other places
  async function savedAt(file, { name, line }) {
    const lines = (await fs.promises.readFile(file, "latin1").catch(() => "")).split(/\r?\n/), saved = { lineCount: lines.length, lineAt: (k) => ({ text: lines[k] }) };
    const all = lines.flatMap((text, k) => { const one = text.slice(0, 200).trimStart().toLowerCase().startsWith(name.toLowerCase()) && elementAt(saved, k); return one && one.name.toLowerCase() === name.toLowerCase() && !cellAt(saved, k) ? [one] : []; });
    return all.reduce((best, one) => (best && Math.abs(best.line - line) <= Math.abs(one.line - line) ? best : one), undefined);
  }

  // A text above 50 MB is not here (editors.js), but the engine has read the file. With edits that are not saved a line can be in
  // another place there: so it gets the words of the line, too
  const readLine = (document, k) => now.engine.ask("line", document.uri.fsPath, k + 1, document.isDirty ? document.lineAt(k).text.replace(/\t/g, " ") : "");

  // Where line `k` of a text is in the circuit: `{ at, what }`, the level and the element in it, or `{ fault }`; undefined
  // when no cell and no element is there. `isInto`: of a block, the level inside it, with the names of `block` and `cell`
  async function placeOf(document, k, isInto) {
    const file = document.uri.fsPath, { cell, element, error } = document.isLarge ? await readLine(document, k) : { cell: cellAt(document, k), element: elementAt(document, k) };
    if (error) return { fault: "The netlist does not have this line: it is in a part of the file that is not used, or it is not saved yet." };
    if (!cell && !element) return undefined;
    // (without a cell: it is at the top level, or in a file that a cell includes)
    const { line } = cell || (document.isDirty && !document.isLarge && (await savedAt(file, element))) || element, on = now.draft && document.uri.scheme !== "file" ? now.draft : now.engine; // (the text that is proposed is no file)
    const found = await on.ask("cell", (cell && cell.name) || "", file, line, now.level ? now.shown.level.path : "");
    if (found.error) return cell && { fault: `The netlist has no cell ${cell.name || ""}: it is in a part of the file that is not used, or it is not saved yet.` };
    const name = cell ? element && element.name : found.element, at = found.path;
    if (!name || !isInto) return { at, what: name && { part: name } };
    const { element: one } = await on.ask("element", at, name);
    if (!one || one.kind !== "instance" || one.device) return { at, what: { part: name } };
    return one.cell ? { at: join(at, one.name), block: one.name, cell: one.cell } : { at, what: { part: name }, fault: `The netlist does not have the cell ${one.model || "of this block"}, so only the block is shown.` };
  }

  // The same for several lines: all elements that stand there, in the cell that the first line with one belongs to
  async function placeOfAll(document, lines) {
    if (lines.length < 2) return placeOf(document, lines[0]);
    const all = await Promise.all(lines.map(async (k) => (document.isLarge ? (await readLine(document, k)).element : elementAt(document, k)))), first = Math.max(0, all.findIndex(Boolean));
    const to = await placeOf(document, lines[first]), found = new Map(all.filter(Boolean).map((one) => [one.line, one.name]));
    if (!to || to.fault || !to.what || found.size < 2) return to;
    const { elements } = await (now.draft && document.uri.scheme !== "file" ? now.draft : now.engine).ask("around", to.at, 0, ...found.values()), { file } = elements.find((e) => e.name === to.what.part) || {};
    // (another cell can have an element of the same name)
    return { at: to.at, what: Picked.of([to.what.part, ...elements.filter((e) => document.isDirty || (found.has(e.line) && e.file === file)).map((e) => e.name)]) };
  }

  // The drawing follows the cursor in the text: the element on its line is selected, and a line of another cell opens that. The elements
  // on all lines that the person has selected are selected there, too
  let resting; // the cursor is at rest for a moment
  function follow(editor) {
    clearTimeout(resting);
    if (editors.isProbing || !now.level || !editor || !now.files.has(editor.document.uri.fsPath)) return;
    editors.unmark(editor); // (it is what was shown last)
    const { document } = editor, file = document.uri.fsPath, lines = editors.linesOf(editor), { level: on } = now.shown, isOf = (document.uri.scheme === "file") === (now.draft === undefined); // the lines are those of what is shown
    const element = lines.length < 2 && isOf && !document.isDirty && on.elements.find((e) => e.line === lines[0] + 1 && (e.file || on.file) === file);
    if (element) return drawing.select({ part: element.name });
    resting = setTimeout(async () => {
      const asked = now.engine, to = view.isSeen && (await placeOfAll(document, lines));
      if (!to || to.fault || asked !== now.engine) return;
      if (to.at !== now.shown.level.path) drawing.go(to.at, { what: to.what, isFromText: true });
      else if (to.what) drawing.select(to.what);
    }, 200);
  }

  context.subscriptions.push(vscode.window.onDidChangeTextEditorSelection(({ textEditor }) => follow(textEditor)), vscode.commands.registerCommand("_circuit.cursor", (at) => follow(editors.large(at))));
  return { placeOf, placeOfAll, follow };
}

module.exports = { placesOf };
