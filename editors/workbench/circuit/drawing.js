// What is in front: the level of the netlist that is open, or of what somebody proposes. The page
// draws it (view.js), and the lists on the left mark it.
const path = require("path");

const above = (at) => at.slice(0, Math.max(0, at.lastIndexOf(".")));
const titleOf = ({ deck: file, level: { path: at, top, cell } }) =>
  !at ? path.basename(file) : at === top ? cell : `${at.split(".").pop()} : ${cell}`;
// In a netlist of definitions alone: its largest top cell
const homeOf = (top) =>
  top.definitions && top.elements.length
    ? top.elements.reduce((most, cell) => (most.mosfets >= cell.mosfets ? most : cell)).name
    : undefined;
const draftOf = ({ id, isNew, isDone, isSaved, past, by: { reason } }) => ({
  id,
  isNew,
  isDone,
  isSaved,
  past,
  reason,
}); // (for the page)

// `moved`: other plugins are told there that the person goes elsewhere. `renewed`: the netlist was
// read again, and its level is there
function drawingOf({ now, view, lists, moved, renewed }) {
  let told = []; // the differences that the page has, and since when they are
  function send(more) {
    const { deck: file, level: on, version, result, changes, checks } = now.shown;
    const since = now.draft ? undefined : now.since;
    const isTold = changes === told[0] && since === told[1];
    const from = now.draft ? now.draft.isNew && now.deck : now.before && now.before.file;
    // (a level with very many elements has no drawing: the page asks for the one that is picked)
    const level = on.count > on.elements.length ? { ...on, elements: [] } : on;
    view.tell({
      type: "level",
      level,
      deck: path.basename(file),
      file,
      version,
      extra: now.engine && now.engine.more,
      result,
      state: { deck: now.deck, at: now.draft && now.draft.isNew ? now.place : on.path },
      from: from ? path.basename(from) : undefined,
      draft: now.draft && draftOf(now.draft),
      ...(!isTold && { changes: changes || null, since: since || null, checks }),
      ...more,
    });
    told = [changes, since];
  }

  // Selects `what` in the open level, for the text
  function select(what, isAlone) {
    if (view.isReady) view.tell({ type: "select", what, isAlone });
    else view.wanted = { what, isAlone, isFromText: true };
  }

  // Opens the level `at`. `what`: what to select in it (media/picked.js). `isAlone`: nothing else
  // is drawn. `isFromText`: the text asks for it, and stays as it is. `again`: the netlist was read
  // again, and the user is at work in one of its files. `isFirst`: it was opened just now
  async function go(at, { again, isFirst, what, isAlone, isFromText } = {}) {
    if (!now.engine && !now.draft) return;
    const one = again || isFirst ? undefined : now.draft;
    const asked = now.engine;
    const { level: open_, home: first } = one || now;
    // above a top cell there is nothing
    if (!at && first) at = open_ && open_.top && open_.copies ? open_.top : first;
    if (open_ && at === open_.path && isFromText) {
      view.open();
      return select(what, isAlone);
    }
    const answer = await (one || now.engine).ask("children", at);
    if (asked !== now.engine || (one && one !== now.draft)) return;
    if (answer.error) {
      // (nothing is drawn yet, and the page waits for a level)
      if (!open_ && at !== (first || "")) await go(first || "", { isFirst });
      return view.tell({ type: "say", text: `${at}: ${answer.error}` });
    }
    const next = { ...answer, file: answer.file || (one || now).deck };
    if (one) one.level = next;
    else [now.level, now.top] = [next];
    if (!again && !one) now.place = now.level.path;
    arrive({ again, isFirst, what, isAlone, isFromText });
  }
  // The level that is open now goes to the page. `more`: as for `go`; and `inView` is what has to
  // be seen of it: that is selected, too, but only if nothing else is
  function arrive({ again, isFirst, ...more }) {
    moved.fire();
    if (now.draft && (again || isFirst)) return; // (what is proposed stays in front)
    if (!again) view.open();
    view.title = titleOf(now.shown);
    if (view.isReady) send(more);
    else if (!again) view.wanted = more;
    // (nothing waits for it: after F9 the keyboard has to be in the drawing before the next key)
    lists.place();
    if (again) renewed();
  }

  function tellChanges(isNew) {
    lists.mark();
    if (now.draft) return; // (they come when that is over)
    view.tell({ type: "changes", changes: now.changes, since: now.since, isNew });
    told = [now.changes, now.since];
  }

  // The place in the netlist that was read again: the same instance, the same cell when the
  // instance is gone, or a level above
  async function placeAgain() {
    if (!now.place || !(await now.engine.ask("children", now.place)).error) return now.place;
    const cell =
      now.level &&
      now.level.path === now.place &&
      now.level.cell &&
      (await now.engine.ask(
        "cell",
        now.level.cell,
        now.level.file,
        now.level.line || 0,
        above(now.place),
      ));
    if (cell && !cell.error) return (now.place = cell.path);
    let at = above(now.place);
    while (at && (await now.engine.ask("children", at)).error) at = above(at);
    return at;
  }

  return {
    go,
    arrive,
    select,
    placeAgain,
    tellChanges,
    // A page that knows nothing yet gets all of it
    begin() {
      told = [];
      if (!now.shown.level) return false;
      send(view.wanted);
      view.wanted = undefined;
      return true;
    },
  };
}

module.exports = { drawingOf, titleOf, homeOf, draftOf };
