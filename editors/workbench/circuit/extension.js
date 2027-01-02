// Shows a netlist as a circuit: its blocks in a tree on the left, a page with the drawing in the
// middle (media/page.js),
// and its text below the drawing, or beside it, when it is asked for. Only the public plugin API is
// used, so the same files also run in an unmodified VS Code. This file only puts the parts
// together:
//
//     netlist.js      opens a netlist, and reads it again. client.js: the engine, which reads it
//                     and answers all questions about it
//     drawing.js      the level that is in front. view.js: the page that draws it; lists.js: the
//                     lists on the left (trees.js)
//     editors.js      the text of the netlist. places.js: where a line of it is in the drawing
//                     (text.js); cursor.js: where the person is in it; lens.js: what is shown in it
//     simulation.js   the operating point
//     history.js      what has happened to the netlist: each state of it is a version by itself
//                     (versions.js: Git keeps them)
//     side.js         the list of these versions, on the left in place of the blocks
//     comparison.js   what is different from another version
//     proposals.js    what somebody proposes to change
//     past.js         an earlier version, as it was then. restore.js: back to one, or one change
//                     taken back
//     connect.js      the connection to Virtuoso (virtuoso.js). bridge.js, far.js: the ways to it,
//                     on this machine and on another one
//     jump.js         the schematic there (library.js, origin.js). back.js: and back to the drawing
//                     (post.js)
//     copying.js      the schematic as it is drawn there (copies.js, drawn.js)
//     button.js       the netlist that the button in Virtuoso has written. starter.js: how Virtuoso
//                     starts this program for it
//     ahead.js        what goes into the schematics there (sync.js, base.js, update.js; form.js:
//                     values, wires.js: connections, names.js), and from an earlier netlist into
//                     the next one of Virtuoso (carry.js)
//     saving.js       a picture, a table, or all schematics in a file (picture.js, document.js)
//     commands.js     what the person asks for with a key or in a menu
//     begin.js        what a window begins with. recent.js: the start page
//     files.js, boxes.js, kept.js: what a file is, the messages, and what is kept for a netlist
//
// What other plugins can ask for is at the end.
const vscode = require("vscode");
const path = require("path");
const { aheadOf } = require("./ahead");
const { backOf } = require("./back");
const { Base } = require("./base");
const { beginOf } = require("./begin");
const { inform } = require("./boxes");
const { buttonOf } = require("./button");
const { enginesOf, othersOf, toolsIn } = require("./client");
const { commandsOf } = require("./commands");
const { comparisonOf } = require("./comparison");
const { connectOf } = require("./connect");
const { copyingOf } = require("./copying");
const { cursorOf } = require("./cursor");
const { drawingOf, titleOf } = require("./drawing");
const { editorsOf } = require("./editors");
const { historyOf } = require("./history");
const { jumpOf } = require("./jump");
const { keptOf } = require("./kept");
const { lensOf } = require("./lens");
const { libraryOf } = require("./library");
const { listsOf } = require("./lists");
const Picked = require("./media/picked");
const Words = require("./media/words");
const { netlistOf } = require("./netlist");
const { Origins } = require("./origin");
const { pastOf } = require("./past");
const { toolsOf } = require("./picture");
const { placesOf } = require("./places");
const { proposalsOf } = require("./proposals");
const { recentOf } = require("./recent");
const { restoreOf } = require("./restore");
const { savingOf } = require("./saving");
const { sideOf } = require("./side");
const { simulationOf } = require("./simulation");
const { viewOf } = require("./view");

function activate(context) {
  const settings = vscode.workspace.getConfiguration("circuit");
  const tool = settings.get("engine") || context.asAbsolutePath("bin/circuit-engine");
  // What is open. All parts read it, and above each group is the part that changes it. While
  // something is awaited it can change: so it is asked for again after that
  const now = {
    // netlist.js. Another netlist begins there, without what is below that is of the one before
    deck: undefined,
    engine: undefined, // the netlist that is open, and the engine that has read it
    coming: undefined, // the engine that is reading
    files: new Set(), // all files of the netlist
    rows: [], // its cells: the answer to `cells`
    top: undefined, // its top level (the answer to `children`), until a level is drawn
    version: 0, // counts how often a netlist was read
    // where to start in a netlist of definitions alone (a CDL export, a library): its largest top
    // cell
    home: undefined,
    fault: undefined, // why the last netlist was not opened
    unread: undefined, // why the open netlist could not be read again
    // drawing.js
    // the engine's answer for the level that is open; undefined: none is drawn yet
    level: undefined,
    // where the user went: `level` is above it while the netlist does not have the instance. (Also
    // in the last session, begin.js, and in what was proposed, proposals.js)
    place: "",
    // simulation.js, comparison.js, proposals.js
    result: undefined, // the operating point that is shown, as the page wants it
    other: undefined, // the file of the version that the netlist is compared with,
    // or the earlier state of its own: `{ id, time, by, title, name, steps: [what has happened
    // since then], isAsked, isWork, isNotice, fault }`
    since: undefined,
    changes: undefined, // what is different
    // what somebody proposes, or an earlier version, while it is drawn in place of the netlist
    draft: undefined,
    before: undefined, // the netlist `{ file, at }` that a new one has taken the place of
    // the page
    // what is selected in the drawing: `{ at, parts: [names], nets: [{ net, full: its name in all
    // levels }] }`, `at` is the path of the level
    picked: undefined,
    get shown() {
      return now.draft || now;
    }, // what the page has in front: the netlist, or what is proposed
  };
  const offers = [];
  const engines = enginesOf(tool);
  const others = othersOf(tool);
  // for other plugins: what they do with it, `{ title, key, run, isButton }`; the user goes
  // elsewhere
  const moved = new vscode.EventEmitter();
  const sendOffers = () =>
    view.tell({
      type: "offers",
      offers: offers.map(({ title, key, isButton }) => [title, key, isButton]),
    });
  let waiting = 0; // so many questions of the agent wait for an answer
  const sendWaiting = () => view.tell({ type: "waiting", count: waiting });
  let unsaved = ""; // what the page knows of it
  function sendUnsaved(isNew) {
    // the files of the netlist with edits that are not saved: the button "Netlist" has a mark then
    const names = vscode.workspace.textDocuments
      .filter((one) => one.isDirty && now.files.has(one.uri.fsPath))
      .map((one) => path.basename(one.uri.fsPath));
    const text = names.join("\n");
    if (isNew !== true && text === unsaved) return;
    unsaved = text;
    view.tell({ type: "unsaved", names });
  }
  const NARROW = 760; // px. A page that is narrower has no room for its drawing
  let width;
  let isBeside = false;
  // how wide the page is; another page is beside it; whether the lists have to go for that is still
  // to be decided
  let isAsked = false;
  async function makeRoom(is = isBeside) {
    isBeside = isAsked = is;
    if (!is) return lists.fold(false);
    await new Promise((done) => setTimeout(done, 400)); // (the page tells its width a moment later)
    return fold();
  }
  // Once for each time that the other page comes: lists that the person opens beside it stay
  async function fold() {
    if (!isAsked || width === undefined) return;
    isAsked = false;
    if (width < NARROW) await lists.fold(true);
  }
  context.subscriptions.push(moved, engines, others);

  const take = {
    // what the page asks for
    ask: async ({ id, question: [what, ...more] }) =>
      view.tell({
        type: "answer",
        id,
        answer:
          what === "history"
            ? await history.ofElement(...more)
            : now.draft || now.engine
              ? await (now.draft || now.engine).ask(what, ...more)
              : { error: "no netlist is open" },
      }),
    go: (m) => drawing.go(m.path),
    decide: (m) => now.draft && now.draft.id === m.id && now.draft.by.decide(m.is),
    goBack: () =>
      now.draft && now.draft.isNew
        ? proposals.end(now.draft.id)
        : now.before && netlist.open(now.before.file, now.before.at),
    open: (m) => netlist.open(m.path),
    example: () => commands.all.example(),
    text: (m) => now.shown.level && editors.showShown(m),
    noText: () => editors.hide(),
    picked(m) {
      now.picked = m;
      moved.fire();
    },
    offer: (m) => offers[m.number] && offers[m.number].run(),
    save: (m) => saving.save(m),
    document: () => saving.saveDocument(),
    addFile: () => netlist.addFile(),
    leaveFile: (m) => netlist.leaveFile(m.path),
    compare: () => comparison.compare(),
    noCompare: () => endCompare(),
    agree: () => comparison.agree(),
    history: ({ do: step, ...more }) => STEPS[step] && STEPS[step](more),
    listing: () => simulation.open(),
    showListing: () => simulation.show(),
    noListing: () => simulation.hide(),
    point: (m) => simulation.choose(m.number),
    width(m) {
      const isFirst = width === undefined;
      width = m.width;
      editors.resized();
      return isFirst && fold();
    },
    virtuoso: (m) => jump.to(m),
    fromVirtuoso: () => back.from(),
    schematic: (m) => copying.answer(m),
    connect: () => connection.connect(),
    ahead: ({ do: step, ...more }) => ahead.step(step, more),
  };
  const STEPS = {
    // with the versions of the netlist, each one by its `id`
    open: () => side.show(),
    look: ({ is }) => history.look(is),
    more: () => history.more(),
    show: ({ id, was }) => past.show(id, was),
    async close() {
      // (the netlist as it is now, and nothing beside it)
      past.forget();
      // (first, or it is seen for a moment when the version goes)
      if (now.since && now.since.isAsked) await endCompare();
      if (now.draft && now.draft.past) await proposals.end(now.draft.id);
    },
    text: (m) => past.showText(m),
    name: ({ id }) => past.name(id),
    compare: ({ id, was }) => past.compare(id, was),
    back: ({ id }) => restore.back(id),
    undo: (m) => restore.undo(m),
  };

  async function endCompare() {
    const isVersion = now.since && now.since.isAsked;
    await comparison.end();
    if (isVersion) past.hideText();
  }

  // ------------------------------------------------------------------------- the parts

  // Each one knows those above it. What it needs of one below comes as a function
  const kept = keptOf(context.globalState);
  const openNetlist = (...given) => netlist.open(...given);
  const openFirst = (text) =>
    // (what is asked for needs one)
    inform(text, "Open a Netlist").then((isWanted) => isWanted && openNetlist());
  const view = viewOf({
    context,
    take,
    hears: (message) => side.hears(message),
    title: () => now.shown.level && titleOf(now.shown),
    begin() {
      connection.begin();
      recent.send();
      sendOffers();
      sendUnsaved(true);
      sendWaiting();
      history.send();
      if (drawing.begin()) ahead.send();
      else if (now.coming) view.tell({ type: "reading", name: now.coming.name });
    },
    end() {
      now.picked = undefined;
      lens.renew();
    },
  });
  const side = sideOf({
    context,
    now,
    view,
    moved,
    step: (what, more) => STEPS[what] && STEPS[what](more),
    seen: () => lists.keep(),
  });
  const lists = listsOf({ context, now, view, side });
  const recent = recentOf({ context, now, view });
  const cursor = cursorOf({ context, now, view });
  const editors = editorsOf({ context, now, view, cursor });
  const drawing = drawingOf({ now, view, lists, moved, renewed: () => places.renewed() });
  const places = placesOf({ context, now, view, cursor, drawing, editors });
  const lens = lensOf({ context, now, view, lists, places });
  const history = historyOf({
    context,
    now,
    engines,
    kept,
    view,
    elsewhere: (deck) => comparison.wait(deck),
  });
  const proposals = proposalsOf({
    context,
    now,
    engines,
    view,
    lists,
    drawing,
    recent,
    openNetlist,
  });
  const simulation = simulationOf({
    context,
    now,
    kept,
    view,
    lists,
    drawing,
    proposals,
    openFirst,
    openNetlist,
  });
  const comparison = comparisonOf({
    now,
    view,
    drawing,
    proposals,
    history,
    kept,
    openFirst,
    watch: () => netlist.watch(),
  });
  const past = pastOf({
    context,
    now,
    view,
    cursor,
    editors,
    history,
    comparison,
    proposals,
    tellChanges: () => drawing.tellChanges(),
  });
  const restore = restoreOf({ now, view, history, readNow: () => netlist.readNow() });
  const base = new Base(path.join(context.globalStorageUri.fsPath, "netlists"));
  const origins = new Origins(base);
  const library = libraryOf({ now, base, origins });
  const connection = connectOf({
    context,
    view,
    recent,
    seen: (all) => [back, copying, ahead].forEach((one) => one.enter(all)),
  });
  const jump = jumpOf({ now, view, library, connection });
  const copying = copyingOf({ context, now, view, library, connection });
  const button = buttonOf({ kept, base, virtuoso: connection.virtuoso });
  const back = backOf({
    context,
    now,
    view,
    drawing,
    editors,
    origins,
    connection,
    button,
    read: (...given) => netlist.read(...given),
    readNow: () => netlist.readNow(),
  });
  const ahead = aheadOf({ context, now, engines, view, connection, jump, base, origins, restore });
  const netlist = netlistOf({
    context,
    now,
    engines,
    kept,
    view,
    lists,
    drawing,
    editors,
    recent,
    proposals,
    simulation,
    history,
    comparison,
    ahead,
    lens,
  });
  const saving = savingOf({ now, view, copying });
  const commands = commandsOf({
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
  });

  context.subscriptions.push(
    ...Object.entries(commands.all).map(([name, act]) =>
      vscode.commands.registerCommand(`circuit.${name}`, act),
    ),
  );
  context.subscriptions.push(
    vscode.workspace.onDidChangeTextDocument(sendUnsaved),
    vscode.workspace.onDidSaveTextDocument(sendUnsaved),
    vscode.workspace.onDidCloseTextDocument(sendUnsaved),
    moved.event(sendUnsaved),
  );
  // The line `{ file, line }` in the text, and its place in the drawing, as when the person puts
  // the cursor there
  async function showLine(one) {
    const document = await editors.show(one);
    const to =
      document &&
      view.isSeen &&
      now.files.has(one.file) &&
      (await places.placeOf(document, one.line - 1));
    if (to && !to.fault) await drawing.go(to.at, { what: to.what, isFromText: true });
  }
  beginOf({ context, settings, now, view, lists, recent, netlist, showLine, makeRoom })().finally(
    back.begin,
  ); // (what was asked for in Virtuoso goes before the last session)

  // ------------------------------------------------------------------ for other plugins

  // `vscode.extensions.getExtension("netlist-db.circuit").exports`
  return {
    // What is open; undefined: nothing. `level`: the top level, until one is drawn. `selected`:
    // what is selected in it, `{ parts: [names], nets: [{ net, full }] }`, with the name of a net
    // in all levels
    state() {
      const level = now.level || now.top;
      const { parts, nets } =
        now.picked && level && now.picked.at === level.path ? now.picked : { parts: [], nets: [] };
      return (
        level && {
          deck: now.deck,
          files: [...now.files],
          version: now.version,
          level,
          result: now.result,
          changes: now.changes,
          since: now.since,
          selected: { parts, nets },
        }
      );
    },
    onDidMove: moved.event, // another netlist, level or selection, or the same one with new values
    ask: async (...question) =>
      // (engine/main.cc has the questions)
      now.engine ? now.engine.ask(...question) : { error: "no netlist is open" },
    // what an agent can ask, `{ about, tools }`, each with the question `tool` (the table is in
    // src/agent)
    tools: () => toolsIn(tool),
    // the question `tool` about another netlist, which its arguments name: the person goes on with
    // the open one meanwhile
    askOther: others.ask,
    library: toolsOf, // `{ Words, … }`: how the page names things and writes values
    // What has happened to the netlist (history.js). Whoever writes a file says so: `begin(file, {
    // by, title, text, turn, asked })`, and `end(file)` when it is written. `command({ title, text,
    // turn, asked })`: one is at work that can write, until the answer is called (with true: all
    // that it has written was told with `begin`). `turn({ turn })`: the agent begins
    // with what the person has asked for. All that it changes until the answer is called is shown
    // in one go then (comparison.js), and that answers what is different. `list(most)`: the
    // versions, the newest first; `ofElement(cell, element)`: those that have changed
    // it, `{ found, unknown }`; `askSince(id, …question)`: a question that ends with the texts of a
    // version, as `told`; `textsOf(was, id, most)`: what was different in the files
    history: {
      begin: history.begin,
      end: history.end,
      list: history.list,
      ofElement: history.ofElement,
      askSince: history.askSince,
      textsOf: history.textsOf,
      command(about) {
        const end = history.command(about);
        return (isTold) => {
          end(isTold);
          netlist.settled().catch(() => {});
        };
      }, // (what it has changed is a version of its own, and the next one can come soon)
      turn(about) {
        const done = comparison.begin(about);
        return () => done(netlist.settled);
      },
    },
    open: netlist.open,
    compare: comparison.show,
    showText: editors.show,
    showLine,
    columnOfText: editors.column,
    // When the person was last in a page of another plugin: a netlist that is read meanwhile leaves
    // the keyboard there. Infinity: whatever is shown leaves it where it is, until this is called
    // again
    leaveKeys: view.leaveKeys,
    // Another page is beside the drawing now, or it is gone (`is`). In a small window the lists on
    // the left are closed for as long as it is there
    makeRoom,
    // So many questions wait there for an answer: the button "Ask" has a mark then
    setWaiting(count) {
      waiting = count;
      sendWaiting();
    },
    // Reads the netlist again, and waits for it: a file of it was written. Answers why it cannot be
    // read
    read: netlist.readNow,
    // Where the person is in the texts. `cursor.text`: the editor where they have put the cursor;
    // undefined: they are in the drawing or on another page. `cursor.last`: where they were before
    // that. `cursor.quietly(act)`: `act` shows, closes or writes something in the texts, and that
    // changes neither where the person is nor what is selected in the drawing. (`activeTextEditor`
    // can be a text where only a program is)
    cursor,
    // Where the lines that are selected in an editor are in the circuit: `{ at, what }`, the level
    // and the elements in it; undefined: nowhere
    async placeOf(editor) {
      const found =
        now.level && (await places.placeOfAll(editor.document, editors.linesOf(editor)));
      return found && !found.fault ? found : undefined;
    },
    // Opens a level and selects `{ part }`, `{ net }` or `{ parts: [names], nets: [names] }` in it.
    // `isAlone`: nothing else of it is drawn. Answers why it does not
    async show(at, some, { isAlone } = {}) {
      const { error } = now.engine
        ? await (now.draft || now.engine).ask("children", at)
        : { error: "no netlist is open" };
      const what = Picked.of(Picked.partsOf(some), Picked.netsOf(some));
      if (error) return error;
      await drawing.go(at, { what, isAlone, isFromText: true });
      if (view.look.isText) await editors.showShown({ what });
    },
    // What somebody wants to change in the netlist, or a new netlist, before it is written (above).
    // `state` and `ask` go on with the netlist as it is. The answer is `{ why }`, why it is not
    // drawn, or `{ words }`, what would be different in the circuit
    async propose(by) {
      await netlist.upToDate(); // (or what was written just before would be a part of it)
      const why = await proposals.propose(by);
      const { by: shown, changes } = now.draft || {};
      return why ? { why } : { words: changes && shown === by ? Words.summary(changes) : [] };
    },
    // (`openNew(files)`: the same for new netlists that were written without a question. Nothing of
    // them was drawn until now)
    endProposal: proposals.end,
    openDraft: proposals.openDraft,
    openNew: proposals.openNew,
    // Lights up a level, or `{ part }` or `{ net }` in it, while the mouse is on its name in
    // another page; nothing: that is over
    glance: (at, what) => view.tell({ type: "glance", at, what }),
    // An entry for the right click in the drawing: `{ title, key, run }`. `state` says what it is
    // for. `isButton`: it is the button "Ask" above the drawing instead
    offer(one) {
      offers.push(one);
      sendOffers();
      return new vscode.Disposable(() => {
        offers.splice(offers.indexOf(one), 1);
        sendOffers();
      });
    },
  };
}

module.exports = { activate };
