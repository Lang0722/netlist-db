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
  const mark = vscode.window.createTextEditorDecorationType({ isWholeLine: true, backgroundColor: new vscode.ThemeColor("editor.findMatchHighlightBackground"), overviewRulerColor: new vscode.ThemeColor("charts.yellow") });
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
  // Shows the line of an element of the open level, or any line
  async function showText({ name, line, file }) {
    const element = now.level && now.level.elements.find((e) => e.name === name);
    const uri = vscode.Uri.file(file || (element && element.file) || now.level.file), n = line || (element ? element.line : now.level.line) || 1;
    const shown = !view.isOpen && vscode.window.visibleTextEditors.find((editor) => editor.document.uri.fsPath === uri.fsPath);
    showing++;
    probing++;
    try {
      const at = { viewColumn: (shown && shown.viewColumn) || (await columnOfText()), preserveFocus: true, preview: false };
      if ((await vscode.workspace.fs.stat(uri)).size > 50 * 2 ** 20) { // VS Code shows such a file, but hands it to no plugin
        const start = new vscode.Position(n - 1, 0);
        return await vscode.commands.executeCommand("vscode.open", uri, { ...at, selection: new vscode.Range(start, start) });
      }
      const document = await asNetlist(await vscode.workspace.openTextDocument(uri)), editor = await vscode.window.showTextDocument(document, at);
      const { range } = document.lineAt(Math.min(n, document.lineCount) - 1); // (it can have edits that are not saved)
      editor.selection = new vscode.Selection(range.start, range.start);
      editor.setDecorations(mark, [range]);
      editor.revealRange(range, vscode.TextEditorRevealType.InCenter);
    } finally {
      showing--;
      setTimeout(() => probing--, 150); // (VS Code tells of the cursor a moment later)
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
  // VS Code hands a text above 50 MB to no plugin. The one of this program tells where its cursor is (cut/cut.patch), and the
  // file has the lines: so this is like an editor of VS Code, as far as commands.js needs one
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

  context.subscriptions.push(mark, vscode.window.tabGroups.onDidChangeTabs(tabsChanged), vscode.workspace.onDidOpenTextDocument((document) => now.files.has(document.uri.fsPath) && asNetlist(document)));
  return {
    get isProbing() { return probing > 0; }, column: columnOfText, show: showText, showShown: textOfShown, hide: hideText, close, lineOf, unmark: (editor) => editor.setDecorations(mark, []),
    // The one with the text `uri`, or without that the one where the person is
    find: async (uri) => textOf(uri) || largeText(uri),
  };
}

module.exports = { editorsOf, asNetlist };
