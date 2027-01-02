// The netlist that is open is compared with another version of it: with another file, or with an
// earlier state of its own (history.js).
//
// What the agent, Virtuoso or another program has changed is shown by itself, until the person says
// that they have seen it. What they change by hand they know. The agent can change a netlist many
// times for one question. Each of these changes is in the history, but the drawing shows all of
// them in one go, when the agent is done: what is different now from before the question. Until
// then a line says that it is at work.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { fail, inform } = require("./boxes");
const { ENDINGS, short, startOf, whyNot } = require("./files");
const { nameOf, sinceOf } = require("./history");
const Words = require("./media/words");

// ms that a netlist takes to be read: a larger one is compared with its own past only when the
// person wants to see it, or when the agent is done
const QUICK = 1500;
const LATE = 6000; // ms: the answer for the terminal does not wait longer for a comparison
// ms: what another program changes with no longer pause than that belongs together
const PAUSE = 600000;
const LONG = 200000; // letters: nobody reads more of a difference in a terminal
const MANY = 200; // versions that are looked through at first
const IS_OWN = /^(hand|back|first)$/; // who it was: the person knows of it
const NOTHING = { texts: {}, files: [] };
const isNothing = (all) =>
  [all.cells, all.new, all.gone, all.params, all.lines].every((one) => !one.length);

// `openFirst`: asks for a netlist when none is open. `watch`: looks after the files of the netlist,
// and after the other version
function comparisonOf({ now, view, drawing, proposals, history, kept, openFirst, watch }) {
  let deck;
  let seen; // the netlist that was read last, and the id of its newest version then
  // Has something changed in this netlist since the person has agreed with it? That is kept until
  // they do, also when the program ends meanwhile
  const isUnseen = (file) => Boolean(kept.seenOf(file).isUnseen);
  const keepUnseen = (file, is) => isUnseen(file) !== is && kept.keepSeen(file, { isUnseen: is });
  // what the agent does for one question of the person, `{ turn, hasShown: on its way it has shown
  // a comparison with another file }`
  let work;
  let turn = 0; // what was asked for last counts

  // ----------------------------------------------------------------------- with another file

  // `file`: the other version; without one the user chooses it. `again`: one of the two was read
  // again. `isShown`: the agent shows it, and so it gives way to what the agent has changed in the
  // end. One that the person wants does not
  async function compare(file, { again, isShown } = {}) {
    if (!now.engine) {
      return openFirst("First open the netlist, then choose the version to compare it with.");
    }
    if (!file) {
      const [picked] =
        (await vscode.window.showOpenDialog({
          title: `Choose the Version to Compare ${path.basename(now.deck)} With`,
          openLabel: "Compare",
          defaultUri: vscode.Uri.file(path.dirname(now.other || now.deck)),
          filters: { "All files": ["*"], Netlists: ENDINGS },
        })) || [];
      if (!picked) return;
      file = picked.fsPath;
    }
    const name = path.basename(file);
    const asked = now.engine;
    const what = `${path.basename(now.deck)} was not compared with ${name}`;
    const say = async (why, more) => {
      view.tell({ type: "say", text: what });
      if (
        await vscode.window.showErrorMessage(
          `${what}: ${why}${more ? `. ${more}` : ""}`,
          "Choose Another File",
        )
      ) {
        compare();
      }
    };
    if (file === now.deck) return say("it is the netlist that is open");
    if (!again) {
      if (now.draft) await proposals.end(now.draft.id);
      view.open();
      view.tell({ type: "say", text: `Comparing with ${name} …` });
    }
    if (work && !again) work.hasShown = Boolean(isShown);
    const why = whyNot(await startOf(file).catch(() => ""));
    if (why) return again ? undefined : say(...why); // (it is being written)
    const answer = await view.working(`Comparing with ${name}`, () => asked.ask("compare", file));
    if (asked !== now.engine) return;
    if (answer.error) return again ? undefined : say(answer.error);
    turn++;
    [now.other, now.since, now.changes] = [
      file,
      undefined,
      { ...answer, name, place: short(path.dirname(file)), version: now.version },
    ];
    watch();
    if (!again) drawing.tellChanges(true);
  }
  async function stop() {
    turn++;
    if (now.engine) now.engine.ask("compare"); // (it can forget it)
    [now.other, now.since, now.changes] = [];
    watch();
    const [all, k] = isUnseen(now.deck) ? await find(baseOf) : [[], -1];
    if (k > 0) await renew(sinceOf(all, k));
    drawing.tellChanges();
  }

  // ------------------------------------------------------- with an earlier state of its own

  // `now.since`, for the page: the version that the netlist is compared with, and what has happened
  // since then (`sinceOf` of history.js). `isAsked`: the person wants to compare with it, with
  // `was` and `of` as in `withVersion`; `isWork`: the agent has not done yet; `isNotice`: nothing
  // was compared; `fault`: why nobody can read the netlist now

  // The versions, the newest first, and the place `of(all)` in them; -1: there is none. `of`
  // answers with the number of all when that place is behind them: then more are listed. (An agent
  // that works for hours can make hundreds of versions for one question)
  async function find(of) {
    for (let most = MANY + (now.since ? now.since.steps.length : 0); ; most *= 4) {
      const all = await history.list(most);
      const k = of(all);
      if (k < all.length || all.length < most) return [all, k < all.length ? k : -1];
    }
  }
  const placeIn = (all, is) => {
    const k = all.findIndex(is);
    return k < 0 ? all.length : k;
  };
  // The place in `all` of the version that the newest one is compared with: it is before all that
  // belongs together. That is what the agent has done for one question, `turn`, or what another
  // program has changed in a row; and nothing is older than what the person has agreed with
  function baseOf(all, turn) {
    const from = all.findIndex(({ by }) => !IS_OWN.test(by));
    const one = turn ? { by: "agent", turn } : all[from];
    if (!one) return all.length;
    let last =
      one.by === "agent" && one.turn
        ? all.findLastIndex(({ by, turn }) => by === "agent" && turn === one.turn)
        : from;
    if (last < 0) return -1;
    while (
      one.by === "program" &&
      (all[last + 1] || {}).by === "program" &&
      all[last].time - all[last + 1].time < PAUSE
    ) {
      last++;
    }
    const { agreed } = kept.seenOf(now.deck);
    return placeIn(all, ({ id, isBroken }, k) => (k > last || id === agreed) && !isBroken);
  }

  // The netlist was read, and `told` is what the history has of it now
  async function follow(told) {
    const isGone = now.other !== undefined && !fs.existsSync(now.other);
    if (isGone) {
      // (somebody has deleted it: so what has changed in the netlist itself is told again)
      inform(
        `${path.basename(now.other)} is not there any more, so ${path.basename(now.deck)} is not compared with it.`,
      );
      [now.other, now.changes] = [];
      watch();
    }
    const { version } = told || {};
    const isFirst = deck !== now.deck;
    const isNew = version && (isFirst ? told.isNew : version.id !== seen);
    // (another one was open before, or the program was closed)
    const isBack = (isFirst || isGone) && isUnseen(now.deck);
    [deck, seen] = [now.deck, version && version.id];
    if (version && isNew && !IS_OWN.test(version.by)) keepUnseen(deck, true);
    if (now.other) return compare(now.other, { again: true });
    let { since } = now;
    const own = ++turn;
    if (version && (isNew || isBack)) {
      const isOwn = IS_OWN.test(version.by);
      const goesOn = since && (since.isAsked || since.isWork || isOwn);
      const [all, k] =
        goesOn || isBack || !isOwn
          ? await find((all) => (goesOn ? placeIn(all, ({ id }) => id === since.id) : baseOf(all)))
          : [[], -1];
      if (k > 0) since = sinceOf(all, k, goesOn && { isAsked: since.isAsked, was: since.was });
    }
    return own === turn && since ? renew(since, { isLater: isFirst && !isBack }) : undefined;
  }
  // Each engine has to be told of it anew. `isLater`: nobody has asked for it, and the person has
  // just opened the netlist: a line says that it was changed. `isWanted`: somebody waits for it,
  // however long it takes. The answer is why it cannot be compared
  async function renew({ isWork, isNotice, fault, ...since }, { isLater, isWanted } = {}) {
    const { engine } = now;
    const own = ++turn;
    if (!engine) return undefined;
    if (!history.open) return void ([now.since, now.changes] = []); // (it is not kept any more)
    if (!since.isAsked && work && since.steps.some((one) => one.turn === work.turn)) {
      return void ([now.since, now.changes] = [{ ...since, isWork: true }]);
    }
    if (!since.isAsked && now.unread) {
      return void ([now.since, now.changes] = [{ ...since, fault: now.unread }]);
    }
    if (!since.isAsked && !isWanted && (isLater || engine.took > QUICK)) {
      // (that takes no time: when somebody has taken all of it back, there is nothing to say)
      const isSame = await history.isAsIn(since.id).catch(() => false);
      if (engine !== now.engine || own !== turn) return undefined;
      if (isSame) keepUnseen(now.deck, false);
      return void ([now.since, now.changes] = isSame ? [] : [{ ...since, isNotice: true }]);
    }
    const answer = await history
      .sinceThen(since.id, (all) => engine.ask("before", ...all.flat()))
      .catch((e) => ({ error: e.message }));
    if (engine !== now.engine || own !== turn) return undefined;
    if (!answer.error && !since.isAsked && isNothing(answer)) keepUnseen(now.deck, false);
    if (answer.error || (!since.isAsked && isNothing(answer))) [now.since, now.changes] = [];
    else {
      [now.since, now.changes] = [since, { ...answer, name: nameOf(since), version: now.version }];
      // (then the history can have words for it, too)
      if (engine.took > QUICK) history.after(engine).catch(() => {});
    }
    return answer.error;
  }
  // The person wants to see what is different from this version. (The line that only says that
  // something has changed asks for the same). `was`: as in past.js, for the way back. `of`: what
  // they want to see is the newest version, `{ id, was }`, and `id` is the one before it
  async function withVersion(id, { was, of } = {}) {
    const all = history.open ? await history.list() : [];
    const k = all.findIndex((one) => one.id === id);
    // (else it is asked for in the history)
    const isOld = !of && !now.draft && now.since && now.since.isNotice && now.since.id === id;
    if (k < 0) return;
    if (now.draft) await proposals.end(now.draft.id);
    view.open();
    view.tell({ type: "say", text: `Comparing with ${nameOf(all[k])} …` });
    const had = [now.since, now.changes];
    const why = await view.working("Comparing", () =>
      renew(sinceOf(all, k, isOld ? {} : { isAsked: true, was, of }), { isWanted: true }),
    );
    if (!why) {
      now.other = undefined;
      watch();
      if (!now.changes) {
        view.tell({ type: "say", text: "The circuit is as it was: only the text is different." });
      }
      return drawing.tellChanges(true);
    }
    [now.since, now.changes] = had;
    fail(`The netlist was not compared with ${nameOf(all[k])}: ${why}`);
  }

  // ------------------------------------------------------------------ what the agent does

  // The agent has done what it was asked for: all that it has changed is shown. The answer is that
  // for the terminal: `{ words: what is different in the circuit, texts: what is different in its
  // files, { file: { type, content | unified_diff } }, files: those that it knows this of }`. In
  // place of `words` it can have `fault`, why nobody can read the netlist now; or neither, when
  // that takes longer
  async function over({ turn: id, hasShown }) {
    const [all, k] = history.open ? await find((all) => baseOf(all, id)) : [[], -1];
    const { engine, since } = now;
    if (k <= 0) {
      if (since && since.isWork) {
        [now.since, now.changes] = [];
        drawing.tellChanges();
      } // (somebody has deleted the history meanwhile)
      return NOTHING;
    }
    const base = all[k].id;
    const { repository, files } = history.open;
    // (else the person looks at another comparison)
    const isOwn = hasShown || (!now.other && !(since && since.isAsked));
    if (hasShown) {
      now.other = undefined;
      watch();
    }
    const inCircuit = (async () => {
      if (isOwn) {
        await renew(sinceOf(all, k), { isWanted: true });
        drawing.tellChanges(true);
      }
      if (now.unread) return { fault: now.unread };
      const told =
        (isOwn && now.since && now.since.id === base && now.changes) ||
        (await history.sinceThen(base, (texts) => engine.ask("since", ...texts.flat())));
      if (!told.cells) return {};
      // (if all of these versions are from this turn, the history has the sum of them with the last
      // one)
      if (k > 1 && all.slice(0, k).every(({ by, turn }) => by === "agent" && turn === id)) {
        repository
          .together(all[0].id, k, Words.summary(told))
          .then(history.send)
          .catch(() => {});
      }
      return { words: isNothing(told) ? [] : Words.summary(told) };
    })().catch(() => ({}));
    const texts = await repository.changesSince(base, all[0].id, files, LONG);
    return {
      ...(await Promise.race([inCircuit, new Promise((done) => setTimeout(() => done({}), LATE))])),
      texts,
      files,
    };
  }

  // The person has seen it
  function agree() {
    kept.keepSeen(now.deck, { agreed: seen, isUnseen: false });
    return stop();
  }

  return {
    follow,
    withVersion,
    agree,
    compare: (file) => compare(file),
    show: (file) => compare(file, { isShown: true }),
    // No comparison any more. After one that the person has asked for there can be something that
    // they have not seen yet
    end: () => (now.other || (now.since && now.since.isAsked) ? stop() : agree()),
    // The agent begins with what the person has asked for, `{ turn }`. The answer is to be called
    // when it is done, and answers as `over`
    begin(about) {
      work = about;
      return async (settled) => {
        await settled();
        if (work === about) work = undefined;
        return over(about).catch(() => NOTHING); // (the history is not there any more)
      };
    },
    get isAtWork() {
      return work !== undefined;
    },
    // The agent has changed a netlist that is not open: that is shown when it is
    wait: (one) => void keepUnseen(one, true),
  };
}

module.exports = { comparisonOf, isNothing };
