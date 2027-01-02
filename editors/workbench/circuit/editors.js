// The text of the netlist, in the editors of the window: below the drawing or beside it when the
// page asks for it, or where the person has it.
const vscode = require("vscode");
const fs = require("fs");
const { inform } = require("./boxes");
const { isCalledNetlist, isNetlist } = require("./files");
const Picked = require("./media/picked");
const { cellAt, rangeOf, netsAt } = require("./text");

const LOOKS = [
  // of what is marked: the lines of what is shown, and the names of nets
  {
    isWholeLine: true,
    backgroundColor: new vscode.ThemeColor("editor.findMatchHighlightBackground"),
    overviewRulerColor: new vscode.ThemeColor("charts.yellow"),
  },
  {
    backgroundColor: new vscode.ThemeColor("editor.findMatchBackground"),
    overviewRulerColor: new vscode.ThemeColor("charts.blue"),
  },
];
const USERS = 1000; // a net is marked at so many elements
const CHOSEN = 2000; // a person selects so many lines for what is on them. More are no choice

// VS Code knows a netlist by the ending of its name. This one can have another, or none
const asNetlist = async (document) => {
  if (document.languageId !== "plaintext") return document;
  return vscode.languages.setTextDocumentLanguage(document, "spice").then(
    (d) => d,
    () => document,
  );
};

// The layout of the editors, `{ orientation, groups }` as VS Code tells it, with the text on
// another side of the drawing: `orientation` 0 beside it, 1 below it, and `part` of the room of
// both. They are the groups `drawing` and `text`, counted from 0. All others stay, as VS Code keeps
// the order of the groups. So these two have to follow each other: undefined if they do not
function turned({ orientation: outer, groups }, { drawing, text, orientation, part }) {
  if (Math.abs(drawing - text) !== 1) return undefined;
  let count = 0;
  const isSame = (way) => way === orientation;
  const walk = (list, way) => {
    // (what is within a group of a list stands the other way)
    const all = list.map((one) =>
      one.groups
        ? { size: one.size, groups: walk(one.groups, 1 - way) }
        : { size: one.size, number: count++ },
    );
    const isBoth =
      all.some(({ number }) => number === drawing) && all.some(({ number }) => number === text);
    return all.flatMap((one) => {
      if (one.number === text) return [];
      if (one.number === drawing) {
        const size = one.size + (isBoth ? all.find(({ number }) => number === text).size : 0);
        const both = [{ size: size * (1 - part) }, { size: size * part }];
        if (text < drawing) both.reverse();
        return isSame(way)
          ? both
          : [
              {
                size,
                groups: both.map((half, k) => ({
                  size: [1 - part, part][text < drawing ? 1 - k : k],
                })),
              },
            ];
      }
      if (!one.groups) return [{ size: one.size }];
      if (one.groups.length !== 1) return one.groups.length ? [one] : [];
      const [{ size, groups: inner }] = one.groups;
      // (nothing divides this one any more)
      const sum = inner && inner.reduce((n, each) => n + each.size, 0);
      return inner
        ? inner.map((each) => ({ ...each, size: (one.size * each.size) / sum }))
        : [{ size: one.size ?? size }];
    });
  };
  const all = walk(groups, outer);
  if (count <= Math.max(drawing, text)) return undefined;
  return all.length === 1 && all[0].groups
    ? { orientation: 1 - outer, groups: all[0].groups }
    : { orientation: outer, groups: all };
}

function editorsOf({ context, now, view, cursor }) {
  const marks = LOOKS.map((look) => vscode.window.createTextEditorDecorationType(look));
  let turn = 0; // what was asked for last counts: something else can take longer
  let showing = 0; // texts that this program is opening or closing
  const isText = (tab) =>
    tab.input instanceof vscode.TabInputText && now.files.has(tab.input.uri.fsPath);

  // The text is below the drawing, or beside it, as the person likes it. How much of the height or
  // of the width it has is kept for each of the two
  const wayOf = (isBeside) =>
    isBeside
      ? { orientation: 0, key: "beside", usual: 0.43 }
      : { orientation: 1, key: "below", usual: 0.42 };
  const keptPart = (isBeside) => {
    const { key, usual } = wayOf(isBeside);
    return (view.look.parts || {})[key] || usual;
  };
  let lastPart; // the one that the text got here, or that the person gave it after that
  const place = (isBeside, least = 0) => {
    lastPart = Math.max(least, keptPart(isBeside));
    return vscode.commands.executeCommand("vscode.setEditorLayout", {
      orientation: wayOf(isBeside).orientation,
      groups: [{ size: 1 - lastPart }, { size: lastPart }],
    });
  };
  // The part that the text has now; undefined: there is none, or the user has put it elsewhere
  async function partOfText(isBeside = Boolean(view.look.isBeside)) {
    const { orientation, groups } = await vscode.commands.executeCommand("vscode.getEditorLayout");
    const [drawing, text] = groups.map(({ size }) => size);
    return orientation === wayOf(isBeside).orientation && groups.length === 2 && text > 0
      ? text / (drawing + text)
      : undefined;
  }
  const keepPart = (isBeside, part) =>
    view.keepLook({
      parts: { ...view.look.parts, [wayOf(isBeside).key]: Math.min(0.85, Math.max(0.1, part)) },
    });
  const hasPicture = () =>
    vscode.window.tabGroups.all.some(
      (group) =>
        group.viewColumn !== view.column &&
        group.tabs.some(({ input }) => input instanceof vscode.TabInputCustom),
    ); // (it has its own size)
  // The drawing has another size. When the person closes the text by its tab it is gone at once: so
  // its part is kept as soon as they have changed it
  async function resized() {
    const { isBeside } = view.look;
    const hasText = () => !showing && view.isOpen && !hasPicture() && groupsOfText().length > 0;
    if (!hasText()) return;
    const part = await partOfText(Boolean(isBeside));
    if (
      part === undefined ||
      !hasText() ||
      (lastPart !== undefined && Math.abs(part - lastPart) < 0.01)
    ) {
      return;
    }
    lastPart = part;
    await keepPart(Boolean(isBeside), part);
  }
  const groupsOfText = () =>
    vscode.window.tabGroups.all.filter(
      (group) => group.viewColumn !== view.column && group.tabs.some(isText),
    );
  // The person wants it on the other side now
  async function turnText() {
    if (vscode.window.tabGroups.all.length > 2) return turnAmongOthers();
    const { isBeside } = view.look;
    const part = !hasPicture() && (await partOfText(!isBeside));
    if (part) await keepPart(!isBeside, part);
    if (vscode.window.tabGroups.all.length === 2) await ours(() => place(isBeside));
  }
  async function turnAmongOthers() {
    const { isBeside } = view.look;
    const [group] = groupsOfText();
    if (!group) return;
    const layout = turned(await vscode.commands.executeCommand("vscode.getEditorLayout"), {
      drawing: view.column - 1,
      text: group.viewColumn - 1,
      orientation: wayOf(isBeside).orientation,
      part: keptPart(isBeside),
    });
    if (layout) {
      return void (await ours(() =>
        vscode.commands.executeCommand("vscode.setEditorLayout", layout),
      ));
    }
    view.setLook({ isBeside: !isBeside });
    view.report(
      "Other editors are between the drawing and the netlist. Drag the tab of the netlist to where you want it.",
    );
  }
  // The column for a text. If there are two groups of editors already, they stay where the user has
  // put them. Without a drawing the text has all the room. `least`: something that needs more room
  // than a text has it, such as a picture
  async function columnOfText(least = 0) {
    if (!view.isOpen) return vscode.ViewColumn.Active;
    const [text] = groupsOfText();
    if (vscode.window.tabGroups.all.length > 2 && text && !least) return text.viewColumn;
    if (vscode.window.tabGroups.all.length < 2 || (least && (await partOfText()) < least)) {
      await place(view.look.isBeside, least);
    }
    return vscode.ViewColumn.Two;
  }
  // `act` opens or closes texts. The person stays where they are
  async function ours(act) {
    showing++;
    try {
      return await cursor.quietly(act);
    } finally {
      showing--;
    }
  }
  // Shows a line of a file, and marks it; or marks all of `lines`, and the `nets` in those of
  // `users`: a statement begins at each of them, and a user is `[line, how many nets it names]`. If
  // one of the lines `enough` is seen already, the text stays where it is. The answer is its
  // document. undefined: VS Code does not hand this text to plugins, so nothing is marked in it. It
  // is too large (above 450 MB, or in an unmodified VS Code above 50 MB), or no text; VS Code shows
  // it all the same, or says there why not
  async function showText({ file, line = 1, lines = [line], users = [], nets = [], enough = [] }) {
    const own = ++turn;
    const uri = vscode.Uri.file(file);
    const shown = textOf(uri);
    const isSeen =
      shown &&
      enough.some((n) =>
        shown.visibleRanges.some(({ start, end }) => n > start.line && n <= end.line + 1),
      );
    const start = new vscode.Position(line - 1, 0);
    return ours(async () => {
      const at = {
        viewColumn: (!view.isOpen && shown && shown.viewColumn) || (await columnOfText()),
        preserveFocus: true,
        preview: false,
        ...(!isSeen && { selection: new vscode.Range(start, start) }),
      };
      const found = await vscode.workspace.openTextDocument(uri).then(
        (one) => one,
        () => undefined,
      );
      // (that makes the text the active editor, so the keys of the drawing work no more: only where
      // there is no other way)
      if (!found) return void (await vscode.commands.executeCommand("vscode.open", uri, at));
      const editor = await vscode.window.showTextDocument(found, at).then(
        (one) => one,
        () => undefined,
      ); // (undefined: something else is in its place already)
      const document =
        now.files.has(file) || (await isNetlist(file)) ? await asNetlist(found) : found;
      const within = (n) => Math.min(n, document.lineCount) - 1;
      // (it can have edits that are not saved)
      const names = new Set(nets.map((net) => net.toLowerCase()));
      if (editor && own === turn) {
        markIn(editor, [
          lines.map((n) => rangeOf(document, within(n))),
          users.flatMap(([n, most]) => netsAt(document, within(n), names, most)),
        ]);
      }
      return document;
    });
  }
  const markIn = (editor, all) =>
    marks.forEach((mark, k) =>
      editor.setDecorations(
        mark,
        all[k].map((range) => new vscode.Range(...range)),
      ),
    );
  // Somebody else has written this file. VS Code has its new text in the editor a moment later than
  // the engine has read it, and a line that is marked before that goes along with the old one. So
  // this waits for it
  async function settle(file) {
    const document = vscode.workspace.textDocuments.find(
      ({ uri }) => uri.scheme === "file" && uri.fsPath === file,
    );
    const text = document && (await fs.promises.readFile(file, "utf8").catch(() => undefined));
    const isDone = () => text === undefined || document.isDirty || document.getText() === text;
    if (isDone()) return;
    await new Promise((done) => {
      const on = vscode.workspace.onDidChangeTextDocument(
        (e) => e.document === document && isDone() && end(),
      );
      const timer = setTimeout(end, 3000); // (in another encoding it is never the same)
      function end() {
        on.dispose();
        clearTimeout(timer);
        done();
      }
    });
  }
  // The text of what is drawn: any line; or `what` is in the open level, the first element of it in
  // front, and its nets wherever they are; or the level itself
  async function textOfShown({ what, line, file, isTurned }) {
    if (isTurned) await turnText();
    const own = ++turn;
    const { level: on } = now.shown;
    const found = line ? {} : await linesOfShown(on, Picked.partsOf(what), Picked.netsOf(what));
    if (own === turn) await showOrTell({ file: file || on.file, line: line || on.line, ...found });
  }
  // (what somebody proposes is not in the file yet: so they show it)
  const showOrTell = (at) =>
    now.draft && now.draft.changed.includes(at.file)
      ? now.draft.by.showText(at.file, at.line || 1)
      : showText(at);
  // Where elements and nets of a level are in the netlist, as `showText` takes it. Nothing: they
  // are not there
  async function linesOfShown(on, names, nets) {
    const ask = (...question) => (now.draft || now.engine).ask("around", on.path, ...question);
    const elementsOf = async (all) => (all.length ? (await ask(0, ...all)).elements || [] : []);
    const [parts, { nets: found = [] }] = await Promise.all([
      elementsOf(names),
      nets.length ? ask(USERS, "", ...nets) : {},
    ]);
    const isPin = on.line && on.ports.some(([pin]) => found.some(({ net }) => net === pin));
    const users = [
      ...(isPin ? [on] : []),
      ...(await elementsOf([...new Set(found.flatMap((one) => one.names))])),
    ].sort((a, b) => a.line - b.line);
    const first = parts.find((e) => e.name === names[0]) || parts[0] || users[0];
    if (!first) return {};
    const file = first.file || on.file;
    const here = (all) => all.filter((e) => (e.file || on.file) === file);
    const lines = here(parts).map((e) => e.line);
    const named = here(users).map((e) => [
      e.line,
      /^[eg]$/.test(e.kind) ? undefined : (e.pins || e.ports).length,
    ]); // (E and G lines can have other words between their nets)
    return {
      file,
      line: first.line,
      lines,
      users: named,
      nets: found.map(({ net }) => net),
      enough: !parts.length
        ? named.map(([n]) => n)
        : names.length + nets.length > 1
          ? [first.line]
          : [],
    };
  }
  async function hideText() {
    // (a text with edits that are not saved stays)
    if (now.draft) now.draft.by.hideText();
    const below = vscode.window.tabGroups.all.filter((group) => group.viewColumn !== view.column);
    const tabs = below.flatMap((group) => group.tabs).filter((tab) => isText(tab) && !tab.isDirty);
    if (!tabs.length) return;
    const part = !hasPicture() && (await partOfText());
    if (part) keepPart(Boolean(view.look.isBeside), part); // (the next time it is as large)
    await close(tabs);
  }
  const close = (tabs) =>
    ours(() => vscode.window.tabGroups.close(tabs, true).then(undefined, () => {}));
  function tabsChanged({ closed }) {
    // the user closed the text: then it stays closed
    if (view.look.isText && !showing && view.isOpen && closed.some(isText)) {
      view.setLook({ isText: false, isTextClosed: true });
    }
  }

  const textOf = (uri) => {
    const all = vscode.window.visibleTextEditors.filter(({ document }) =>
      uri
        ? String(document.uri) === String(uri)
        : document.languageId === "spice" || now.files.has(document.uri.fsPath),
    );
    return all.find((editor) => editor === vscode.window.activeTextEditor) || all[0];
  };
  // The one with the text `uri`, or without that the one where the person is
  function find(uri) {
    const editor = textOf(uri);
    const { input } = vscode.window.tabGroups.activeTabGroup.activeTab || {};
    const file = !editor && input instanceof vscode.TabInputText && input.uri.fsPath;
    if (file && (uri ? file === uri.fsPath : isCalledNetlist(file) || now.files.has(file))) {
      inform(
        "This text is too large: VS Code tells no plugin where the cursor is in it. Find the cell by its name in the schematic (Ctrl+F).",
      );
    }
    return editor;
  }

  // The line that the user looks at: that of the cursor, or if it is out of the window, one in the
  // middle of it
  function lineOf({ document, selection, visibleRanges: seen }) {
    const cursor = selection.active.line;
    const [first, last] = seen.length
      ? [seen[0].start.line, seen[seen.length - 1].end.line]
      : [cursor, cursor];
    const middle = (first + last) >> 1;
    if (cursor >= first && cursor <= last) return cursor;
    for (let k = middle; k <= last; k++) if (cellAt(document, k, k > middle ? middle : 0)) return k;
    return middle;
  }
  // The lines that the person has selected, that of the cursor first. One that is only touched at
  // its beginning is none of them
  function linesOf({ selection: { active }, selections }) {
    const all = new Set();
    for (const { start, end } of selections) {
      for (
        let k = start.line;
        k <= end.line - (end.line > start.line && !end.character) && all.size <= CHOSEN;
        k++
      ) {
        all.add(k);
      }
    }
    return all.size > CHOSEN
      ? [active.line]
      : [...new Set([active.line, ...all])].filter((k) => all.has(k));
  }

  context.subscriptions.push(
    ...marks,
    vscode.window.tabGroups.onDidChangeTabs(tabsChanged),
    vscode.workspace.onDidOpenTextDocument(
      (document) => now.files.has(document.uri.fsPath) && asNetlist(document),
    ),
  );
  return {
    column: columnOfText,
    show: showText,
    settle,
    showShown: textOfShown,
    hide: hideText,
    close,
    lineOf,
    linesOf,
    find,
    resized,
    unmark: (editor) =>
      markIn(
        editor,
        LOOKS.map(() => []),
      ),
  };
}

module.exports = { editorsOf, asNetlist, turned };
