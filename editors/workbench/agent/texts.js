// A change that the agent proposes, as the text has it: the difference from the file, or a new file, in the column of the text.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { changed } = require("./change");

const SCHEME = "agent-change", LARGE = 50 * 2 ** 20; // bytes: VS Code does not compare larger texts
// The first line that is different
const firstLine = (difference) => { const [, start] = /^@@ -\d+(?:,\d+)? \+(\d+)/m.exec(difference) || [0, 1], [, after = ""] = difference.split(/^@@.*@@.*\n/m); return Math.max(1, +start + Math.max(0, after.split("\n").findIndex((line) => /^[+-]/.test(line)))); };
const uriOf = ({ input }) => (input instanceof vscode.TabInputTextDiff ? input.modified : input instanceof vscode.TabInputText ? input.uri : undefined);
const editorOf = (file) => vscode.window.visibleTextEditors.find(({ document, viewColumn }) => viewColumn && document.uri.scheme === "file" && document.uri.fsPath === file);

function textsOf({ circuit, files: { fullOf, textOf } }) {
  const shown = new Map(); // the changes that are shown, by the ids of their questions: `{ address: text }`, the new texts by the addresses that the editor has for them
  let written = Promise.resolve(); // the last new file is in the place of its text before

  // The text that a file would have; undefined: it has the change already, or is a newer one, or the change takes the file away
  const newText = async ({ type, content, unified_diff: difference }, file) => (type === "add" ? content : type === "update" ? changed(await textOf(file), difference) : undefined);

  // `changes`: `{ file: { type, content, unified_diff } }`, those of the question with this id
  async function show(id, changes) {
    const texts = {};
    shown.set(id, texts);
    for (const [name, change] of Object.entries(changes)) {
      if (change.type === "delete") continue;
      const file = fullOf(name), isNew = change.type === "add", line = isNew ? 1 : firstLine(change.unified_diff);
      if (!isNew && (await fs.promises.stat(file)).size > LARGE) { await circuit.showText({ file, line }); continue; } // (the terminal has the difference, and this is its place)
      const text = await newText(change, file);
      if (text === undefined) { await circuit.showLine({ file, line }); continue; }
      const uri = vscode.Uri.from({ scheme: SCHEME, path: file, query: id });
      texts[uri] = text;
      if (!isNew && !editorOf(file)) await circuit.showText({ file, line }); // (so the text is there when the change is made)
      const at = { viewColumn: isNew ? await circuit.columnOfText() : (editorOf(file) || {}).viewColumn, preserveFocus: true, preview: true, selection: new vscode.Range(line - 1, 0, line - 1, 0) };
      if (!shown.has(id)) return; // it was answered meanwhile
      if (isNew) await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(uri), at);
      else await vscode.commands.executeCommand("vscode.diff", vscode.Uri.file(file), uri, `${path.basename(file)}: what the agent wants to change`, at);
      if (!shown.has(id)) return void hide(id);
    }
  }
  function hide(id) {
    shown.delete(id);
    const tabs = vscode.window.tabGroups.all.flatMap((group) => group.tabs).filter((tab) => { const uri = uriOf(tab); return uri && uri.scheme === SCHEME && uri.query === id; });
    if (tabs.length) vscode.window.tabGroups.close(tabs, true).then(undefined, () => {});
  }
  // A file that the agent has written anew takes the place of its text before
  async function replace(file) {
    const isIt = (tab) => { const uri = uriOf(tab); return uri && uri.scheme === SCHEME && uri.path === file; }, group = vscode.window.tabGroups.all.find((one) => one.tabs.some(isIt));
    if (!group) return;
    const tabs = group.tabs.filter(isIt);
    await vscode.window.showTextDocument(vscode.Uri.file(file), { viewColumn: group.viewColumn, preserveFocus: true, preview: true });
    for (const tab of tabs) hide(uriOf(tab).query);
  }

  return {
    newText, show, hide,
    // The person has answered. A new file stays until it is written
    answered(id, isWanted) {
      const isNew = Object.keys(shown.get(id) || {}).some((address) => !fs.existsSync(vscode.Uri.parse(address).path));
      if (!isNew || !isWanted) hide(id);
    },
    written: (file) => (written = replace(file).catch(() => {})),
    end: () => written.then(() => [...shown.keys()].forEach(hide)), // (a new file that could not be written)
    provider: vscode.workspace.registerTextDocumentContentProvider(SCHEME, { provideTextDocumentContent: (uri) => (shown.get(uri.query) || {})[uri] }),
  };
}

module.exports = { textsOf };
