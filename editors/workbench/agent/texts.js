// A change that the agent proposes, as the text has it: the difference from the file, or a new file, in the column of the text.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { changed } = require("./change");

const SCHEME = "agent-change";
// The first line that is different
const firstLine = (difference) => { const [, start] = /^@@ -\d+(?:,\d+)? \+(\d+)/m.exec(difference) || [0, 1], [, after = ""] = difference.split(/^@@.*@@.*\n/m); return Math.max(1, +start + Math.max(0, after.split("\n").findIndex((line) => /^[+-]/.test(line)))); };
const uriOf = ({ input }) => (input instanceof vscode.TabInputTextDiff ? input.modified : input instanceof vscode.TabInputText ? input.uri : undefined);
const editorOf = (file) => vscode.window.visibleTextEditors.find(({ document, viewColumn }) => viewColumn && document.uri.scheme === "file" && document.uri.fsPath === file);

// `fullOf(name)`: the path of a file that the agent names; `textOf(file)`: its text now, as the editor has it
function textsOf({ circuit, fullOf, textOf }) {
  const proposed = new Map(); // the new texts, by the addresses that the editor has for them
  let written = Promise.resolve(); // the last new file is in the place of its text before

  // `changes`: `{ file: { type, content, unified_diff } }`, those of the question with this id
  async function show(id, changes) {
    for (const [name, change] of Object.entries(changes)) {
      if (change.type === "delete") continue;
      const file = fullOf(name), isNew = change.type === "add", text = isNew ? change.content : changed(await textOf(file), change.unified_diff), line = isNew ? 1 : firstLine(change.unified_diff);
      if (text === undefined) { await circuit.showLine({ file, line }); continue; } // (the file has it already, or is a newer one)
      const uri = vscode.Uri.from({ scheme: SCHEME, path: file, query: id });
      proposed.set(String(uri), text);
      if (!isNew && !editorOf(file)) await circuit.showText({ file, line }); // (so the text is there when the change is made)
      const at = { viewColumn: isNew ? await circuit.columnOfText() : (editorOf(file) || {}).viewColumn, preserveFocus: true, preview: true, selection: new vscode.Range(line - 1, 0, line - 1, 0) };
      if (!proposed.has(String(uri))) return; // it was answered meanwhile
      if (isNew) await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(uri), at);
      else await vscode.commands.executeCommand("vscode.diff", vscode.Uri.file(file), uri, `${path.basename(file)}: what the agent wants to change`, at);
      if (!proposed.has(String(uri))) hide(id);
    }
  }
  const idOf = (address) => vscode.Uri.parse(address).query;
  function hide(id) {
    for (const address of [...proposed.keys()]) if (idOf(address) === id) proposed.delete(address);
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
    show, hide,
    // The person has answered. A new file stays until it is written
    answered(id, isWanted) {
      const isNew = [...proposed.keys()].some((address) => idOf(address) === id && !fs.existsSync(vscode.Uri.parse(address).path));
      if (!isNew || !isWanted) hide(id);
    },
    written: (file) => (written = replace(file).catch(() => {})),
    end: () => written.then(() => [...proposed.keys()].forEach((address) => hide(idOf(address)))), // (a new file that could not be written)
    provider: vscode.workspace.registerTextDocumentContentProvider(SCHEME, { provideTextDocumentContent: (uri) => proposed.get(String(uri)) }),
  };
}

module.exports = { textsOf };
