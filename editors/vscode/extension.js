// The VS Code side of the HSPICE language server: it starts `netlist-lsp`
// for the documents of the language `spice` and stops it with the editor.
const fs = require("fs");
const path = require("path");
const vscode = require("vscode");
const { LanguageClient, TransportKind } = require("vscode-languageclient/node");

let client;
// The folder of the extension, where a packaged one has its server
let extensionPath;

// The server to start: the one of the setting; else the one that the
// package of this platform holds (`server/netlist-lsp`); else `netlist-lsp`
// on PATH.
function serverCommand(config) {
  const set = (config.get("server.path") || "").trim();
  if (set) {
    return set;
  }
  const name = process.platform === "win32" ? "netlist-lsp.exe" : "netlist-lsp";
  const packaged = path.join(extensionPath || "", "server", name);
  if (!fs.existsSync(packaged)) {
    return "netlist-lsp";
  }
  try {
    // (a package that was unpacked without its file modes)
    fs.chmodSync(packaged, 0o755);
  } catch (error) {
    // the start reports a file that cannot be run
  }
  return packaged;
}

function startClient() {
  const config = vscode.workspace.getConfiguration("hspiceNetlist");
  const command = serverCommand(config);
  const serverOptions = { command, args: [], transport: TransportKind.stdio };
  const clientOptions = {
    documentSelector: [{ scheme: "file", language: "spice" }],
    outputChannelName: "HSPICE Netlist",
    initializationOptions: {
      inlayHints: config.get("inlayHints.enabled") !== false,
      pinNames: config.get("inlayHints.pinNames") !== false,
      // The editor shows this many folds, and of more it keeps the first
      // ones: the server chooses the ones to give (the subckts of the
      // whole text first).
      foldingRangeLimit: vscode.workspace
        .getConfiguration("editor", { languageId: "spice" })
        .get("foldingMaximumRegions"),
    },
  };
  client = new LanguageClient("hspiceNetlist", "HSPICE Netlist", serverOptions, clientOptions);
  return client.start().catch((error) => {
    vscode.window.showErrorMessage(
      `HSPICE Netlist: cannot start the language server "${command}" (${error.message}). ` +
        "Install the package of your platform, or build the server with " +
        "`cargo build --release -p netlist-lsp` and set hspiceNetlist.server.path."
    );
  });
}

async function stopClient() {
  longFiles.clear();
  if (client) {
    const stopping = client;
    client = undefined;
    await stopping.stop().catch(() => {});
  }
}

// ---- Files that VS Code does not give to extensions ---------------------
//
// VS Code gives no extension a file of more than 50 MB: the server gets no
// text for it and is asked nothing, so "Go to Definition" does nothing
// there. For such a file the extension asks the server itself: the server
// reads the file from the disk and finds the definition of the name at
// the cursor. (The folds of such a file are those of the editor, from the
// markers of language-configuration.json.)

// The files that the server was told to read, by URI
const longFiles = new Set();

// The URI of the file in the active tab
function activeFile() {
  const tab = vscode.window.tabGroups.activeTabGroup.activeTab;
  const input = tab && tab.input;
  if (input instanceof vscode.TabInputText && input.uri.scheme === "file") {
    return input.uri;
  }
  return undefined;
}

// The word at the cursor of an editor whose text no extension gets. The
// editor does not say where its cursor is either, so the word is taken
// through the clipboard: the editor selects it and copies it, and the
// clipboard gets its text back. "" when there is no word there.
async function wordAtCursor() {
  const kept = await vscode.env.clipboard.readText();
  try {
    await vscode.env.clipboard.writeText("");
    // (with a selection, the next command would select its next match)
    await vscode.commands.executeCommand("cancelSelection");
    await vscode.commands.executeCommand("editor.action.addSelectionToNextFindMatch");
    await vscode.commands.executeCommand("editor.action.clipboardCopyAction");
    const word = await vscode.env.clipboard.readText();
    await vscode.commands.executeCommand("cancelSelection");
    // (with no word at the cursor, the copy is the whole line)
    return /\s/.test(word) ? "" : word;
  } finally {
    await vscode.env.clipboard.writeText(kept);
  }
}

// What the server answers for the name `name` in the file `uri`, which it
// reads from the disk the first time
async function definitionOfName(uri, name) {
  const textDocument = { uri: client.code2ProtocolConverter.asUri(uri) };
  await client.sendNotification("hspiceNetlist/openFile", { textDocument });
  longFiles.add(textDocument.uri);
  for (;;) {
    // (the server answers `reading` after 5 s while it parses the file)
    const answer = await client.sendRequest("hspiceNetlist/definitionOfName", { textDocument, name });
    if (!answer.reading) {
      return answer;
    }
  }
}

// "Go to Definition" in a file that the editor does not give
async function goToDefinitionInLongFile() {
  if (vscode.window.activeTextEditor) {
    // the editor gives this file: its own command
    return vscode.commands.executeCommand("editor.action.revealDefinition");
  }
  const uri = activeFile();
  if (!uri || !client) {
    return undefined;
  }
  const capabilities = (client.initializeResult || {}).capabilities || {};
  if (!(capabilities.experimental || {}).hspiceNetlistLongFiles) {
    return vscode.window.showWarningMessage(
      "HSPICE Netlist: this netlist-lsp is older than the extension and does not read long files. " +
        "Update the server (setting hspiceNetlist.server.path)."
    );
  }
  const name = await wordAtCursor();
  if (!name) {
    return vscode.window.showInformationMessage("HSPICE Netlist: there is no name at the cursor.");
  }
  const file = path.basename(uri.fsPath);
  const answer = await vscode.window.withProgress(
    { location: vscode.ProgressLocation.Window, title: `HSPICE Netlist: reading ${file}` },
    () => definitionOfName(uri, name)
  );
  const places = answer.locations.map((place) => ({
    label: place.text,
    description: `${path.basename(vscode.Uri.parse(place.uri).fsPath)}:${place.range.start.line + 1}`,
    place,
  }));
  if (places.length === 0) {
    return vscode.window.showInformationMessage(`HSPICE Netlist: no definition found for '${name}'.`);
  }
  let chosen = places[0];
  if (places.length > 1) {
    // a name with a definition in several subckts: the cursor would say
    // which one, and the editor does not give it
    const count = answer.more ? `the first ${places.length}` : `${places.length}`;
    chosen = await vscode.window.showQuickPick(places, {
      placeHolder: `'${name}' has a definition in several places (${count}): choose one`,
      matchOnDescription: true,
    });
    if (!chosen) {
      return undefined;
    }
  }
  const { uri: target, range } = chosen.place;
  return vscode.commands.executeCommand("vscode.open", vscode.Uri.parse(target), {
    selection: client.protocol2CodeConverter.asRange(range),
  });
}

// Tells the server to forget the long files that no tab shows any more.
function closeLongFiles() {
  const shown = new Set();
  for (const group of vscode.window.tabGroups.all) {
    for (const tab of group.tabs) {
      if (tab.input instanceof vscode.TabInputText) {
        shown.add(client.code2ProtocolConverter.asUri(tab.input.uri));
      }
    }
  }
  for (const uri of [...longFiles]) {
    if (!shown.has(uri)) {
      longFiles.delete(uri);
      client.sendNotification("hspiceNetlist/closeFile", { textDocument: { uri } });
    }
  }
}

function activate(context) {
  extensionPath = context.extensionPath;
  context.subscriptions.push(
    // The tree of a net through the cells: the server answers the type
    // hierarchy of the protocol for a node (there is no request for a
    // tree of another kind), and this command opens its view.
    vscode.commands.registerCommand("hspiceNetlist.traceNet", () =>
      vscode.commands.executeCommand("editor.showTypeHierarchy")
    ),
    vscode.commands.registerCommand("hspiceNetlist.goToDefinitionInLongFile", goToDefinitionInLongFile),
    vscode.window.tabGroups.onDidChangeTabs((event) => {
      if (client && longFiles.size > 0 && event.closed.length > 0) {
        closeLongFiles();
      }
    }),
    vscode.commands.registerCommand("hspiceNetlist.restartServer", async () => {
      await stopClient();
      await startClient();
    }),
    vscode.workspace.onDidChangeConfiguration(async (event) => {
      if (
        event.affectsConfiguration("hspiceNetlist.server.path") ||
        event.affectsConfiguration("hspiceNetlist.inlayHints.enabled") ||
        event.affectsConfiguration("hspiceNetlist.inlayHints.pinNames") ||
        event.affectsConfiguration("editor.foldingMaximumRegions", { languageId: "spice" })
      ) {
        await stopClient();
        await startClient();
      }
    })
  );
  return startClient();
}

function deactivate() {
  return stopClient();
}

module.exports = { activate, deactivate };
