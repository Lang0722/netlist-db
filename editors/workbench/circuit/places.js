// From the text to the drawing: where a line of the netlist is in the circuit.
const vscode = require("vscode");
const Picked = require("./media/picked");
const { cellAt, elementAt } = require("./text");
const { join } = require("./trees");

function placesOf({ context, now, view, cursor, drawing, editors }) {
  const engineOf = (document) =>
    // (the text that is proposed is no file)
    now.draft && document.uri.scheme !== "file" ? now.draft : now.engine;
  // Where line `k` of a text is in the circuit: `{ at, what }`, the level and the element in it, or
  // `{ fault }`; undefined when no cell and no element is there. `isInto`: of a block, the level
  // inside it, with the names of `block` and `cell`
  async function placeOf(document, k, isInto) {
    const cell = cellAt(document, k);
    const element = elementAt(document, k);
    if (!cell && !element) return undefined;
    // (without a cell: it is at the top level, or in a file that a cell includes. With edits that
    // are not saved, its line can be another one in the file)
    const on = engineOf(document);
    const found = await on.ask(
      "cell",
      (cell && cell.name) || "",
      document.uri.fsPath,
      (cell || element).line,
      now.level ? now.shown.level.path : "",
      !cell && document.isDirty ? element.name : "",
    );
    // (the netlist was read again meanwhile)
    if (on !== engineOf(document)) return placeOf(document, k, isInto);
    if (found.error) {
      return {
        fault: `The netlist has no ${cell ? `cell ${cell.name || ""}` : element.name}: it is in a part of the file that is not used, or it is not saved yet.`,
      };
    }
    const name = cell ? element && element.name : found.element;
    const at = found.path;
    if (!name || !isInto) return { at, what: name && { part: name } };
    const { element: one } = await on.ask("element", at, name);
    if (!one || one.kind !== "instance" || one.device) return { at, what: { part: name } };
    return one.cell
      ? { at: join(at, one.name), block: one.name, cell: one.cell }
      : {
          at,
          what: { part: name },
          fault: `The netlist does not have the cell ${one.model || "of this block"}, so only the block is shown.`,
        };
  }

  // The same for several lines: all elements that stand there, in the cell that the first line with
  // one belongs to
  async function placeOfAll(document, lines) {
    if (lines.length < 2) return placeOf(document, lines[0]);
    const all = lines.map((k) => elementAt(document, k));
    const first = Math.max(0, all.findIndex(Boolean));
    const to = await placeOf(document, lines[first]);
    const found = new Map(all.filter(Boolean).map((one) => [one.line, one.name]));
    if (!to || to.fault || !to.what || found.size < 2) return to;
    const on = engineOf(document);
    const { elements = [] } = await on.ask("around", to.at, 0, ...found.values());
    const { file } = elements.find((e) => e.name === to.what.part) || {};
    if (on !== engineOf(document)) return placeOfAll(document, lines);
    // (another cell can have an element of the same name)
    return {
      at: to.at,
      what: Picked.of([
        to.what.part,
        ...elements
          .filter((e) => document.isDirty || (found.has(e.line) && e.file === file))
          .map((e) => e.name),
      ]),
    };
  }

  // The drawing follows the cursor of the person in the text: the element on its line is selected,
  // and a line of another cell opens that. The elements on all lines that they have selected are
  // selected there, too
  let resting; // the cursor is at rest for a moment
  function follow(editor) {
    clearTimeout(resting);
    if (!now.level || !now.files.has(editor.document.uri.fsPath)) return;
    editors.unmark(editor); // (it is what was shown last)
    const { document } = editor;
    const file = document.uri.fsPath;
    const lines = editors.linesOf(editor);
    const { level: on } = now.shown;
    // the lines are those of what is shown
    const isOf = (document.uri.scheme === "file") === (now.draft === undefined);
    const element =
      lines.length < 2 &&
      isOf &&
      !document.isDirty &&
      on.elements.find((e) => e.line === lines[0] + 1 && (e.file || on.file) === file);
    if (element) return drawing.select({ part: element.name });
    resting = setTimeout(async () => {
      const asked = now.engine;
      const to = view.isSeen && (await placeOfAll(document, lines));
      if (!to || to.fault || asked !== now.engine) return;
      if (to.at !== now.shown.level.path) drawing.go(to.at, { what: to.what, isFromText: true });
      else if (to.what) drawing.select(to.what);
    }, 200);
  }

  // The netlist was read again. When the person has written in its text, what they have written is
  // selected: it can be a new element
  let written; // the editor where somebody has written since the last time
  function renewed() {
    const editor = written;
    written = undefined;
    if (editor && editor === cursor.text) follow(editor);
  }

  context.subscriptions.push(
    cursor.onDidMove(follow),
    vscode.workspace.onDidChangeTextDocument(({ document }) => {
      const editor = vscode.window.activeTextEditor;
      if (document.isDirty && editor && editor.document === document) written = editor;
    }),
  );
  return { placeOf, placeOfAll, renewed };
}

module.exports = { placesOf };
