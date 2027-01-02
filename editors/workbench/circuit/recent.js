// The lists of files on the start page: the last netlists, and those of the folder that is open.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { ENDINGS, short } = require("./files");

function recentOf({ context, now, view }) {
  const recent = () => context.globalState.get("recent", []);
  const remember = (file, isGone) =>
    context.globalState.update(
      "recent",
      [...(isGone ? [] : [file]), ...recent().filter((one) => one !== file)].slice(0, 10),
    );
  let here = []; // the netlists in the folder that is open
  const row = (file, folder) => ({ path: file, name: path.basename(file), place: folder });
  function sendFiles() {
    const [folder] = vscode.workspace.workspaceFolders || [];
    view.tell({
      type: "start",
      recent: recent().map((file) => row(file, short(path.dirname(file)))),
      here: here.map((file) =>
        row(file, path.dirname(vscode.workspace.asRelativePath(file, false)).replace(/^\.$/, "")),
      ),
      folder: folder && folder.name,
      fault: now.fault,
      isConnected: context.globalState.get("virtuoso", false),
      isOpening: (now.engine || now.coming || now.draft) !== undefined,
    });
  }
  // The newest netlists of the folder. It can be a tree of a million files on a slow disk: so not
  // for long
  async function findHere() {
    if (!vscode.workspace.workspaceFolders) return;
    const limit = new vscode.CancellationTokenSource();
    const timer = setTimeout(() => limit.cancel(), 5000);
    const found = await vscode.workspace
      .findFiles(
        `{${["netlist", ...ENDINGS.map((one) => `*.${one}`)].map((one) => `**/${one}`).join(",")}}`,
        undefined,
        300,
        limit.token,
      )
      .then(
        (all) => all,
        () => [],
      );
    clearTimeout(timer);
    const ages = await Promise.all(
      found.map(({ fsPath }) =>
        fs.promises.stat(fsPath).then(
          (s) => [fsPath, s.mtimeMs],
          () => undefined,
        ),
      ),
    );
    here = ages
      .filter(Boolean)
      .sort((a, b) => b[1] - a[1])
      .slice(0, 12)
      .map(([file]) => file);
    sendFiles();
  }

  return {
    send: sendFiles,
    find: findHere,
    remember: (file, isGone) => remember(file, isGone).then(sendFiles),
  };
}

module.exports = { recentOf };
