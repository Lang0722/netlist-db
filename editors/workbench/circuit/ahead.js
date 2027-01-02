// What was changed in the netlist goes into the schematics that it was written from: the list of
// it, and what the person decides there. sync.js does the work, and media/ahead.js shows the list.
const vscode = require("vscode");
const path = require("path");
const { warn, tellError, isYes } = require("./boxes");
const { carry } = require("./carry");
const { Engine } = require("./client");
const { withTexts } = require("./files");
const { Sync } = require("./sync");
const Words = require("./media/words");

// `base`: the netlists as Virtuoso wrote them (base.js); `origins`: which schematics they are from
// (origin.js); `restore`: writes a netlist (restore.js)
function aheadOf({ context, now, tool, view, connection, jump, base, origins, restore }) {
  const sync = new Sync({
    virtuoso: connection.virtuoso,
    origins,
    base,
    tell: () => sendAhead(),
    faultOf: connection.faultOf,
  });
  // (to Virtuoso, when nobody is there: connect.js)
  const waysOut = () => (sync.isAlone ? connection.waysOf(sync.away) : new Map());
  function sendAhead() {
    const ahead = sync.view();
    view.tell({
      type: "ahead",
      ahead: ahead && { ...ahead, ways: [...waysOut().keys()], isAllowed: connection.isAllowed() },
    });
  }
  // The netlist was read. `stamp`: of its file before that. To compare it takes a little longer
  // than to read it, and what the drawing asks has to wait for that: so another engine does it in a
  // large netlist
  const comparing = [];
  function findAhead(own, stamp) {
    // (their netlist is not the one that is open now)
    for (const one of comparing.splice(0)) one.dispose();
    const { deck } = now;
    const open = (texts) => {
      const one = new Engine(tool, deck, () => {}, own.more, texts);
      comparing.push(one);
      return one;
    };
    const since = (texts) =>
      withTexts(
        Object.fromEntries(
          Object.entries(texts).map(([file, text]) => [file, Buffer.from(text, "latin1")]),
        ),
        async (all) => {
          const one = own.took < 400 || own !== now.engine ? own : open();
          const told = await one.ask("since", ...all.flat());
          if (one !== own) one.dispose();
          return told;
        },
      );
    return stepAhead("read", {
      deck,
      files: [...now.files],
      stamp,
      since,
      ask: (...question) => own.ask(...question),
      isOpen: () => own === now.engine,
      carry: (file, texts) => carry(file, texts, open),
      put: restore.bring,
    });
  }

  // Something was saved or discarded in these schematics. (The list tells it, too, but it can be
  // closed)
  function tellDone(words, ids) {
    const names = ((sync.view() || {}).sheets || [])
      .filter(({ id, said }) => ids.includes(id) && said && said[0] === "good")
      .map(({ name }) => name);
    if (names.length) view.tell({ type: "say", text: `${words}: ${Words.names(names, 9)}` });
  }
  const AHEAD = {
    // what the page asks for; `lookBack`: the window is in front again
    read: (netlist) => sync.read(netlist),
    look: async () => (await connection.allow()) && sync.look(),
    async change({ skip = {}, over = {}, isKept }) {
      if (await allowUpdate(skip, over, isKept)) {
        tellDone(
          "Saved in Virtuoso",
          await sync.change(skip, now.level && now.level.definition, { over, isKept }),
        );
      }
    },
    async keep({ ids }) {
      await sync.keep(ids);
      tellDone("Saved in Virtuoso", ids);
    },
    async back({ ids }) {
      const names = Words.names(
        sync
          .view()
          .unsaved.filter(({ id }) => ids.includes(id))
          .map(({ name }) => name),
        9,
      );
      if (
        !(await isYes(
          `Discard all that is not saved in ${names}?`,
          "The schematic is then as it was saved the last time. What you have changed in it yourself since then, in Virtuoso, goes too. The netlist stays as it is.",
          "Discard Edits",
        ))
      ) {
        return;
      }
      await sync.back(ids);
      tellDone("Edits discarded in Virtuoso", ids);
    },
    show: ({ path: at }) => jump.to({ at }),
    done: ({ id, element }) => sync.settle(id, element),
    base: () => takeBase(),
    async forget() {
      if (
        await isYes(
          "Is the netlist right as it is now, and the schematic too?",
          "The changes in this list are then forgotten. Nothing is changed in the netlist or in Virtuoso.",
          "Forget Them",
        )
      ) {
        await sync.take();
      }
    },
    way: ({ words }) => {
      const go = waysOut().get(words);
      return go && go();
    },
    lookBack: () => sync.lookBack(),
    // what Virtuoso has written over (`missing` of sync.js)
    // (`isShort`: it was asked for where nothing tells what does not fit)
    async bring({ isShort }) {
      const { words, left } = (await sync.bring()) || {};
      if (!words) return;
      view.tell({ type: "say", text: `Brought over ${words.join(". ")}` });
      if (isShort && left.length) {
        warn(
          `Not brought over: ${Words.names(
            left.map(({ cell, element, why }) => `${element || cell || "the top level"} (${why})`),
            5,
          )}. The history still has the netlist as it was.`,
        );
      }
    },
    drop: () => sync.drop(),
  };
  async function stepAhead(step, more) {
    try {
      await AHEAD[step](more);
    } catch (e) {
      if (e.kind) connection.tellFault(e);
      else tellError(`A fault of this program, at the schematics in Virtuoso: ${e.message}`);
    } finally {
      if (step !== "read") connection.showLight();
    }
  }

  // The first time that a schematic is to be changed the user is asked: until then nothing here has
  // changed one
  async function allowUpdate(skip, over, isKept) {
    if (context.globalState.get("virtuosoUpdate", false)) return true;
    const names = sync
      .view()
      .sheets.filter(
        ({ id, no, rows }) =>
          !no &&
          rows.some(
            ({ state, isDone, element }) =>
              (state === "do" && !isDone && !(skip[id] || []).includes(element)) ||
              (over[id] || []).includes(element),
          ),
      )
      .map(({ name }) => name);
    const what = `the schematic${names.length > 1 ? "s" : ""} ${Words.names(names, 9)}`;
    const isWanted = await isYes(
      "Update schematics in Virtuoso?",
      `What is ticked in the list goes into ${what}. You see it in Virtuoso at once.\n\n${isKept ? "Then it is checked there, and saved if the check finds no error." : 'Nothing is saved before you choose "Check and save". Until then "Discard edits" undoes all of it.'}`,
      "Update",
    );
    if (isWanted) await context.globalState.update("virtuosoUpdate", true);
    return isWanted;
  }
  // Another netlist to compare with: as Virtuoso wrote it, and nobody has changed it
  async function takeBase() {
    const [uri] =
      (await vscode.window.showOpenDialog({
        title: "The netlist as Virtuoso wrote it",
        openLabel: "Compare with This",
        defaultUri: vscode.Uri.file(path.dirname(now.deck)),
      })) || [];
    if (!uri) return;
    const { cells, top } = await origins.of(uri.fsPath);
    if (cells.length || top) await sync.take(uri.fsPath);
    else {
      warn(
        `${path.basename(uri.fsPath)} was not written by Virtuoso: it does not say which schematics it is from.`,
      );
    }
  }

  context.subscriptions.push(
    { dispose: () => comparing.forEach((one) => one.dispose()) },
    vscode.window.onDidChangeWindowState(({ focused }) => focused && stepAhead("lookBack")),
  );
  // Somebody answers (connect.js): if nobody was there before, the list can look now
  const enter = (all) => {
    if (all.length && sync.isAlone) stepAhead("lookBack");
  };
  return { send: sendAhead, find: findAhead, step: stepAhead, enter };
}

module.exports = { aheadOf };
