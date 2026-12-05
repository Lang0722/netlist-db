// The VS Code side of the HSPICE language server: it starts `netlist-lsp`
// for the documents of the language `spice` and stops it with the editor.
const vscode = require("vscode");
const { LanguageClient, TransportKind } = require("vscode-languageclient/node");

let client;

function startClient() {
  const config = vscode.workspace.getConfiguration("hspiceNetlist");
  const command = config.get("server.path") || "netlist-lsp";
  const serverOptions = { command, args: [], transport: TransportKind.stdio };
  const clientOptions = {
    documentSelector: [{ scheme: "file", language: "spice" }],
    outputChannelName: "HSPICE Netlist",
    initializationOptions: { inlayHints: config.get("inlayHints.enabled") !== false },
  };
  client = new LanguageClient("hspiceNetlist", "HSPICE Netlist", serverOptions, clientOptions);
  return client.start().catch((error) => {
    vscode.window.showErrorMessage(
      `HSPICE Netlist: cannot start the language server "${command}" (${error.message}). ` +
        "Build it with `cargo build --release -p netlist-lsp` and set hspiceNetlist.server.path."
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
  context.subscriptions.push(
    vscode.commands.registerCommand("hspiceNetlist.restartServer", async () => {
      await stopClient();
      await startClient();
    }),
    vscode.workspace.onDidChangeConfiguration(async (event) => {
      if (
        event.affectsConfiguration("hspiceNetlist.server.path") ||
        event.affectsConfiguration("hspiceNetlist.inlayHints.enabled")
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
