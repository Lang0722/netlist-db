// What a window begins with: the netlist of the command line, the drawing of the last session, or
// the start page.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { isCalledNetlist, isNetlist, short } = require("./files");

function beginOf({ context, settings, now, view, lists, recent, netlist, showLine, makeRoom }) {
  // In a window that has nothing open there is the start page. A netlist of the command line, which
  // VS Code shows as a text, is shown as a circuit, and with a line of it (`-g netlist:12`) as
  // both. If it does not exist, VS Code shows an empty new text of that name: the start page says
  // so. Our VS Code (cut/cut.patch) does not load the text of a large file, so that a large netlist
  // is drawn sooner: it is loaded if it is no netlist.
  async function begin() {
    const first = settings.get("netlist") || process.env.CIRCUIT_NETLIST;
    const isWanted = settings.get("startPage");
    if (first) return netlist.open(first, process.env.CIRCUIT_AT);
    recent.find();
    const tabs = vscode.window.tabGroups.all.flatMap((group) => group.tabs);
    const [tab] = tabs;
    const uri =
      tabs.length === 1 &&
      !vscode.workspace.workspaceFolders &&
      tab.input instanceof vscode.TabInputText
        ? tab.input.uri
        : undefined;
    const document =
      uri && vscode.workspace.textDocuments.find((d) => String(d.uri) === String(uri));
    const isNew =
      uri &&
      uri.scheme === "untitled" &&
      path.isAbsolute(uri.path) &&
      document &&
      !document.getText();
    if (isWanted && !tabs.length) await showStart();
    else if (isWanted && isNew && (isCalledNetlist(uri.fsPath) || !path.extname(uri.fsPath))) {
      // (`notes.txt` can be a text to write)
      await vscode.commands.executeCommand("workbench.action.revertAndCloseActiveEditor");
      netlist.failed(
        uri.fsPath,
        false,
        `there is no such file in ${short(path.dirname(uri.fsPath))}`,
      );
      await showStart();
    } else if (uri && uri.scheme === "file" && !tab.isDirty) {
      if (isWanted && (await isNetlist(uri.fsPath))) {
        const editor =
          document && vscode.window.visibleTextEditors.find((one) => one.document === document);
        const line = editor ? editor.selection.active.line : 0;
        await netlist.open(uri);
        if (!now.level) return;
        await vscode.window.tabGroups.close(tab, true);
        if (line) await showLine({ file: uri.fsPath, line: line + 1 });
      } else if (!document) await vscode.commands.executeCommand("vscode.open", uri);
    }
  }
  async function showStart() {
    view.open();
    await lists.arrange();
  }

  // The drawing was open at the end of the last session
  async function restore(restored, state) {
    const hadKeys = restored.active;
    view.open(restored);
    if (!lists.isSeen && context.workspaceState.get("isInFront", true)) {
      // an unmodified VS Code starts with the Explorer
      await vscode.commands.executeCommand(
        `workbench.view.extension.circuit${context.workspaceState.get("isInFront") === "history" ? "-history" : ""}`,
      ); // (it takes the keyboard)
      view.giveBack(hadKeys);
      makeRoom(); // (the agent can be there already)
    }
    if (!state || !state.deck || now.engine || now.coming) return;
    now.place = state.at;
    const isThere = await fs.promises.access(state.deck).then(
      () => true,
      () => false,
    );
    if (isThere) await netlist.read(state.deck, "", true);
    else netlist.failed(state.deck, false, "it is not there any more");
  }

  context.subscriptions.push(
    vscode.window.registerWebviewPanelSerializer("circuit.schematic", {
      deserializeWebviewPanel: restore,
    }),
  );
  return begin;
}

module.exports = { beginOf };
