// What is drawn in place of the netlist: what somebody proposes, a change of it or a new one, until
// it is decided; and an earlier version of it (past.js), until the person goes on.
const fs = require("fs");
const path = require("path");
const { Engine } = require("./client");
const { homeOf, draftOf } = require("./drawing");
const { isNewNetlist, startOf, withTexts } = require("./files");

const isNothing = (all) =>
  // (the drawing has nothing of the commands)
  all && [all.cells, all.new, all.gone, all.params].every((one) => !one.length);

// `openNetlist`: opens another one
function proposalsOf({ context, now, tool, view, lists, drawing, recent, openNetlist }) {
  // A change of the netlist that somebody proposes, or a new netlist, is drawn before it is
  // written: the engine reads it with the new texts in place of the files. The page and the lists
  // show that, and all else goes on with the netlist as it is.
  //
  // `by` tells of it: `{ id, texts, decide, showText, hideText }`. `texts()` gives the new texts,
  // `{ file: text }`, each time that the netlist was read again, or undefined when they do not fit
  // any more. `decide(is)`: the person has answered in the drawing. `reason`: why it is proposed.
  // The answer is why it is not drawn
  async function propose(by) {
    const asked = now.engine;
    const texts = (await by.texts()) || {};
    const names = Object.keys(texts);
    const [name] = names;
    if (!names.length) return "it does not fit the text";
    const next = names.some((one) => now.files.has(one))
      ? await asChange(texts)
      : names.length === 1 && !fs.existsSync(name) && isNewNetlist(name, texts[name])
        ? await asNew(name, texts)
        : { why: "it is not in the netlist that is open" };
    if (next.why) return next.why;
    if (asked !== now.engine) {
      // (it was read again meanwhile)
      if (next.engine) next.engine.dispose();
      return propose(by);
    }
    if (isNothing(next.changes)) return "the circuit is the same";
    return (await put(by, next, names, () => asked === now.engine)) ? undefined : propose(by);
  }
  // From now on `next` is drawn in place of the netlist, if `isStill()` then. `changed`: the files
  // that have another text in it. A proposal comes back after an earlier version
  async function put(by, next, changed, isStill) {
    const old = now.draft;
    const isAgain = old && old.id === by.id;
    const { at, inView } = await startOfDraft(
      next,
      (old && !old.isNew ? old : now).level || now.top,
    );
    const first = await next.ask("children", at);
    if (!isStill()) {
      if (next.engine) next.engine.dispose();
      return false;
    }
    if (old && old.engine) old.engine.dispose();
    const version = `${now.version} ${by.id} ${Date.now()}`;
    const under = next.past && old ? (old.past ? old.under : !old.isDone && old.by) : undefined;
    now.draft = {
      ...next,
      by,
      id: by.id,
      under,
      changed,
      version,
      level: { ...first, file: first.file || next.deck },
      isDone: isAgain && old.isDone,
      ...(next.changes && { changes: { ...next.changes, version } }),
    };
    lists.show();
    drawing.arrive({ inView: isAgain ? undefined : inView, isFromText: true });
    return true;
  }
  // The netlist was read again
  async function proposeAgain() {
    const { by, isNew, past } = now.draft || {};
    const why = by && !isNew && !past && (await propose(by));
    if (why && now.draft && now.draft.by === by) await endProposal(by.id);
  }

  async function asChange(texts) {
    const asked = now.engine;
    const changes = await withTexts(texts, (all) => asked.ask("propose", ...all.flat()));
    if (changes.error) return { why: changes.error };
    const ask = (...question) =>
      // (`was`: about the netlist as it is)
      question[0] === "was" ? asked.ask(...question.slice(1)) : asked.ask("would", ...question);
    // (the values of the simulation stay, or the drawing would be another one; some of the checks
    // look at them)
    const read = now.result && (await ask("results", now.result.file));
    const point =
      read && !read.error && read.open !== now.result.open
        ? await ask("point", now.result.open)
        : read;
    const [checks, cells, top] = await Promise.all([
      ask("checks"),
      ask("cells"),
      ask("children", ""),
    ]);
    return {
      changes,
      checks,
      cells,
      ask,
      deck: now.deck,
      home: homeOf(top),
      result: point && !point.error ? { ...now.result, ...point } : undefined,
    };
  }
  async function asNew(file, texts) {
    const own = await withTexts(texts, async (all) => {
      const one = new Engine(tool, file, () => {}, [], all);
      await one.ask("cells");
      return one;
    });
    const ask = (...question) => own.ask(...question);
    const [checks, cells, top, files] = await Promise.all([
      ask("checks"),
      ask("cells"),
      ask("children", ""),
      ask("files"),
    ]);
    if (!top.error && top.count) {
      return {
        isNew: true,
        isBench: await isBench(file, files, top, ask),
        includes: files,
        engine: own,
        checks,
        cells,
        ask,
        deck: file,
        home: homeOf(top),
      };
    }
    own.dispose();
    return { why: top.error || "there is nothing to draw in it" };
  }
  // A testbench for the netlist that is open includes this one, or uses a cell of it: from another
  // file, or from one that is still to come, and perhaps inside of a cell of its own. (With this
  // cell in its own text it is another version of the circuit. A cell of a library that both
  // include counts only when it is all that is there: what is built from several of them is a new
  // circuit)
  async function isBench(file, files, top, ask) {
    const lower = (name) => String(name).toLowerCase();
    const known = new Set(now.rows.filter((one) => !one.device).map(({ cell }) => lower(cell)));
    const looked = new Set();
    async function uses({ path: at, elements = [] }, isTop) {
      const blocks = elements.filter((e) => e.kind === "instance" && !e.device);
      for (const [cell, e] of new Map(blocks.map((e) => [lower(e.cell || e.model), e]))) {
        const isKnown = known.has(cell);
        if (isKnown && !e.cell) return true;
        if (!e.cell || (!isKnown && looked.has(cell))) continue;
        looked.add(cell);
        const one = await ask("children", at ? `${at}.${e.name}` : e.name);
        if (
          isKnown
            ? one.file !== file && (!now.files.has(one.file) || (isTop && blocks.length === 1))
            : one.file === file && (await uses(one))
        ) {
          return true;
        }
      }
      return false;
    }
    return files.includes(now.deck) || uses(top, true);
  }
  // Where one sees it: at the level that is open, if its cell is different, and else at the first
  // one that is
  async function startOfDraft(
    { isNew, changes: { cells, new: added } = { cells: [], new: [] }, ask, home: first },
    on,
  ) {
    if (isNew) return { at: first || "" };
    const { definition, error } = await ask("children", on.path);
    const here = definition !== undefined && cells.find((c) => c.definition === definition);
    const cell = here || cells[0];
    const other = added.find((c) => c.path);
    if (!cell) return { at: other ? other.path : error ? first || "" : on.path };
    const parts = cell.rows.filter((r) => /^(changed|new)$/.test(r.is));
    return {
      at: here ? on.path : cell.path,
      inView: parts.length > 0 && parts.length < 4 ? { part: parts[0].element } : undefined,
    };
  }

  // It is over: the netlist is shown again. `isWanted`: it is written now, so it stays until the
  // netlist has it
  async function endProposal(id, isWanted) {
    const one = now.draft;
    const { under } = one || {};
    if (under && under.id === id) one.under = undefined;
    if (!one || one.id !== id) return;
    if (isWanted && !one.isDone) {
      one.isDone = true;
      one.timer = setTimeout(() => endProposal(id), 20000); // (nobody has written it)
      return view.tell({ type: "draft", draft: draftOf(one) });
    }
    if (isWanted) return;
    leaveDraft();
    lists.show();
    if (under && !(await propose(under))) return;
    if (now.level) {
      return drawing.go((await drawing.placeAgain()) || now.home || "", { again: true });
    }
    view.title = "Circuit";
    recent.send(); // (nothing was open before)
  }
  function leaveDraft() {
    const one = now.draft;
    now.draft = undefined;
    clearTimeout(one.timer);
    if (one.engine) one.engine.dispose();
    else now.engine.ask("propose"); // (it can forget it)
    // the person can have gone elsewhere in it
    if (one.level && !one.isNew) now.place = one.level.path;
    if (one.past) one.by.hideText();
  }
  // A new netlist that was proposed is there now. It is opened when nobody is at work any more:
  // until then the questions are about the one that is open. A testbench for that one is not
  // opened: the person wants to go on with what it is about
  async function openDraft(isIdle) {
    const one = now.draft;
    if (!one || !one.isNew || !fs.existsSync(one.deck)) return;
    if (one.isBench) return endProposal(one.id);
    clearTimeout(one.timer);
    if (!isIdle) {
      return void view.tell({
        type: "draft",
        draft: draftOf(Object.assign(one, { isDone: true, isSaved: true })),
      });
    }
    await goOn(one.deck, one.level.path);
  }
  // New netlists that somebody has written without a question, in this order, and is done now. So
  // nothing of them was drawn yet. The last one that is a circuit of its own (see `openDraft`), and
  // no part of another one, is opened
  async function openNew(files) {
    const { engine } = now;
    const all = [];
    // (it is open, or it is a part of what is open)
    if (files.some((file) => now.files.has(file))) return;
    for (const file of files.slice(-20)) {
      const text = await startOf(file).catch(() => undefined);
      // (it can be gone by now)
      const one = text !== undefined && isNewNetlist(file, text) ? await asNew(file, {}) : {};
      if (!one.engine) continue;
      one.engine.dispose();
      all.push(one);
    }
    const one = all.findLast(
      ({ deck, isBench }) =>
        !isBench &&
        !all.some(({ deck: other, includes }) => other !== deck && includes.includes(deck)),
    );
    // (else the person has opened something just now)
    if (one && engine === now.engine && !now.coming && !now.draft) await goOn(one.deck);
  }
  // Opens it, with the way back to the netlist that is open until then
  async function goOn(file, at) {
    const from = now.level && { file: now.deck, at: now.level.path };
    await openNetlist(file, at);
    if (now.deck !== file || !from) return;
    now.before = from;
    view.tell({ type: "from", from: path.basename(from.file) });
  }

  context.subscriptions.push({
    dispose: () => now.draft && now.draft.engine && now.draft.engine.dispose(),
  });
  return {
    propose,
    put,
    again: proposeAgain,
    end: endProposal,
    leave: leaveDraft,
    openDraft,
    openNew,
  };
}

module.exports = { proposalsOf };
