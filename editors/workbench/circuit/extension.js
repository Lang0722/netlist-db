// Shows a netlist as a circuit: its blocks in a tree on the left, a page with the drawing in the middle (media/page.js),
// and its text below the drawing when it is asked for. Only the public plugin API is used, so the same files also run in
// an unmodified VS Code.
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("./client");
const { Hierarchy, Cells } = require("./trees");

const ENDINGS = ["sp", "spi", "spice", "hsp", "cir", "ckt", "cdl", "net", "netlist", "spf", "dspf"]; // (package.json has them too)
const above = (at) => at.slice(0, Math.max(0, at.lastIndexOf(".")));
const short = (folder) => (folder === os.homedir() || folder.startsWith(os.homedir() + path.sep) ? "~" + folder.slice(os.homedir().length) : folder);

// VS Code knows a netlist by the ending of its name. This one can have another, or none
const asNetlist = async (document) => {
  if (document.languageId !== "plaintext") return document;
  return vscode.languages.setTextDocumentLanguage(document, "spice").then((d) => d, () => document);
};
const COMMAND = /^[ \t]*\.(subckt|macro|include|inc|lib|model|param|global|options?|tran|ac|dc|end)\b/im;
// (Virtuoso writes a netlist for Spectre if nobody tells it otherwise, and calls it "netlist" too)
const SPECTRE = /^[ \t]*simulator[ \t]+lang[ \t]*=[ \t]*spectre\b|^\/\/ (Library|Cell|View) name:|\n[ \t]*(inline[ \t]+)?(subckt[ \t]+\S|ends([ \t]+[\w!]+)?[ \t]*$)|^[^*$\n]*\([^()\n]*\)[ \t]+(vsource|isource|resistor|capacitor|inductor)\b/m;
const VERILOG = /^[ \t]*(module[ \t]+[\w\\]|endmodule\b|`(include|timescale|define)\b)/m;
const EXPORT = "This program reads HSPICE, SPICE and CDL. From Virtuoso: File → Export → CDL in its main window, or the simulator hspiceD in ADE.";
const startOf = async (file) => {
  const one = await fs.promises.open(file), start = Buffer.alloc(65536);
  const { bytesRead } = await one.read(start, 0, start.length, 0).finally(() => one.close());
  return start.toString("latin1", 0, bytesRead);
};
const isCalledNetlist = (file) => path.basename(file) === "netlist" || ENDINGS.includes(path.extname(file).slice(1).toLowerCase());
async function isNetlist(file) {
  if (isCalledNetlist(file)) return true;
  const text = await startOf(file).catch(() => "");
  return COMMAND.test(text) || SPECTRE.test(text);
}
// A reader of netlists finds something in any file, and a drawing of that is wrong. So the user is told what the file is:
// [why it is not opened, what to do]. `isEmpty`: the reader has found nothing in it
function whyNot(text, isEmpty) {
  if (/^(\x1f\x8b|BZh|PK\x03\x04|\xfd7zXZ)/.test(text)) return ["it is packed", "Unpack it, and open the file that comes out."];
  if ((text.match(/[\0-\x08\x0e-\x1f]/g) || []).length > text.length / 100) return ["it is not a text", EXPORT];
  if (COMMAND.test(text) && !isEmpty) return undefined;
  return SPECTRE.test(text) ? ["it is a Spectre netlist", EXPORT] : VERILOG.test(text) ? ["it is Verilog", EXPORT] : undefined;
}

function activate(context) {
  const settings = vscode.workspace.getConfiguration("circuit");
  const tool = settings.get("engine") || context.asAbsolutePath("bin/circuit-engine");
  let deck, engine; // the netlist that is open, and the engine that has read it
  let coming; // the engine that is reading
  let files = new Set(); // all files of the netlist
  let version = 0; // counts how often a netlist was read
  let home; // where to start in a netlist of definitions alone (a CDL export, a library): its largest top cell
  let level; // the engine's answer for the level that is open
  let place = ""; // where the user went: `level` is above it while the netlist does not have the instance
  let fault; // why the last netlist was not opened
  const hierarchy = new Hierarchy(), cells = new Cells();
  const tree = vscode.window.createTreeView("circuit.hierarchy", { treeDataProvider: hierarchy, showCollapseAll: true });
  const mark = vscode.window.createTextEditorDecorationType({ isWholeLine: true, backgroundColor: new vscode.ThemeColor("editor.findMatchHighlightBackground"), overviewRulerColor: new vscode.ThemeColor("charts.yellow") });
  context.subscriptions.push(tree, mark, vscode.window.createTreeView("circuit.cells", { treeDataProvider: cells }), { dispose() { watch([]); if (engine) engine.dispose(); } });

  // ------------------------------------------------------------------------ the page

  let panel, isReady = false; // it listens
  let hasKeys = false, wantsKeys = false; // it has the keyboard; it gets the keyboard as soon as it listens
  let look = context.globalState.get("look", {}); // as the user likes the page
  const tell = (message) => { if (panel && isReady) panel.webview.postMessage(message); };
  const TAKE = { // what the page asks for
    ready() {
      isReady = true;
      if (wantsKeys) panel.reveal();
      wantsKeys = false;
      tell({ type: "look", look });
      sendFiles();
      if (level) send();
      else if (coming) tell({ type: "reading", name: coming.name });
    },
    ask: async ({ id, question }) => tell({ type: "answer", id, answer: engine ? await engine.ask(...question) : { error: "no netlist is open" } }),
    go: (m) => go(m.path),
    open: (m) => openNetlist(m.path),
    example: () => openExample(),
    text: (m) => showText(m),
    noText: () => hideText(),
    look: (m) => keepLook(m.look),
    keys: (m) => void (hasKeys = m.has),
    copy: (m) => vscode.env.clipboard.writeText(m.text),
    save: (m) => save(m),
  };
  function keepLook(next) {
    look = next;
    return context.globalState.update("look", look);
  }

  // `restored`: the panel of the last session, in its place
  function open(restored) {
    if (panel) return restored ? restored.dispose() : panel.reveal(undefined, true);
    const media = vscode.Uri.joinPath(context.extensionUri, "media"), options = { enableScripts: true, localResourceRoots: [media] };
    if (restored) restored.webview.options = options;
    panel = restored || vscode.window.createWebviewPanel("circuit.schematic", "Circuit", { viewColumn: vscode.ViewColumn.One }, { ...options, retainContextWhenHidden: true });
    panel.iconPath = vscode.Uri.joinPath(media, "circuit.svg");
    isReady = hasKeys = false;
    panel.onDidDispose(() => {
      panel = undefined;
      offer();
    });
    panel.webview.onDidReceiveMessage((m) => Promise.resolve(m.type in TAKE && TAKE[m.type](m)).catch((e) => vscode.window.showErrorMessage(e.message)));
    const frame = fs.readFileSync(vscode.Uri.joinPath(media, "page.html").fsPath, "utf8");
    panel.webview.html = frame.replace(/{{media}}/g, String(panel.webview.asWebviewUri(media))).replace(/{{source}}/g, panel.webview.cspSource);
  }

  function send() {
    // (a flat netlist has no drawing, and its elements would keep the page busy for half a minute)
    const count = level.elements.length, shown = count > 100000 ? { ...level, elements: [], count } : { ...level, count };
    tell({ type: "level", level: shown, deck: path.basename(deck), file: deck, version, state: { deck, at: level.path } });
  }

  // The keyboard goes to the page, if it is not there: VS Code takes it away for a moment, and a key that is pressed then is lost
  const focus = () => { if (!panel.active || !hasKeys) panel.reveal(); };

  // The blocks of the netlist on the left, and the keyboard in the drawing
  async function arrange() {
    if (tree.visible) return panel && focus();
    await vscode.commands.executeCommand("workbench.view.extension.circuit"); // (it takes the keyboard)
    if (panel) panel.reveal();
  }

  // A command of the page: from a key, the menu or the command palette
  async function command(name) {
    if (!panel) open();
    focus();
    for (let k = 0; k < 100 && !isReady; k++) await new Promise((done) => setTimeout(done, 50));
    for (let k = 0; k < 20 && !hasKeys; k++) await new Promise((done) => setTimeout(done, 20)); // (or the find box has the keyboard, and loses it)
    tell({ type: "do", command: name });
  }

  // ------------------------------------------------------------------- the lists of files

  const recent = () => context.globalState.get("recent", []);
  const remember = (file, isGone) => context.globalState.update("recent", [...(isGone ? [] : [file]), ...recent().filter((one) => one !== file)].slice(0, 10));
  let here = []; // the netlists in the folder that is open
  const row = (file, folder) => ({ path: file, name: path.basename(file), place: folder });
  function sendFiles() {
    const [folder] = vscode.workspace.workspaceFolders || [];
    tell({ type: "start", recent: recent().map((file) => row(file, short(path.dirname(file)))), here: here.map((file) => row(file, path.dirname(vscode.workspace.asRelativePath(file, false)).replace(/^\.$/, ""))), folder: folder && folder.name, fault, isOpening: engine !== undefined || coming !== undefined });
  }
  // The newest netlists of the folder. It can be a tree of a million files on a slow disk: so not for long
  async function findHere() {
    if (!vscode.workspace.workspaceFolders) return;
    const limit = new vscode.CancellationTokenSource(), timer = setTimeout(() => limit.cancel(), 5000);
    const found = await vscode.workspace.findFiles(`{${["netlist", ...ENDINGS.map((one) => `*.${one}`)].map((one) => `**/${one}`).join(",")}}`, undefined, 300, limit.token).then((all) => all, () => []);
    clearTimeout(timer);
    const ages = await Promise.all(found.map(({ fsPath }) => fs.promises.stat(fsPath).then((s) => [fsPath, s.mtimeMs], () => undefined)));
    here = ages.filter(Boolean).sort((a, b) => b[1] - a[1]).slice(0, 12).map(([file]) => file);
    sendFiles();
  }

  // ---------------------------------------------------------------- the text of the netlist

  let probing = false; // the cursor in the text is moved by the page
  let showing = 0; // texts that this program is opening or closing
  const isText = (tab) => tab.input instanceof vscode.TabInputText && files.has(tab.input.uri.fsPath);

  // Shows the line of an element of the open level, or any line. A drawing is wide, and so are the lines of a netlist: the
  // text is below the drawing. If there are two groups of editors already, they stay where the user has put them.
  async function showText({ name, line, file }) {
    if (!level) return;
    const element = level.elements.find((e) => e.name === name);
    const uri = vscode.Uri.file(file || (element && element.file) || level.file), n = line || (element ? element.line : level.line) || 1;
    const at = { viewColumn: vscode.ViewColumn.Two, preserveFocus: true, preview: false };
    showing++;
    try {
      if (vscode.window.tabGroups.all.length < 2) await vscode.commands.executeCommand("vscode.setEditorLayout", { orientation: 1, groups: [{ size: 0.68 }, { size: 0.32 }] });
      if ((await vscode.workspace.fs.stat(uri)).size > 50 * 2 ** 20) { // VS Code shows such a file, but hands it to no plugin
        const start = new vscode.Position(n - 1, 0);
        return await vscode.commands.executeCommand("vscode.open", uri, { ...at, selection: new vscode.Range(start, start) });
      }
      probing = true;
      const document = await asNetlist(await vscode.workspace.openTextDocument(uri)), editor = await vscode.window.showTextDocument(document, at);
      const { range } = document.lineAt(Math.min(n, document.lineCount) - 1); // (it can have edits that are not saved)
      editor.selection = new vscode.Selection(range.start, range.start);
      editor.setDecorations(mark, [range]);
      editor.revealRange(range, vscode.TextEditorRevealType.InCenter);
      setTimeout(() => (probing = false), 150);
    } finally {
      showing--;
    }
  }
  async function hideText() { // (a text with edits that are not saved stays)
    const below = vscode.window.tabGroups.all.filter((group) => !panel || group.viewColumn !== panel.viewColumn), tabs = below.flatMap((group) => group.tabs).filter((tab) => isText(tab) && !tab.isDirty);
    showing++;
    if (tabs.length) await vscode.window.tabGroups.close(tabs, true).then(undefined, () => {});
    showing--;
  }
  function tabsChanged({ closed }) { // the user closed the text: then it stays closed
    if (!look.isText || showing || !panel || !closed.some(isText)) return;
    keepLook({ ...look, isText: false });
    tell({ type: "look", look });
  }

  // The element on the line of the cursor is selected in the drawing too
  function follow(editor) {
    if (probing || !level || !editor) return;
    editor.setDecorations(mark, []); // (it is the line that was shown last)
    const [file, line] = [editor.document.uri.fsPath, editor.selection.active.line + 1], element = level.elements.find((e) => e.line === line && (e.file || level.file) === file);
    if (element) tell({ type: "select", name: element.name });
  }

  // -------------------------------------------------------------- the netlist and its levels

  // Opens the level `at`. `again`: the netlist was read again, and the user is at work in one of its files
  async function go(at, again) {
    if (!engine) return;
    if (!at && home) at = level ? level.top : home; // above a top cell there is nothing
    const asked = engine, answer = await engine.ask("children", at);
    if (asked !== engine) return;
    if (answer.error) return tell({ type: "say", text: `${at}: ${answer.error}` });
    level = { ...answer, file: answer.file || deck };
    if (!again) {
      place = level.path;
      open();
    }
    if (panel) panel.title = level.path ? level.path.split(".").pop() + (level.path === level.top ? "" : ` : ${level.cell}`) : path.basename(deck);
    send();
    await showPlace();
    if (again) follow(vscode.window.activeTextEditor);
  }
  // The open level is marked in the tree
  async function showPlace() {
    const node = level && level.path && tree.visible && (await hierarchy.find(level.path));
    if (node) await tree.reveal(node, { select: true, focus: false, expand: false }).then(undefined, () => {}); // (the tree can be a new one by now)
  }

  async function openNetlist(file, at = "") {
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: "Open a Netlist", openLabel: "Open", defaultUri: deck && vscode.Uri.file(path.dirname(deck)), filters: { "All files": ["*"], Netlists: ENDINGS } })) || [];
      if (!picked) return;
      file = picked;
    }
    await read(typeof file === "string" ? path.resolve(file) : file.fsPath, at);
  }

  // `again`: after a change of the one that is open; then the place stays, and so do the view and the cursor
  async function read(file, at, again) {
    if (coming && again && !coming.again) return; // another netlist is on its way
    if (coming) coming.dispose(); // (its answer is not used)
    const name = path.basename(file), next = (coming = new Engine(tool, file, (why) => next === engine && lost(why)));
    Object.assign(next, { again, name });
    if (!again) {
      open();
      tell({ type: "reading", name });
    }
    const answer = next.ask("cells");
    if (again) vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `Reading ${name}` }, () => answer);
    const [all, top, text] = await Promise.all([answer, next.ask("children", ""), startOf(file).catch(() => "")]);
    if (next !== coming) return;
    coming = undefined;
    const said = all.error || top.error, why = said ? [said] : whyNot(text, !top.elements.length);
    if (why) {
      next.dispose();
      return failed(file, again, ...why);
    }
    if (!again) await hideText(); // of the netlist that was open
    files = new Set(await next.ask("files"));
    if (engine) engine.dispose();
    [engine, deck, fault] = [next, file, undefined];
    version++;
    if (!again) {
      level = undefined;
      remember(file).then(sendFiles);
    }
    watch([...files]);
    vscode.workspace.textDocuments.filter((d) => files.has(d.uri.fsPath)).forEach(asNetlist);
    home = top.definitions && top.elements.length ? top.elements.reduce((most, cell) => (most.mosfets >= cell.mosfets ? most : cell)).name : undefined;
    tree.message = !top.elements.length ? "This file has no cell and no element." : top.elements.some((e) => e.kind === "instance") ? undefined : "This netlist has no blocks: all of it is in one level.";
    await vscode.commands.executeCommand("setContext", "circuit.isOpen", true);
    hierarchy.show(engine);
    cells.show(all);
    offer();
    if (again) {
      at = place;
      while (at && (await engine.ask("children", at)).error) at = above(at);
    } else await arrange();
    await go(at || home || "", again);
  }
  function failed(file, again, why, more = "") {
    const name = path.basename(file);
    if (!level) { // the start page says it
      fault = `${name} was not opened: ${why}`;
      return remember(file, true).then(sendFiles);
    }
    const what = `${name} was not ${again ? "read again" : "opened"}`;
    tell({ type: "say", text: what });
    // (without a button VS Code would cut a long text)
    vscode.window.showErrorMessage(`${what}: ${why}${more && `. ${more}`}`, "Open Another Netlist").then((isWanted) => isWanted && openNetlist());
  }
  async function lost(why) {
    if (await vscode.window.showErrorMessage(`The program that reads the netlist stopped: ${why}`, "Read It Again")) read(deck, "", true);
  }

  // Another program can write the netlist anew, and on a network disk nobody tells of it: so its files are looked at now
  // and then. It is read when they are at rest.
  let watched = [], timer;
  const changed = (now) => {
    clearTimeout(timer);
    if (now.mtimeMs) timer = setTimeout(() => read(deck, "", true), 1000);
  };
  function watch(next) {
    clearTimeout(timer);
    for (const file of watched) fs.unwatchFile(file, changed);
    watched = next.slice(0, 200);
    for (const file of watched) fs.watchFile(file, { interval: 2500, persistent: false }, changed);
  }

  // ------------------------------------------------------------------- pictures, the example

  let folder; // of the last picture
  async function save({ name, text, data }) {
    const kind = name.endsWith(".svg") ? { "SVG picture": ["svg"] } : { "PNG picture": ["png"] };
    const uri = await vscode.window.showSaveDialog({ title: "Save the Picture", defaultUri: vscode.Uri.file(path.join(folder || path.dirname(deck), name)), filters: kind });
    if (!uri) return;
    await vscode.workspace.fs.writeFile(uri, Buffer.from(text === undefined ? data : text, text === undefined ? "base64" : "utf8"));
    folder = path.dirname(uri.fsPath);
    tell({ type: "say", text: `The picture is saved: ${uri.fsPath}` });
  }

  // A copy of its own for each user, who can change it
  async function openExample() {
    const from = vscode.Uri.joinPath(context.extensionUri, "example"), to = vscode.Uri.joinPath(context.globalStorageUri, `example ${context.extension.packageJSON.version}`);
    await vscode.workspace.fs.copy(from, to, { overwrite: false }).then(undefined, () => {}); // (it is there)
    await openNetlist(vscode.Uri.joinPath(to, "ldo.sp"));
  }

  // ----------------------------- "Show as circuit" above the text of a netlist that is not shown

  const lenses = new vscode.EventEmitter();
  function offer() {
    lenses.fire();
    vscode.commands.executeCommand("setContext", "circuit.shown", panel && deck ? [deck] : []);
  }
  const lens = {
    onDidChangeCodeLenses: lenses.event,
    provideCodeLenses: ({ uri }) => (panel && files.has(uri.fsPath) ? [] : [new vscode.CodeLens(new vscode.Range(0, 0, 0, 0), { title: "$(circuit-board) Show as circuit", command: "circuit.show", arguments: [uri] })]),
  };

  // --------------------------------------------------------------------------- all of it

  const { registerCommand } = vscode.commands;
  const PAGE = ["back", "forward", "up", "into", "find", "fit", "zoomIn", "zoomOut", "checks", "properties", "text", "picture", "pictureSvg", "copyPicture", "help"];
  context.subscriptions.push(lenses,
    registerCommand("circuit.openNetlist", () => openNetlist()),
    registerCommand("circuit.show", (uri) => {
      const editor = vscode.window.activeTextEditor, file = uri || (editor && editor.document.uri);
      if (!file || !level || file.fsPath !== deck) return openNetlist(file);
      open(); // (it is open: the place and the view stay)
      focus();
    }),
    registerCommand("circuit.example", openExample),
    registerCommand("circuit.readAgain", () => deck && read(deck, "", true)),
    registerCommand("circuit.open", () => open()),
    registerCommand("circuit.go", (at) => (panel && level && at === level.path ? open() : go(at))),
    ...PAGE.map((name) => registerCommand(`circuit.${name}`, () => command(name))),
    vscode.languages.registerCodeLensProvider({ language: "spice", scheme: "file" }, lens),
    vscode.workspace.onDidSaveTextDocument((document) => files.has(document.uri.fsPath) && read(deck, "", true)),
    vscode.workspace.onDidOpenTextDocument((document) => files.has(document.uri.fsPath) && asNetlist(document)),
    vscode.window.registerWebviewPanelSerializer("circuit.schematic", {
      async deserializeWebviewPanel(restored, state) { // the drawing was open at the end of the last session
        const hadKeys = restored.active;
        open(restored);
        if (!tree.visible && context.workspaceState.get("isInFront", true)) { // an unmodified VS Code starts with the Explorer
          await vscode.commands.executeCommand("workbench.view.extension.circuit"); // (it takes the keyboard)
          if (hadKeys && isReady) panel.reveal();
          else wantsKeys = hadKeys;
        }
        if (!state || !state.deck || level || coming) return;
        place = state.at;
        const isThere = await fs.promises.access(state.deck).then(() => true, () => false);
        if (isThere) await read(state.deck, "", true);
        else failed(state.deck, false, "it is not there any more");
      },
    }),
    tree.onDidChangeVisibility(({ visible }) => {
      context.workspaceState.update("isInFront", visible);
      showPlace();
    }),
    vscode.window.tabGroups.onDidChangeTabs(tabsChanged),
    vscode.window.onDidChangeTextEditorSelection(({ textEditor }) => follow(textEditor)));

  // In a window that has nothing open there is the start page. A netlist of the command line, which VS Code shows as a
  // text, is shown as a circuit. If it does not exist, VS Code shows an empty new text of that name: the start page says so.
  async function begin() {
    const first = settings.get("netlist") || process.env.CIRCUIT_NETLIST;
    if (first) return openNetlist(first, process.env.CIRCUIT_AT);
    findHere();
    if (!settings.get("startPage")) return;
    const tabs = vscode.window.tabGroups.all.flatMap((group) => group.tabs), [tab] = tabs;
    const uri = tabs.length === 1 && !vscode.workspace.workspaceFolders && tab.input instanceof vscode.TabInputText ? tab.input.uri : undefined;
    const isNew = uri && uri.scheme === "untitled" && path.isAbsolute(uri.path) && vscode.workspace.textDocuments.some((d) => String(d.uri) === String(uri) && !d.getText());
    const isWrong = isNew && (isCalledNetlist(uri.fsPath) || !path.extname(uri.fsPath)); // (`notes.txt` can be a text to write)
    if (isWrong) {
      await vscode.commands.executeCommand("workbench.action.revertAndCloseActiveEditor");
      failed(uri.fsPath, false, `there is no such file in ${short(path.dirname(uri.fsPath))}`);
    }
    if (!tabs.length || isWrong) {
      open();
      await arrange();
    } else if (uri && uri.scheme === "file" && !tab.isDirty && (await isNetlist(uri.fsPath))) {
      await openNetlist(uri);
      if (level) await vscode.window.tabGroups.close(tab, true);
    }
  }
  begin();
}

module.exports = { activate };
