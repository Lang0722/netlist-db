// Shows a netlist as a circuit: its blocks in a tree on the left, a page with the drawing in the middle (media/page.js),
// and its text below the drawing when it is asked for. Only the public plugin API is used, so the same files also run in
// an unmodified VS Code.
const vscode = require("vscode");
const crypto = require("crypto");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("./client");
const { cellAt, elementAt, wordAt, cellsIn } = require("./text");
const { Hierarchy, Cells, join, isBlock } = require("./trees");
const { pictureOf, toolsOf } = require("./picture");
const { documentOf } = require("./document");
const { Virtuoso, elementOf, errorIn } = require("./virtuoso");
const { Origins } = require("./origin");
const { Base, stampOf } = require("./base");
const { Sync } = require("./sync");
const Words = require("./media/words");

const ENDINGS = ["sp", "spi", "spice", "hsp", "cir", "ckt", "cdl", "net", "netlist", "spf", "dspf"]; // (package.json has them too)
const above = (at) => at.slice(0, Math.max(0, at.lastIndexOf(".")));
// A box shows one line of its text only, unless it has a button. So a longer text gets one: all of it can be read
const box = (kind) => (text, ...buttons) => vscode.window[kind](text, ...(buttons.length || text.length < 55 ? buttons : ["OK"]));
const [inform, warn, fail] = ["showInformationMessage", "showWarningMessage", "showErrorMessage"].map(box);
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
const isListing = (file) => /\.lis$/i.test(file); // what HSPICE prints
async function isNetlist(file) {
  if (isCalledNetlist(file)) return true;
  if (isListing(file)) return false; // (the netlist is in it as well)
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
  // What is open. While something is awaited it can change: so it is asked for again after that
  const now = {
    deck: undefined, engine: undefined, // the netlist that is open, and the engine that has read it
    coming: undefined, // the engine that is reading
    files: new Set(), // all files of the netlist
    rows: [], // its cells: the answer to `cells`
    version: 0, // counts how often a netlist was read
    home: undefined, // where to start in a netlist of definitions alone (a CDL export, a library): its largest top cell
    level: undefined, // the engine's answer for the level that is open
    place: "", // where the user went: `level` is above it while the netlist does not have the instance
    fault: undefined, // why the last netlist was not opened
    unread: undefined, // why the open netlist could not be read again
    before: undefined, // the netlist `{ file, at }` that a new one has taken the place of
    other: undefined, changes: undefined, // the file of the version that the netlist is compared with, and what is different
    result: undefined, // the operating point that is shown, as the page wants it
    draft: undefined, // what somebody proposes, while it is drawn in place of the netlist (`propose`)
    picked: undefined, // what is selected in the drawing: `{ at, what }`, the path of the level and `{ part }` or `{ net, full }`
    get shown() { return now.draft || now; }, // what the page has in front: the netlist, or what is proposed
  };
  let points = 0; // counts how often an operating point was opened
  const offers = [], moved = new vscode.EventEmitter(); // for other plugins: what they do with it, `{ title, key, run }`; the user goes elsewhere
  const hierarchy = new Hierarchy(), cells = new Cells();
  const tree = vscode.window.createTreeView("circuit.hierarchy", { treeDataProvider: hierarchy, showCollapseAll: true }), list = vscode.window.createTreeView("circuit.cells", { treeDataProvider: cells });
  const mark = vscode.window.createTextEditorDecorationType({ isWholeLine: true, backgroundColor: new vscode.ThemeColor("editor.findMatchHighlightBackground"), overviewRulerColor: new vscode.ThemeColor("charts.yellow") });
  context.subscriptions.push(tree, list, mark, moved, { dispose() { watch([]); listings.watch([]); for (const one of [now.engine, comparing, now.draft && now.draft.engine]) if (one) one.dispose(); } });

  // ------------------------------------------------------------------------ the page

  let panel, isHere = false, isReady = false; // its page has begun; it listens
  let hasKeys = false, gotKeys = 0, wantsKeys = 0; // it has the keyboard; when it got it; since when it waits for it (it gets it as soon as it listens)
  let elsewhere = 0; // when the person was last in the page of another plugin. Infinity: the keyboard stays where it is
  let wanted, late = []; // until it listens: what to select, as in `go`: `{ what, isFromText }`; and what else it was told
  let look = context.globalState.get("look", {}); // as the user likes the page
  const tell = (message) => {
    if (isReady) panel.webview.postMessage(message);
    else if (message.type === "say" || message.type === "changes") late.push(message); // (`ready` sends all the rest)
  };
  const TAKE = { // what the page asks for
    here: () => void (isHere = true),
    broken: () => renew(),
    ready() {
      isReady = true;
      if (wantsKeys > elsewhere) panel.reveal();
      wantsKeys = 0;
      tell({ type: "look", look });
      light = undefined;
      showLight();
      sendFiles();
      sendOffers();
      told = undefined;
      if (now.shown.level) {
        send(wanted);
        wanted = undefined;
        sendAhead();
      } else if (now.coming) tell({ type: "reading", name: now.coming.name });
      late.splice(0).forEach(tell);
    },
    ask: async ({ id, question }) => tell({ type: "answer", id, answer: now.draft || now.engine ? await (now.draft || now.engine).ask(...question) : { error: "no netlist is open" } }),
    go: (m) => go(m.path),
    decide: (m) => now.draft && now.draft.id === m.id && now.draft.by.decide(m.is),
    goBack: () => (now.draft && now.draft.isNew ? endProposal(now.draft.id) : now.before && openNetlist(now.before.file, now.before.at)),
    open: (m) => openNetlist(m.path),
    example: () => openExample(),
    text: (m) => now.level && textOfShown(m),
    noText: () => hideText(),
    look: (m) => keepLook({ ...look, ...m.look }),
    keys(m) {
      hasKeys = m.has;
      if (!hasKeys) return;
      gotKeys = Date.now();
      passKeys();
    },
    picked(m) {
      now.picked = m;
      moved.fire();
    },
    offer: (m) => offers[m.number] && offers[m.number].run(),
    copy: (m) => vscode.env.clipboard.writeText(m.text),
    save: (m) => save(m),
    document: () => saveDocument(),
    addFile: () => addFile(),
    leaveFile: (m) => keepMore(now.deck, moreOf(now.deck).filter((file) => file !== m.path)).then(() => read(now.deck, "", true)),
    compare: () => compare(),
    noCompare: () => noCompare(),
    listing: () => openListing(),
    showListing: () => showListing(),
    noListing: () => hideListing(),
    point: (m) => openPoint(m.number),
    virtuoso: (m) => toVirtuoso(m),
    fromVirtuoso: () => fromVirtuoso(),
    ahead: ({ do: step, ...more }) => stepAhead(step, more),
  };
  const sendOffers = () => tell({ type: "offers", offers: offers.map(({ title, key }) => [title, key]) });
  function keepLook(next) {
    look = next;
    return context.globalState.update("look", look);
  }

  // `restored`: the panel of the last session, in its place. `column`: where, if it takes the place of another one (`renew`)
  function open(restored, column) {
    if (panel) return restored ? restored.dispose() : panel.reveal(undefined, true);
    if (!column) patience = 10000;
    const media = vscode.Uri.joinPath(context.extensionUri, "media"), options = { enableScripts: true, localResourceRoots: [media] };
    if (restored) restored.webview.options = options;
    const own = (panel = restored || vscode.window.createWebviewPanel("circuit.schematic", "Circuit", { viewColumn: column || vscode.ViewColumn.One, preserveFocus: elsewhere === Infinity }, { ...options, retainContextWhenHidden: true }));
    own.iconPath = vscode.Uri.joinPath(media, "circuit.svg");
    if (now.shown.level) own.title = titleOf(now.shown);
    isHere = isReady = hasKeys = false;
    [wanted, late] = [undefined, []];
    own.onDidChangeViewState(() => Date.now() - gotKeys < 200 && setTimeout(passKeys, 100)); // (no hand is as fast as that: the text came right after the keyboard)
    own.onDidDispose(() => {
      if (own !== panel) return;
      panel = now.picked = undefined;
      isReady = false;
      lenses.fire();
    });
    own.webview.onDidReceiveMessage((m) => Promise.resolve(own === panel && m.type in TAKE && TAKE[m.type](m)).catch((e) => fail(e.message)));
    const frame = fs.readFileSync(vscode.Uri.joinPath(media, "page.html").fsPath, "utf8"), nonce = crypto.randomBytes(16).toString("hex");
    own.webview.html = frame.replace(/{{media}}/g, String(own.webview.asWebviewUri(media))).replace(/{{source}}/g, own.webview.cspSource).replace(/{{nonce}}/g, nonce);
    watchPage(own);
  }

  // VS Code brings a page and its files through a worker that all windows share. If an answer is lost there, the window stays
  // empty. Then another page takes the place of this one: when a file has not come, or when the page has not begun after
  // `patience` milliseconds. That is longer each time: the computer can be slow
  let patience;
  function watchPage(own) {
    setTimeout(() => own === panel && !isHere && (own.visible ? renew() : watchPage(own)), patience); // (it begins when it is seen)
  }
  function renew() {
    if (patience > 100000) return fail("The page of the schematic does not load. Close this window and start the program again.");
    const own = panel, kept = [wanted, late, wantsKeys];
    patience *= 2;
    panel = undefined;
    open(undefined, own.viewColumn || vscode.ViewColumn.One); // (first the new one: a group of editors without a tab closes)
    [wanted, late, wantsKeys] = kept;
    own.dispose();
  }

  const titleOf = ({ deck: file, level: { path: at, top, cell } }) => (!at ? path.basename(file) : at === top ? cell : `${at.split(".").pop()} : ${cell}`);
  let told; // the differences that the page has
  function send(more) {
    const { deck: file, level: on, version, result, changes, checks } = now.shown, from = now.draft ? now.draft.isNew && now.deck : now.before && now.before.file;
    // (a flat netlist has no drawing, and its elements would keep the page busy for half a minute)
    const count = on.elements.length, level = count > 100000 ? { ...on, elements: [], count } : { ...on, count };
    tell({ type: "level", level, deck: path.basename(file), file, version, extra: now.engine && now.engine.more, result, state: { deck: now.deck, at: now.draft && now.draft.isNew ? now.place : on.path }, from: from ? path.basename(from) : undefined, draft: now.draft && draftOf(now.draft), ...(changes !== told && { changes: changes || null, checks }), ...more });
    told = changes;
  }

  // Selects `what` in the open level, for the text
  function select(what) {
    if (isReady) tell({ type: "select", what });
    else wanted = { what, isFromText: true };
  }

  // The keyboard goes to the page, if it is not there: VS Code takes it away for a moment, and a key that is pressed then is lost
  function focus() {
    wantsKeys = isReady ? 0 : Date.now(); // (then it gets it in `ready`)
    if (!panel.active || !hasKeys) panel.reveal();
  }

  // When the box of `Ctrl+P` closes, VS Code gives the keyboard back to the page and then opens the text. On a busy computer
  // the page takes it last: the text is in front, and what is typed goes to a page that nobody sees. The text gets it
  function passKeys() {
    if (panel && !panel.visible && elsewhere < Infinity && vscode.window.activeTextEditor) vscode.commands.executeCommand("workbench.action.focusActiveEditorGroup");
  }

  // The blocks of the netlist on the left, and the keyboard in the drawing. `isElsewhere`: the person has gone on to another
  // page while a large netlist was read, and types there
  async function arrange(isElsewhere) {
    if (isElsewhere) {
      const [node] = tree.visible ? [] : await hierarchy.getChildren();
      return node && tree.reveal(node, { select: false, focus: false, expand: false }).then(undefined, () => {});
    }
    if (tree.visible) return panel && focus();
    await vscode.commands.executeCommand("workbench.view.extension.circuit"); // (it takes the keyboard)
    if (panel) panel.reveal();
  }

  // A command of the page: from a key, the menu or the command palette
  async function command(name) {
    const isOpened = !panel;
    if (isOpened) open();
    focus();
    for (let k = 0; k < 100 && !isReady; k++) await new Promise((done) => setTimeout(done, 50));
    for (let k = 0; k < 20 && !hasKeys; k++) await new Promise((done) => setTimeout(done, 20)); // (or the find box has the keyboard, and loses it)
    tell({ type: "do", command: name, isOpened });
  }

  // ------------------------------------------------------------------- the lists of files

  const recent = () => context.globalState.get("recent", []);
  const remember = (file, isGone) => context.globalState.update("recent", [...(isGone ? [] : [file]), ...recent().filter((one) => one !== file)].slice(0, 10));
  let here = []; // the netlists in the folder that is open
  const row = (file, folder) => ({ path: file, name: path.basename(file), place: folder });
  function sendFiles() {
    const [folder] = vscode.workspace.workspaceFolders || [];
    tell({ type: "start", recent: recent().map((file) => row(file, short(path.dirname(file)))), here: here.map((file) => row(file, path.dirname(vscode.workspace.asRelativePath(file, false)).replace(/^\.$/, ""))), folder: folder && folder.name, fault: now.fault, isOpening: (now.engine || now.coming || now.draft) !== undefined });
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
  const isText = (tab) => tab.input instanceof vscode.TabInputText && now.files.has(tab.input.uri.fsPath);

  // The column for a text. A drawing is wide, and so are the lines of a netlist: the text is below the drawing. If there are
  // two groups of editors already, they stay where the user has put them. Without a drawing the text has all the room.
  async function columnOfText() {
    if (!panel) return vscode.ViewColumn.Active;
    if (vscode.window.tabGroups.all.length < 2) await vscode.commands.executeCommand("vscode.setEditorLayout", { orientation: 1, groups: [{ size: 1 - (look.below || 0.32) }, { size: look.below || 0.32 }] });
    return vscode.ViewColumn.Two;
  }
  // Shows the line of an element of the open level, or any line
  async function showText({ name, line, file }) {
    const element = now.level && now.level.elements.find((e) => e.name === name);
    const uri = vscode.Uri.file(file || (element && element.file) || now.level.file), n = line || (element ? element.line : now.level.line) || 1;
    const shown = !panel && vscode.window.visibleTextEditors.find((editor) => editor.document.uri.fsPath === uri.fsPath);
    showing++;
    try {
      const at = { viewColumn: (shown && shown.viewColumn) || (await columnOfText()), preserveFocus: true, preview: false };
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
  // The same in the text of what is drawn. Of a proposal somebody else has it
  function textOfShown({ name, line, file }) {
    if (!now.draft) return showText({ name, line, file });
    const { level: on } = now.draft, one = on.elements.find((e) => e.name === name);
    return now.draft.by.showText(file || (one && one.file) || on.file, line || (one ? one.line : on.line) || 1);
  }
  async function hideText() { // (a text with edits that are not saved stays)
    if (now.draft) now.draft.by.hideText();
    const below = vscode.window.tabGroups.all.filter((group) => !panel || group.viewColumn !== panel.viewColumn), tabs = below.flatMap((group) => group.tabs).filter((tab) => isText(tab) && !tab.isDirty);
    if (!tabs.length) return;
    const { orientation, groups } = await vscode.commands.executeCommand("vscode.getEditorLayout"), [above, text] = groups.map((g) => g.size);
    if (orientation === 1 && groups.length === 2 && text > 0) keepLook({ ...look, below: Math.min(0.85, Math.max(0.1, text / (above + text))) }); // (the next time it is as high)
    showing++;
    await vscode.window.tabGroups.close(tabs, true).then(undefined, () => {});
    showing--;
  }
  function tabsChanged({ closed }) { // the user closed the text: then it stays closed
    if (!look.isText || showing || !panel || !closed.some(isText)) return;
    keepLook({ ...look, isText: false });
    tell({ type: "look", look });
  }

  // -------------------------------------------------------------- from the text to the drawing

  // The element on its line in the file itself: the text has edits that are not saved, and its lines are in other places
  async function savedAt(file, { name, line }) {
    const lines = (await fs.promises.readFile(file, "latin1").catch(() => "")).split(/\r?\n/), saved = { lineCount: lines.length, lineAt: (k) => ({ text: lines[k] }) };
    const all = lines.flatMap((text, k) => { const one = text.slice(0, 200).trimStart().toLowerCase().startsWith(name.toLowerCase()) && elementAt(saved, k); return one && one.name.toLowerCase() === name.toLowerCase() && !cellAt(saved, k) ? [one] : []; });
    return all.reduce((best, one) => (best && Math.abs(best.line - line) <= Math.abs(one.line - line) ? best : one), undefined);
  }

  // Where line `k` of a text is in the circuit: `{ at, what }`, the level and the element in it, or `{ fault }`; undefined
  // when no cell and no element is there. `isInto`: of a block, the level inside it, with the names of `block` and `cell`
  async function placeOf(document, k, isInto) {
    const cell = cellAt(document, k), element = elementAt(document, k), file = document.uri.fsPath;
    if (!cell && !element) return undefined;
    // (without a cell: it is at the top level, or in a file that a cell includes)
    const { line } = cell || (document.isDirty && (await savedAt(file, element))) || element, on = now.draft && document.uri.scheme !== "file" ? now.draft : now.engine; // (the text that is proposed is no file)
    const found = await on.ask("cell", (cell && cell.name) || "", file, line, now.level ? now.shown.level.path : "");
    if (found.error) return cell && { fault: `The netlist has no cell ${cell.name || ""}: it is in a part of the file that is not used, or it is not saved yet.` };
    const name = cell ? element && element.name : found.element, at = found.path;
    if (!name || !isInto) return { at, what: name && { part: name } };
    const { elements = [] } = await on.ask("children", at), one = elements.find((e) => e.name.toLowerCase() === name.toLowerCase());
    if (!one || one.kind !== "instance" || one.device) return { at, what: { part: name } };
    return one.cell ? { at: join(at, one.name), block: one.name, cell: one.cell } : { at, what: { part: name }, fault: `The netlist does not have the cell ${one.model || "of this block"}, so only the block is shown.` };
  }

  // The drawing follows the cursor in the text: the element on its line is selected, and a line of another cell opens that
  let resting; // the cursor is at rest for a moment
  function follow(editor) {
    clearTimeout(resting);
    if (probing || !now.level || !editor || !now.files.has(editor.document.uri.fsPath)) return;
    editor.setDecorations(mark, []); // (it is the line that was shown last)
    const { document, selection } = editor, file = document.uri.fsPath, k = selection.active.line, { level: on } = now.shown, isOf = (document.uri.scheme === "file") === (now.draft === undefined); // the lines are those of what is shown
    const element = isOf && !document.isDirty && on.elements.find((e) => e.line === k + 1 && (e.file || on.file) === file);
    if (element) return select({ part: element.name });
    resting = setTimeout(async () => {
      const asked = now.engine, to = panel && panel.visible && (await placeOf(document, k));
      if (!to || to.fault || asked !== now.engine) return;
      if (to.at !== now.shown.level.path) go(to.at, { what: to.what, isFromText: true });
      else if (to.what) select(to.what);
    }, 200);
  }

  const textOf = (uri) => {
    const all = vscode.window.visibleTextEditors.filter(({ document }) => (uri ? String(document.uri) === String(uri) : document.languageId === "spice" || now.files.has(document.uri.fsPath)));
    return all.find((editor) => editor === vscode.window.activeTextEditor) || all[0];
  };
  // VS Code hands a text above 50 MB to no plugin. The one of this program tells where its cursor is (cut/cut.patch), and the
  // file has the lines: so this is like an editor of VS Code, as far as `showSchematic` needs one
  async function largeText(uri) {
    const { activeTabGroup, all } = vscode.window.tabGroups, fileOf = ({ activeTab: tab }) => (tab && tab.input instanceof vscode.TabInputText ? tab.input.uri.fsPath : "");
    const group = [activeTabGroup, ...all].find((one) => (uri ? fileOf(one) === uri.fsPath : isCalledNetlist(fileOf(one)) || now.files.has(fileOf(one)))), file = group && fileOf(group);
    if (!file) return undefined;
    const at = (await vscode.commands.executeCommand("_workbench.getCursors").then((all) => all, () => [])).find((one) => one.file === file);
    if (!at) return void inform("This text is larger than 50 MB, and VS Code tells no plugin where the cursor is in it. Find the cell by its name in the schematic (Ctrl+F).");
    const bytes = await fs.promises.readFile(file), starts = [0], textAt = (k) => bytes.toString("utf8", starts[k], (starts[k + 1] || bytes.length + 1) - 1).replace(/\r$/, "");
    for (let k = bytes.indexOf(10); k >= 0; k = bytes.indexOf(10, k + 1)) starts.push(k + 1);
    let line = at.line - 1; // (after changes that are not saved, it is some lines away in the file)
    for (let d = 0; d < 1000; d++) {
      const near = [line - d, line + d].find((k) => k >= 0 && k < starts.length && textAt(k) === at.text);
      if (near === undefined) continue;
      line = near;
      break;
    }
    return {
      document: { uri: vscode.Uri.file(file), isDirty: false, lineCount: starts.length, lineAt: (k) => ({ text: textAt(k) }) }, viewColumn: group.viewColumn,
      selection: { active: { line, character: at.column - 1 } }, visibleRanges: at.first ? [{ start: { line: at.first - 1 }, end: { line: at.last - 1 } }] : [],
    };
  }
  // The line that the user looks at: that of the cursor, or if it is out of the window, one in the middle of it
  function lineOf(editor) {
    const cursor = editor.selection.active.line, seen = editor.visibleRanges, [first, last] = seen.length ? [seen[0].start.line, seen[seen.length - 1].end.line] : [cursor, cursor];
    if (cursor >= first && cursor <= last) return cursor;
    for (let k = (first + last) >> 1; k <= last; k++) if (cellAt(editor.document, k)) return k;
    return (first + last) >> 1;
  }

  // The schematic of what the text is about: of the cell that holds the line, of the block that an X line makes (`isInto`),
  // or of the whole netlist. Without a `line` it is the one of the cursor. `isNet`: the net under the cursor
  async function showSchematic({ uri, line, isInto, isNet }) {
    const editor = textOf(uri) || (await largeText(uri));
    if (!editor) return uri ? showFile(uri) : open();
    const { document, viewColumn: column } = editor, file = document.uri.fsPath, k = line ? line - 1 : lineOf(editor), net = isNet && wordAt(document, editor.selection.active);
    if (isNet && !net) return;
    const find = async () => {
      const { fault: why, at = "", what } = (await placeOf(document, k, isInto)) || {};
      if (why) warn(why);
      return why && !what ? undefined : { at, what: net ? { net } : what };
    };
    const isOpen = now.level && now.files.has(file), isCovered = column === (panel ? panel.viewColumn : vscode.ViewColumn.One);
    if (isOpen) {
      const to = await find();
      if (!to) return;
      await go(to.at, { what: to.what, isFromText: true });
      focus();
    } else await read(file, find);
    if (!isCovered || !now.level || !now.files.has(file)) return;
    // The text was where the drawing is now: it goes below it, so that both are seen
    keepLook({ ...look, isText: true });
    tell({ type: "look", look });
    await showText({ line: k + 1, file });
    const group = vscode.window.tabGroups.all.find((one) => one.viewColumn === column), tab = group && group.tabs.find((one) => one.input instanceof vscode.TabInputText && one.input.uri.fsPath === file);
    showing++;
    if (tab && vscode.window.tabGroups.all.length > 1) await vscode.window.tabGroups.close(tab, true).then(undefined, () => {});
    showing--;
  }

  // The text of a cell, from the lists on the left
  async function showCellText(row) {
    const { file = now.deck, line, error } = await now.engine.ask("children", row.path || row.first);
    if (error) return;
    keepLook({ ...look, isText: true });
    tell({ type: "look", look });
    await showText({ file, line });
  }

  // A netlist as a whole
  function showFile(file) {
    if (!file || !now.level || file.fsPath !== now.deck) return openNetlist(file);
    open(); // (it is open: the place and the view stay)
    focus();
  }

  // -------------------------------------------------------------- the netlist and its levels

  // Opens the level `at`. `what`: `{ part }` or `{ net }` to select in it. `isFromText`: the text asks for it, and stays as it
  // is. `again`: the netlist was read again, and the user is at work in one of its files
  async function go(at, { again, what, isFromText } = {}) {
    if (!now.engine && !now.draft) return;
    const one = again ? undefined : now.draft, asked = now.engine, { level: open_, home: first } = one || now;
    if (!at && first) at = open_ && open_.top && open_.copies ? open_.top : first; // above a top cell there is nothing
    if (open_ && at === open_.path && isFromText) {
      open();
      return select(what);
    }
    const answer = await (one || now.engine).ask("children", at);
    if (asked !== now.engine || (one && one !== now.draft)) return;
    if (answer.error) {
      if (!open_ && at !== (first || "")) await go(first || ""); // (nothing is drawn yet, and the page waits for a level)
      return tell({ type: "say", text: `${at}: ${answer.error}` });
    }
    const next = { ...answer, file: answer.file || (one || now).deck };
    if (one) one.level = next;
    else now.level = next;
    if (!again && !one) now.place = now.level.path;
    arrive({ again, what, isFromText });
  }
  // The level that is open now goes to the page
  function arrive({ again, what, isFromText }) {
    moved.fire();
    if (!again) open();
    else if (now.draft) return; // (what is proposed stays in front)
    if (panel) panel.title = titleOf(now.shown);
    if (isReady) send({ what, isFromText });
    else if (!again) wanted = { what, isFromText };
    showPlace(); // (nothing waits for it: after F9 the keyboard has to be in the drawing before the next key)
    if (again) follow(vscode.window.activeTextEditor);
  }
  // The open level is marked in the tree, and its cell in the list of cells. (Not in one that is hidden: that would show it)
  async function showPlace() {
    const { level: on } = now.shown, node = on && on.path && tree.visible && (await hierarchy.find(on.path));
    if (node && tree.visible) await tree.reveal(node, { select: true, focus: false, expand: false }).then(undefined, () => {}); // (the tree can be a new one by now)
    const row = on && on.cell && list.visible && cells.find(on.cell, on.copies > 0);
    if (row) await list.reveal(row, { select: true, focus: false }).then(undefined, () => {});
  }

  async function openNetlist(file, at = "") {
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: "Open a Netlist", openLabel: "Open", defaultUri: now.deck && vscode.Uri.file(path.dirname(now.deck)), filters: { "All files": ["*"], Netlists: ENDINGS } })) || [];
      if (!picked) return;
      file = picked;
    }
    const name = typeof file === "string" ? path.resolve(file) : file.fsPath;
    await (isListing(name) ? openWithNetlist(name) : read(name, at));
  }

  // `at`: the level to open, or a function that finds `{ at, what }` when the netlist is read. `again`: after a change of the
  // one that is open; then the place stays, and so do the view and the cursor
  async function read(file, at, again) {
    if (now.coming && again && !now.coming.again) return; // another netlist is on its way
    if (now.coming) now.coming.dispose(); // (its answer is not used)
    const name = path.basename(file), more = moreOf(file).filter((one) => fs.existsSync(one)), began = Date.now(), stamp = stampOf(file).catch(() => undefined);
    const next = (now.coming = new Engine(tool, file, (why) => next === now.engine && lost(why), more));
    Object.assign(next, { again, name, more });
    if (!again) {
      open();
      tell({ type: "reading", name });
    }
    const answer = next.ask("cells");
    if (again) vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `Reading ${name}` }, () => answer);
    const point = await pointOf(next, file), [all, top, text] = await Promise.all([answer, next.ask("children", ""), startOf(file).catch(() => "")]);
    if (next !== now.coming) return;
    now.coming = undefined;
    next.took = Date.now() - began;
    const said = all.error || top.error, why = said ? [said] : whyNot(text, !top.elements.length);
    if (why) {
      next.dispose();
      return failed(file, again, ...why);
    }
    if (!again) await hideText(); // of the netlist that was open
    if (now.draft && (!again || (now.draft.isDone && !now.draft.isNew))) leaveDraft(); // (now the netlist has what was proposed)
    now.files = new Set(await next.ask("files"));
    if (now.engine) now.engine.dispose();
    if (!again) now.before = undefined;
    [now.engine, now.deck, now.fault, now.unread, now.result, now.rows] = [next, file, undefined, undefined, point, all];
    now.version++;
    if (!again) {
      [now.level, now.other, now.changes] = [];
      remember(file).then(sendFiles);
    }
    watch([...now.files, ...(now.other ? [now.other] : [])]);
    listings.watch(listingsFor(now.deck));
    vscode.workspace.textDocuments.filter((d) => now.files.has(d.uri.fsPath)).forEach(asNetlist);
    now.home = homeOf(top);
    tree.message = !top.elements.length ? "This file has no cell and no element." : top.elements.some(isBlock) ? undefined : "This netlist has no blocks: all of it is in one level.";
    await vscode.commands.executeCommand("setContext", "circuit.isOpen", true);
    vscode.commands.executeCommand("setContext", "circuit.files", Object.fromEntries([...now.files].map((file) => [file, true]))); // (for the keys in a text: `asNetlist` does not reach a large one)
    vscode.commands.executeCommand("setContext", "circuit.hasPoint", now.result !== undefined);
    showLists();
    lenses.fire();
    if (again) {
      await go(await placeAgain() || now.home || "", { again });
      if (now.draft && !now.draft.isNew) await proposeAgain();
      findAhead(next, stamp);
      return now.other && compare(now.other, true);
    }
    await arrange(elsewhere > began + 500); // (a dialog that closes gives the keyboard back to where it was)
    const to = typeof at === "function" ? await at() : { at };
    await go((to && to.at) || now.home || "", to && { what: to.what, isFromText: typeof at === "function" });
    findAhead(next, stamp);
  }
  function showLists() {
    hierarchy.show(now.draft || now.engine);
    cells.show(now.draft ? now.draft.cells : now.rows);
    showMarks();
  }
  // In a netlist of definitions alone: its largest top cell
  const homeOf = (top) => (top.definitions && top.elements.length ? top.elements.reduce((most, cell) => (most.mosfets >= cell.mosfets ? most : cell)).name : undefined);
  // What is kept for a netlist, by its file: of the last hundred
  function keepOf(what, file, value) {
    const { [file]: gone, ...others } = context.globalState.get(what, {});
    return context.globalState.update(what, Object.fromEntries([...Object.entries(others), ...(value ? [[file, value]] : [])].slice(-100)));
  }
  // Files that have cells or models which a netlist lacks: the user has chosen them, and they are read with it each time
  const moreOf = (file) => context.globalState.get("more", {})[file] || [];
  const keepMore = (file, list) => keepOf("more", file, list.length ? list : undefined);
  async function addFile() {
    if (!now.engine) return;
    const was = moreOf(now.deck), lacks = async () => {
      const rows = ((await now.engine.ask("checks")).rows || []).filter((c) => /^(no_cell|no_model|models)$/.test(c.kind));
      return { all: rows.map((c) => `${c.title} ${c.kind === "no_cell" ? "" : c.more}`).join("\n"), cells: [...new Set(rows.flatMap((c) => (/^The cell (.+) is missing$/.exec(c.title) || []).slice(1)))] };
    };
    const picked = await vscode.window.showOpenDialog({ title: "Choose the File That Has the Missing Cells", openLabel: "Read It Too", canSelectMany: true, defaultUri: vscode.Uri.file(path.dirname(was[was.length - 1] || now.deck)), filters: { "All files": ["*"], Netlists: ENDINGS } });
    if (!picked) return;
    const file = now.deck, before = await lacks(), names = picked.map((uri) => path.basename(uri.fsPath)).join(", ");
    await keepMore(file, [...new Set([...was, ...picked.map((uri) => uri.fsPath)])].filter((one) => one !== file));
    await read(file, "", true);
    if (now.deck !== file || !now.engine) return;
    const after = await lacks(), still = after.cells;
    if (before.all === after.all) { // (nothing of it was needed)
      await keepMore(file, was);
      await read(file, "", true);
      return vscode.window.showWarningMessage(`${names} has nothing that this netlist lacks, so it is not read with it.`, "Choose Another File").then((isWanted) => isWanted && addFile());
    }
    inform(still.length ? `${before.cells.filter((name) => !still.includes(name)).length} of ${before.cells.length} missing cells are in ${names}. Still missing: ${still.slice(0, 3).join(", ")}${still.length > 3 ? " …" : ""}` : `What was missing is in ${names}. It is read with this netlist from now on.`);
  }

  // ----------------------------------------------- the operating point of a simulation

  // HSPICE prints it into its listing, `ldo.lis` for `ldo.sp`. A listing that lies beside its netlist is found, and the user can
  // choose another one. Kept for a netlist: `{ file, point, isHidden }`, the listing that was chosen, which of its points, and
  // whether the user does not want to see it
  const LARGE = 200 * 2 ** 20; // bytes: such a listing is read only when the user has chosen it
  const listingOf = (file) => context.globalState.get("listings", {})[file] || {}, keepListing = (file, more) => keepOf("listings", file, { ...listingOf(file), ...more });
  const besides = (file) => [...new Set([file.replace(/\.[^./\\]*$/, ""), file])].map((name) => `${name}.lis`);
  function listingsFor(file) {
    const { file: chosen, isHidden } = listingOf(file);
    return isHidden ? [] : chosen ? [chosen] : besides(file);
  }
  let refused = ""; // why the last listing was not taken
  const newest = async (all) => Math.max(0, ...(await Promise.all(all.map((file) => fs.promises.stat(file).then((s) => s.mtimeMs, () => 0)))));

  // Has `reader` read the listing of the netlist `file`, and opens the point that was open. Undefined: there is none
  async function pointOf(reader, file) {
    const { file: chosen, point } = listingOf(file);
    for (const one of listingsFor(file)) {
      const about = await fs.promises.stat(one).catch(() => undefined);
      if (!about || (!chosen && about.size > LARGE)) continue;
      let answer = await reader.ask("results", one);
      if ((refused = answer.error || "")) continue;
      const k = point === undefined ? -1 : Words.points(answer.points).indexOf(point), other = k >= 0 && k !== answer.open && (await reader.ask("point", k));
      if (other && !other.error) answer = other;
      const files = await reader.ask("files"), isOld = Array.isArray(files) && (await newest(files.slice(0, 200))) > about.mtimeMs + 3000;
      return { ...answer, name: path.basename(one), id: ++points, isOld };
    }
    return undefined;
  }
  // The open level gets the values of `next`, or none
  async function takePoint(next) {
    now.result = next;
    listings.watch(listingsFor(now.deck));
    vscode.commands.executeCommand("setContext", "circuit.hasPoint", now.result !== undefined);
    hierarchy.show(now.draft || now.engine);
    if (now.level) await go(now.level.path, { again: true });
    if (now.draft && !now.draft.isNew) await proposeAgain();
  }

  // `file`: the listing; without one the user chooses it
  async function openListing(file) {
    if (!now.level) return vscode.window.showInformationMessage("First open the netlist that was simulated, then the listing of the simulation.", "Open a Netlist").then((isWanted) => isWanted && openNetlist());
    const was = listingOf(now.deck), own = now.deck, asked = now.engine;
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: `Choose the Listing That HSPICE Has Written for ${path.basename(now.deck)}`, openLabel: "Show Its Values", defaultUri: vscode.Uri.file(path.dirname(was.file || now.deck)), filters: { "Listings of HSPICE": ["lis", "list", "out", "log"], "All files": ["*"] } })) || [];
      if (!picked) return;
      file = picked.fsPath;
    }
    const name = path.basename(file);
    open();
    await keepListing(own, { file, point: undefined, isHidden: false });
    const next = await vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `Reading ${name}` }, () => pointOf(asked, own));
    if (asked !== now.engine) return;
    if (next) {
      await takePoint(next);
      return tell({ type: "say", text: `The operating point of ${name} is shown: ${Words.points(next.points)[next.open]}` });
    }
    await keepOf("listings", own, was); // (what is shown stays)
    const why = /another circuit/.test(refused) ? "it is the simulation of another circuit. Its nets and devices have other names." : /hspice/i.test(await startOf(file).catch(() => "")) ? "it has no operating point. Write the command .op into the netlist, and simulate it again." : "it is not a listing of HSPICE. That is the file with the ending .lis.";
    if (await vscode.window.showErrorMessage(`${name} has nothing to show: ${why}`, "Choose Another File")) openListing();
  }
  // The one that was hidden, or lies beside the netlist
  async function showListing() {
    if (!now.level || now.result) return;
    const asked = now.engine;
    await keepListing(now.deck, { isHidden: false });
    const next = await pointOf(asked, now.deck);
    if (asked === now.engine) await (next ? takePoint(next) : openListing());
  }
  async function hideListing() {
    if (!now.result) return;
    await keepListing(now.deck, { isHidden: true });
    await now.engine.ask("results", "");
    await takePoint();
  }
  async function openPoint(number) {
    const asked = now.engine, answer = now.result && (await asked.ask("point", number));
    if (!answer || asked !== now.engine) return;
    if (answer.error) return pointAgain(); // (the listing was changed)
    await keepListing(now.deck, { point: Words.points(answer.points)[number] });
    await takePoint({ ...now.result, ...answer, id: ++points });
  }
  // The simulator has written the listing anew. While it has no operating point yet, the values that it had before stay
  async function pointAgain() {
    const asked = now.engine, next = asked && (await pointOf(asked, now.deck));
    if (asked !== now.engine) return;
    if (next) await takePoint(next);
    else if (now.result) tell({ type: "result", result: (now.result = { ...now.result, isBusy: true }) });
  }

  // A listing that is opened like a netlist: its netlist lies beside it
  async function openWithNetlist(file) {
    const start = file.slice(0, -4), own = [start, ...ENDINGS.map((one) => `${start}.${one}`)].find((one) => fs.existsSync(one) && fs.statSync(one).isFile());
    if (!own || (now.level && own === now.deck)) return openListing(file);
    await keepListing(own, { file, isHidden: false });
    await read(own, "");
  }

  // ----------------------------------------------------- compared with another version

  // `file`: the other version; without one the user chooses it. `again`: one of the two was read again
  async function compare(file, again) {
    if (!now.engine) return vscode.window.showInformationMessage("First open the netlist, then choose the version to compare it with.", "Open a Netlist").then((isWanted) => isWanted && openNetlist());
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: `Choose the Version to Compare ${path.basename(now.deck)} With`, openLabel: "Compare", defaultUri: vscode.Uri.file(path.dirname(now.other || now.deck)), filters: { "All files": ["*"], Netlists: ENDINGS } })) || [];
      if (!picked) return;
      file = picked.fsPath;
    }
    const name = path.basename(file), asked = now.engine, what = `${path.basename(now.deck)} was not compared with ${name}`;
    const say = async (why, more) => {
      tell({ type: "say", text: what });
      if (await vscode.window.showErrorMessage(`${what}: ${why}${more ? `. ${more}` : ""}`, "Choose Another File")) compare();
    };
    if (file === now.deck) return say("it is the netlist that is open");
    if (!again) {
      if (now.draft) await endProposal(now.draft.id);
      open();
      tell({ type: "say", text: `Comparing with ${name} …` });
    }
    const why = whyNot(await startOf(file).catch(() => ""));
    if (why) return again ? undefined : say(...why); // (it is being written)
    const answer = await vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `Comparing with ${name}` }, () => asked.ask("compare", file));
    if (asked !== now.engine) return;
    if (answer.error) return again ? undefined : say(answer.error);
    now.other = file;
    now.changes = { ...answer, name, place: short(path.dirname(file)), version: now.version };
    watch([...now.files, now.other]);
    tellChanges(!again);
  }
  function noCompare() {
    [now.other, now.changes] = [];
    watch([...now.files]);
    tellChanges();
  }
  function tellChanges(isNew) {
    showMarks();
    if (now.draft) return; // (they come when that is over)
    tell({ type: "changes", changes: now.changes, isNew });
    told = now.changes;
  }
  function showMarks() {
    const { changes: all } = now.shown;
    hierarchy.compare(all);
    cells.compare(all);
    vscode.commands.executeCommand("setContext", "circuit.isCompared", now.changes !== undefined);
  }

  // ------------------------------------------------------------------ what is proposed

  // A change of the netlist that somebody proposes, or a new netlist, is drawn before it is written: the engine reads it with the
  // new texts in place of the files. The page and the lists show that, and all else goes on with the netlist as it is.
  //
  // `by` tells of it: `{ id, texts, decide, showText, hideText, isDecided }`. `texts()` gives the new texts, `{ file: text }`, each time
  // that the netlist was read again, or undefined when they do not fit any more. `decide(is)`: the person has answered in the
  // drawing; `isDecided`: nobody is asked, and it is written in a moment.
  // The answer is what is different: `{ changes, checks, was }`, with the checks of both; for a new netlist `{ isNew, top, simulation }`,
  // what is in it and what it simulates; or `{ why }` it cannot be told
  async function propose(by) {
    const asked = now.engine, texts = (await by.texts()) || {}, names = Object.keys(texts), [name] = names;
    if (!names.length) return { why: "it does not fit the text" };
    const next = names.some((one) => now.files.has(one)) ? await asChange(texts) : names.length === 1 && !fs.existsSync(name) && (isCalledNetlist(name) || COMMAND.test(texts[name])) && !whyNot(texts[name]) ? await asNew(name, texts) : { why: "it is not in the netlist that is open" };
    if (next.why) return next;
    if (asked !== now.engine) { // (it was read again meanwhile)
      if (next.engine) next.engine.dispose();
      return propose(by);
    }
    const { changes: all, checks, was, isNew, top, simulation } = next, facts = { changes: all, checks, was, isNew, top, simulation };
    if (isNothing(all)) return facts; // the circuit is the same
    const old = now.draft, isAgain = old && old.id === by.id, { at, what } = await startOfDraft(next, (old && !old.isNew ? old : now).level), first = await next.ask("children", at);
    if (asked !== now.engine) return propose(by);
    if (old && old.engine) old.engine.dispose();
    now.draft = { ...next, by, id: by.id, version: `${now.version} ${by.id} ${Date.now()}`, level: { ...first, file: first.file || next.deck }, isDone: isAgain && old.isDone };
    if (all) now.draft.changes = { ...all, version: now.draft.version };
    if (by.isDecided && !isAgain) await endProposal(by.id, true);
    showLists();
    arrive({ what: isAgain ? undefined : what, isFromText: true });
    return facts;
  }
  const isNothing = (all) => all && !all.cells.length && !all.new.length && !all.gone.length;
  async function proposeAgain() {
    const { by } = now.draft, { why, changes: all } = await propose(by);
    if ((why || isNothing(all)) && now.draft && now.draft.by === by) await endProposal(by.id);
  }

  async function withTexts(texts, act) {
    const folder = await fs.promises.mkdtemp(path.join(os.tmpdir(), "circuit-")), all = Object.entries(texts).map(([file, text], k) => [file, path.join(folder, String(k)), text]);
    try {
      for (const [, own, text] of all) await fs.promises.writeFile(own, text, { mode: 0o600 });
      return await act(all.map(([file, own]) => [file, own]));
    } finally {
      await fs.promises.rm(folder, { recursive: true, force: true });
    }
  }
  async function asChange(texts) {
    const asked = now.engine, changes = await withTexts(texts, (all) => asked.ask("propose", ...all.flat()));
    if (changes.error) return { why: changes.error };
    const ask = (...question) => (question[0] === "was" ? asked.ask(...question.slice(1)) : asked.ask("would", ...question));
    // (the values of the simulation stay, or the drawing would be another one; some of the checks look at them)
    const read = now.result && (await ask("results", now.result.file)), point = read && !read.error && read.open !== now.result.open ? await ask("point", now.result.open) : read;
    const [was, checks, cells, top] = await Promise.all([asked.ask("checks"), ask("checks"), ask("cells"), ask("children", "")]);
    return { changes, was, checks, cells, ask, deck: now.deck, home: homeOf(top), result: point && !point.error ? { ...now.result, ...point } : undefined };
  }
  async function asNew(file, texts) {
    const own = await withTexts(texts, async (all) => { const one = new Engine(tool, file, () => {}, [], all); await one.ask("cells"); return one; }), ask = (...question) => own.ask(...question);
    const [checks, cells, top, simulation] = await Promise.all([ask("checks"), ask("cells"), ask("children", ""), ask("simulation")]);
    if (!top.error && top.elements.length) return { isNew: true, engine: own, checks, cells, top, simulation, ask, deck: file, home: homeOf(top) };
    own.dispose();
    return { why: top.error || "there is nothing to draw in it" };
  }
  // Where one sees it: at the level that is open, if its cell is different, and else at the first one that is
  async function startOfDraft({ isNew, changes: all, ask, home: first }, on) {
    if (isNew) return { at: first || "" };
    const { definition } = await ask("children", on.path), here = definition !== undefined && all.cells.find((c) => c.definition === definition), cell = here || all.cells[0], other = all.new.find((c) => c.path);
    if (!cell) return { at: other ? other.path : on.path };
    const parts = cell.rows.filter((r) => /^(changed|new)$/.test(r.is));
    return { at: here ? on.path : cell.path, what: parts.length > 0 && parts.length < 4 ? { part: parts[0].element } : undefined };
  }
  const draftOf = ({ id, isNew, isDone, isSaved }) => ({ id, isNew, isDone, isSaved }); // (for the page)

  // It is over: the netlist is shown again. `isWanted`: it is written now, so it stays until the netlist has it
  async function endProposal(id, isWanted) {
    const one = now.draft;
    if (!one || one.id !== id) return;
    if (isWanted && !one.isDone) {
      one.isDone = true;
      one.timer = setTimeout(() => endProposal(id), 20000); // (nobody has written it)
      return tell({ type: "draft", draft: draftOf(one) });
    }
    if (isWanted) return;
    leaveDraft();
    showLists();
    if (now.level) return go(await placeAgain() || now.home || "", { again: true });
    if (panel) panel.title = "Circuit";
    sendFiles(); // (nothing was open before)
  }
  function leaveDraft() {
    const one = now.draft;
    now.draft = undefined;
    clearTimeout(one.timer);
    if (one.engine) one.engine.dispose();
    else {
      now.engine.ask("propose"); // (it can forget it)
      if (one.level) now.place = one.level.path; // the person can have gone elsewhere in it
    }
  }
  // A new netlist that was proposed is there now. It is opened when nobody is at work any more: until then the questions are
  // about the one that is open
  async function openDraft(isIdle) {
    const one = now.draft;
    if (!one || !one.isNew || !fs.existsSync(one.deck)) return;
    clearTimeout(one.timer);
    if (!isIdle) return void tell({ type: "draft", draft: draftOf(Object.assign(one, { isDone: true, isSaved: true })) });
    const from = now.level && { file: now.deck, at: now.level.path };
    await openNetlist(one.deck, one.level.path);
    if (now.deck !== one.deck || !from) return;
    now.before = from;
    tell({ type: "from", from: path.basename(from.file) });
  }

  // The place in the netlist that was read again: the same instance, the same cell when the instance is gone, or a level above
  async function placeAgain() {
    if (!now.place || !(await now.engine.ask("children", now.place)).error) return now.place;
    const cell = now.level && now.level.path === now.place && now.level.cell && (await now.engine.ask("cell", now.level.cell, now.level.file, now.level.line || 0, above(now.place)));
    if (cell && !cell.error) return (now.place = cell.path);
    let at = above(now.place);
    while (at && (await now.engine.ask("children", at)).error) at = above(at);
    return at;
  }
  function failed(file, again, why, more = "") {
    const name = path.basename(file);
    if (!now.level) { // the start page says it
      now.fault = `${name} was not opened: ${why}`;
      return remember(file, true).then(sendFiles);
    }
    const what = `${name} was not ${again ? "read again" : "opened"}`;
    if (again) now.unread = why;
    tell({ type: "say", text: what });
    // (without a button VS Code would cut a long text)
    vscode.window.showErrorMessage(`${what}: ${why}${more && `. ${more}`}`, "Open Another Netlist").then((isWanted) => isWanted && openNetlist());
  }
  async function lost(why) {
    if (await vscode.window.showErrorMessage(`The program that reads the netlist stopped: ${why}`, "Read It Again")) read(now.deck, "", true);
  }

  // Another program can write the netlist anew, and on a network disk nobody tells of it: so its files are looked at now
  // and then. It is read when they are at rest. A simulator writes its listing for a while: that one is at rest when nothing was
  // new the next time.
  function watcher(rest, act) {
    let watched = [], timer;
    const changed = (now) => {
      clearTimeout(timer);
      if (now.mtimeMs) timer = setTimeout(act, rest);
    };
    return function watch(next) {
      clearTimeout(timer);
      for (const file of watched) fs.unwatchFile(file, changed);
      watched = next.slice(0, 200);
      for (const file of watched) fs.watchFile(file, { interval: 2500, persistent: false }, changed);
    };
  }
  const watch = watcher(1000, () => read(now.deck, "", true)), listings = { watch: watcher(3500, pointAgain) };

  // ------------------------------------------------------------- pictures and tables, the example

  const KINDS = { svg: ["SVG picture", "picture"], png: ["PNG picture", "picture"], csv: ["Table for a spreadsheet", "table"] };
  let folder; // of the last one
  async function save({ name, text, data }) {
    const ending = name.split(".").pop(), [kind, what] = KINDS[ending];
    const uri = await vscode.window.showSaveDialog({ title: `Save the ${Words.start(what)}`, defaultUri: vscode.Uri.file(path.join(folder || path.dirname(now.deck), name)), filters: { [kind]: [ending] } });
    if (!uri) return;
    await vscode.workspace.fs.writeFile(uri, Buffer.from(text === undefined ? data : text, text === undefined ? "base64" : "utf8"));
    folder = path.dirname(uri.fsPath);
    tell({ type: "say", text: `The ${what} is saved: ${uri.fsPath}` });
  }

  // The schematics of the open level and of all levels below it, or of the whole netlist, in one file
  async function saveDocument() {
    if (!now.level) return;
    const file = now.deck, asked = now.engine, ask = (...question) => asked.ask(...question), own = now.level.path && now.level.path !== now.level.top && now.level.cell;
    const picked = own ? await vscode.window.showQuickPick([{ label: `$(chip) ${now.level.cell}`, description: "and all cells in it", at: now.level.path }, { label: "$(library) The whole netlist", at: "" }], { title: "Save the Schematics in One File", placeHolder: "Which schematics?" }) : { at: now.level.top || "" };
    if (!picked) return;
    const name = (picked.at && now.level.cell) || path.basename(file).replace(/\.\w+$/, "");
    const uri = await vscode.window.showSaveDialog({ title: "Save the Schematics in One File", defaultUri: vscode.Uri.file(path.join(folder || path.dirname(file), `${name.replace(/[^\w.-]+/g, "_")}_schematics.html`)), filters: { "Page for a browser": ["html"] } });
    if (!uri) return;
    const netlist = { name: path.basename(file), time: (await fs.promises.stat(file)).mtime }, differences = now.changes && now.changes.version === now.version ? now.changes : undefined;
    const point = now.result && { words: `${now.result.name}, ${Words.points(now.result.points)[now.result.open]}`, beside: look.beside };
    const made = await vscode.window.withProgress({ location: vscode.ProgressLocation.Notification, title: "Drawing", cancellable: true }, (progress, token) => {
      let last = 0;
      const count = (done, all) => { progress.report({ message: `${Words.whole(done)} of ${Words.some(all, "schematic")}`, increment: ((done - last) / all) * 100 }); last = done; };
      return documentOf(ask, { path: picked.at, netlist, changes: differences, point }, count, (end) => token.onCancellationRequested(end)).catch((e) => ({ why: asked === now.engine ? e.message : "the netlist was read again" }));
    });
    if (!made || !made.count) return tell({ type: "say", text: made && !made.why ? "There is no schematic in it." : `The schematics were not saved${made ? `: ${made.why}` : "."}` });
    await vscode.workspace.fs.writeFile(uri, Buffer.from(made.text));
    folder = path.dirname(uri.fsPath);
    const words = made.count === 1 ? "The schematic is" : `The ${Words.whole(made.count)} schematics are`;
    tell({ type: "say", text: `${words} saved: ${uri.fsPath}` });
    if (await vscode.window.showInformationMessage(`${words} in ${path.basename(uri.fsPath)}. A browser shows it, prints it, and makes a PDF of it.`, "Open in the Browser")) vscode.env.openExternal(uri);
  }

  // A copy of its own for each user, who can change it
  async function openExample() {
    const from = vscode.Uri.joinPath(context.extensionUri, "example"), to = vscode.Uri.joinPath(context.globalStorageUri, `example ${context.extension.packageJSON.version}`);
    await vscode.workspace.fs.copy(from, to, { overwrite: false }).then(undefined, () => {}); // (it is there)
    await openNetlist(vscode.Uri.joinPath(to, "ldo.sp"));
  }

  // ------------------------------------------------------------ the real schematic, in Virtuoso

  const virtuoso = new Virtuoso(context.asAbsolutePath("virtuoso.il")), base = new Base(path.join(context.globalStorageUri.fsPath, "netlists")), origins = new Origins(base), ASKED = 20; // seconds
  const isAllowed = () => context.globalState.get("virtuoso", false);
  const HOW = "Circuit Workbench speaks to Virtuoso through virtuoso-bridge-lite, version 1.1 or later. In a terminal, on this machine or on the computer where you have the bridge, type: virtuoso-bridge start. It prints a line that begins with load: paste that into the main window of Virtuoso (the CIW).";
  const FAULTS = {
    off: ["Virtuoso is not connected", `${HOW} If that is done already: Virtuoso has to run on the same machine as this program, which is ${os.hostname()}.`],
    token: ["The bridge in Virtuoso does not know this program", `It was started by another user, or with another key, or it is too old. ${HOW}`],
    busy: ["Virtuoso is busy", "It is still at work, or a dialog is open in it: answer that first."],
    slow: [`Virtuoso did not answer within ${ASKED} seconds`, "It can still show the schematic later. If a dialog is open in it, answer that."],
  };
  const faultOf = (e) => FAULTS[e.kind] || (e.kind === "elsewhere" ? ["Virtuoso is not connected", `The bridge was last started on ${e.message}, and this program runs on ${os.hostname()}. If Virtuoso still runs on ${e.message}, start Circuit Workbench there as well. If it runs here now, type in a terminal: virtuoso-bridge start, and paste the line that it prints into the main window of Virtuoso (the CIW).`] : ["Virtuoso reports an error", e.message.slice(0, 300)]);
  // What Virtuoso says of an error goes to somebody who can do something about it
  const tellError = (text) => void warn(text, "Copy This Text").then((isWanted) => isWanted && vscode.env.clipboard.writeText(text));
  const tellFault = (e) => {
    if (!e.kind) throw e;
    (/^(skill|line)$/.test(e.kind) ? tellError : warn)(faultOf(e).join(". "));
  };
  // What happens there is said where the user looks: below the drawing, or in the line at the bottom of the window
  const report = (text) => (panel && panel.visible ? tell({ type: "say", text }) : vscode.window.setStatusBarMessage(text, 10000));

  // The light on the button: nobody asks for Virtuoso before the user has allowed it, or while another window is in front
  let light;
  async function showLight() {
    if (!isAllowed() || !panel || !panel.visible || !vscode.window.state.focused) return;
    const [one] = await virtuoso.all().catch(() => []), lane = one && one.daemon.lane, is = !one ? "off" : lane && (!/^(idle|busy)$/.test(lane.state) || (lane.state === "busy" && one.daemon.server_time_ms - lane.since_ms > 2500)) ? "stuck" : "on";
    const next = { is, where: one && placeOfVirtuoso(one) };
    if (JSON.stringify(next) === JSON.stringify(light)) return;
    light = next;
    tell({ type: "light", light });
  }
  const placeOfVirtuoso = ({ far, folder, port }) => [far ? `on ${far}` : "on this machine", folder && `started in ${short(folder)}`, `port ${port}`].filter(Boolean).join(", ");
  const lighting = setInterval(showLight, 3000);
  context.subscriptions.push({ dispose: () => clearInterval(lighting) }, vscode.window.onDidChangeWindowState(showLight));

  // The first time the user is asked: a program that can give commands to Virtuoso should not do it unasked
  async function allow() {
    if (isAllowed()) return true;
    const [one] = await virtuoso.all(true);
    if (!one) return true; // (`jump` says how to connect it)
    const detail = `Found: Virtuoso ${placeOfVirtuoso(one)}.\n\nCircuit Workbench opens schematics in it for reading, selects devices and nets, and zooms to them. It changes a schematic only when you choose that, and asks you before the first time.`;
    const isWanted = await vscode.window.showInformationMessage("Show schematics in Virtuoso?", { modal: true, detail }, "Connect");
    if (isWanted) await context.globalState.update("virtuoso", true);
    return isWanted;
  }

  // Shows the schematic of the level `at` (without it: of the open one), with these devices and nets selected. Virtuoso does one
  // thing after the other: of all that is asked for while it is at work, only the last one counts, and a double click is one click
  let atWork, after;
  async function toVirtuoso({ at = now.level && (now.draft && !now.draft.isNew ? now.draft : now).level.path, parts = [], nets = [] } = {}) {
    const wish = { deck: now.deck, at, parts, nets };
    after = atWork && JSON.stringify(atWork) === JSON.stringify(wish) ? undefined : wish;
    if (atWork) return;
    try {
      while (after) {
        [atWork, after] = [after, undefined];
        await jump(atWork);
      }
    } finally {
      atWork = undefined;
    }
  }
  async function jump({ deck: of, at, parts, nets }) {
    if (!now.level || of !== now.deck) return;
    const asked = now.engine, shown = at === now.level.path ? now.level : await now.engine.ask("children", at);
    if (asked !== now.engine || shown.error) return;
    const file = shown.file || now.deck, name = shown.cell || path.basename(now.deck), said = await origins.at(file, shown.line).catch(() => undefined);
    if (!said && !shown.line) return void warn("The netlist does not say which schematic its top level is. The netlister of Virtuoso writes that above it, in the lines ** Library name, ** Cell name and ** View name.");
    let from = said || { cell: shown.cell };
    const chosen = parts.map((part) => shown.elements.find((e) => e.name === part)).filter(Boolean).map((e) => ({ name: e.name, of: e.cell || e.model })), other = []; // what is not as the netlist says
    if (!(await allow())) return;
    const ask = (more) => {
      from = { ...from, ...more };
      report(`Virtuoso opens ${from.cell} …`);
      const waiting = setTimeout(() => { report(`Virtuoso has not opened ${from.cell} yet. If a dialog is open in it, answer that first.`); showLight(); }, 3000);
      return virtuoso.jump(from, chosen, nets).finally(() => clearTimeout(waiting));
    };
    try {
      let answer = await ask();
      if (answer.state === "absent" && answer.views && answer.views.includes("schematic") && from.view !== "schematic") { // (an extracted view, a layout)
        other.push(`the netlist was made from its view ${from.view}`);
        answer = await ask({ view: "schematic" });
      }
      if (answer.state === "absent" && answer.libs) {
        report("");
        const lib = await whichLibrary(from, answer);
        if (!lib) return;
        answer = await ask({ lib });
      }
      if (answer.state === "shown") return tellShown(from, answer, other, await writtenAt(file));
      if (answer.state === "failed") return report(`Virtuoso did not open ${from.cell}. Its main window says why.`);
      report("");
      warn(missingIn(from, name, answer));
    } catch (e) {
      report("");
      if (!/^(off|elsewhere)$/.test(e.kind)) return void tellFault(e);
      // (nobody waits for the answer: the box can stay open while the user goes on)
      warn(faultOf(e).join(". "), "Copy a Line for Virtuoso").then(async (isWanted) => {
        if (!isWanted) return;
        await vscode.env.clipboard.writeText(virtuoso.line(from, chosen, nets));
        report("Copied. Paste it into the main window of Virtuoso (the CIW): it shows the schematic without a bridge.");
      });
    } finally {
      showLight();
    }
  }
  const missingIn = ({ lib, cell, view = "schematic" }, name, { what, views }) => (!lib ? `The netlist does not say from which library ${name} is, and Virtuoso has no schematic of that name. Is it a cell of the PDK?`
    : what === "library" ? `This Virtuoso does not know the library ${lib}, and no other one has a cell ${cell}. Was it started in another folder?`
      : what === "cell" ? `The library ${lib} has no cell ${cell}.` : `The cell ${cell} in ${lib} has no view ${view}.${views ? ` It has: ${views.join(", ")}.` : ""}`);
  // The same cell in other libraries: the netlist can come from a colleague, whose libraries have other names
  async function whichLibrary({ lib, cell }, { libs, what }) {
    const title = !lib ? `The netlist does not say from which library ${cell} is` : what === "library" ? `This Virtuoso does not know the library ${lib}` : `The library ${lib} does not have it`;
    const picked = await vscode.window.showQuickPick(libs.map((label) => ({ label, description: `has a cell ${cell}` })), { title, placeHolder: "Show the one of another library?" });
    return picked && picked.label;
  }
  // When the netlist was written, in seconds: it says so itself, and a copy of it has a newer date
  async function writtenAt(file) {
    const said = Date.parse((/^\*\*? Generated on: *(.*\d)\s*$/m.exec(await startOf(now.deck).catch(() => "")) || [])[1]), { mtimeMs } = await fs.promises.stat(file).catch(() => ({ mtimeMs: Infinity })); // (it is written anew just now)
    return Math.min(mtimeMs, Number.isNaN(said) ? Infinity : said) / 1000;
  }
  function tellShown({ lib, cell }, { found, several, missing, kept, trouble, edited, saved }, other, written) {
    const names = [...new Set((found || []).map(([, name]) => name))], many = names.length > 4 ? `${names.slice(0, 3).join(", ")} and ${names.length - 3} more` : names.join(", ");
    if (several) other.push(`${several.join(" and ")} have the same name in the netlist`);
    if (missing && names.length) other.push(`not in it: ${missing.join(", ")}`);
    if (kept && !trouble) other.push("its selection filter keeps some of them out");
    if (edited) other.push("it has changes that are not saved");
    else if (saved > written + 60) other.push("it was saved after this netlist was written");
    report(`Virtuoso shows ${cell} of ${lib}${names.length && !trouble ? `, ${many} selected` : ""}${other.length ? ` · ${other.join(" · ")}` : ""}`);
    if (trouble) tellError(`The schematic is open in Virtuoso, but it could not select or show all of it: ${errorIn(trouble).slice(0, 300)}`);
    if (missing && !names.length) warn(`${missing.slice(0, 5).join(", ")} ${missing.length > 1 ? "are" : "is"} not in the schematic ${cell} in Virtuoso.${saved > written + 60 ? " It was saved after this netlist was written, so it can have changed." : ""}`);
  }

  // --------------------------- what was changed in the netlist goes into the schematics that it was written from

  const sync = new Sync({
    virtuoso, origins, base, tell: () => sendAhead(),
    faultOf: (e) => (e.kind === "slow" ? ["Virtuoso has not answered yet", "It can still be at work, or a dialog is open in it: answer that first, then look again. What you have asked for can be done already."] : faultOf(e)),
  });
  function sendAhead() {
    const ahead = sync.view();
    tell({ type: "ahead", ahead: ahead && { ...ahead, isAllowed: isAllowed() } });
  }
  // The netlist was read. `stamp`: of its file before that. To compare it takes a little longer than to read it, and what the drawing
  // asks has to wait for that: so another engine does it in a large netlist
  let comparing;
  function findAhead(own, stamp) {
    if (comparing) comparing.dispose(); // (its netlist is not the one that is open now)
    comparing = undefined;
    const since = (texts) => withTexts(Object.fromEntries(Object.entries(texts).map(([file, text]) => [file, Buffer.from(text, "latin1")])), async (all) => {
      const one = own.took < 400 || own !== now.engine ? own : (comparing = new Engine(tool, now.deck, () => {}, own.more)), told = await one.ask("since", ...all.flat());
      if (one !== own) one.dispose();
      return told;
    });
    return stepAhead("read", { deck: now.deck, files: [...now.files], stamp, since, ask: (...question) => own.ask(...question), isOpen: () => own === now.engine });
  }
  const isYes = async (question, detail, words) => (await vscode.window.showInformationMessage(question, { modal: true, detail }, words)) === words;
  const AHEAD = { // what the page asks for; `lookBack`: the window is in front again
    read: (netlist) => sync.read(netlist),
    look: async () => (await allow()) && sync.look(),
    change: async ({ skip }) => (await allowUpdate(skip)) && sync.change(skip, now.level && now.level.definition),
    keep: ({ ids }) => sync.keep(ids),
    async back({ ids }) {
      const names = Words.names(sync.view().unsaved.filter(({ id }) => ids.includes(id)).map(({ name }) => name), 9);
      if (await isYes(`Take back all that is not saved in ${names}?`, "The schematic is then as it was saved the last time. What you have changed in it yourself since then, in Virtuoso, goes too.", "Take It Back")) await sync.back(ids);
    },
    show: ({ path: at }) => toVirtuoso({ at }),
    done: ({ id, element }) => sync.settle(id, element),
    base: () => takeBase(),
    async forget() {
      if (await isYes("Is the netlist right as it is now, and the schematic too?", "The changes in this list are then forgotten. Nothing is changed in the netlist or in Virtuoso.", "Forget Them")) await sync.take();
    },
    lookBack: () => sync.lookBack(),
  };
  async function stepAhead(step, more) {
    try {
      await AHEAD[step](more);
    } catch (e) {
      if (e.kind) tellFault(e);
      else tellError(`A fault of this program, at the schematics in Virtuoso: ${e.message}`);
    } finally {
      if (step !== "read") showLight();
    }
  }
  context.subscriptions.push(vscode.window.onDidChangeWindowState(({ focused }) => focused && stepAhead("lookBack")));

  // The first time that a schematic is to be changed the user is asked: until then nothing here has changed one
  async function allowUpdate(skip) {
    if (context.globalState.get("virtuosoUpdate", false)) return true;
    const names = sync.view().sheets.filter(({ id, no, rows }) => !no && rows.some(({ state, isDone, element }) => state === "do" && !isDone && !(skip[id] || []).includes(element))).map(({ name }) => name), what = `the schematic${names.length > 1 ? "s" : ""} ${Words.names(names, 9)}`;
    const isWanted = await isYes("Update schematics in Virtuoso?", `What is ticked in the list goes into ${what}. You see it in Virtuoso at once.\n\nNothing is saved before you choose "Check and Save". Until then "Take It Back" undoes all of it.`, "Update");
    if (isWanted) await context.globalState.update("virtuosoUpdate", true);
    return isWanted;
  }
  // Another netlist to compare with: as Virtuoso wrote it, and nobody has changed it
  async function takeBase() {
    const [uri] = (await vscode.window.showOpenDialog({ title: "The netlist as Virtuoso wrote it", openLabel: "Compare with This", defaultUri: vscode.Uri.file(path.dirname(now.deck)) })) || [];
    if (!uri) return;
    const { cells, top } = await origins.of(uri.fsPath);
    if (cells.length || top) await sync.take(uri.fsPath);
    else warn(`${path.basename(uri.fsPath)} was not written by Virtuoso: it does not say which schematics it is from.`);
  }

  // From the text: what the cursor is on. A net of the line, its device, or the cell
  async function textToVirtuoso(uri) {
    const editor = textOf(uri) || (await largeText(uri));
    if (!editor) return;
    const { document } = editor;
    if (!now.level || !now.files.has(document.uri.fsPath)) await read(document.uri.fsPath, "");
    const to = now.level && (await placeOf(document, editor.selection.active.line));
    if (!to) return;
    if (to.fault) return void warn(to.fault);
    const { elements = [] } = await now.engine.ask("children", to.at), word = wordAt(document, editor.selection.active).toLowerCase(), element = to.what && elements.find((e) => e.name.toLowerCase() === to.what.part.toLowerCase());
    const pin = element && element.name.toLowerCase() !== word && element.pins.find(([, net]) => net.toLowerCase() === word);
    await toVirtuoso({ at: to.at, ...(pin ? { nets: [pin[1]] } : element ? { parts: [element.name] } : {}) });
  }

  // The way back: the schematic that is in front in Virtuoso, with what is selected in it
  async function fromVirtuoso() {
    if (!now.level || !(await allow())) return;
    const is = await virtuoso.here().catch((e) => { tellFault(e); return false; });
    showLight();
    if (is === false) return;
    if (!is) return report("No schematic is in front in Virtuoso. Click into its window, then try again.");
    const cell = await origins.find([...now.files], is);
    if (!cell) return void warn(`The schematic in front in Virtuoso is not in this netlist: ${is.cell} of ${is.lib}.`);
    const to = cell.isTop ? { path: "" } : await now.engine.ask("cell", cell.name, cell.file, cell.line, now.level.path);
    if (to.error) return report(`${is.cell}: ${to.error}`);
    const { elements = [] } = await now.engine.ask("children", to.path), parts = (is.insts || []).map((name) => elementOf(elements, name)).filter(Boolean), [net] = is.nets || [];
    await go(to.path, { what: parts.length ? { part: parts[0].name } : net && { net: net === "gnd!" ? "0" : net }, isFromText: true });
    if (is.insts && !parts.length) report(`${is.insts[0]} is not in the netlist of ${is.cell}`);
  }

  // The places where a cell is used: the only one is opened, and of several the user picks one
  async function whereUsed(name, file, line) {
    const found = await now.engine.ask("cell", name, file, line, now.level ? now.level.path : ""), { definition } = found.error ? {} : await now.engine.ask("children", found.path);
    if (definition === undefined) return;
    const { rows, total } = await now.engine.ask("uses", definition, 1000), show = (use) => go(use.path, { what: { part: use.name } });
    if (rows.length < 2) return rows.length ? show(rows[0]) : inform(`No block uses ${name}.`);
    const items = rows.map((use) => ({ use, label: `$(chip) ${use.name}`, description: `${use.cell ? `in ${use.cell}` : "at the top level"}${use.copies > 1 ? ` ×${Words.short(use.copies)}` : use.copies ? "" : ", not used"}`, detail: use.path && use.path !== use.cell ? use.path : undefined }));
    const picked = await vscode.window.showQuickPick(items, { title: `Where ${name} is used`, placeHolder: total > rows.length ? `The first ${rows.length} of ${Words.whole(total)} places` : `${total} places: choose one to see it in the drawing`, matchOnDescription: true, matchOnDetail: true });
    if (picked) await show(picked.use);
  }

  // ----------------------------- "Show schematic" above each cell in the text, and what is known of the cell

  const lenses = new vscode.EventEmitter();
  const lens = {
    onDidChangeCodeLenses: lenses.event,
    provideCodeLenses(document) {
      const { uri } = document, isOpen = now.files.has(uri.fsPath), above = (line, title, command = "", ...given) => new vscode.CodeLens(new vscode.Range(line - 1, 0, line - 1, 0), { title, command, arguments: given });
      const all = isOpen && panel ? [] : [above(1, "$(circuit-board) Show this netlist as a schematic", "circuit.show", uri)];
      for (const { name, line } of cellsIn(document)) {
        all.push(above(line, "$(circuit-board) Show schematic", "circuit.schematic", uri, line));
        const row = isOpen && cells.find(name);
        if (row) all.push(above(line, `${Words.used(row.copies)} · ${row.mosfets ? Words.some(row.mosfets, "transistor") : "no transistors"}`, row.copies && !isTop(row) ? "circuit.whereUsed" : "", name, uri.fsPath, line));
      }
      return all;
    },
  };
  const isTop = (row) => row.first.toLowerCase() === row.cell.toLowerCase(); // (of a netlist of definitions alone)

  // Over the name of a cell or a block in the text: its schematic, small. The other plugin says what the line means
  const small = new Map(), space = vscode.env.appName === "Circuit Workbench" ? 300 : 140; // by the cell, its values and the colours. (An unmodified VS Code cuts a tip after 250 pixels)
  const hover = {
    async provideHover(document, position) {
      const word = wordAt(document, position).toLowerCase(), k = position.line;
      if (!word || !now.engine || !now.files.has(document.uri.fsPath)) return undefined;
      const cell = cellAt(document, k), isStart = cell && cell.line === k + 1 && cell.name.toLowerCase() === word, to = await placeOf(document, k, !isStart);
      if (!to || to.fault || (!isStart && ![to.block, to.cell].some((name) => name && name.toLowerCase() === word))) return undefined;
      const inside = await now.engine.ask("children", to.at), { kind } = vscode.window.activeColorTheme, isDark = kind !== vscode.ColorThemeKind.Light && kind !== vscode.ColorThemeKind.HighContrastLight;
      if (inside.error) return undefined;
      const key = JSON.stringify([isDark, inside.ports, inside.elements]);
      if (!small.has(key)) small.set(key, pictureOf(inside, { width: 480, height: space, isDark }).catch(() => undefined));
      if (small.size > 50) small.delete(small.keys().next().value);
      const picture = await small.get(key), text = new vscode.MarkdownString();
      text.appendText(`${inside.cell}: ${Words.some(inside.mosfets, "transistor")}  `).appendMarkdown(`[Show schematic](command:circuit.schematic?${encodeURIComponent(JSON.stringify([String(document.uri), k + 1, !isStart]))} "F9")`);
      if (picture) text.appendMarkdown(`\n\n![schematic](data:image/svg+xml;base64,${Buffer.from(picture.svg).toString("base64")}|width=${picture.width},height=${picture.height})`);
      text.isTrusted = { enabledCommands: ["circuit.schematic"] };
      return text.value.length < 1e5 ? new vscode.Hover(text) : undefined; // (VS Code would cut it)
    },
  };

  // --------------------------------------------------------------------------- all of it

  const { registerCommand } = vscode.commands;
  const PAGE = ["back", "forward", "up", "into", "find", "fit", "zoomIn", "zoomOut", "checks", "properties", "devices", "text", "update", "picture", "pictureSvg", "copyPicture", "help"];
  context.subscriptions.push(lenses,
    registerCommand("circuit.openNetlist", () => openNetlist()),
    registerCommand("circuit.show", (uri) => {
      const editor = vscode.window.activeTextEditor;
      return showFile(uri || (editor && editor.document.uri));
    }),
    // From a key or a menu: what the cursor is on. (A menu gives other things behind the file)
    registerCommand("circuit.schematic", (uri, line, isInto) => showSchematic({ uri: typeof uri === "string" ? vscode.Uri.parse(uri) : uri, ...(typeof line === "number" ? { line, isInto } : { isInto: true }) })),
    registerCommand("circuit.showNet", (uri) => showSchematic({ uri, isNet: true })),
    registerCommand("circuit.whereUsed", whereUsed),
    registerCommand("circuit.cellText", showCellText),
    registerCommand("circuit.example", openExample),
    registerCommand("circuit.readAgain", () => now.deck && read(now.deck, "", true)),
    registerCommand("circuit.addFile", addFile),
    registerCommand("circuit.document", saveDocument),
    registerCommand("circuit.compare", () => compare()),
    registerCommand("circuit.compareWith", (uri) => uri && compare(uri.fsPath)),
    registerCommand("circuit.noCompare", noCompare),
    registerCommand("circuit.listing", (uri) => (uri && uri.fsPath ? openWithNetlist(uri.fsPath) : openListing())),
    registerCommand("circuit.noListing", hideListing),
    registerCommand("circuit.virtuoso", (uri) => (uri && uri.fsPath ? textToVirtuoso(uri) : command("virtuoso"))),
    registerCommand("circuit.fromVirtuoso", fromVirtuoso),
    registerCommand("circuit.open", () => open()),
    registerCommand("circuit.go", (at) => (panel && now.level && at === now.shown.level.path ? open() : go(at))),
    ...PAGE.map((name) => registerCommand(`circuit.${name}`, () => command(name))),
    vscode.languages.registerCodeLensProvider({ language: "spice", scheme: "file" }, lens),
    vscode.languages.registerHoverProvider({ language: "spice", scheme: "file" }, hover),
    vscode.workspace.onDidSaveTextDocument((document) => now.files.has(document.uri.fsPath) && read(now.deck, "", true)),
    vscode.workspace.onDidOpenTextDocument((document) => now.files.has(document.uri.fsPath) && asNetlist(document)),
    vscode.window.registerWebviewPanelSerializer("circuit.schematic", {
      async deserializeWebviewPanel(restored, state) { // the drawing was open at the end of the last session
        const hadKeys = restored.active;
        open(restored);
        if (!tree.visible && context.workspaceState.get("isInFront", true)) { // an unmodified VS Code starts with the Explorer
          await vscode.commands.executeCommand("workbench.view.extension.circuit"); // (it takes the keyboard)
          if (hadKeys && isReady) panel.reveal();
          else wantsKeys = hadKeys ? Date.now() : 0;
        }
        if (!state || !state.deck || now.level || now.coming) return;
        now.place = state.at;
        const isThere = await fs.promises.access(state.deck).then(() => true, () => false);
        if (isThere) await read(state.deck, "", true);
        else failed(state.deck, false, "it is not there any more");
      },
    }),
    tree.onDidChangeVisibility(({ visible }) => {
      context.workspaceState.update("isInFront", visible);
      if (visible) showPlace(); // (when both are hidden, the other one is the later one to know)
    }),
    list.onDidChangeVisibility(({ visible }) => visible && showPlace()),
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
      if (now.level) await vscode.window.tabGroups.close(tab, true);
    }
  }
  begin();

  // ------------------------------------------------------------------ for other plugins

  // `vscode.extensions.getExtension("netlist-db.circuit").exports`
  return {
    // What is open; undefined: nothing. `selected` is `{ part }`, or `{ net, full }` with its name in all levels
    state: () => now.level && { deck: now.deck, files: [...now.files], version: now.version, level: now.level, result: now.result, changes: now.changes, selected: now.picked && now.picked.at === now.level.path ? now.picked.what : undefined },
    onDidMove: moved.event, // another netlist, level or selection, or the same one with new values
    ask: async (...question) => (now.engine ? now.engine.ask(...question) : { error: "no netlist is open" }), // (engine/main.cc has the questions)
    library: toolsOf, // `{ Words, Schematic, Devices }`: how the page names things and writes values
    open: openNetlist, compare, showText, columnOfText,
    // The line `{ file, line }` in the text, and its place in the drawing, as when the person puts the cursor there
    async showLine(one) {
      await showText(one);
      const editor = panel && panel.visible && now.files.has(one.file) && vscode.window.visibleTextEditors.find(({ document }) => document.uri.fsPath === one.file), to = editor && (await placeOf(editor.document, one.line - 1));
      if (to && !to.fault) await go(to.at, { what: to.what, isFromText: true });
    },
    // When the person was last in a page of another plugin: a netlist that is read meanwhile leaves the keyboard there.
    // Infinity: whatever is shown leaves it where it is, until this is called again
    leaveKeys: (since) => void (elsewhere = since),
    // Reads the netlist again, and waits for it: a file of it was written. Answers why it cannot be read
    async read() {
      if (now.deck) await read(now.deck, "", true);
      while (now.coming) await new Promise((done) => setTimeout(done, 50)); // (the change was seen, too, and it is read once more)
      return now.unread;
    },
    // Where a line of a text is in the circuit: `{ at, what }`, the level and the element in it; undefined: nowhere
    async placeOf(document, line) {
      const found = now.level && (await placeOf(document, line));
      return found && !found.fault ? found : undefined;
    },
    // Opens a level and selects `{ part }` or `{ net }` in it. Answers why it does not
    async show(at, what) {
      const { error } = now.engine ? await (now.draft || now.engine).ask("children", at) : { error: "no netlist is open" };
      if (error) return error;
      await go(at, { what, isFromText: true });
      if (look.isText) await textOfShown({ name: what && what.part });
    },
    // What somebody wants to change in the netlist, or a new netlist, before it is written (above). `state` and `ask` go on with
    // the netlist as it is
    propose, endProposal, openDraft,
    isTextShown: () => Boolean(look.isText),
    // Lights up a level, or `{ part }` or `{ net }` in it, while the mouse is on its name in another page; nothing: that is over
    glance: (at, what) => tell({ type: "glance", at, what }),
    // An entry for the right click in the drawing: `{ title, key, run }`. `state` says what it is for
    offer(one) {
      offers.push(one);
      sendOffers();
      return new vscode.Disposable(() => { offers.splice(offers.indexOf(one), 1); sendOffers(); });
    },
  };
}

module.exports = { activate };
