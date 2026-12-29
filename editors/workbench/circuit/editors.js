// The text of the netlist, in the editors of the window: below the drawing when the page asks for it, or where the person has it.
const vscode = require("vscode");
const fs = require("fs");
const { inform } = require("./boxes");
const { isCalledNetlist } = require("./files");
const Picked = require("./media/picked");
const { cellAt, rangeOf, netsAt, GOES_ON } = require("./text");

const LARGE = 50 * 2 ** 20; // bytes: VS Code shows a larger text, but hands it to no plugin
const LOOKS = [ // of what is marked: the lines of what is shown, and the names of nets
  { isWholeLine: true, backgroundColor: new vscode.ThemeColor("editor.findMatchHighlightBackground"), overviewRulerColor: new vscode.ThemeColor("charts.yellow") },
  { backgroundColor: new vscode.ThemeColor("editor.findMatchBackground"), overviewRulerColor: new vscode.ThemeColor("charts.blue") },
];
const USERS = 1000; // a net is marked at so many elements
const CHOSEN = 2000; // a person selects so many lines for what is on them. More are no choice

// VS Code knows a netlist by the ending of its name. This one can have another, or none
const asNetlist = async (document) => {
  if (document.languageId !== "plaintext") return document;
  return vscode.languages.setTextDocumentLanguage(document, "spice").then((d) => d, () => document);
};

function editorsOf({ context, now, view }) {
  const marks = LOOKS.map((look) => vscode.window.createTextEditorDecorationType(look));
  let turn = 0; // what was asked for last counts: something else can take longer
  let probing = 0; // texts in which the page is moving the cursor
  let showing = 0; // texts that this program is opening or closing
  const isText = (tab) => tab.input instanceof vscode.TabInputText && now.files.has(tab.input.uri.fsPath);

  // The column for a text. A drawing is wide, and so are the lines of a netlist: the text is below the drawing. If there are
  // two groups of editors already, they stay where the user has put them. Without a drawing the text has all the room.
  async function columnOfText() {
    if (!view.isOpen) return vscode.ViewColumn.Active;
    if (vscode.window.tabGroups.all.length < 2) await vscode.commands.executeCommand("vscode.setEditorLayout", { orientation: 1, groups: [{ size: 1 - (view.look.below || 0.32) }, { size: view.look.below || 0.32 }] });
    return vscode.ViewColumn.Two;
  }
  // Shows a line of a file, and marks it; or marks all of `lines`, and the `nets` in those of `users`: a statement begins at each of
  // them, and a user is `[line, how many nets it names]`. If one of the lines `enough` is seen already, the text stays where it is. The
  // answer is its document
  async function showText({ file, line = 1, lines = [line], users = [], nets = [], enough = [] }) {
    const own = ++turn, uri = vscode.Uri.file(file), shown = await editorOf(uri), isSeen = shown && enough.some((n) => shown.visibleRanges.some(({ start, end }) => n > start.line && n <= end.line + 1));
    showing++;
    probing++;
    try {
      const at = { viewColumn: (!view.isOpen && shown && shown.viewColumn) || (await columnOfText()), preserveFocus: true, preview: false }, isLarge = (await vscode.workspace.fs.stat(uri)).size > LARGE;
      const { document, read, mark } = await (isLarge ? openLarge : openSmall)(uri, at, isSeen ? undefined : line), [all, names] = [await read([...lines, ...users.map(([n]) => n)]), new Set(nets.map((net) => net.toLowerCase()))];
      const found = all.map(([text, k, above], n) => (n < lines.length ? [rangeOf(text, k)] : netsAt(text, k, names, users[n - lines.length][1])).map(([from, column, to, last]) => [from + above, column, to + above, last]));
      if (own === turn) await mark([found.slice(0, lines.length).flat(), found.slice(lines.length).flat()]);
      return document;
    } finally {
      showing--;
      setTimeout(() => probing--, 150); // (VS Code tells of the cursor a moment later)
    }
  }
  // Opens a text, and goes to a `line` if there is one. `read`: the statements that begin at these lines, each as `[text, k, above]`: line
  // `k` of a text that begins `above` lines further down in the file. `mark`: marks these ranges, for each of LOOKS
  async function openSmall(uri, at, line) {
    const document = await asNetlist(await vscode.workspace.openTextDocument(uri)), editor = await vscode.window.showTextDocument(document, at), within = (n) => Math.min(n, document.lineCount) - 1; // (it can have edits that are not saved)
    if (line) {
      const { range } = document.lineAt(within(line));
      editor.selection = new vscode.Selection(range.start, range.start);
      editor.revealRange(range, vscode.TextEditorRevealType.InCenter);
    }
    return { document, read: (lines) => lines.map((n) => [document, within(n), 0]), mark: (all) => markIn(editor, all) };
  }
  async function openLarge(uri, at, line) {
    const start = line && new vscode.Position(line - 1, 0);
    await vscode.commands.executeCommand("vscode.open", uri, start ? { ...at, selection: new vscode.Range(start, start) } : at);
    await asNetlist({ uri, languageId: "plaintext" }); // (it is done, although there is no document to answer with)
    const editor = (await editorOf(uri)) || { document: { uri, isLarge: true } };
    const read = async (lines) => ((await ofLarge("getLines", uri.fsPath, lines, GOES_ON)) || []).map((texts, k) => [{ lineCount: texts.length, lineAt: (n) => ({ text: texts[n] }) }, 0, lines[k] - 1]);
    return { document: editor.document, read, mark: (all) => markIn(editor, all) };
  }
  const markIn = (editor, all) => (editor.document.isLarge ? ofLarge("mark", editor.document.uri.fsPath, LOOKS.map((look, k) => [look, all[k]])) : marks.forEach((mark, k) => editor.setDecorations(mark, all[k].map((range) => new vscode.Range(...range)))));
  // Somebody else has written this file. VS Code has its new text in the editor a moment later than the engine has read it, and a line
  // that is marked before that goes along with the old one. So this waits for it
  async function settle(file) {
    const document = vscode.workspace.textDocuments.find(({ uri }) => uri.scheme === "file" && uri.fsPath === file), text = document && (await fs.promises.readFile(file, "utf8").catch(() => undefined));
    const isDone = () => text === undefined || document.isDirty || document.getText() === text;
    if (isDone()) return;
    await new Promise((done) => {
      const on = vscode.workspace.onDidChangeTextDocument((e) => e.document === document && isDone() && end()), timer = setTimeout(end, 3000); // (in another encoding it is never the same)
      function end() { on.dispose(); clearTimeout(timer); done(); }
    });
  }
  // The text of what is drawn: any line; or `what` is in the open level, the first element of it in front, and its nets wherever they are;
  // or the level itself
  async function textOfShown({ what, line, file }) {
    const own = ++turn, { level: on } = now.shown, found = line ? {} : await linesOfShown(on, Picked.partsOf(what), Picked.netsOf(what));
    if (own === turn) await showOrTell({ file: file || on.file, line: line || on.line, ...found });
  }
  // (what somebody proposes is not in the file yet: so they show it)
  const showOrTell = (at) => (now.draft && now.draft.changed.includes(at.file) ? now.draft.by.showText(at.file, at.line || 1) : showText(at));
  // Where elements and nets of a level are in the netlist, as `showText` takes it. Nothing: they are not there
  async function linesOfShown(on, names, nets) {
    const ask = (...question) => (now.draft || now.engine).ask("around", on.path, ...question), elementsOf = async (all) => (all.length ? (await ask(0, ...all)).elements || [] : []);
    const [parts, { nets: found = [] }] = await Promise.all([elementsOf(names), nets.length ? ask(USERS, "", ...nets) : {}]), isPin = on.line && on.ports.some(([pin]) => found.some(({ net }) => net === pin));
    const users = [...(isPin ? [on] : []), ...(await elementsOf([...new Set(found.flatMap((one) => one.names))]))].sort((a, b) => a.line - b.line), first = parts.find((e) => e.name === names[0]) || parts[0] || users[0];
    if (!first) return {};
    const file = first.file || on.file, here = (all) => all.filter((e) => (e.file || on.file) === file), lines = here(parts).map((e) => e.line), named = here(users).map((e) => [e.line, /^[eg]$/.test(e.kind) ? undefined : (e.pins || e.ports).length]); // (E and G lines can have other words between their nets)
    return { file, line: first.line, lines, users: named, nets: found.map(({ net }) => net), enough: !parts.length ? named.map(([n]) => n) : names.length + nets.length > 1 ? [first.line] : [] };
  }
  async function hideText() { // (a text with edits that are not saved stays)
    if (now.draft) now.draft.by.hideText();
    const below = vscode.window.tabGroups.all.filter((group) => group.viewColumn !== view.column), tabs = below.flatMap((group) => group.tabs).filter((tab) => isText(tab) && !tab.isDirty);
    if (!tabs.length) return;
    const { orientation, groups } = await vscode.commands.executeCommand("vscode.getEditorLayout"), [above, text] = groups.map((g) => g.size);
    if (orientation === 1 && groups.length === 2 && text > 0) view.keepLook({ below: Math.min(0.85, Math.max(0.1, text / (above + text))) }); // (the next time it is as high)
    await close(tabs);
  }
  async function close(tabs) {
    showing++;
    await vscode.window.tabGroups.close(tabs, true).then(undefined, () => {});
    showing--;
  }
  function tabsChanged({ closed }) { // the user closed the text: then it stays closed
    if (view.look.isText && !showing && view.isOpen && closed.some(isText)) view.setLook({ isText: false, isTextClosed: true });
  }

  const textOf = (uri) => {
    const all = vscode.window.visibleTextEditors.filter(({ document }) => (uri ? String(document.uri) === String(uri) : document.languageId === "spice" || now.files.has(document.uri.fsPath)));
    return all.find((editor) => editor === vscode.window.activeTextEditor) || all[0];
  };
  // VS Code hands a text above 50 MB to no plugin. That of this program has commands for it (cut/cut.patch, largeText.ts): they say
  // where the cursors are and what stands in a line, and mark what we want; and it calls ours when a cursor is moved. So this is like
  // an editor of VS Code, as far as this plugin needs one. Its document has only the line of the cursor: the engine has read the others
  // (places.js)
  const largeEditor = ({ file, isDirty, line, column, text, first, last, selections }, viewColumn) => {
    const position = (n, at) => ({ line: n - 1, character: at - 1 }), all = selections.map(([from, at, to, end]) => ({ start: position(from, at), end: position(to, end), active: position(line, column), isEmpty: from === to && at === end }));
    const document = { uri: vscode.Uri.file(file), languageId: "spice", isDirty, isLarge: true, lineAt: (k) => ({ text: k === line - 1 ? text : "" }) };
    return { document, viewColumn, selection: all[0], selections: all, visibleRanges: first ? [{ start: position(first, 1), end: position(last, 1) }] : [] };
  };
  const ofLarge = (command, ...given) => vscode.commands.executeCommand(`_workbench.${command}`, ...given).then((answer) => answer, () => undefined); // (an unmodified VS Code does not have them)
  async function largeIn(groups, isIt) {
    const fileOf = ({ activeTab: tab }) => (tab && tab.input instanceof vscode.TabInputText ? tab.input.uri.fsPath : ""), group = groups.find((one) => fileOf(one) && isIt(fileOf(one)));
    if (!group) return {};
    const at = ((await ofLarge("getCursors")) || []).find((one) => one.file === fileOf(group));
    return at ? { editor: largeEditor(at, group.viewColumn) } : { isUnknown: true };
  }
  // The one that shows this file
  const editorOf = async (uri) => textOf(uri) || (await largeIn(vscode.window.tabGroups.all, (file) => file === uri.fsPath)).editor;
  // The one with the text `uri`, or without that the one where the person is
  async function find(uri) {
    const small = textOf(uri), { activeTabGroup, all } = vscode.window.tabGroups;
    if (small) return small;
    const { editor, isUnknown } = await largeIn([activeTabGroup, ...all], (file) => (uri ? file === uri.fsPath : isCalledNetlist(file) || now.files.has(file)));
    if (isUnknown) inform("This text is larger than 50 MB, and VS Code tells no plugin where the cursor is in it. Find the cell by its name in the schematic (Ctrl+F).");
    return editor;
  }
  // The one with the keyboard, if a text of the netlist has it
  const active = async () => vscode.window.activeTextEditor || (await largeIn([vscode.window.tabGroups.activeTabGroup], (file) => now.files.has(file))).editor;

  // The line that the user looks at: that of the cursor, or if it is out of the window, one in the middle of it
  function lineOf(editor) {
    const cursor = editor.selection.active.line, seen = editor.visibleRanges, [first, last] = seen.length ? [seen[0].start.line, seen[seen.length - 1].end.line] : [cursor, cursor];
    if (cursor >= first && cursor <= last) return cursor;
    if (!editor.document.isLarge) for (let k = (first + last) >> 1; k <= last; k++) if (cellAt(editor.document, k)) return k;
    return (first + last) >> 1;
  }
  // The lines that the person has selected, that of the cursor first. One that is only touched at its beginning is none of them
  function linesOf({ selection: { active }, selections }) {
    const all = new Set();
    for (const { start, end } of selections) for (let k = start.line; k <= end.line - (end.line > start.line && !end.character) && all.size <= CHOSEN; k++) all.add(k);
    return all.size > CHOSEN ? [active.line] : [...new Set([active.line, ...all])].filter((k) => all.has(k));
  }

  context.subscriptions.push(...marks, vscode.window.tabGroups.onDidChangeTabs(tabsChanged), vscode.workspace.onDidOpenTextDocument((document) => now.files.has(document.uri.fsPath) && asNetlist(document)));
  return {
    get isProbing() { return probing > 0; }, column: columnOfText, show: showText, settle, showShown: textOfShown, hide: hideText, close, lineOf, linesOf, find, active, large: largeEditor,
    unmark: (editor) => markIn(editor, LOOKS.map(() => [])),
  };
}

module.exports = { editorsOf, asNetlist };
