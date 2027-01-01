// The netlist that is open is compared with another version of it: with another file, or with an earlier state of its own (history.js).
//
// What the agent, Virtuoso or another program has changed is shown by itself: the drawing marks what is different since the person has asked the agent,
// or since the version before, until they say that they have seen it. What they change by hand they know.
const vscode = require("vscode");
const path = require("path");
const { fail } = require("./boxes");
const { ENDINGS, short, startOf, whyNot } = require("./files");
const Words = require("./media/words");

const QUICK = 1500; // ms that a netlist takes to be read: a larger one is compared with its own past only when the person wants to see it
const isNothing = (all) => [all.cells, all.new, all.gone, all.params, all.lines].every((one) => !one.length);

// `openFirst`: asks for a netlist when none is open. `watch`: looks after the files of the netlist, and after the other version
function comparisonOf({ now, view, drawing, proposals, history, openFirst, watch }) {
  let deck, seen, agreed; // the netlist that was read last, its newest version then, and the one with which the person has agreed: their ids
  let turn = 0; // what was asked for last counts

  // ----------------------------------------------------------------------- with another file

  // `file`: the other version; without one the user chooses it. `again`: one of the two was read again
  async function compare(file, again) {
    if (!now.engine) return openFirst("First open the netlist, then choose the version to compare it with.");
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: `Choose the Version to Compare ${path.basename(now.deck)} With`, openLabel: "Compare", defaultUri: vscode.Uri.file(path.dirname(now.other || now.deck)), filters: { "All files": ["*"], Netlists: ENDINGS } })) || [];
      if (!picked) return;
      file = picked.fsPath;
    }
    const name = path.basename(file), asked = now.engine, what = `${path.basename(now.deck)} was not compared with ${name}`;
    const say = async (why, more) => {
      view.tell({ type: "say", text: what });
      if (await vscode.window.showErrorMessage(`${what}: ${why}${more ? `. ${more}` : ""}`, "Choose Another File")) compare();
    };
    if (file === now.deck) return say("it is the netlist that is open");
    if (!again) {
      if (now.draft) await proposals.end(now.draft.id);
      view.open();
      view.tell({ type: "say", text: `Comparing with ${name} …` });
    }
    const why = whyNot(await startOf(file).catch(() => ""));
    if (why) return again ? undefined : say(...why); // (it is being written)
    const answer = await vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `Comparing with ${name}` }, () => asked.ask("compare", file));
    if (asked !== now.engine) return;
    if (answer.error) return again ? undefined : say(answer.error);
    turn++;
    [now.other, now.since, now.changes] = [file, undefined, { ...answer, name, place: short(path.dirname(file)), version: now.version }];
    watch();
    if (!again) drawing.tellChanges(true);
  }
  function end() {
    turn++;
    if (now.engine) now.engine.ask("compare"); // (it can forget it)
    [now.other, now.since, now.changes] = [];
    watch();
    drawing.tellChanges();
  }

  // ------------------------------------------------------- with an earlier state of its own

  // `now.since`, for the page: the version at the place `k` of them `all`, and what has happened since then, the newest first
  const sinceOf = (all, k, more) => ({ ...Object.fromEntries(["id", "time", "by", "title", "name"].map((key) => [key, all[k][key]])), steps: all.slice(0, k).map(({ id, time, by, title, text, asked, turn }) => ({ id, time, by, title, text, asked, turn })), ...more });
  const nameOf = ({ name, time }) => (name ? `“${name}”` : `the version of ${Words.moment(time)}`);

  // The netlist was read, and `told` is what the history has of it now
  async function follow(told) {
    const { version } = told || {}, isFirst = deck !== now.deck, isNew = version && (isFirst ? told.isNew : version.id !== seen); // (another one was open before)
    [deck, seen] = [now.deck, version && version.id];
    if (isFirst) agreed = undefined;
    if (now.other) return compare(now.other, true);
    let { since } = now;
    const own = ++turn;
    if (isNew && !(since && since.isAsked) && !/^(hand|back|first)$/.test(version.by)) {
      const all = await history.list(200), ofTurn = version.by === "agent" && version.turn ? all.findLastIndex((one) => one.by === "agent" && one.turn === version.turn) : 0, k = all.findIndex((one, n) => (n > ofTurn || one.id === agreed) && !one.isBroken);
      if (k > 0) since = sinceOf(all, k);
    } else if (isNew && since) {
      const all = await history.list(200), k = all.findIndex(({ id }) => id === since.id);
      if (k > 0) since = sinceOf(all, k, { isAsked: since.isAsked });
    }
    return own === turn && since ? renew(since, isFirst) : undefined;
  }
  // Each engine has to be told of it anew. `isLater`: nobody has asked for it, and the person has just opened the netlist: a line says that it was changed.
  // The answer is why it cannot be compared
  async function renew(since, isLater) {
    const { engine } = now, own = ++turn;
    if (!engine) return undefined;
    if (!since.isAsked && (isLater || engine.took > QUICK)) return void ([now.since, now.changes] = [{ ...since, isNotice: true }]);
    const answer = await history.sinceThen(since.id, (all) => engine.ask("before", ...all.flat())).catch((e) => ({ error: e.message }));
    if (engine !== now.engine || own !== turn) return undefined;
    if (answer.error || (!since.isAsked && isNothing(answer))) [now.since, now.changes] = [];
    else [now.since, now.changes] = [since, { ...answer, name: nameOf(since), version: now.version }];
    return answer.error;
  }
  // The person wants to see what is different from this version
  async function withVersion(id) {
    const all = history.open ? await history.list() : [], k = all.findIndex((one) => one.id === id);
    if (k < 0) return;
    if (now.draft) await proposals.end(now.draft.id);
    view.open();
    view.tell({ type: "say", text: `Comparing with ${nameOf(all[k])} …` });
    const had = [now.since, now.changes], why = await vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: "Comparing" }, () => renew(sinceOf(all, k, { isAsked: true })));
    if (!why) {
      now.other = undefined;
      watch();
      return drawing.tellChanges(true);
    }
    [now.since, now.changes] = had;
    fail(`The netlist was not compared with ${nameOf(all[k])}: ${why}`);
  }

  return {
    compare, follow, withVersion, end,
    // The person has seen it
    agree() {
      agreed = seen;
      end();
    },
  };
}

module.exports = { comparisonOf, isNothing };
