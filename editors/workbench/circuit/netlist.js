// Opens a netlist, and reads it again when one of its files was changed. All that is told of it
// comes from its engine (client.js).
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { inform } = require("./boxes");
const { Engine } = require("./client");
const { homeOf } = require("./drawing");
const { asNetlist } = require("./editors");
const {
  ENDINGS,
  isListing,
  nearFirst,
  stampOf,
  stampsOf,
  startOf,
  watcher,
  whyNot,
} = require("./files");

// ms that a netlist takes to be read: then what is different in it comes with the drawing, and not
// after it
const QUICK = 400;

function netlistOf({
  context,
  now,
  tool,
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
}) {
  let failing; // the last time that nobody could read it: a promise, until the history has that
  let isOver = false; // the window is closed

  async function openNetlist(file, at = "") {
    if (!file) {
      const [picked] =
        (await vscode.window.showOpenDialog({
          title: "Open a Netlist",
          openLabel: "Open",
          defaultUri: now.deck && vscode.Uri.file(path.dirname(now.deck)),
          filters: { "All files": ["*"], Netlists: ENDINGS },
        })) || [];
      if (!picked) return;
      file = picked;
    }
    const name = typeof file === "string" ? path.resolve(file) : file.fsPath;
    await (isListing(name) ? simulation.openWithNetlist(name) : read(name, at));
  }

  // `at`: the level to open, or a function that finds `{ at, what }` when the netlist is read.
  // `again`: after a change of the one that is open; then the place stays, and so do the view and
  // the cursor
  async function read(file, at, again) {
    if (isOver) return;
    if (now.coming && again && !now.coming.again) return; // another netlist is on its way
    if (now.coming) now.coming.dispose(); // (its answer is not used)
    const name = path.basename(file);
    const more = kept.moreOf(file).filter((one) => fs.existsSync(one));
    const began = Date.now();
    const stamp = stampOf(file).catch(() => undefined);
    const next = (now.coming = new Engine(
      tool,
      file,
      (why) => next === now.engine && lost(why),
      more,
    ));
    Object.assign(next, { again, name, more, stamps: stampsOf(again ? watched() : [file]) });
    if (!again) {
      view.open();
      view.tell({ type: "reading", name });
    }
    const answer = next.ask("cells");
    if (again) view.working(`Reading ${name}`, () => answer);
    const point = await simulation.pointOf(next, file);
    const [all, top, text, files] = await Promise.all([
      answer,
      next.ask("children", ""),
      startOf(file).catch(() => ""),
      next.ask("files"),
    ]);
    if (next !== now.coming) return;
    next.took = Date.now() - began;
    // (nobody knew which files it includes before they were read. One that is older than that is
    // still the same)
    if (!files.error) {
      next.stamps = Promise.all([next.stamps, stampsOf(files)]).then(
        ([had, is]) =>
          new Map([...[...is].filter(([, stamp]) => parseFloat(stamp) < began), ...had]),
      );
    }
    const said = all.error || top.error;
    const why = said ? [said] : whyNot(text, !top.count);
    if (why) {
      now.coming = undefined;
      next.dispose();
      return (failing = failed(file, again && next, ...why));
    }
    if (!again) await editors.hide(); // of the netlist that was open
    if (next !== now.coming) return;
    // All of it changes at once: whoever asks what is open gets the one or the other
    now.coming = undefined;
    // (now the netlist has what was proposed)
    if (now.draft && (!again || (now.draft.isDone && !now.draft.isNew))) proposals.leave();
    if (now.engine) now.engine.dispose();
    [now.engine, now.deck, now.files, now.fault, now.unread, now.result, now.rows, now.top] = [
      next,
      file,
      new Set(files),
      undefined,
      undefined,
      point,
      all,
      { ...top, file: top.file || file },
    ];
    now.version++;
    if (!again) {
      [now.level, now.other, now.since, now.changes, now.before, now.picked] = [];
      recent.remember(file);
    }
    watch();
    simulation.watch();
    vscode.workspace.textDocuments.filter((d) => now.files.has(d.uri.fsPath)).forEach(asNetlist);
    now.home = homeOf(top);
    const follow = () =>
      history
        .read(next)
        .then((told) => comparison.follow(told))
        .catch(console.error)
        .finally(() => (next.isFollowed = true));
    const isQuick = again && next.took < QUICK;
    if (isQuick) await follow();
    if (next !== now.engine) return;
    lists.begin(top);
    await vscode.commands.executeCommand("setContext", "circuit.isOpen", true);
    vscode.commands.executeCommand(
      "setContext",
      "circuit.files",
      Object.fromEntries([...now.files].map((file) => [file, true])),
    ); // (for the keys in a text that VS Code takes for something else)
    vscode.commands.executeCommand("setContext", "circuit.hasPoint", now.result !== undefined);
    lists.show();
    lens.renew();
    if (again) {
      await drawing.go((await drawing.placeAgain()) || now.home || "", { again });
      await proposals.again();
      ahead.find(next, stamp);
      if (!isQuick) await follow();
      if (next !== now.engine) return;
      if (!isQuick) drawing.tellChanges();
      return history.after(next);
    }
    // (a dialog that closes gives the keyboard back to where it was. What is shown for somebody
    // leaves the window as it is)
    if (view.elsewhere < Infinity) await lists.arrange(view.elsewhere > began + 500);
    const to = typeof at === "function" ? await at() : { at };
    await drawing.go((to && to.at) || now.home || "", {
      isFirst: true,
      ...(to && { what: to.what, isFromText: typeof at === "function" }),
    });
    ahead.find(next, stamp);
    follow().then(() => {
      // (nobody waits for this)
      if (next !== now.engine) return undefined;
      if (now.since) drawing.tellChanges();
      return history.after(next);
    });
  }

  // `again`: the engine that has tried to read it again
  async function failed(file, again, why, more = "") {
    const name = path.basename(file);
    if (!now.engine) {
      // the start page says it
      now.fault = `${name} was not opened: ${why}`;
      return recent.remember(file, true);
    }
    const what = `${name} was not ${again ? "read again" : "opened"}`;
    if (again) {
      now.unread = why;
      await isFollowed(); // (the history can still be at the version before this one)
      if (now.unread !== why) return undefined;
      const { by } = (await history.broken(why, () => isReadBy(again)).catch(() => {})) || {};
      // (it hears of that, and has not done yet)
      if (comparison.isAtWork && (by === "agent" || !fs.existsSync(file))) return undefined;
      if (now.unread !== why) return undefined; // (it was read meanwhile)
    }
    view.tell({ type: "say", text: what });
    // (without a button VS Code would cut a long text)
    vscode.window
      .showErrorMessage(`${what}: ${why}${more && `. ${more}`}`, "Open Another Netlist")
      .then((isWanted) => isWanted && openNetlist());
  }
  async function lost(why) {
    if (
      await vscode.window.showErrorMessage(
        `The program that reads the netlist stopped: ${why}`,
        "Read It Again",
      )
    ) {
      readAgain();
    }
  }

  // Files that have cells or models which the netlist lacks
  async function addFile() {
    if (!now.engine) return;
    const was = kept.moreOf(now.deck);
    const lacks = async () => {
      const rows = ((await now.engine.ask("checks")).rows || []).filter((c) =>
        /^(no_cell|no_model|models)$/.test(c.kind),
      );
      return {
        all: rows.map((c) => `${c.title} ${c.kind === "no_cell" ? "" : c.more}`).join("\n"),
        cells: [
          ...new Set(
            rows.flatMap((c) => (/^The cell (.+) is missing$/.exec(c.title) || []).slice(1)),
          ),
        ],
      };
    };
    const picked = await vscode.window.showOpenDialog({
      title: "Choose the File That Has the Missing Cells",
      openLabel: "Read It Too",
      canSelectMany: true,
      defaultUri: vscode.Uri.file(path.dirname(was[was.length - 1] || now.deck)),
      filters: { "All files": ["*"], Netlists: ENDINGS },
    });
    if (!picked) return;
    const file = now.deck;
    const before = await lacks();
    const names = picked.map((uri) => path.basename(uri.fsPath)).join(", ");
    await kept.keepMore(
      file,
      [...new Set([...was, ...picked.map((uri) => uri.fsPath)])].filter((one) => one !== file),
    );
    await read(file, "", true);
    if (now.deck !== file || !now.engine) return;
    const after = await lacks();
    const still = after.cells;
    if (before.all === after.all) {
      // (nothing of it was needed)
      await kept.keepMore(file, was);
      await read(file, "", true);
      return vscode.window
        .showWarningMessage(
          `${names} has nothing that this netlist lacks, so it is not read with it.`,
          "Choose Another File",
        )
        .then((isWanted) => isWanted && addFile());
    }
    inform(
      still.length
        ? `${before.cells.filter((name) => !still.includes(name)).length} of ${before.cells.length} missing cells are in ${names}. Still missing: ${still.slice(0, 3).join(", ")}${still.length > 3 ? " …" : ""}`
        : `What was missing is in ${names}. It is read with this netlist from now on.`,
    );
  }

  const readAgain = async () => now.deck && read(now.deck, "", true);
  // The same, and waits for it. Answers why it cannot be read
  async function readNow() {
    if (!now.coming || !(await isRead())) await readAgain();
    await isFollowed();
    return now.unread;
  }
  const pause = () => new Promise((done) => setTimeout(done, 50));
  const isFollowed = async () => {
    for (
      let k = 0;
      now.coming || (now.engine && !now.engine.isFollowed && k < 1200);
      k += now.coming ? 0 : 1
    ) {
      await pause();
    }
  }; // (somebody else can have asked for it as well; and what is different in it belongs to it)
  // All that was written until now is read. (Nobody waits for another netlist that is just being
  // opened)
  async function upToDate() {
    if (now.engine && !(await isRead())) await readAgain();
    while (now.coming && now.coming.again) await pause();
  }
  // The same, and the history has it
  async function settled() {
    await upToDate();
    await isFollowed();
    await failing;
  }
  // (the version that the netlist is compared with can change as well)
  const watched = () => [
    ...(now.other ? [now.other] : []),
    ...(now.deck ? nearFirst(now.deck, now.files) : []),
  ];
  // Is it read already as it is on the disk now, or just being read? The disk tells of a change
  // some seconds after VS Code does, and a large netlist takes that long to be read
  const isRead = () => isReadBy(now.coming || now.engine || {});
  // Has nobody written it since this engine has begun to read it?
  async function isReadBy({ stamps }) {
    const had = await stamps;
    const is = await stampsOf(watched());
    return (
      had !== undefined &&
      [...is].every(([file, stamp]) => stamp !== undefined && stamp === had.get(file))
    );
  }
  // (a program that writes the netlist anew can delete it first, and write what it includes before
  // it: it is read when it is back)
  const watchAll = watcher(
    1000,
    async () => fs.existsSync(now.deck) && ((await isRead()) || readAgain()),
  );
  const watch = () => watchAll(watched());
  function end() {
    isOver = true;
    watchAll([]);
    for (const one of [now.engine, now.coming]) if (one) one.dispose();
    now.coming = undefined; // (its answer is not used)
  }
  context.subscriptions.push(
    { dispose: end },
    vscode.workspace.onDidSaveTextDocument(
      (document) => now.files.has(document.uri.fsPath) && readAgain(),
    ),
  );
  return {
    open: openNetlist,
    read,
    readAgain,
    readNow,
    upToDate,
    settled,
    failed,
    addFile,
    watch,
    leaveFile: (one) =>
      kept
        .keepMore(
          now.deck,
          kept.moreOf(now.deck).filter((file) => file !== one),
        )
        .then(readAgain),
  };
}

module.exports = { netlistOf };
