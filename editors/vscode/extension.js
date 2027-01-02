// The VS Code side of the HSPICE language server: it starts `netlist-lsp`
// for the documents of the language `spice` and stops it with the editor.
// For a file that is too long for the editor, it offers a copy in parts.
const { execFile } = require("child_process");
const fs = require("fs");
const path = require("path");
const vscode = require("vscode");
const { LanguageClient, TransportKind } = require("vscode-languageclient/node");

let client;
// The folder of the extension, where a packaged one has its server
let extensionPath;

// The limits of VS Code for a long file. They are fixed in the editor.
// It gives its extensions no file of more than 50 MB: such a netlist has
// no outline, no folds and no definitions. Above 20 MB or 300 000 lines it
// turns off folding and colors, unless `editor.largeFileOptimizations` is
// false.
const MB = 1024 * 1024;
const EXTENSION_LIMIT = 50 * MB;
const OPTIMIZED_LIMIT = { bytes: 20 * MB, lines: 300000 };
// A part of a split file is this much of a limit: room for the lines that
// a user adds to it.
const PART_FILL = 0.8;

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
  } catch {
    // the start reports a file that cannot be run
  }
  return packaged;
}

// Whether the call tree has an entry for each `X` line, by its name
function callHierarchyInstances(config) {
  return config.get("callHierarchy.instances") === true;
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
      callHierarchyInstances: callHierarchyInstances(config),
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
        "Install the package of your platform, or build the server with CMake " +
        "(`cmake --build build --target netlist-lsp`) and set hspiceNetlist.server.path.",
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

// The file of the active tab, when it is a file on the disk. (The editor
// has no document for a file that it does not give to extensions; its tab
// is there.)
function activeFile() {
  const tab = vscode.window.tabGroups.activeTabGroup.activeTab;
  const input = tab && tab.input;
  const isFile = input instanceof vscode.TabInputText && input.uri.scheme === "file";
  return isFile ? input.uri.fsPath : undefined;
}

// The file that includes the parts of the copy of `file`, as
// `netlist-lsp split` names it: `big.sp` gives `big.split.sp`.
function topOfCopy(file) {
  const { dir, name, ext } = path.parse(file);
  return path.join(dir, `${name}.split${ext}`);
}

// The most that a part holds, so that the editor does all for it
function partLimit() {
  const editor = vscode.workspace.getConfiguration("editor", { languageId: "spice" });
  if (editor.get("largeFileOptimizations") === false) {
    return { bytes: Math.floor(EXTENSION_LIMIT * PART_FILL) };
  }
  return {
    bytes: Math.floor(OPTIMIZED_LIMIT.bytes * PART_FILL),
    lines: Math.floor(OPTIMIZED_LIMIT.lines * PART_FILL),
  };
}

// Runs `netlist-lsp split` for `file` and gives what it prints: the path
// of the file that includes the parts, then what was done.
function runSplit(file, replace) {
  const limit = partLimit();
  const args = ["split", file, "--bytes", String(limit.bytes)];
  if (limit.lines) {
    args.push("--lines", String(limit.lines));
  }
  if (replace) {
    args.push("--replace");
  }
  const command = serverCommand(vscode.workspace.getConfiguration("hspiceNetlist"));
  return new Promise((resolve, reject) => {
    execFile(command, args, (error, stdout, stderr) => {
      if (error) {
        reject(new Error(stderr.trim() || error.message));
      } else {
        resolve(stdout.trim().split("\n"));
      }
    });
  });
}

// Writes the copy of `file` in parts, beside it, and opens the file that
// includes them.
async function splitCopy(file, replace) {
  const progress = {
    location: vscode.ProgressLocation.Notification,
    title: `HSPICE Netlist: splitting a copy of ${path.basename(file)}`,
  };
  try {
    const [top, ...done] = await vscode.window.withProgress(progress, () =>
      runSplit(file, replace),
    );
    await vscode.window.showTextDocument(vscode.Uri.file(top));
    vscode.window.showInformationMessage(done.join(" "));
  } catch (error) {
    vscode.window.showErrorMessage(`HSPICE Netlist: ${error.message}`);
  }
}

// The copy of `file` is there: asks whether to open it or to write it
// again, and does it. The sentence `why`, if any, comes first.
async function openOrSplitAgain(file, why) {
  const copy = topOfCopy(file);
  const there = `${path.basename(file)} has a copy in parts: ${path.basename(copy)}.`;
  const message = why ? `${why} ${there}` : there;
  const choice = await vscode.window.showInformationMessage(
    message,
    "Open the copy",
    "Split again",
  );
  if (choice === "Open the copy") {
    await vscode.window.showTextDocument(vscode.Uri.file(copy));
  } else if (choice === "Split again") {
    await splitCopy(file, true);
  }
}

// The command: the copy in parts of the file of the active tab
async function splitActiveFile() {
  const file = activeFile();
  if (!file) {
    vscode.window.showInformationMessage("HSPICE Netlist: open the netlist to split first.");
  } else if (fs.existsSync(topOfCopy(file))) {
    await openOrSplitAgain(file);
  } else {
    await splitCopy(file, false);
  }
}

// Offers the copy in parts when the file of the active tab is a netlist
// that the editor does not give to extensions; once for a file (`asked`).
async function offerToSplit(netlistExtensions, asked) {
  const file = activeFile();
  if (!file || asked.has(file) || !netlistExtensions.includes(path.extname(file).toLowerCase())) {
    return;
  }
  if (!vscode.workspace.getConfiguration("hspiceNetlist").get("offerToSplit")) {
    return;
  }
  const size = await fs.promises.stat(file).then(
    (stat) => stat.size,
    () => 0,
  );
  // (the tabs can change again while the size is read)
  if (size <= EXTENSION_LIMIT || asked.has(file)) {
    return;
  }
  asked.add(file);
  const why =
    `${path.basename(file)} has ${Math.round(size / MB)} MB. VS Code gives its extensions no file ` +
    `of more than ${EXTENSION_LIMIT / MB} MB, so this one has no outline, no folds and no definitions.`;
  if (fs.existsSync(topOfCopy(file))) {
    await openOrSplitAgain(file, why);
    return;
  }
  const offer =
    "A copy in parts that the editor takes has them. It is written beside the file, which is not changed.";
  if (await vscode.window.showInformationMessage(`${why} ${offer}`, "Split a copy")) {
    await splitCopy(file, false);
  }
}

// The command: the call tree by `X` line, or by subckt again. It changes
// the setting where it is set (the workspace, else the user).
async function toggleCallHierarchyInstances() {
  const config = vscode.workspace.getConfiguration("hspiceNetlist");
  const set = config.inspect("callHierarchy.instances");
  const inWorkspace = set && set.workspaceValue !== undefined;
  const target = inWorkspace
    ? vscode.ConfigurationTarget.Workspace
    : vscode.ConfigurationTarget.Global;
  const instances = !callHierarchyInstances(config);
  await config.update("callHierarchy.instances", instances, target);
  vscode.window.setStatusBarMessage(
    instances
      ? "HSPICE Netlist: the call tree lists each X line by its name. Show the call hierarchy again."
      : "HSPICE Netlist: the call tree lists each subckt once. Show the call hierarchy again.",
    8000,
  );
}

function activate(context) {
  extensionPath = context.extensionPath;
  const netlistExtensions = context.extension.packageJSON.contributes.languages[0].extensions;
  const asked = new Set();
  offerToSplit(netlistExtensions, asked);
  context.subscriptions.push(
    vscode.window.tabGroups.onDidChangeTabs(() => offerToSplit(netlistExtensions, asked)),
    vscode.commands.registerCommand("hspiceNetlist.splitFile", splitActiveFile),
    // The tree of a net through the cells: the server answers the type
    // hierarchy of the protocol for a node (there is no request for a
    // tree of another kind), and this command opens its view.
    vscode.commands.registerCommand("hspiceNetlist.traceNet", () =>
      vscode.commands.executeCommand("editor.showTypeHierarchy"),
    ),
    vscode.commands.registerCommand(
      "hspiceNetlist.toggleCallHierarchyInstances",
      toggleCallHierarchyInstances,
    ),
    vscode.commands.registerCommand("hspiceNetlist.restartServer", async () => {
      await stopClient();
      await startClient();
    }),
    vscode.workspace.onDidChangeConfiguration(async (event) => {
      // The server takes this one as it runs: the next answer follows it.
      if (event.affectsConfiguration("hspiceNetlist.callHierarchy.instances") && client) {
        const config = vscode.workspace.getConfiguration("hspiceNetlist");
        client
          .sendNotification("workspace/didChangeConfiguration", {
            settings: { callHierarchyInstances: callHierarchyInstances(config) },
          })
          .catch(() => {});
      }
      if (
        event.affectsConfiguration("hspiceNetlist.server.path") ||
        event.affectsConfiguration("hspiceNetlist.inlayHints.enabled") ||
        event.affectsConfiguration("hspiceNetlist.inlayHints.pinNames") ||
        event.affectsConfiguration("editor.foldingMaximumRegions", { languageId: "spice" })
      ) {
        await stopClient();
        await startClient();
      }
    }),
  );
  return startClient();
}

function deactivate() {
  return stopClient();
}

module.exports = { activate, deactivate };
