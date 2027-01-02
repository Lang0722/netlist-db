// What the person keeps in a file: a picture, a table, or all schematics.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { documentOf } = require("./document");
const Words = require("./media/words");

const KINDS = {
  svg: ["SVG picture", "picture"],
  png: ["PNG picture", "picture"],
  csv: ["Table for a spreadsheet", "table"],
};

function savingOf({ now, view, copying }) {
  let folder; // of the last one
  async function save({ name, text, data }) {
    const ending = name.split(".").pop();
    const [kind, what] = KINDS[ending];
    const uri = await vscode.window.showSaveDialog({
      title: `Save the ${Words.start(what)}`,
      defaultUri: vscode.Uri.file(path.join(folder || path.dirname(now.deck), name)),
      filters: { [kind]: [ending] },
    });
    if (!uri) return;
    await vscode.workspace.fs.writeFile(
      uri,
      Buffer.from(text === undefined ? data : text, text === undefined ? "base64" : "utf8"),
    );
    folder = path.dirname(uri.fsPath);
    view.tell({ type: "say", text: `The ${what} is saved: ${uri.fsPath}` });
  }

  // The schematics of the open level and of all levels below it, or of the whole netlist, in one
  // file
  async function saveDocument() {
    if (!now.level) return;
    const file = now.deck;
    const asked = now.engine;
    const ask = (...question) => asked.ask(...question);
    const own = now.level.path && now.level.path !== now.level.top && now.level.cell;
    const picked = own
      ? await vscode.window.showQuickPick(
          [
            {
              label: `$(chip) ${now.level.cell}`,
              description: "and all cells in it",
              at: now.level.path,
            },
            { label: "$(library) The whole netlist", at: "" },
          ],
          { title: "Save the Schematics in One File", placeHolder: "Which schematics?" },
        )
      : { at: now.level.top || "" };
    if (!picked) return;
    const name = (picked.at && now.level.cell) || path.basename(file).replace(/\.\w+$/, "");
    const uri = await vscode.window.showSaveDialog({
      title: "Save the Schematics in One File",
      defaultUri: vscode.Uri.file(
        path.join(
          folder || path.dirname(file),
          `${name.replace(/[^\w.-]+/g, "_")}_schematics.html`,
        ),
      ),
      filters: { "Page for a browser": ["html"] },
    });
    if (!uri) return;
    const netlist = { name: path.basename(file), time: (await fs.promises.stat(file)).mtime };
    const differences =
      now.changes && now.changes.version === now.version ? now.changes : undefined;
    const point = now.result && {
      words: `${now.result.name}, ${Words.points(now.result.points)[now.result.open]}`,
      beside: view.look.beside,
    };
    const made = await vscode.window.withProgress(
      { location: vscode.ProgressLocation.Notification, title: "Drawing", cancellable: true },
      (progress, token) => {
        let last = 0;
        const count = (done, all) => {
          progress.report({
            message: `${Words.whole(done)} of ${Words.some(all, "schematic")}`,
            increment: ((done - last) / all) * 100,
          });
          last = done;
        };
        return documentOf(
          ask,
          {
            path: picked.at,
            netlist,
            changes: differences,
            point,
            copyOf: view.look.isCopied ? copying.reader() : undefined,
          },
          count,
          (end) => token.onCancellationRequested(end),
        ).catch((e) => ({ why: asked === now.engine ? e.message : "the netlist was read again" }));
      },
    );
    if (!made || !made.count) {
      return view.tell({
        type: "say",
        text:
          made && !made.why
            ? "There is no schematic in it."
            : `The schematics were not saved${made ? `: ${made.why}` : "."}`,
      });
    }
    await vscode.workspace.fs.writeFile(uri, Buffer.from(made.text));
    folder = path.dirname(uri.fsPath);
    const words =
      made.count === 1 ? "The schematic is" : `The ${Words.whole(made.count)} schematics are`;
    view.tell({ type: "say", text: `${words} saved: ${uri.fsPath}` });
    if (
      await vscode.window.showInformationMessage(
        `${words} in ${path.basename(uri.fsPath)}. A browser shows it, prints it, and makes a PDF of it.`,
        "Open in the Browser",
      )
    ) {
      vscode.env.openExternal(uri);
    }
  }

  return { save, saveDocument };
}

module.exports = { savingOf };
