// In the text of a netlist: "Show schematic" above each cell, and over the name of one its
// schematic, small.
const vscode = require("vscode");
const Words = require("./media/words");
const { pictureOf, FEW } = require("./picture");
const { cellAt, wordAt, cellsIn } = require("./text");

// (of a netlist of definitions alone)
const isTop = (row) => row.first.toLowerCase() === row.cell.toLowerCase();

function lensOf({ context, now, view, lists, places }) {
  const lenses = new vscode.EventEmitter();
  const lens = {
    onDidChangeCodeLenses: lenses.event,
    provideCodeLenses(document) {
      const { uri } = document;
      const isOpen = now.files.has(uri.fsPath);
      const above = (line, title, command = "", ...given) =>
        new vscode.CodeLens(new vscode.Range(line - 1, 0, line - 1, 0), {
          title,
          command,
          arguments: given,
        });
      const all =
        isOpen && view.isOpen
          ? []
          : [above(1, "$(circuit-board) Show this netlist as a schematic", "circuit.show", uri)];
      for (const { name, line } of cellsIn(document)) {
        all.push(above(line, "$(circuit-board) Show schematic", "circuit.schematic", uri, line));
        const row = isOpen && lists.cellOf(name);
        if (row) {
          all.push(
            above(
              line,
              `${Words.used(row.copies)} · ${row.mosfets ? Words.some(row.mosfets, "transistor") : "no transistors"}`,
              row.copies && !isTop(row) ? "circuit.whereUsed" : "",
              name,
              uri.fsPath,
              line,
            ),
          );
        }
      }
      return all;
    },
  };

  // Over the name of a cell or a block in the text: its schematic, small. The other plugin says
  // what the line means
  const pictures = new Map();
  // by the cell, its values and the colours. (An unmodified VS Code cuts a tip after 250 pixels)
  const space = vscode.env.appName === "Circuit Workbench" ? 300 : 140;
  function small(inside, isDark) {
    // (nobody could read it, and the name of it alone would be large)
    if (inside.count > FEW) return undefined;
    const key = JSON.stringify([isDark, inside.ports, inside.elements]);
    if (!pictures.has(key)) {
      pictures.set(
        key,
        pictureOf(inside, { width: 480, height: space, isDark }).catch(() => undefined),
      );
    }
    if (pictures.size > 50) pictures.delete(pictures.keys().next().value);
    return pictures.get(key);
  }
  const hover = {
    async provideHover(document, position) {
      const word = wordAt(document, position).toLowerCase();
      const k = position.line;
      if (!word || !now.engine || !now.files.has(document.uri.fsPath)) return undefined;
      const cell = cellAt(document, k);
      const isStart = cell && cell.line === k + 1 && cell.name.toLowerCase() === word;
      const to = await places.placeOf(document, k, !isStart);
      if (
        !to ||
        to.fault ||
        (!isStart &&
          ![to.block, to.cell, (to.cell || "").split(">").pop()].some(
            (name) => name && name.toLowerCase() === word,
          ))
      ) {
        return undefined;
      } // (`outer>inner` is only `inner` in the text)
      const inside = await now.engine.ask("children", to.at);
      const { kind } = vscode.window.activeColorTheme;
      const isDark =
        kind !== vscode.ColorThemeKind.Light && kind !== vscode.ColorThemeKind.HighContrastLight;
      if (inside.error) return undefined;
      const picture = await small(inside, isDark);
      const text = new vscode.MarkdownString();
      text
        .appendText(`${inside.cell}: ${Words.some(inside.mosfets, "transistor")}  `)
        .appendMarkdown(
          `[Show schematic](command:circuit.schematic?${encodeURIComponent(JSON.stringify([String(document.uri), k + 1, !isStart]))} "F9")`,
        );
      if (picture) {
        text.appendMarkdown(
          `\n\n![schematic](data:image/svg+xml;base64,${Buffer.from(picture.svg).toString("base64")}|width=${picture.width},height=${picture.height})`,
        );
      }
      text.isTrusted = { enabledCommands: ["circuit.schematic"] };
      return text.value.length < 1e5 ? new vscode.Hover(text) : undefined; // (VS Code would cut it)
    },
  };

  context.subscriptions.push(
    lenses,
    vscode.languages.registerCodeLensProvider({ language: "spice", scheme: "file" }, lens),
    vscode.languages.registerHoverProvider({ language: "spice", scheme: "file" }, hover),
  );
  return { renew: () => lenses.fire() };
}

module.exports = { lensOf };
