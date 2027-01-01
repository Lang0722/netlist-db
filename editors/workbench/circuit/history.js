// What has happened to the netlist. Each state of it that is seen here becomes a version by itself (versions.js, where Git keeps them), with who made it,
// when, why, and what is different in the circuit then.
//
// Who it was: the agent tells what it writes (`begin`, `end`) and which command it runs; what is saved in an editor of this window was changed by hand;
// Virtuoso writes into a netlist when it has made it; all else is another program. What was changed while the netlist was not open here is seen when it is
// opened again.
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { madeIn } = require("./base");
const { warn } = require("./boxes");
const { Engine } = require("./client");
const { isCalledNetlist, isNetlist, short, stampOf, startOf } = require("./files");
const Words = require("./media/words");
const { Versions } = require("./versions");

const SMALL = 2 ** 21; // bytes: a larger file from elsewhere without a cell of the circuit has the models of a process
const QUICK = 1500; // ms that a netlist takes to be read: one that takes longer is compared only when somebody wants to see it
const NEAR = 1500; // ms: a file that was written so short before or after a command of the agent was written by it
const PATIENCE = 120000; // ms that the agent has for a file that it wants to write. (It can have been stopped)
const MANY = 60; // entries in the list, until the person wants to see more. All that the agent has done for one question is one of them
const LOTS = 16; // versions for each of these entries: with more of them in all, the list ends at the next entry
const BROKEN = "The netlist cannot be read";

const user = (() => { try { return os.userInfo().username; } catch { return "somebody"; } })(); // (a number that the computer has no name for)
const NAMES = { agent: "The agent", hand: user, back: user, virtuoso: "Virtuoso", program: "Another program", first: "Circuit Workbench" };
// How a version is called in a sentence. And the one at the place `k` of them `all`, with all that has happened since then, the newest first
const nameOf = ({ name, time }) => (name ? `“${name}”` : `the version of ${Words.moment(time)}`);
const sinceOf = (all, k, more) => ({ ...Object.fromEntries(["id", "time", "by", "title", "name"].map((key) => [key, all[k][key]])), steps: stepsOf(all.slice(0, k)), ...more });
const stepsOf = (all) => all.map(({ id, time, by, title, text, asked, turn }) => ({ id, time, by, title, text, asked, turn }));
const isOneAnswer = (one, next) => one.by === "agent" && next.by === "agent" && one.turn !== undefined && one.turn === next.turn;
const isBroken = ({ words }) => Boolean(words && words[0].startsWith(BROKEN)), isIn = (folder, file) => !path.relative(folder, file).startsWith("..");

// `elsewhere`: the agent has changed this netlist, which is not open
function historyOf({ context, now, tool, kept, view, elsewhere }) {
  const setting = (name) => vscode.workspace.getConfiguration("circuit").get(name);
  const own = context.asAbsolutePath("bin/git"), versions = new Versions(setting("git") || (fs.existsSync(own) ? own : "git"), setting("historyFolder") || path.join(context.globalStorageUri.fsPath, "history"));

  let open; // of the netlist that is open: `{ deck, files: those that are kept, repository, version: the newest one, before }`
  let last; // the netlist that was read last
  let fault, hasWarned = false; // why it is not recorded; the person was told so
  let most = MANY, sending = 0;
  const writing = new Map(); // the files that the agent writes just now: file => who, and why, `from` when. `isLate`: they are written when the person saves them
  const written = new Map(); // who has written a file: file => `{ stamp: which state of it, who }`
  const commands = []; // the last ones of the agent: `{ title, text, turn, asked, from, to }`
  const isOn = () => setting("history") !== false;

  // ------------------------------------------------------------------------------- what is kept

  // The netlist, and what it includes and a designer changes: all in its folder, all that has cells of the circuit, and what is small and may be written.
  // (Not the models of a process: they are large, and others look after them)
  async function filesOf(deck) {
    const folder = path.dirname(deck), withCells = new Set(now.rows.filter((one) => one.file && !one.device).map(({ file }) => file)), all = [...now.files].filter((file) => file !== deck && !file.includes("\n"));
    const isSmall = async (file) => (await fs.promises.stat(file)).size <= SMALL && fs.promises.access(file, fs.constants.W_OK).then(() => true);
    const is = await Promise.all(all.map((file) => isIn(folder, file) || withCells.has(file) || isSmall(file).catch(() => false)));
    return [deck, ...all.filter((_, k) => is[k])];
  }
  // The netlist that a file belongs to: the one that is open, or itself; undefined: it is none
  async function netlistWith(file) {
    if (open && open.deck === now.deck && now.files.has(file)) return open;
    return isCalledNetlist(file) || (await isNetlist(file)) ? { deck: file, files: [file] } : undefined;
  }

  // --------------------------------------------------------------------------------- who it was

  function writerOf(file) {
    const one = writing.get(file);
    if (one && !one.isLate && Date.now() - one.from > PATIENCE) writing.delete(file);
    return writing.get(file);
  }
  // As far as this window knows. `mtimeMs`: when it was written; undefined: it is gone
  async function knownFor(file, mtimeMs) {
    const { stamp, who } = written.get(file) || {};
    return writerOf(file) || (stamp && (await stamp) === (await stampOf(file).catch(() => undefined)) ? who : undefined) || (kept.wroteAt(file) === mtimeMs && mtimeMs !== undefined ? { by: "virtuoso" } : undefined);
  }
  // The command that was at work at this time, or the nearest one short before or after it
  function commandAt(time) {
    const far = ({ from, to }) => Math.max(from - time, time - to, 0);
    return commands.filter((one) => far(one) <= NEAR).reduce((best, one) => (best && far(best) < far(one) ? best : one), undefined);
  }
  const TITLES = { first: "First version here", hand: "Changed by hand", virtuoso: "New netlist from Virtuoso", program: "Changed by another program", agent: "Changed by the agent" };
  // These files are `changed`, of which `added` were in no version before. `isLater`: the netlist was not open here meanwhile
  async function makerOf(deck, { changed, added, isFirst, before }, isLater) {
    const times = await Promise.all(changed.map((file) => fs.promises.stat(file).then(({ mtimeMs }) => mtimeMs, () => undefined))), made = madeIn(await startOf(deck).catch(() => "")).replace(/ +/g, " "); // (`Mar  3`: as Git keeps it)
    const last = Math.min(Date.now(), Math.max(...times.map((time) => time ?? Date.now()))), known = (await Promise.all(changed.map((file, k) => knownFor(file, times[k])))).find(Boolean);
    const command = commandAt(last), isJoined = !isFirst && added.length === changed.length;
    const who = known || (isFirst ? { by: "first" } : isJoined ? { ...before, text: "", title: `${Words.names(added.map((file) => path.basename(file)), 3)} ${added.length > 1 ? "are parts" : "is a part"} of it now` }
      : made && before && made !== before.made ? { by: "virtuoso" } : command ? { by: "agent", title: "With a command", ...command } : { by: "program" });
    const { by, title = TITLES[isFirst && by === "hand" ? "first" : by], text = "", turn, asked } = who;
    return { by, name: NAMES[by], title, text: [text, isLater && !isFirst && "It was not open here at that time."].filter(Boolean).join("\n\n"), turn, asked, made, time: before && last < before.time ? Date.now() : last };
  }

  // The state that the files of a netlist have now. This can be asked for at any time: what is a version already is not another one. The answer is
  // `{ repository, version: the newest one, before, isNew }`; undefined: it could not be kept
  async function record({ deck, files }, isLater) {
    for (let k = 0; ; k++) {
      try {
        const repository = await versions.of(deck), told = await repository.add(files, (what) => makerOf(deck, what, isLater));
        fault = undefined;
        return { repository, ...told };
      } catch (e) {
        if (!e.isBusy || k > 30) return void failed(deck, e);
        await new Promise((done) => setTimeout(done, 300)); // (somebody is writing one of them)
      }
    }
  }
  function failed(deck, { message }) {
    fault = message;
    if (!hasWarned && !/is not there$/.test(message)) warn(`The history of ${path.basename(deck)} is not kept: ${message}`);
    hasWarned = true;
  }

  // ------------------------------------------------------------------------- what was different

  // What the newest version has changed in the circuit, in words. The engine has told it already if the drawing shows just that
  async function describe(engine) {
    const { repository, version, before, files } = open || {}, { since, changes } = now, isShown = before && changes && since && since.id === before.id && changes.version === now.version;
    if (!before || version.words || (engine.took > QUICK && !isShown)) return;
    const base = isBroken(before) ? (await repository.list(files, { most: 50 })).slice(1).find((one) => !isBroken(one)) : before;
    if (!base) return;
    const told = isShown ? changes : await sinceThen(base.id, (all) => engine.ask("since", ...all.flat()));
    if (!told.error) await keepWords(repository, version, told);
  }
  async function keepWords(repository, version, changes) {
    const { cells, new: added, gone, params, lines } = changes, few = { cells: cells.slice(0, 200).map(({ cell, was, rows, count, ports, defaults }) => ({ cell, was, rows: rows.slice(0, 200), count, ports, defaults })), new: added, gone, params, lines };
    version.words = Words.summary(changes);
    await repository.note(version.id, version.words, JSON.stringify(few).length < 2 ** 19 ? few : {});
  }
  // `act` gets the texts that the files had in a version, as the engine takes them: `[[file, its text], …]`. `of`: the netlist
  const sinceThen = (id, act, of = open) => of.repository.withTexts(id, of.files, act);
  // An engine that has read a version of it. It throws why nobody can read that
  const engineOf = (id, of = open) => sinceThen(id, async (all) => {
    const one = new Engine(tool, of.deck, () => {}, now.engine && now.engine.more, all), { error } = await one.ask("cells");
    if (!error) return one;
    one.dispose();
    throw new Error(error);
  }, of);

  // The versions of a small netlist that nobody has compared yet, such as the first ones of two that came at once: one after the other, while the list
  // is seen. `isAll`: somebody waits for all of them
  let filling, isSeen = false;
  const fill = (isAll) => (filling ||= compareAll(isAll).catch(() => {}).finally(() => (filling = undefined))); // (then they stay without)
  async function compareAll(isAll) {
    const of = open, isMine = () => (isSeen || isAll) && of && open && open.repository === of.repository && open.files === of.files;
    if (!isMine() || !now.engine || now.engine.took > QUICK) return;
    const { repository, files } = of, all = await repository.list(files, isAll ? {} : { most });
    for (let k = 0; k + 1 < all.length && isMine(); k++) {
      const base = all[k].words ? undefined : all.slice(k + 1).find((one) => !isBroken(one));
      if (!base) continue;
      const one = await engineOf(all[k].id, of).catch(({ message: fault }) => ({ fault })), told = one.fault ? {} : await sinceThen(base.id, (texts) => one.ask("since", ...texts.flat()), of).finally(() => one.dispose());
      if (one.fault) await repository.note(all[k].id, (all[k].words = [`${BROKEN}: ${one.fault}`]), {});
      else if (!told.error) await keepWords(repository, all[k], told);
      if (isMine()) await send();
    }
  }

  // ------------------------------------------------------------------------------ for the page

  // The versions of the netlist, the newest first. `isBroken`: nobody could read the netlist as it was then. (There are none when Git does not find them any
  // more, as when somebody has deleted them: the drawing does not wait for that)
  async function list(many) {
    if (!open || open.deck !== now.deck) return [];
    const all = await open.repository.list(open.files, { most: many }).catch(({ message }) => { fault = message; return []; });
    return all.map((one) => ({ ...one, isBroken: isBroken(one) }));
  }
  // Those of `most` entries. An entry has all of its versions, however many they are. `before`: the one that is older than all of them
  async function listed() {
    for (let many = 2 * most; ; many *= 4) {
      const all = await list(many);
      let count = 0;
      const end = all.findIndex((one, k) => !(k && isOneAnswer(all[k - 1], one)) && (++count > most || k > LOTS * most));
      if (end >= 0) return { versions: all.slice(0, end), isMore: true, before: all[end].id };
      if (all.length < many) return { versions: all, isMore: false };
    }
  }
  async function send() {
    const turn = ++sending, all = await listed(), { place } = (all.versions.length && open && open.repository) || {};
    if (turn === sending) view.tell({ type: "history", file: now.deck, isOff: !isOn(), fault, ...all, ...(place && { place, shortPlace: short(place) }) }); // (or another one is on its way)
  }
  // What has happened to one element of a cell: `[{ version, row }]`, the newest first. It can have had other names
  async function ofElement(cell, element) {
    if (!open) return [];
    await fill(true);
    const { repository, files } = open, [all, told] = await Promise.all([repository.list(files), repository.allChanges()]), low = (text = "") => text.toLowerCase(), found = [];
    let [own, name] = [low(cell), low(element)];
    for (const version of all) {
      const { cells = [] } = told.get(version.id) || {}, change = cells.find((one) => low(one.cell) === own), row = change && change.rows.find((one) => one.is !== "gone" && low(one.element) === name);
      if (row && !(row.is === "changed" && !Words.changes(row).length)) found.push({ version, row });
      if (row && row.is === "new") break;
      if (row && row.was) name = low(row.was);
      if (change && change.was !== undefined) own = low(change.was);
    }
    return found;
  }

  context.subscriptions.push(
    // The editor has written it just now. (When the agent writes there, it has said so)
    vscode.workspace.onDidSaveTextDocument(async ({ uri: { scheme, fsPath: file } }) => {
      const who = scheme === "file" && isOn() ? writerOf(file) : { isNone: true };
      if (who && !who.isLate) return;
      written.set(file, { stamp: stampOf(file).catch(() => undefined), who: who ? { ...who, text: [who.text, "It was saved by hand, with other changes."].filter(Boolean).join("\n\n") } : { by: "hand" } });
      writing.delete(file);
      const one = await netlistWith(file); // (the one that is open can be large, and it takes some time until it is read)
      if (one) record(one);
    }),
    vscode.workspace.onDidChangeConfiguration((e) => e.affectsConfiguration("circuit.history") && now.engine && read(now.engine).then(() => after(now.engine))));

  // The netlist that is open was read, by this engine. The answer is that of `record`
  async function read(engine) {
    const deck = now.deck, isLater = deck !== last;
    last = deck;
    if (!isOn()) {
      open = undefined;
      return void send();
    }
    if (!open || open.deck !== deck) [open, most] = [undefined, MANY];
    const files = await filesOf(deck), told = await record({ deck, files }, isLater);
    if (engine !== now.engine) return undefined; // (it was read again meanwhile)
    open = told && { deck, files, ...told };
    if (!told) send();
    return told;
  }
  // The same, and what is different is shown: all that takes longer comes now
  async function after(engine) {
    await describe(engine).catch(() => {}); // (it is read again just now: then the next one tells it)
    await send();
    fill();
  }

  function done(file) {
    written.set(file, { stamp: stampOf(file).catch(() => undefined), who: writing.get(file) });
    writing.delete(file);
  }

  return {
    read, after, list, send, sinceThen, engineOf, ofElement,
    // The text that a file had in a version of a netlist
    textOf: async (deck, id, file) => (await versions.of(deck)).text(id, file),
    differenceOf: async (deck, was, id, file) => (await versions.of(deck)).difference(was, id, file),
    // Has the netlist the same text now as in this version of it?
    isAsIn: async (id) => open !== undefined && open.repository.isSame(id, open.version.id, open.files),
    // For the agent: what is different in the circuit now from a version, as the engine tells it; and what in the files between two versions, of each not more
    // than `most` letters
    async changesSince(id) { return open ? sinceThen(id, (all) => now.engine.ask("since", ...all.flat())) : { error: "its history is not kept" }; },
    textsOf: (was, id, most) => open.repository.changesSince(was, id, open.files, most),
    get open() { return open && open.deck === now.deck ? open : undefined; },
    more() {
      most += 4 * MANY;
      return send();
    },
    // `is`: the person sees the list now
    look(is) {
      isSeen = is;
      fill();
    },
    // It was changed, and nobody can read it now. The answer is that version. (There is none while the netlist is away)
    async broken(why) {
      const told = open && open.deck === now.deck && fs.existsSync(now.deck) && (await record(open));
      if (!told) return undefined;
      Object.assign(open, told);
      if (told.before && !told.version.words) {
        await told.repository.note(told.version.id, [`${BROKEN}: ${why}`], {});
        await send();
      }
      return told.version;
    },

    // ---- who writes here

    // `act` writes these files of the netlist that is open. All of that is one version, from `who`: `{ by, title, text, turn, asked }`. The answer is
    // the version that the netlist was before, with what these files had. (It is not written if that cannot be kept)
    async write(files, who, act) {
      const one = { ...open, files: [...new Set([...open.files, ...files])] }, had = await record(one);
      if (!had) throw new Error(`the state that it has now cannot be kept: ${fault}`);
      for (const file of files) writing.set(file, { ...who, from: Date.now() });
      try {
        await act();
        return had.version;
      } finally {
        await record(one);
        for (const file of files) done(file);
      }
    },

    // The agent is to write this file. What others have changed until now is a version of its own
    async begin(file, who) {
      if (!isOn()) return;
      const one = await netlistWith(file);
      if (one) await record(one);
      writing.set(file, { ...who, of: one, from: Date.now() });
    },
    // It is written. `isLate`: not yet: the person has other changes in the editor that are not saved
    async end(file, { isLate } = {}) {
      const one = writing.get(file);
      if (!one) return;
      if (isLate) return void (one.isLate = true);
      const of = one.of || (await netlistWith(file)), told = of && (await record(of)); // (it can be a new one)
      if (told && told.isNew && told.before && of.deck !== now.deck) elsewhere(of.deck);
      done(file);
    },
    // A command of the agent is at work: what is different in a file then is from it. `about`: `{ title, text, turn, asked }`. The answer ends it. `isTold`:
    // all that it has written was told with `begin`, so nothing else is from it
    command(about) {
      const one = { ...about, from: Date.now(), to: Infinity };
      commands.push(one);
      commands.splice(0, commands.length - 50);
      return (isTold) => {
        one.to = Date.now();
        if (isTold && commands.includes(one)) commands.splice(commands.indexOf(one), 1);
      };
    },
  };
}

module.exports = { historyOf, nameOf, sinceOf, stepsOf };
