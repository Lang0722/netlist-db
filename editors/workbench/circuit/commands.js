// What the person asks for: with a key, in a menu, or in the palette.
const vscode = require("vscode");
const { inform, warn } = require("./boxes");
const Picked = require("./media/picked");
const Words = require("./media/words");
const { wordAt } = require("./text");

const PAGE = [
  "back",
  "forward",
  "up",
  "into",
  "find",
  "only",
  "fit",
  "zoomIn",
  "zoomOut",
  "zoomBox",
  "checks",
  "properties",
  "devices",
  "text",
  "beside",
  "copied",
  "update",
  "picture",
  "pictureSvg",
  "copyPicture",
  "help",
  "nextChange",
  "previousChange",
];

function commandsOf({
  context,
  now,
  view,
  drawing,
  editors,
  places,
  netlist,
  side,
  simulation,
  comparison,
  endCompare,
  past,
  saving,
  connection,
  jump,
  back,
}) {
  // The schematic of what the text is about: of the cell that holds the line, of the block that an
  // X line makes (`isInto`), or of the whole netlist. Without a `line` it is the one of the cursor,
  // or all lines that are selected. `isNet`: the net under the cursor
  async function showSchematic({ uri, line, isInto, isNet }) {
    const editor = await editors.find(uri);
    if (!editor) return uri ? showFile(uri) : view.open();
    const { document, viewColumn: column } = editor;
    const file = document.uri.fsPath;
    const net = isNet && wordAt(document, editor.selection.active);
    const all = line || isNet ? [] : editors.linesOf(editor);
    const isSeveral = all.length > 1;
    const k = line ? line - 1 : isSeveral ? all[0] : editors.lineOf(editor);
    if (isNet && !net) return;
    const find = async () => {
      const {
        fault: why,
        at = "",
        what,
      } = (await (isSeveral
        ? places.placeOfAll(document, all)
        : places.placeOf(document, k, isInto))) || {};
      if (why) warn(why);
      return why && !what ? undefined : { at, what: net ? { net } : what };
    };
    const isOpen = now.level && now.files.has(file);
    const isCovered = column === (view.isOpen ? view.column : vscode.ViewColumn.One);
    if (isOpen) {
      const to = await find();
      if (!to) return;
      await drawing.go(to.at, { what: to.what, isFromText: true });
      view.focus();
    } else await netlist.read(file, find);
    if (!isCovered || !now.level || !now.files.has(file)) return;
    // The text was where the drawing is now: it goes below it, so that both are seen
    view.setLook({ isText: true });
    await editors.show({ line: k + 1, file });
    const group = vscode.window.tabGroups.all.find((one) => one.viewColumn === column);
    const tab =
      group &&
      group.tabs.find(
        (one) => one.input instanceof vscode.TabInputText && one.input.uri.fsPath === file,
      );
    if (tab && vscode.window.tabGroups.all.length > 1) await editors.close(tab);
  }

  // The text of a cell, from the lists on the left. They have what is drawn, like the page: so it
  // can be a cell that is only proposed
  async function showCellText(row) {
    const {
      file = now.shown.deck,
      line,
      error,
    } = await (now.draft || now.engine).ask("children", row.path || row.first);
    if (error) return;
    view.setLook({ isText: true });
    await editors.showShown({ file, line });
  }

  // A netlist as a whole
  function showFile(file) {
    if (!file || !now.level || file.fsPath !== now.deck) return netlist.open(file);
    view.open(); // (it is open: the place and the view stay)
    view.focus();
  }

  // A copy of its own for each user, who can change it
  async function openExample() {
    const from = vscode.Uri.joinPath(context.extensionUri, "example");
    const to = vscode.Uri.joinPath(
      context.globalStorageUri,
      `example ${context.extension.packageJSON.version}`,
    );
    // (it is there)
    await vscode.workspace.fs.copy(from, to, { overwrite: false }).then(undefined, () => {});
    await netlist.open(vscode.Uri.joinPath(to, "ldo.sp"));
  }

  // From the text: what the cursor is on. A net of the line, its device, or the cell. Or the
  // devices of all lines that are selected
  async function textToVirtuoso(uri) {
    const editor = await editors.find(uri);
    if (!editor) return;
    const { document } = editor;
    if (!now.level || !now.files.has(document.uri.fsPath)) {
      await netlist.read(document.uri.fsPath, "");
    }
    const to = now.level && (await places.placeOfAll(document, editors.linesOf(editor)));
    if (!to) return;
    if (to.fault) return void warn(to.fault);
    const { element } =
      to.what && !Picked.isGroup(to.what)
        ? await now.engine.ask("element", to.at, to.what.part)
        : {};
    const word = wordAt(document, editor.selection.active).toLowerCase();
    const pin =
      element &&
      element.name.toLowerCase() !== word &&
      element.pins.find(([, net]) => net.toLowerCase() === word);
    await jump.to({ at: to.at, what: pin ? { net: pin[1] } : to.what });
  }

  // The places where a cell is used: the only one is opened, and of several the user picks one
  async function whereUsed(name, file, line) {
    const { engine } = now;
    const found = await engine.ask("cell", name, file, line, now.level ? now.level.path : "");
    const { definition } = found.error ? {} : await engine.ask("children", found.path);
    const { rows, total } =
      definition === undefined ? {} : await engine.ask("uses", definition, 1000);
    // (the netlist was read again meanwhile)
    if (engine !== now.engine) return whereUsed(name, file, line);
    if (!rows) return;
    const show = (use) => drawing.go(use.path, { what: { part: use.name } });
    if (rows.length < 2) return rows.length ? show(rows[0]) : inform(`No block uses ${name}.`);
    const items = rows.map((use) => ({
      use,
      label: `$(chip) ${use.name}`,
      description: `${use.cell ? `in ${use.cell}` : "at the top level"}${use.copies > 1 ? ` ×${Words.short(use.copies)}` : use.copies ? "" : ", not used"}`,
      detail: use.path && use.path !== use.cell ? use.path : undefined,
    }));
    const picked = await vscode.window.showQuickPick(items, {
      title: `Where ${name} is used`,
      placeHolder:
        total > rows.length
          ? `The first ${rows.length} of ${Words.whole(total)} places`
          : `${total} places: choose one to see it in the drawing`,
      matchOnDescription: true,
      matchOnDetail: true,
    });
    if (picked) await show(picked.use);
  }

  const all = {
    openNetlist: () => netlist.open(),
    show(uri) {
      const editor = vscode.window.activeTextEditor;
      return showFile(uri || (editor && editor.document.uri));
    },
    // From a key or a menu: what the cursor is on. (A menu gives other things behind the file)
    schematic: (uri, line, isInto) =>
      showSchematic({
        uri: typeof uri === "string" ? vscode.Uri.parse(uri) : uri,
        ...(typeof line === "number" ? { line, isInto } : { isInto: true }),
      }),
    showNet: (uri) => showSchematic({ uri, isNet: true }),
    whereUsed,
    cellText: showCellText,
    example: openExample,
    lists: () => vscode.commands.executeCommand("workbench.view.extension.circuit"),
    readAgain: netlist.readAgain,
    addFile: netlist.addFile,
    document: saving.saveDocument,
    compare: () => comparison.compare(),
    compareWith: (uri) => uri && comparison.compare(uri.fsPath),
    noCompare: endCompare,
    history: () => side.show(),
    nameVersion: () => past.name(),
    listing: (uri) =>
      uri && uri.fsPath ? simulation.openWithNetlist(uri.fsPath) : simulation.open(),
    noListing: simulation.hide,
    virtuoso: (uri) => (uri && uri.fsPath ? textToVirtuoso(uri) : view.command("virtuoso")),
    fromVirtuoso: back.from,
    connect: connection.connect,
    connectFar: connection.connectFar,
    open: () => view.open(),
    go: (at) =>
      view.isOpen && now.level && at === now.shown.level.path ? view.open() : drawing.go(at),
    ...Object.fromEntries(PAGE.map((name) => [name, () => view.command(name)])),
  };
  return { all };
}

module.exports = { commandsOf };
