// A change that the agent proposes, as the text has it: the difference from the file, or a new
// file, in the column of the text.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { changed, excerptsOf, placeOf } = require("./change");

const SCHEME = "agent-change";
const LARGE = 50 * 2 ** 20; // bytes: VS Code does not compare larger texts
const uriOf = ({ input }) =>
  input instanceof vscode.TabInputTextDiff
    ? input.modified
    : input instanceof vscode.TabInputText
      ? input.uri
      : undefined;
const editorOf = (file) =>
  vscode.window.visibleTextEditors.find(
    ({ document, viewColumn }) =>
      viewColumn && document.uri.scheme === "file" && document.uri.fsPath === file,
  );

function textsOf({ circuit, files: { fullOf, textOf } }) {
  // the changes that are shown, by the ids of their questions: `{ address: text }`, by the
  // addresses that the editor has for the texts
  const shown = new Map();
  let written = Promise.resolve(); // the last new file is in the place of its text before

  // The text that a file would have; undefined: it has the change already, or is a newer one, or
  // the change takes the file away
  const newText = async ({ type, content, unified_diff: difference }, file) =>
    type === "add"
      ? content
      : type === "update"
        ? changed(await textOf(file), difference)
        : undefined;

  // `changes`: `{ file: { type, content, unified_diff } }`, those of the question with this id
  async function show(id, changes) {
    const texts = {};
    shown.set(id, texts);
    for (const [name, change] of Object.entries(changes)) {
      if (change.type === "delete") continue;
      const file = fullOf(name);
      const isNew = change.type === "add";
      const isLarge = !isNew && (await fs.promises.stat(file)).size > LARGE;
      const place = isNew ? 0 : placeOf(change.unified_diff);
      const {
        was,
        now,
        line = place,
      } = isLarge ? excerptsOf(change.unified_diff) : { now: await newText(change, file) };
      if (now === undefined) {
        await circuit.showLine({ file, line: place + 1 });
        continue;
      }
      const uri = vscode.Uri.from({ scheme: SCHEME, path: file, query: id });
      const old = isLarge ? uri.with({ fragment: "was" }) : vscode.Uri.file(file);
      Object.assign(texts, { [uri]: now, ...(isLarge && { [old]: was }) });
      // (so the text is there when the change is made)
      if (!isNew && !editorOf(file)) await circuit.showText({ file, line: place + 1 });
      const at = {
        viewColumn: isNew ? await circuit.columnOfText() : (editorOf(file) || {}).viewColumn,
        preserveFocus: true,
        preview: true,
        selection: new vscode.Range(line, 0, line, 0),
      };
      if (!shown.has(id)) return; // it was answered meanwhile
      await circuit.cursor.quietly(async () =>
        isNew
          ? vscode.window.showTextDocument(await vscode.workspace.openTextDocument(uri), at)
          : vscode.commands.executeCommand(
              "vscode.diff",
              old,
              uri,
              `${path.basename(file)}: what the agent wants to change`,
              at,
            ),
      );
      if (!shown.has(id)) return void hide(id);
    }
  }
  function hide(id) {
    shown.delete(id);
    const tabs = vscode.window.tabGroups.all
      .flatMap((group) => group.tabs)
      .filter((tab) => {
        const uri = uriOf(tab);
        return uri && uri.scheme === SCHEME && uri.query === id;
      });
    if (tabs.length) {
      circuit.cursor.quietly(() => vscode.window.tabGroups.close(tabs, true)).catch(() => {});
    }
  }
  // A file that the agent has written anew takes the place of its text before
  async function replace(file) {
    const isIt = (tab) => {
      const uri = uriOf(tab);
      return uri && uri.scheme === SCHEME && uri.path === file;
    };
    const group = vscode.window.tabGroups.all.find((one) => one.tabs.some(isIt));
    if (!group) return;
    const tabs = group.tabs.filter(isIt);
    await circuit.cursor.quietly(() =>
      vscode.window.showTextDocument(vscode.Uri.file(file), {
        viewColumn: group.viewColumn,
        preserveFocus: true,
        preview: true,
      }),
    );
    for (const tab of tabs) hide(uriOf(tab).query);
  }

  return {
    newText,
    show,
    hide,
    // The person has answered. A new file stays until it is written
    answered(id, isWanted) {
      const isNew = Object.keys(shown.get(id) || {}).some(
        (address) => !fs.existsSync(vscode.Uri.parse(address).path),
      );
      if (!isNew || !isWanted) hide(id);
    },
    written: (file) => (written = replace(file).catch(() => {})),
    // (a new file that could not be written)
    end: () => written.then(() => [...shown.keys()].forEach(hide)),
    provider: vscode.workspace.registerTextDocumentContentProvider(SCHEME, {
      provideTextDocumentContent: (uri) => (shown.get(uri.query) || {})[uri],
    }),
  };
}

module.exports = { textsOf };
