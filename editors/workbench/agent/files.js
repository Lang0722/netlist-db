// The files of the person, for the agent: which one a name means, what stands in it, and how it is changed. One that is open is read
// and changed in the editor: so edits that are not saved count, and the person can take a change back.
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");

const NETLIST = { language: "spice" }; // what the editor calls the text of a netlist
const documentOf = (file) => vscode.workspace.textDocuments.find((one) => one.uri.scheme === "file" && one.uri.fsPath === file && !one.isClosed);
const hasTab = (file) => vscode.window.tabGroups.all.some(({ tabs }) => tabs.some(({ input }) => input instanceof vscode.TabInputText && input.uri.scheme === "file" && input.uri.fsPath === file));
async function textOf(file) { const document = documentOf(file); return document ? document.getText() : fs.promises.readFile(file, "utf8"); }

// Changes a file that is open. The answer is what is not as it should be, `{ note }`; undefined: the file is not open
async function edit(file, text) {
  const document = documentOf(file);
  if (!document) return undefined;
  const old = document.getText(), wasDirty = document.isDirty, most = Math.min(old.length, text.length);
  let [start, end] = [0, 0]; // only what is different, or the cursor would go to the end
  while (start < most && old[start] === text[start]) start++;
  while (end < most - start && old[old.length - 1 - end] === text[text.length - 1 - end]) end++;
  const edit = new vscode.WorkspaceEdit();
  edit.replace(document.uri, new vscode.Range(document.positionAt(start), document.positionAt(old.length - end)), text.slice(start, text.length - end));
  if (!(await vscode.workspace.applyEdit(edit))) throw new Error("the editor did not take the change");
  if (wasDirty) return { note: "The person has changes in this file that are not saved, so it was not saved now either. The circuit tools see it as it was, until the person saves it." };
  return (await document.save()) ? {} : { note: "The change is in the editor, but the file could not be saved." };
}

function filesOf(circuit) {
  // The folder where the agent works: that of the window, else that of the netlist. An earlier conversation has its own, and
  // `/cd` goes to another
  let folder;
  function folderNow() {
    const [open] = vscode.workspace.workspaceFolders || [], now = circuit.state();
    return open && open.uri.scheme === "file" ? open.uri.fsPath : now ? path.dirname(now.deck) : os.homedir();
  }
  const folderOf = () => folder || folderNow();
  const isPart = (file) => { const now = circuit.state(); return Boolean(now && now.files.includes(file)); };

  // The text where the user is, or was before they went to another page
  let lastText = vscode.window.activeTextEditor;
  const textNow = () => vscode.window.activeTextEditor || vscode.window.visibleTextEditors.find((one) => one === lastText);

  return {
    documentOf, hasTab, textOf, edit, isPart, // (it is a part of the netlist that is open)
    folder: folderOf,
    // A conversation works there. Without a folder it is a new one
    workIn: (one = folderNow()) => (folder = one),
    fullOf: (name) => path.resolve(folderOf(), name), // (an agent of the user's own can name a file from its folder)
    shortOf(file) { const name = path.relative(folderOf(), file); return name.startsWith("..") ? file : name; }, // (as the agent finds it)
    cursor() {
      const editor = textNow();
      if (!editor || editor.document.uri.scheme !== "file") return undefined;
      const { document, selection } = editor, { line } = selection.active;
      return { file: document.uri.fsPath, line: line + 1, text: document.lineAt(line).text, isDirty: document.isDirty, ...(selection.isEmpty ? {} : { from: selection.start.line + 1, to: selection.end.line + 1 }) };
    },
    // The person takes a change of the agent back, or makes it again
    async put(file, text) {
      if (!(await edit(file, text))) await fs.promises.writeFile(file, text);
      if (isPart(file)) await circuit.read();
    },
    watcher: vscode.window.onDidChangeActiveTextEditor((editor) => editor && (lastText = editor)),
  };
}

module.exports = { NETLIST, filesOf };
