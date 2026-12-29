// The text of the netlist, in the editors of the window: below the drawing when the page asks for it, or where the person has it.
const vscode = require("vscode");
const fs = require("fs");
const { inform } = require("./boxes");
const { isCalledNetlist } = require("./files");
const { cellAt } = require("./text");

// VS Code knows a netlist by the ending of its name. This one can have another, or none
const asNetlist = async (document) => {
  if (document.languageId !== "plaintext") return document;
  return vscode.languages.setTextDocumentLanguage(document, "spice").then((d) => d, () => document);
};

function editorsOf({ context, now, view }) {
  const LOOK = { isWholeLine: true, backgroundColor: new vscode.ThemeColor("editor.findMatchHighlightBackground"), overviewRulerColor: new vscode.ThemeColor("charts.yellow") }; // of the line that is shown
  const mark = vscode.window.createTextEditorDecorationType(LOOK);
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
  // Shows a line of a file. The answer is its document
  async function showText({ file, line }) {
    const uri = vscode.Uri.file(file), n = line || 1;
    const shown = !view.isOpen && vscode.window.visibleTextEditors.find((editor) => editor.document.uri.fsPath === uri.fsPath);
    showing++;
    probing++;
    try {
      const at = { viewColumn: (shown && shown.viewColumn) || (await columnOfText()), preserveFocus: true, preview: false };
      if ((await vscode.workspace.fs.stat(uri)).size > 50 * 2 ** 20) { // VS Code shows such a file, but hands it to no plugin
        const start = new vscode.Position(n - 1, 0);
        await vscode.commands.executeCommand("vscode.open", uri, { ...at, selection: new vscode.Range(start, start) });
        await asNetlist({ uri, languageId: "plaintext" }); // (it is done, although there is no document to answer with)
        await markLarge(uri.fsPath, [n]);
        const { editor } = await largeIn(vscode.window.tabGroups.all, (one) => one === uri.fsPath);
        return editor && editor.document;
      }
      const document = await asNetlist(await vscode.workspace.openTextDocument(uri)), editor = await vscode.window.showTextDocument(document, at);
      const { range } = document.lineAt(Math.min(n, document.lineCount) - 1); // (it can have edits that are not saved)
      editor.selection = new vscode.Selection(range.start, range.start);
      editor.setDecorations(mark, [range]);
      editor.revealRange(range, vscode.TextEditorRevealType.InCenter);
      return document;
    } finally {
      showing--;
      setTimeout(() => probing--, 150); // (VS Code tells of the cursor a moment later)
    }
  }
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
  // The text of what is drawn: the line of an element of the open level, of the level itself, or any line. What somebody proposes is not
  // in the file yet: so they show it
  async function textOfShown({ name, line, file }) {
    const { draft, shown: { level: on } } = now, one = name && (on.elements.find((e) => e.name === name) || (await (draft || now.engine).ask("element", on.path, name)).element), at = { file: file || (one && one.file) || on.file, line: line || (one ? one.line : on.line) || 1 };
    return draft && draft.changed.includes(at.file) ? draft.by.showText(at.file, at.line) : showText(at);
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
    if (view.look.isText && !showing && view.isOpen && closed.some(isText)) view.setLook({ isText: false });
  }

  const textOf = (uri) => {
    const all = vscode.window.visibleTextEditors.filter(({ document }) => (uri ? String(document.uri) === String(uri) : document.languageId === "spice" || now.files.has(document.uri.fsPath)));
    return all.find((editor) => editor === vscode.window.activeTextEditor) || all[0];
  };
  // VS Code hands a text above 50 MB to no plugin. That of this program has commands for it (cut/cut.patch, largeText.ts): one says
  // where the cursors are, one marks lines, and it calls ours when a cursor is moved. So this is like an editor of VS Code, as far as
  // this plugin needs one. It has only one line, that of the cursor: the engine has read the others (places.js)
  const largeEditor = ({ file, isDirty, line, column, text, first, last }, viewColumn) => ({
    document: { uri: vscode.Uri.file(file), languageId: "spice", isDirty, isLarge: true, lineAt: (k) => ({ text: k === line - 1 ? text : "" }) }, viewColumn,
    selection: { active: { line: line - 1, character: column - 1 }, isEmpty: true }, visibleRanges: first ? [{ start: { line: first - 1 }, end: { line: last - 1 } }] : [],
  });
  const markLarge = (file, lines) => vscode.commands.executeCommand("_workbench.markLines", file, LOOK, lines).then(undefined, () => {}); // (an unmodified VS Code does not have it)
  async function largeIn(groups, isIt) {
    const fileOf = ({ activeTab: tab }) => (tab && tab.input instanceof vscode.TabInputText ? tab.input.uri.fsPath : ""), group = groups.find((one) => fileOf(one) && isIt(fileOf(one)));
    if (!group) return {};
    const cursors = await vscode.commands.executeCommand("_workbench.getCursors").then((all) => all, () => []), at = cursors.find((one) => one.file === fileOf(group));
    return at ? { editor: largeEditor(at, group.viewColumn) } : { isUnknown: true };
  }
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

  context.subscriptions.push(mark, vscode.window.tabGroups.onDidChangeTabs(tabsChanged), vscode.workspace.onDidOpenTextDocument((document) => now.files.has(document.uri.fsPath) && asNetlist(document)));
  return {
    get isProbing() { return probing > 0; }, column: columnOfText, show: showText, settle, showShown: textOfShown, hide: hideText, close, lineOf, find, active, large: largeEditor,
    unmark: (editor) => (editor.document.isLarge ? markLarge(editor.document.uri.fsPath, []) : editor.setDecorations(mark, [])),
  };
}

module.exports = { editorsOf, asNetlist };
