// What is in front: the level of the netlist that is open, or of what somebody proposes. The page draws it (view.js), and the lists
// on the left mark it.
const path = require("path");

const above = (at) => at.slice(0, Math.max(0, at.lastIndexOf(".")));
const titleOf = ({ deck: file, level: { path: at, top, cell } }) => (!at ? path.basename(file) : at === top ? cell : `${at.split(".").pop()} : ${cell}`);
// In a netlist of definitions alone: its largest top cell
const homeOf = (top) => (top.definitions && top.elements.length ? top.elements.reduce((most, cell) => (most.mosfets >= cell.mosfets ? most : cell)).name : undefined);
const draftOf = ({ id, isNew, isDone, isSaved }) => ({ id, isNew, isDone, isSaved }); // (for the page)

// `moved`: other plugins are told there that the person goes elsewhere. `renewed`: the netlist was read again, and its level is there
function drawingOf({ now, view, lists, moved, renewed }) {
  let told; // the differences that the page has
  function send(more) {
    const { deck: file, level: on, version, result, changes, checks } = now.shown, from = now.draft ? now.draft.isNew && now.deck : now.before && now.before.file;
    // (a flat netlist has no drawing, and its elements would keep the page busy for half a minute)
    const count = on.elements.length, level = count > 100000 ? { ...on, elements: [], count } : { ...on, count };
    view.tell({ type: "level", level, deck: path.basename(file), file, version, extra: now.engine && now.engine.more, result, state: { deck: now.deck, at: now.draft && now.draft.isNew ? now.place : on.path }, from: from ? path.basename(from) : undefined, draft: now.draft && draftOf(now.draft), ...(changes !== told && { changes: changes || null, checks }), ...more });
    told = changes;
  }

  // Selects `what` in the open level, for the text
  function select(what) {
    if (view.isReady) view.tell({ type: "select", what });
    else view.wanted = { what, isFromText: true };
  }

  // Opens the level `at`. `what`: `{ part }` or `{ net }` to select in it. `isFromText`: the text asks for it, and stays as it
  // is. `again`: the netlist was read again, and the user is at work in one of its files. `isFirst`: it was opened just now
  async function go(at, { again, isFirst, what, isFromText } = {}) {
    if (!now.engine && !now.draft) return;
    const one = again || isFirst ? undefined : now.draft, asked = now.engine, { level: open_, home: first } = one || now;
    if (!at && first) at = open_ && open_.top && open_.copies ? open_.top : first; // above a top cell there is nothing
    if (open_ && at === open_.path && isFromText) {
      view.open();
      return select(what);
    }
    const answer = await (one || now.engine).ask("children", at);
    if (asked !== now.engine || (one && one !== now.draft)) return;
    if (answer.error) {
      if (!open_ && at !== (first || "")) await go(first || "", { isFirst }); // (nothing is drawn yet, and the page waits for a level)
      return view.tell({ type: "say", text: `${at}: ${answer.error}` });
    }
    const next = { ...answer, file: answer.file || (one || now).deck };
    if (one) one.level = next;
    else [now.level, now.top] = [next];
    if (!again && !one) now.place = now.level.path;
    arrive({ again, isFirst, what, isFromText });
  }
  // The level that is open now goes to the page
  function arrive({ again, isFirst, what, isFromText }) {
    moved.fire();
    if (now.draft && (again || isFirst)) return; // (what is proposed stays in front)
    if (!again) view.open();
    view.title = titleOf(now.shown);
    if (view.isReady) send({ what, isFromText });
    else if (!again) view.wanted = { what, isFromText };
    lists.place(); // (nothing waits for it: after F9 the keyboard has to be in the drawing before the next key)
    if (again) renewed();
  }

  function tellChanges(isNew) {
    lists.mark();
    if (now.draft) return; // (they come when that is over)
    view.tell({ type: "changes", changes: now.changes, isNew });
    told = now.changes;
  }

  // The place in the netlist that was read again: the same instance, the same cell when the instance is gone, or a level above
  async function placeAgain() {
    if (!now.place || !(await now.engine.ask("children", now.place)).error) return now.place;
    const cell = now.level && now.level.path === now.place && now.level.cell && (await now.engine.ask("cell", now.level.cell, now.level.file, now.level.line || 0, above(now.place)));
    if (cell && !cell.error) return (now.place = cell.path);
    let at = above(now.place);
    while (at && (await now.engine.ask("children", at)).error) at = above(at);
    return at;
  }

  return {
    go, arrive, select, placeAgain, tellChanges,
    // A page that knows nothing yet gets all of it
    begin() {
      told = undefined;
      if (!now.shown.level) return false;
      send(view.wanted);
      view.wanted = undefined;
      return true;
    },
  };
}

module.exports = { drawingOf, titleOf, homeOf, draftOf };
