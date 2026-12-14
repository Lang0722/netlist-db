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
  if (client) {
    const stopping = client;
    client = undefined;
    await stopping.stop().catch(() => {});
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
