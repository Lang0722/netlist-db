// The files of the person, for the agent: which one a name means, what stands in it, and how it is
// changed. Edits that are not saved count. And one that is open is changed in the editor: so the
// person sees it at once, and can take it back.
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { editsOf } = require("./change");

const NETLIST = { language: "spice" }; // what the editor calls the text of a netlist
const isPicture = (file) => /\.(png|jpe?g|gif|webp|bmp)$/i.test(file);
const hasPicture = () =>
  vscode.window.tabGroups.all.some(({ tabs }) =>
    tabs.some(({ input }) => input && input.uri && isPicture(input.uri.fsPath)),
  );
// What the window can show of a file: a "picture", a "text", or nothing. Waves and programs have a
// zero somewhere at their beginning
async function kindOf(file) {
  let one;
  try {
    // (a folder; and to open a pipe would wait for its other end)
    if (!(await fs.promises.stat(file)).isFile()) return undefined;
    if (isPicture(file)) return "picture";
    one = await fs.promises.open(file);
    const { buffer, bytesRead } = await one.read(Buffer.alloc(1024), 0, 1024, 0);
    return buffer.subarray(0, bytesRead).includes(0) ? undefined : "text";
  } catch {
    return undefined; // (it is not there, or the person may not read it)
  } finally {
    if (one) await one.close();
  }
}
const documentOf = (file) =>
  vscode.workspace.textDocuments.find(
    (one) => one.uri.scheme === "file" && one.uri.fsPath === file && !one.isClosed,
  );
const tabOf = (file) =>
  vscode.window.tabGroups.all
    .flatMap(({ tabs }) => tabs)
    .find(
      ({ input }) =>
        input instanceof vscode.TabInputText &&
        input.uri.scheme === "file" &&
        input.uri.fsPath === file,
    );
// The text with the edits of the person that are not saved; undefined: there are none, so it is the
// one on the disk
function unsavedOf(file) {
  const document = documentOf(file);
  return document && document.isDirty ? document.getText() : undefined;
}
async function textOf(file) {
  return unsavedOf(file) ?? fs.promises.readFile(file, "utf8");
}

// Whether a file is changed in the editor. A text that is too large for plugins is changed on the
// disk, and the editor reads it again: but not when it has changes of its own
function isEdited(file) {
  if (documentOf(file)) return true;
  if ((tabOf(file) || {}).isDirty) {
    throw new Error(
      "the person has changes in this file that are not saved, and it is too large to be changed in the editor. Nothing was written: ask the person to save it first",
    );
  }
  return false;
}
// Changes a file that is open. The answer is what is not as it should be, `{ note }`
async function edit(file, difference) {
  const document = documentOf(file);
  const wasDirty = document.isDirty;
  const all = editsOf(document, difference);
  const edits = new vscode.WorkspaceEdit();
  if (!all) {
    throw new Error(
      "the text in the editor is another one now. Nothing was written: read the file again",
    );
  }
  for (const { range, text } of all) edits.replace(document.uri, new vscode.Range(...range), text);
  if (all.length && !(await vscode.workspace.applyEdit(edits))) {
    throw new Error("the editor did not take the change");
  }
  if (wasDirty) {
    return {
      note: "The person has changes in this file that are not saved, so it was not saved now either. The circuit tools see it as it was, until the person saves it.",
    };
  }
  return (await document.save())
    ? {}
    : { note: "The change is in the editor, but the file could not be saved." };
}

function filesOf(circuit) {
  // The folder where the agent works: that of the window, else that of the netlist. An earlier
  // conversation has its own, and `/cd` goes to another
  let folder;
  function folderNow() {
    const [open] = vscode.workspace.workspaceFolders || [];
    const now = circuit.state();
    return open && open.uri.scheme === "file"
      ? open.uri.fsPath
      : now
        ? path.dirname(now.deck)
        : os.homedir();
  }
  const folderOf = () => folder || folderNow();
  const isPart = (file) => {
    const now = circuit.state();
    return Boolean(now && now.files.includes(file));
  };

  // Where the cursor is in an editor: `{ file, line, text, isDirty }`, with `from` and `to` if
  // lines are selected
  function placeIn({
    document,
    selection: {
      active: { line },
      start,
      end,
      isEmpty,
    },
  }) {
    // (the last line is only touched at its beginning)
    const isTouched = end.line > start.line && !end.character;
    return {
      file: document.uri.fsPath,
      line: line + 1,
      text: document.lineAt(line).text,
      isDirty: document.isDirty,
      ...(isEmpty ? {} : { from: start.line + 1, to: end.line + (isTouched ? 0 : 1) }),
    };
  }

  return {
    hasTab: (file) => Boolean(tabOf(file)),
    unsavedOf,
    textOf,
    isEdited,
    edit,
    isPart, // (it is a part of the netlist that is open)
    folder: folderOf,
    // A conversation works there. Without a folder it is a new one
    workIn: (one = folderNow()) => (folder = one),
    // (an agent of the user's own can name a file from its folder)
    fullOf: (name) => path.resolve(folderOf(), name),
    shortOf(file) {
      const name = path.relative(folderOf(), file);
      return name.startsWith("..") ? file : name;
    }, // (as the agent finds it)
    placeIn,
    // A picture that the agent has made, such as a plot: below the drawing, as a text is, but with
    // more room. (The person can take that away: the next one leaves it so.) A link leads to it,
    // too
    showPicture: (file) =>
      circuit.cursor.quietly(async () =>
        vscode.commands.executeCommand("vscode.open", vscode.Uri.file(file), {
          viewColumn: await circuit.columnOfText(hasPicture() ? 0 : 0.5),
          preserveFocus: true,
          preview: false,
        }),
      ),
    // The place where the person is in a file, or was before they went to another page
    cursor() {
      const { last } = circuit.cursor;
      return last && last.document.uri.scheme === "file" ? placeIn(last) : undefined;
    },
  };
}

module.exports = { NETLIST, filesOf, kindOf };
