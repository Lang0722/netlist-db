// What a window begins with: the netlist of the command line, the drawing of the last session, or the start page.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { isCalledNetlist, isNetlist, short } = require("./files");

function beginOf({ context, settings, now, view, lists, recent, netlist }) {
  // In a window that has nothing open there is the start page. A netlist of the command line, which VS Code shows as a
  // text, is shown as a circuit. If it does not exist, VS Code shows an empty new text of that name: the start page says so.
  async function begin() {
    const first = settings.get("netlist") || process.env.CIRCUIT_NETLIST;
    if (first) return netlist.open(first, process.env.CIRCUIT_AT);
    recent.find();
    if (!settings.get("startPage")) return;
    const tabs = vscode.window.tabGroups.all.flatMap((group) => group.tabs), [tab] = tabs;
    const uri = tabs.length === 1 && !vscode.workspace.workspaceFolders && tab.input instanceof vscode.TabInputText ? tab.input.uri : undefined;
    const isNew = uri && uri.scheme === "untitled" && path.isAbsolute(uri.path) && vscode.workspace.textDocuments.some((d) => String(d.uri) === String(uri) && !d.getText());
    const isWrong = isNew && (isCalledNetlist(uri.fsPath) || !path.extname(uri.fsPath)); // (`notes.txt` can be a text to write)
    if (isWrong) {
      await vscode.commands.executeCommand("workbench.action.revertAndCloseActiveEditor");
      netlist.failed(uri.fsPath, false, `there is no such file in ${short(path.dirname(uri.fsPath))}`);
    }
    if (!tabs.length || isWrong) {
      view.open();
      await lists.arrange();
    } else if (uri && uri.scheme === "file" && !tab.isDirty && (await isNetlist(uri.fsPath))) {
      await netlist.open(uri);
      if (now.level) await vscode.window.tabGroups.close(tab, true);
    }
  }

  // The drawing was open at the end of the last session
  async function restore(restored, state) {
    const hadKeys = restored.active;
    view.open(restored);
    if (!lists.isSeen && context.workspaceState.get("isInFront", true)) { // an unmodified VS Code starts with the Explorer
      await vscode.commands.executeCommand("workbench.view.extension.circuit"); // (it takes the keyboard)
      view.giveBack(hadKeys);
    }
    if (!state || !state.deck || now.engine || now.coming) return;
    now.place = state.at;
    const isThere = await fs.promises.access(state.deck).then(() => true, () => false);
    if (isThere) await netlist.read(state.deck, "", true);
    else netlist.failed(state.deck, false, "it is not there any more");
  }

  context.subscriptions.push(vscode.window.registerWebviewPanelSerializer("circuit.schematic", { deserializeWebviewPanel: restore }));
  return begin;
}

module.exports = { beginOf };
