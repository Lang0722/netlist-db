// VS Code without a screen, as much of it as the two plugins need: so their extension.js runs in a test as it is, with the real
// programs behind it. What the plugins show is kept (tabs, boxes, pages), and the test answers for the person.
const assert = require("node:assert/strict");
const Module = require("module");
const fs = require("fs");
const os = require("os");
const path = require("path");

// (what the plugins do after some seconds does not keep the tests waiting at their end)
const { setTimeout: later } = global;
global.setTimeout = (act, time, ...more) => { const one = later(act, time, ...more); return time >= 3000 ? one.unref() : one; };

// ------------------------------------------------------------------------ the small parts of the API

class Disposable {
  constructor(act) { this.act = act; }
  dispose() { const { act } = this; this.act = undefined; if (act) act(); }
}
class EventEmitter {
  constructor() {
    const all = (this.all = new Set());
    this.event = (take, self, list) => { const one = (e) => take.call(self, e), end = new Disposable(() => all.delete(one)); all.add(one); if (list) list.push(end); return end; };
  }
  fire(e) { for (const take of [...this.all]) take(e); }
  dispose() { this.all.clear(); }
}
class Position { constructor(line, character) { Object.assign(this, { line, character }); } }
class Range {
  constructor(a, b, c, d) {
    const [one, other] = typeof a === "number" ? [new Position(a, b), new Position(c, d)] : [a, b], isRight = one.line < other.line || (one.line === other.line && one.character <= other.character);
    [this.start, this.end] = isRight ? [one, other] : [other, one];
  }
  get isEmpty() { return this.start.line === this.end.line && this.start.character === this.end.character; }
}
class Selection extends Range {
  constructor(...given) { const [anchor, active] = given.length > 2 ? [new Position(...given.slice(0, 2)), new Position(...given.slice(2))] : given; super(anchor, active); Object.assign(this, { anchor, active }); }
}
class Uri {
  constructor({ scheme, path: at = "", query = "" }) { Object.assign(this, { scheme, path: at, query }); }
  get fsPath() { return this.path; }
  toString() { return `${this.scheme}://${this.path.split("/").map(encodeURIComponent).join("/")}${this.query && `?${encodeURIComponent(this.query)}`}`; }
  static file(at) { return new Uri({ scheme: "file", path: at }); }
  static from(parts) { return new Uri(parts); }
  static parse(text) { const [, scheme, at, query = ""] = /^([\w+.-]+):\/\/([^?]*)(?:\?(.*))?$/.exec(text); return new Uri({ scheme, path: decodeURIComponent(at), query: decodeURIComponent(query) }); }
  static joinPath(uri, ...names) { return new Uri({ ...uri, path: path.join(uri.path, ...names) }); }
}
class MarkdownString {
  constructor(value = "") { this.value = value; }
  appendText(text) { this.value += text; return this; }
  appendMarkdown(text) { this.value += text; return this; }
}
const kept = (...names) => class { constructor(...given) { names.forEach((name, k) => (this[name] = given[k])); } }; // a class that only keeps what it is given
const CONSTANTS = {
  ViewColumn: { Active: -1, Beside: -2, One: 1, Two: 2 }, ProgressLocation: { Window: 10, Notification: 15 }, TreeItemCollapsibleState: { None: 0, Collapsed: 1, Expanded: 2 }, ColorThemeKind: { Light: 1, Dark: 2, HighContrast: 3, HighContrastLight: 4 },
  TextEditorRevealType: { InCenter: 1 }, InlineCompletionTriggerKind: { Invoke: 0, Automatic: 1 }, CodeActionKind: { QuickFix: "quickfix" }, ConfigurationTarget: { Global: 1, Workspace: 2, WorkspaceFolder: 3 },
};
const CLASSES = {
  Disposable, EventEmitter, Position, Range, Selection, Uri, MarkdownString, ThemeColor: kept("id"), ThemeIcon: kept("id", "color"), TreeItem: kept("label", "collapsibleState"), TabInputText: kept("uri"), TabInputTextDiff: kept("original", "modified"),
  Hover: kept("contents"), CodeLens: kept("range", "command"), CodeAction: kept("title", "kind"), InlineCompletionItem: kept("insertText", "range"),
  CancellationTokenSource: class { constructor() { this.token = { isCancellationRequested: false, onCancellationRequested: () => new Disposable() }; } cancel() { this.token.isCancellationRequested = true; } },
  WorkspaceEdit: class { constructor() { this.edits = []; } replace(uri, range, text) { this.edits.push({ uri, range, text }); } },
};

const linesIn = (file) => fs.readFileSync(file, "utf8").split("\n");
class Document {
  constructor(uri, text, languageId, saved) { Object.assign(this, { uri, languageId, saved, isDirty: false, isClosed: false }); this.text = text; }
  set text(text) { this.all = text; this.starts = [0, ...[...text.matchAll(/\n/g)].map(({ index }) => index + 1)]; }
  get lineCount() { return this.starts.length; }
  lineAt(at) {
    const line = typeof at === "number" ? at : at.line;
    assert.ok(line >= 0 && line < this.lineCount, `there is no line ${line} in ${this.uri.path}`); // (VS Code throws, too)
    const text = this.all.slice(this.starts[line], this.starts[line + 1]).replace(/\r?\n$/, "");
    return { text, lineNumber: line, range: new Range(line, 0, line, text.length) };
  }
  offsetAt({ line, character }) { return this.starts[line] + character; }
  positionAt(offset) { const line = this.starts.findLastIndex((start) => start <= offset); return new Position(line, offset - this.starts[line]); }
  getText(range) { return range ? this.all.slice(this.offsetAt(range.start), this.offsetAt(range.end)) : this.all; }
  // (`isRefused`: the disk is full, for example)
  async save() { if (this.isRefused) return false; fs.writeFileSync(this.uri.fsPath, this.all); this.isDirty = false; this.saved(this); return true; }
}

// Lines as VS Code marks them for a plugin. `marks`: those that are marked as a whole, counted from 1. `named`: marked words, `[line, word]`
const marksOf = (textAt, isWhole, ranges) => (isWhole ? { marks: ranges.flatMap(({ start, end }) => Array.from({ length: end.line - start.line + 1 }, (_, k) => start.line + 1 + k)) } : { named: ranges.map(({ start, end }) => [start.line + 1, textAt(start.line).slice(start.character, end.character)]) });

class Editor {
  constructor(document, viewColumn) { const start = new Position(0, 0); Object.assign(this, { document, viewColumn, selection: new Selection(start, start), marks: [], named: [], visibleRanges: [new Range(0, 0, document.lineCount - 1, 0)], shown: [] }); }
  get selection() { return this.selections[0]; }
  set selection(one) { this.selections = [one]; }
  get marked() { return this.marks.map((line) => this.document.lineAt(line - 1).text); }
  revealRange({ start }) { this.shown.push(start.line + 1); } // (`shown`: where the text went)
  setDecorations({ isWholeLine }, ranges) { Object.assign(this, marksOf((line) => this.document.lineAt(line).text, isWholeLine, ranges)); }
}

// ------------------------------------------------------------------------ a page

// A page of a plugin. It says that it is there, as the real ones do, unless `isLost`: then it did not load. `says`: all that it was
// told
class Page {
  constructor(isLost) {
    const [from, gone] = [new EventEmitter(), new EventEmitter()], page = this;
    Object.assign(this, { says: [], from, gone, isLost, loads: 0 });
    this.webview = {
      options: {}, cspSource: "source", onDidReceiveMessage: from.event, asWebviewUri: (uri) => uri, postMessage: (m) => { page.says.push(structuredClone(m)); return Promise.resolve(true); },
      get html() { return page.html; }, set html(text) { page.html = text; page.loads++; if (!page.isLost) setTimeout(() => page.begin()); },
    };
  }
  begin() { this.tells("here"); this.tells("ready", this.first); }
  tells(type, more) { this.from.fire({ type, ...more }); }
  all(type) { return this.says.filter((m) => m.type === type); }
  last(type) { return this.all(type).at(-1); }
  // The next message of a type that it is told, or one that was not looked at yet. `is`: which one
  async gets(type, is = () => true) {
    this.seen ||= new Set();
    const next = () => this.says.find((m) => m.type === type && !this.seen.has(m) && is(m));
    await until(next, `the message "${type}" to the page`);
    const m = next();
    for (const one of this.says.slice(0, this.says.indexOf(m) + 1)) this.seen.add(one);
    return m;
  }
}

async function until(is, what, most = 10000) {
  for (const end = Date.now() + most; ; ) {
    const value = await is();
    if (value) return value;
    if (Date.now() > end) assert.fail(`it does not come: ${what}`);
    await new Promise((done) => setTimeout(done, 10));
  }
}

// ------------------------------------------------------------------------ the window

const plugins = path.join(__dirname, "../..");
const inPlugins = (file) => /^(circuit|agent)\/(?!test\/)/.test(path.relative(plugins, file));
let api; // what `require("vscode")` gives now
const { _load: load } = Module;
Module._load = (name, ...more) => (name === "vscode" ? api : load(name, ...more));

// `folder`: the one that is open. `settings`: those that are not as in package.json. `state`: what the plugins have kept from
// the last session. `appRoot`: where VS Code is
function windowOf(t, { folder, settings = {}, state = {}, appRoot = "/opt/none/resources/app" } = {}) {
  const own = fs.mkdtempSync(path.join(os.tmpdir(), "window-")), on = Object.fromEntries(["tabs", "editor", "cursor", "window", "saved", "opened", "changed", "settings", "trust"].map((name) => [name, new EventEmitter()]));
  const w = { own, large: new Set(), marked: {}, boxes: [], answers: [], done: [], contexts: {}, status: [], commands: new Map(), views: {}, pages: {}, providers: {}, exports: {}, defaults: {}, settings, isTrusted: true, clipboard: "", web: [], groups: [], documents: [], until };
  const contexts = [], editors = new Map(); // (an editor stays the same one for a document in a column)

  // ---- tabs and texts

  const groupAt = (column) => {
    const at = column > 0 ? column : (w.groups.find((group) => group.isActive) || {}).viewColumn || 1;
    while (w.groups.length < at) w.groups.push({ viewColumn: w.groups.length + 1, tabs: [], activeTab: undefined, isActive: !w.groups.length });
    return w.groups[at - 1];
  };
  const activate = (group) => { for (const one of w.groups) one.isActive = one === group; };
  function show(group, tab, isQuiet) {
    if (!group.tabs.includes(tab)) { group.tabs.push(tab); on.tabs.fire({ opened: [tab], closed: [], changed: [] }); }
    group.activeTab = tab;
    if (!isQuiet) activate(group);
  }
  const editorOf = (group) => {
    const { uri } = (group.activeTab && group.activeTab.input) || {}, document = uri && w.documents.find((one) => String(one.uri) === String(uri));
    if (!document) return undefined;
    const key = `${group.viewColumn} ${uri}`;
    if (!editors.has(key)) editors.set(key, new Editor(document, group.viewColumn));
    return editors.get(key);
  };
  const language = (file) => (/\.(sp|spi|spice|hsp|cir|ckt|cdl|net|netlist|spf|dspf)$/i.test(file) ? "spice" : "plaintext");
  const workspace = {
    get workspaceFolders() { return folder && [{ uri: Uri.file(folder), name: path.basename(folder) }]; }, get isTrusted() { return w.isTrusted; }, textDocuments: w.documents,
    getConfiguration: (section) => ({ get: (name) => w.settings[`${section}.${name}`] ?? w.defaults[`${section}.${name}`], update: async (name, value) => w.set({ [`${section}.${name}`]: value }) }),
    async openTextDocument(at) {
      const uri = typeof at === "string" ? Uri.file(at) : at, known = w.documents.find((one) => String(one.uri) === String(uri));
      if (known) return known;
      const text = uri.scheme === "file" ? fs.readFileSync(uri.fsPath, "utf8") : await w.providers[uri.scheme].provideTextDocumentContent(uri), document = new Document(uri, text, uri.scheme === "file" ? language(uri.fsPath) : "plaintext", (one) => on.saved.fire(one));
      w.documents.push(document);
      on.opened.fire(document);
      return document;
    },
    async applyEdit({ edits }) {
      if (w.isLocked) return false;
      for (const { uri, range, text } of edits) { const one = w.documents.find((document) => String(document.uri) === String(uri)), old = one.getText(); one.text = old.slice(0, one.offsetAt(range.start)) + text + old.slice(one.offsetAt(range.end)); one.isDirty = true; }
      return true;
    },
    fs: {
      stat: async ({ fsPath }) => { const { size, mtimeMs } = fs.statSync(fsPath); return { size: w.large.has(fsPath) ? 2 ** 26 : size, mtime: mtimeMs }; }, writeFile: async ({ fsPath }, bytes) => fs.writeFileSync(fsPath, bytes),
      copy: async (from, to, { overwrite }) => fs.cpSync(from.fsPath, to.fsPath, { recursive: true, errorOnExist: !overwrite, force: overwrite }),
    },
    async findFiles(glob, _, most) {
      const like = new RegExp(`^(?:${glob.replace(/^\{|\}$/g, "").split(",").map((one) => one.replace(/\*\*\/|\*|\./g, (part) => ({ "**/": "(?:.+/)?", "*": "[^/]*", ".": "\\." })[part])).join("|")})$`);
      return fs.readdirSync(folder, { recursive: true }).filter((name) => like.test(name)).slice(0, most).map((name) => Uri.file(path.join(folder, name)));
    },
    asRelativePath: (file) => (folder && !path.relative(folder, file).startsWith("..") ? path.relative(folder, file) : file),
    registerTextDocumentContentProvider(scheme, one) { w.providers[scheme] = one; return new Disposable(); },
    onDidSaveTextDocument: on.saved.event, onDidOpenTextDocument: on.opened.event, onDidChangeTextDocument: on.changed.event, onDidChangeConfiguration: on.settings.event, onDidGrantWorkspaceTrust: on.trust.event,
  };

  // A file that somebody else writes: VS Code takes its new text into an open document after some time. (Only if a test wants that)
  w.follow = (delay) => {
    const times = new Map(), timer = setInterval(() => {
      for (const document of w.documents.filter(({ uri }) => uri.scheme === "file" && fs.existsSync(uri.fsPath))) {
        const { mtimeMs } = fs.statSync(document.uri.fsPath), was = times.get(document);
        times.set(document, mtimeMs);
        if (was !== undefined && was !== mtimeMs) setTimeout(() => { if (document.isDirty) return; document.text = fs.readFileSync(document.uri.fsPath, "utf8"); on.changed.fire({ document, contentChanges: [{}] }); }, delay);
      }
    }, 10);
    t.after(() => clearInterval(timer));
  };

  // ---- the window

  // A box, a list or a dialog. The first of `answers` that fits is what the person does; without one it is closed
  const ask = (kind) => async (text, ...more) => {
    const isMore = (one) => one && typeof one === "object" && !Array.isArray(one), options = isMore(more[0]) ? more.shift() : isMore(text) ? text : {}, title = typeof text === "string" ? text : options.title || "", rows = Array.isArray(text) ? text : more;
    const box = { kind, text: title, detail: options.detail || options.prompt, rows }, k = w.answers.findIndex(([is]) => is.test(title));
    w.boxes.push(box);
    if (k < 0) return undefined;
    const [[, answer]] = w.answers.splice(k, 1);
    return typeof answer === "function" ? answer(box) : answer;
  };
  const progress = [{ report() {} }, { isCancellationRequested: false, onCancellationRequested: () => new Disposable() }];
  const window = {
    tabGroups: {
      get all() { return w.groups; }, get activeTabGroup() { return w.groups.find((group) => group.isActive) || groupAt(1); }, onDidChangeTabs: on.tabs.event,
      async close(what) {
        const closed = [what].flat();
        for (const tab of closed) { tab.group.tabs = tab.group.tabs.filter((one) => one !== tab); if (tab.group.activeTab === tab) tab.group.activeTab = tab.group.tabs.at(-1); if (tab.page) tab.page.gone.fire(); }
        if (w.groups.length > 1) w.groups = w.groups.filter(({ tabs }) => tabs.length).map((group, k) => Object.assign(group, { viewColumn: k + 1 })); // (a group without a tab closes)
        if (w.groups.length && !w.groups.some((group) => group.isActive)) activate(w.groups[0]);
        on.tabs.fire({ opened: [], closed, changed: [] });
        return true;
      },
    },
    get visibleTextEditors() { return w.groups.map(editorOf).filter(Boolean); }, get activeTextEditor() { const group = w.groups.find((one) => one.isActive); return group && editorOf(group); },
    state: { focused: true }, activeColorTheme: { kind: CONSTANTS.ColorThemeKind.Dark },
    async showTextDocument(what, options = {}) {
      const document = what instanceof Document ? what : await workspace.openTextDocument(what), group = groupAt(typeof options === "number" ? options : options.viewColumn), had = window.activeTextEditor;
      show(group, group.tabs.find(({ input }) => input instanceof CLASSES.TabInputText && String(input.uri) === String(document.uri)) || { input: new CLASSES.TabInputText(document.uri), group, get isDirty() { return document.isDirty; } }, options.preserveFocus);
      const editor = editorOf(group);
      if (options.selection) editor.selection = new Selection(options.selection.start, options.selection.end);
      if (window.activeTextEditor !== had) on.editor.fire(window.activeTextEditor);
      return editor;
    },
    createWebviewPanel(type, title, { viewColumn, preserveFocus }) {
      const page = (w.pages[type] = new Page(w.isLost)), seen = new EventEmitter(), group = groupAt(viewColumn), tab = { input: { viewType: type }, group, page, isDirty: false };
      const panel = {
        title, webview: page.webview, onDidDispose: page.gone.event, onDidChangeViewState: seen.event, get viewColumn() { return tab.group.viewColumn; }, get visible() { return tab.group.activeTab === tab; }, get active() { return panel.visible && Boolean(tab.group.isActive); },
        reveal(_, isQuiet) { show(tab.group, tab, isQuiet); page.reveals = (page.reveals || 0) + 1; seen.fire({}); }, dispose: () => void window.tabGroups.close(tab),
      };
      page.panel = panel;
      show(group, tab, preserveFocus);
      return panel;
    },
    registerWebviewPanelSerializer(type, one) { w.providers[type] = one; return new Disposable(); },
    registerWebviewViewProvider(id, one) { w.providers[id] = one; return new Disposable(); }, registerUriHandler(one) { w.providers.uri = one; return new Disposable(); },
    createTreeView(id, { treeDataProvider }) {
      const seen = new EventEmitter(), view = (w.views[id] = { rows: treeDataProvider, visible: false, shown: undefined, onDidChangeVisibility: seen.event, async reveal(row) { view.shown = row; }, dispose() {}, show(is = true) { if (view.visible === is) return; view.visible = is; seen.fire({ visible: is }); } });
      return view;
    },
    createTextEditorDecorationType: (look) => Object.assign(new Disposable(), look), withProgress: (_, act) => act(...progress), setStatusBarMessage(text) { w.status.push(text); return new Disposable(); },
    ...Object.fromEntries(["showInformationMessage", "showWarningMessage", "showErrorMessage", "showOpenDialog", "showSaveDialog", "showQuickPick", "showInputBox"].map((name) => [name, ask(name)])),
    onDidChangeWindowState: on.window.event, onDidChangeTextEditorSelection: on.cursor.event, onDidChangeActiveTextEditor: on.editor.event,
  };

  // ---- commands of VS Code itself

  const BUILT_IN = {
    setContext: (name, value) => (w.contexts[name] = value),
    "vscode.setEditorLayout": ({ groups }) => void groupAt(groups.length), "vscode.getEditorLayout": () => ({ orientation: 1, groups: w.groups.map(() => ({ size: 1 / w.groups.length })) }),
    // (`w.large`: files above 50 MB. VS Code shows them, but no plugin gets their text)
    "vscode.open"(uri, options) { if (!w.large.has(uri.fsPath)) return window.showTextDocument(uri, options); const group = groupAt(options.viewColumn); show(group, { input: new CLASSES.TabInputText(uri), group, isDirty: false }, options.preserveFocus); },
    async "vscode.diff"(original, modified, _, options) { const group = groupAt(options.viewColumn); await workspace.openTextDocument(modified); show(group, { input: new CLASSES.TabInputTextDiff(original, modified), group, isDirty: false }, options.preserveFocus); },
    "workbench.view.extension.circuit": () => { for (const view of Object.values(w.views)) view.show(); },
    "workbench.action.revertAndCloseActiveEditor": () => { const group = w.groups.find((one) => one.isActive); return group && group.activeTab && window.tabGroups.close(group.activeTab); },
    // (these are of this program: for a text above 50 MB, see largeText.ts in cut/cut.patch)
    "_workbench.getCursors": () => w.cursors || [],
    "_workbench.getLines"(file, lines, goesOn) {
      const all = linesIn(file), isMore = new RegExp(goesOn), endOf = (k) => { while (k + 1 < all.length && isMore.test(`${all[k]}\n${all[k + 1]}`)) k++; return k; };
      return lines.map((line) => all.slice(line - 1, endOf(line - 1) + 1));
    },
    "_workbench.mark"(file, all) { for (const [look, ranges] of all) Object.assign((w.marked[path.basename(file)] ||= {}), marksOf((line) => linesIn(file)[line], look.isWholeLine, ranges.map((range) => new Range(...range)))); },
    "agent.page.focus": () => w.showView("agent.page"),
  };
  // A page in the panel below, which begins when it is seen first
  w.showView = (id, first) => {
    if (w.pages[id]) return void (w.pages[id].shows = (w.pages[id].shows || 0) + 1);
    const page = (w.pages[id] = Object.assign(new Page(w.isLost), { first })), view = { webview: page.webview, visible: true, badge: undefined, show: () => (page.shows = (page.shows || 0) + 1), onDidDispose: page.gone.event };
    page.view = view;
    w.providers[id].resolveWebviewView(view);
  };
  const commands = {
    registerCommand(name, act) { assert.ok(!w.commands.has(name), `the command ${name} is there already`); w.commands.set(name, act); return new Disposable(() => w.commands.delete(name)); },
    async executeCommand(name, ...given) {
      if (name !== "setContext") w.done.push(name);
      return (w.commands.get(name) || BUILT_IN[name] || (() => undefined))(...given);
    },
  };

  const provider = (name) => (_, one) => { w.providers[name] = one; return new Disposable(); };
  const vscode = {
    ...CONSTANTS, ...CLASSES, version: "1.89.1", workspace, window, commands,
    languages: { setTextDocumentLanguage: async (document, languageId) => Object.assign(document, { languageId }), registerCodeLensProvider: provider("lens"), registerHoverProvider: provider("hover"), registerInlineCompletionItemProvider: provider("completion"), registerCodeActionsProvider: provider("actions") },
    env: { appName: "Circuit Workbench", appRoot, uriScheme: "circuit-workbench", asExternalUri: async (uri) => new Uri({ ...uri, query: "windowId=1" }), clipboard: { writeText: async (text) => void (w.clipboard = text), readText: async () => w.clipboard }, openExternal: async (uri) => w.web.push(String(uri)) },
    extensions: { getExtension: (id) => ({ exports: w.exports[id], extensionUri: Uri.file(path.join(plugins, id.split(".")[1].replace(/^circuit-/, ""))) }) },
  };

  // ---- a plugin

  const memento = (values = {}) => ({ values, get: (name, other) => (name in values ? values[name] : other), async update(name, value) { if (value === undefined) delete values[name]; else values[name] = JSON.parse(JSON.stringify(value)); } });
  // `name`: circuit or agent. `programs`: where the ones in bin/ are; `settle`: what to do with its modules before it starts
  w.start = async (name, { programs = {}, secrets = {} } = {}) => {
    const at = path.join(plugins, name), packageJSON = JSON.parse(fs.readFileSync(path.join(at, "package.json"), "utf8")), subscriptions = [], id = `${packageJSON.publisher}.${packageJSON.name}`;
    for (const [key, { default: value }] of Object.entries(packageJSON.contributes.configuration.properties)) w.defaults[key] = value;
    const context = {
      subscriptions, extension: { packageJSON }, extensionUri: Uri.file(at), globalStorageUri: Uri.file(path.join(own, name)), globalState: memento(state[name]), workspaceState: memento(), asAbsolutePath: (file) => programs[path.basename(file)] || path.join(at, file),
      secrets: { get: async (key) => secrets[key], store: async (key, value) => void (secrets[key] = value), delete: async (key) => void delete secrets[key] },
    };
    contexts.push(context);
    api = vscode;
    w.exports[id] = await require(path.join(at, "extension.js")).activate(context);
    return Object.assign(w, { [name]: w.exports[id], [`${name}Context`]: context })[name];
  };
  // Where the person is in a text above 50 MB, as this program tells it: at the end of line `line`, if the lines from `from` to it are selected
  w.cursorIn = (file, line, { from = line, ...more } = {}) => { const text = linesIn(file)[line - 1], column = from < line ? text.length + 1 : 1; return { file, isDirty: false, line, column, text, first: line, last: line + 20, selections: [[from, 1, line, column]], ...more }; };
  // The person selects lines in a text that is seen, each one `[first, last]`, counted from 1
  w.select = (editor, ...all) => {
    editor.selections = all.map(([first, last]) => new Selection(first - 1, 0, last - 1, editor.document.lineAt(last - 1).text.length));
    on.cursor.fire({ textEditor: editor });
  };
  // The person puts the cursor somewhere in a text that is seen: a line counted from 1, a text in it
  w.put = (editor, line, text = "") => {
    const character = Math.max(0, editor.document.lineAt(line - 1).text.indexOf(text)), at = new Position(line - 1, character);
    editor.selection = new Selection(at, at);
    on.cursor.fire({ textEditor: editor });
  };
  w.set = (more) => { // (`undefined` takes a setting away)
    for (const [name, value] of Object.entries(more)) if (value === undefined) delete w.settings[name]; else w.settings[name] = value;
    on.settings.fire({ affectsConfiguration: (name) => Object.keys(more).some((key) => key === name || key.startsWith(`${name}.`)) });
  };
  w.trust = () => { w.isTrusted = true; on.trust.fire(); }; // the person trusts the folder from now on
  w.focus = (focused) => { window.state = { focused }; on.window.fire({ focused }); };
  w.run = (name, ...given) => commands.executeCommand(name, ...given);
  Object.assign(w, { vscode, window, workspace, show: (file, options) => window.showTextDocument(typeof file === "string" ? Uri.file(file) : file, options) });
  w.close = () => {
    for (const { subscriptions } of contexts.splice(0).reverse()) {
      for (const one of subscriptions.splice(0).reverse()) one.dispose();
      subscriptions.push = (one) => one.dispose(); // (what is only there now, a socket for example, would keep a test that has failed from its end)
    }
    fs.rmSync(own, { recursive: true, force: true });
  };
  // (the modules of the plugins keep the API that they have found: the next window has another one)
  for (const file of Object.keys(require.cache)) if (inPlugins(file)) delete require.cache[file];
  api = vscode;
  t.after(w.close);
  return w;
}

module.exports = { windowOf, until, Uri, Document };
