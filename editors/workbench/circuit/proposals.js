// What somebody proposes: a change of the netlist, or a new one. It is drawn in place of the netlist until it is decided.
const fs = require("fs");
const path = require("path");
const { Engine } = require("./client");
const { homeOf, draftOf } = require("./drawing");
const { COMMAND, isCalledNetlist, whyNot, withTexts } = require("./files");

const isNothing = (all) => all && !all.cells.length && !all.new.length && !all.gone.length;

// `openNetlist`: opens another one
function proposalsOf({ context, now, tool, view, lists, drawing, recent, openNetlist }) {
  // A change of the netlist that somebody proposes, or a new netlist, is drawn before it is written: the engine reads it with the
  // new texts in place of the files. The page and the lists show that, and all else goes on with the netlist as it is.
  //
  // `by` tells of it: `{ id, texts, decide, showText, hideText, isDecided }`. `texts()` gives the new texts, `{ file: text }`, each time
  // that the netlist was read again, or undefined when they do not fit any more. `decide(is)`: the person has answered in the
  // drawing; `isDecided`: nobody is asked, and it is written in a moment.
  // The answer is what is different: `{ changes, checks, was }`, with the checks of both; for a new netlist `{ isNew, top, simulation }`,
  // what is in it and what it simulates; or `{ why }` it cannot be told
  async function propose(by) {
    const asked = now.engine, texts = (await by.texts()) || {}, names = Object.keys(texts), [name] = names;
    if (!names.length) return { why: "it does not fit the text" };
    const next = names.some((one) => now.files.has(one)) ? await asChange(texts) : names.length === 1 && !fs.existsSync(name) && (isCalledNetlist(name) || COMMAND.test(texts[name])) && !whyNot(texts[name]) ? await asNew(name, texts) : { why: "it is not in the netlist that is open" };
    if (next.why) return next;
    if (asked !== now.engine) { // (it was read again meanwhile)
      if (next.engine) next.engine.dispose();
      return propose(by);
    }
    const { changes: all, checks, was, isNew, top, simulation } = next, facts = { changes: all, checks, was, isNew, top, simulation };
    if (isNothing(all)) return facts; // the circuit is the same
    const old = now.draft, isAgain = old && old.id === by.id, { at, what } = await startOfDraft(next, (old && !old.isNew ? old : now).level || now.top), first = await next.ask("children", at);
    if (asked !== now.engine) return propose(by);
    if (old && old.engine) old.engine.dispose();
    now.draft = { ...next, by, id: by.id, changed: names, version: `${now.version} ${by.id} ${Date.now()}`, level: { ...first, file: first.file || next.deck }, isDone: isAgain && old.isDone };
    if (all) now.draft.changes = { ...all, version: now.draft.version };
    if (by.isDecided && !isAgain) await endProposal(by.id, true);
    lists.show();
    drawing.arrive({ what: isAgain ? undefined : what, isFromText: true });
    return facts;
  }
  async function proposeAgain() {
    const { by } = now.draft, { why, changes: all } = await propose(by);
    if ((why || isNothing(all)) && now.draft && now.draft.by === by) await endProposal(by.id);
  }

  async function asChange(texts) {
    const asked = now.engine, changes = await withTexts(texts, (all) => asked.ask("propose", ...all.flat()));
    if (changes.error) return { why: changes.error };
    const ask = (...question) => (question[0] === "was" ? asked.ask(...question.slice(1)) : asked.ask("would", ...question));
    // (the values of the simulation stay, or the drawing would be another one; some of the checks look at them)
    const read = now.result && (await ask("results", now.result.file)), point = read && !read.error && read.open !== now.result.open ? await ask("point", now.result.open) : read;
    const [was, checks, cells, top] = await Promise.all([asked.ask("checks"), ask("checks"), ask("cells"), ask("children", "")]);
    return { changes, was, checks, cells, ask, deck: now.deck, home: homeOf(top), result: point && !point.error ? { ...now.result, ...point } : undefined };
  }
  async function asNew(file, texts) {
    const own = await withTexts(texts, async (all) => { const one = new Engine(tool, file, () => {}, [], all); await one.ask("cells"); return one; }), ask = (...question) => own.ask(...question);
    const [checks, cells, top, simulation] = await Promise.all([ask("checks"), ask("cells"), ask("children", ""), ask("simulation")]);
    if (!top.error && top.elements.length) return { isNew: true, engine: own, checks, cells, top, simulation, ask, deck: file, home: homeOf(top) };
    own.dispose();
    return { why: top.error || "there is nothing to draw in it" };
  }
  // Where one sees it: at the level that is open, if its cell is different, and else at the first one that is
  async function startOfDraft({ isNew, changes: all, ask, home: first }, on) {
    if (isNew) return { at: first || "" };
    const { definition } = await ask("children", on.path), here = definition !== undefined && all.cells.find((c) => c.definition === definition), cell = here || all.cells[0], other = all.new.find((c) => c.path);
    if (!cell) return { at: other ? other.path : on.path };
    const parts = cell.rows.filter((r) => /^(changed|new)$/.test(r.is));
    return { at: here ? on.path : cell.path, what: parts.length > 0 && parts.length < 4 ? { part: parts[0].element } : undefined };
  }

  // It is over: the netlist is shown again. `isWanted`: it is written now, so it stays until the netlist has it
  async function endProposal(id, isWanted) {
    const one = now.draft;
    if (!one || one.id !== id) return;
    if (isWanted && !one.isDone) {
      one.isDone = true;
      one.timer = setTimeout(() => endProposal(id), 20000); // (nobody has written it)
      return view.tell({ type: "draft", draft: draftOf(one) });
    }
    if (isWanted) return;
    leaveDraft();
    lists.show();
    if (now.level) return drawing.go(await drawing.placeAgain() || now.home || "", { again: true });
    view.title = "Circuit";
    recent.send(); // (nothing was open before)
  }
  function leaveDraft() {
    const one = now.draft;
    now.draft = undefined;
    clearTimeout(one.timer);
    if (one.engine) one.engine.dispose();
    else {
      now.engine.ask("propose"); // (it can forget it)
      if (one.level) now.place = one.level.path; // the person can have gone elsewhere in it
    }
  }
  // A new netlist that was proposed is there now. It is opened when nobody is at work any more: until then the questions are
  // about the one that is open
  async function openDraft(isIdle) {
    const one = now.draft;
    if (!one || !one.isNew || !fs.existsSync(one.deck)) return;
    clearTimeout(one.timer);
    if (!isIdle) return void view.tell({ type: "draft", draft: draftOf(Object.assign(one, { isDone: true, isSaved: true })) });
    const from = now.level && { file: now.deck, at: now.level.path };
    await openNetlist(one.deck, one.level.path);
    if (now.deck !== one.deck || !from) return;
    now.before = from;
    view.tell({ type: "from", from: path.basename(from.file) });
  }

  context.subscriptions.push({ dispose: () => now.draft && now.draft.engine && now.draft.engine.dispose() });
  return { propose, again: proposeAgain, end: endProposal, leave: leaveDraft, openDraft };
}

module.exports = { proposalsOf };
