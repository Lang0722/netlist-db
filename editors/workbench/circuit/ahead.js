// What was changed in the netlist goes into the schematics that it was written from: the list of it, and what the person decides there.
// sync.js does the work, and media/ahead.js shows the list.
const vscode = require("vscode");
const path = require("path");
const { warn, tellError, isYes } = require("./boxes");
const { Engine } = require("./client");
const { withTexts } = require("./files");
const { Sync } = require("./sync");
const Words = require("./media/words");

// `base`: the netlists as Virtuoso wrote them (base.js); `origins`: which schematics they are from (origin.js)
function aheadOf({ context, now, tool, view, connection, jump, base, origins }) {
  const sync = new Sync({
    virtuoso: connection.virtuoso, origins, base, tell: () => sendAhead(),
    faultOf: (e) => (e.kind === "slow" ? ["Virtuoso has not answered yet", "It can still be at work, or a dialog is open in it: answer that first, then look again. What you have asked for can be done already."] : connection.faultOf(e)),
  });
  function sendAhead() {
    const ahead = sync.view();
    view.tell({ type: "ahead", ahead: ahead && { ...ahead, isAllowed: connection.isAllowed() } });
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

  const AHEAD = { // what the page asks for; `lookBack`: the window is in front again
    read: (netlist) => sync.read(netlist),
    look: async () => (await connection.allow()) && sync.look(),
    change: async ({ skip }) => (await allowUpdate(skip)) && sync.change(skip, now.level && now.level.definition),
    keep: ({ ids }) => sync.keep(ids),
    async back({ ids }) {
      const names = Words.names(sync.view().unsaved.filter(({ id }) => ids.includes(id)).map(({ name }) => name), 9);
      if (await isYes(`Take back all that is not saved in ${names}?`, "The schematic is then as it was saved the last time. What you have changed in it yourself since then, in Virtuoso, goes too.", "Take It Back")) await sync.back(ids);
    },
    show: ({ path: at }) => jump.to({ at }),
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
      if (e.kind) connection.tellFault(e);
      else tellError(`A fault of this program, at the schematics in Virtuoso: ${e.message}`);
    } finally {
      if (step !== "read") connection.showLight();
    }
  }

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

  context.subscriptions.push({ dispose: () => comparing && comparing.dispose() }, vscode.window.onDidChangeWindowState(({ focused }) => focused && stepAhead("lookBack")));
  return { send: sendAhead, find: findAhead, step: stepAhead };
}

module.exports = { aheadOf };
