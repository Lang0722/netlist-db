// Back to an earlier version of the netlist (history.js), or one change in it taken back. That is a
// change like the others: the history has it, and so it can be taken back as well.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { pick, withStatements } = require("./base");
const { fail, inform, isYes, warn } = require("./boxes");
const { isLocked, replaceAll, withTexts } = require("./files");
const Words = require("./media/words");

const low = (text = "") => text.toLowerCase();
// (a cell in another one is `outer>inner`, and the text has the last name)
const lastOf = (cell) => cell.split(">").pop();
const namesOf = (files) =>
  Words.names(
    files.map((file) => path.basename(file)),
    3,
  );
// The words that stay right: the list shows the day when it was done
const titleOf = ({ name, time }) =>
  name
    ? `Back to “${name}”`
    : `Back to the version of ${Words.day(time) === "today" ? "" : `${Words.day(time, 0)}, `}${Words.clock(time)}`;

// `readNow`: reads the netlist again, and waits for it
function restoreOf({ now, view, history, readNow }) {
  const isIn = (files) => (uri) => uri && uri.scheme === "file" && files.includes(uri.fsPath);
  // The tabs of texts that VS Code does not give to a plugin, as they are too large, with edits
  // that are not saved
  const largeWith = (files, open) =>
    vscode.window.tabGroups.all
      .flatMap(({ tabs }) => tabs)
      .filter(
        ({ isDirty, input }) =>
          isDirty &&
          input instanceof vscode.TabInputText &&
          isIn(files)(input.uri) &&
          !open.some(({ uri }) => uri.fsPath === input.uri.fsPath),
      );
  // What the person has written in these files and not saved is saved first. So it is a version of
  // its own, and not lost. `false`: they do not want that
  async function saved(files, words) {
    const open = vscode.workspace.textDocuments.filter(
      ({ uri, isDirty }) => isDirty && isIn(files)(uri),
    );
    const large = largeWith(files, open);
    if (large.length) {
      return void warn(
        `${namesOf(large.map(({ input }) => input.uri.fsPath))} has edits that are not saved. Save them first: so they are not lost.`,
      );
    }
    if (!open.length) return "nothing";
    if (
      !(await isYes(
        `${namesOf(open.map(({ uri }) => uri.fsPath))} ${open.length > 1 ? "have" : "has"} edits that are not saved`,
        "They are saved first, as a version of their own: so they are not lost.",
        words,
      ))
    ) {
      return undefined;
    }
    const isDone = (await Promise.all(open.map((one) => one.save()))).every(Boolean);
    if (isDone) await readNow();
    return isDone ? "all" : undefined;
  }
  async function mayWrite(files) {
    const locked = (
      await Promise.all(files.map(async (file) => ((await isLocked(file)) ? [file] : [])))
    ).flat();
    if (locked.length) warn(`Nothing was changed: you may not write ${namesOf(locked)}.`);
    return !locked.length;
  }
  // `texts`: `{ file: its text }`. The answer is the version that the netlist was before;
  // undefined: it was not written. `then`: what belongs to it
  async function write(texts, title, then = () => {}) {
    try {
      const act = () => replaceAll(texts).then(then);
      const { id } = history.open
        ? await history.write(Object.keys(texts), { by: "back", title }, act)
        : (await act(), { id: "none" }); // (`circuit.history` can be off)
      // (the netlist is drawn again as soon as it is read)
      if (now.draft && now.draft.past) now.draft.isDone = true;
      await readNow();
      return id;
    } catch ({ message }) {
      return void fail(`${path.basename(now.deck)} is as it was: ${message}`);
    }
  }

  // ------------------------------------------------------------------- all of it

  // The files that are different in a version, and were part of the netlist then, or are one of
  // `also`. (Others in the same folder are netlists of their own)
  async function filesOf(id, of, also) {
    const all = await of.repository.differences(id, of.files);
    const isOwn = (file) => file === of.deck || also.includes(file);
    if (all.every(isOwn)) return all;
    const engine = await history.engineOf(id, of).catch(() => undefined);
    const had = engine ? await engine.ask("files") : of.files;
    if (engine) engine.dispose();
    return all.filter((file) => isOwn(file) || had.includes(file));
  }
  // `also`: files that get back what they had then, too: those that the way back has written that
  // is taken back now. (Another program can have changed one of them while the netlist did not have
  // it)
  async function back(id, also = []) {
    if (!history.open || !(await saved(history.open.files, "Save and Go Back"))) return;
    const of = history.open;
    const one = (await history.list()).find((version) => version.id === id);
    if (!one) return;
    const name = path.basename(of.deck);
    const when = one.name
      ? `in “${one.name}”`
      : `at ${Words.moment(one.time)}`.replace("at yesterday", "yesterday");
    const files = await filesOf(id, of, also);
    if (!files.length) return void inform(`${name} is as it was ${when}.`);
    if (!(await mayWrite(files))) return;
    const was = await write(
      Object.fromEntries(
        await Promise.all(files.map(async (file) => [file, await of.repository.text(id, file)])),
      ),
      titleOf(one),
    );
    if (
      was &&
      (await inform(
        `${name} is again as it was ${when}. What came after that is still in the history.`,
        "Undo",
      ))
    ) {
      back(was, files);
    }
  }

  // ------------------------------------------------------------------- one change

  // What is different in one element since the version that the netlist is compared with: its
  // statement is as it was then. `given`: `{ cell, element, is }`, as the comparison has it
  async function undo({ cell, element, is }) {
    if (!history.open || !(await saved(history.open.files, "Save and Take It Back"))) return;
    const of = history.open;
    const { changes, since, engine, deck } = now;
    const change = of && since && changes && changes.cells.find((one) => one.cell === cell);
    const row = change && change.rows.find((one) => one.element === element && one.is === is);
    if (!row) return;
    const isNew = is === "new";
    const [here, then, { element: old }] = await Promise.all([
      engine.ask("children", change.path),
      engine.ask("was", "children", change.wasPath),
      isNew ? {} : engine.ask("was", "element", change.wasPath, row.was || element),
    ]);
    const file = row.file || here.file || deck;
    const from = (old && old.file) || then.file || deck;
    const names = new Map(
      [...(change.nets || []), ...((change.ports || {}).renamed || [])]
        .filter(([, was, is]) => was && is)
        .map(([, was, is]) => [low(was), is]),
    );
    const text = await fs.promises.readFile(file, "latin1");
    const [{ lines }] = isNew
      ? [{ lines: [] }]
      : pick(
          String(
            await of.repository.text(since.id, from).then(
              (data) => data.toString("latin1"),
              () => "",
            ),
          ),
          [
            {
              cell: lastOf(change.was ?? cell),
              element: row.was || element,
              nets: old && old.pins.map(([, net]) => [net, names.get(low(net)) || net]),
            },
          ],
        );
    const next =
      (isNew || lines.length) &&
      withStatements(text, [{ cell: lastOf(cell), element, was: element, lines }]);
    const what = element || "It";
    if (next === text) {
      return void warn(
        `The line of ${what} is as it was: its values come from a parameter, or from the cell. That has changed, so change it back there.`,
      );
    }
    // (only this one may be different then. A part that has changed along with others has to be
    // taken back together with them)
    const told = next
      ? await withTexts({ [file]: Buffer.from(next, "latin1") }, (all) =>
          engine.ask("since", ...all.flat()),
        )
      : {};
    const { cells: [only, ...others] = [] } = told;
    const isAlone =
      only &&
      !others.length &&
      only.rows.length === 1 &&
      low(only.rows[0].element) === low(element) &&
      !only.ports &&
      [told.new, told.gone, told.params, told.lines].every((one) => !one.length);
    if (!isAlone) {
      return void warn(
        `${what} cannot be taken back by itself: other parts have changed along with it. Go back to the version before, or change it in the text.`,
      );
    }
    if (engine !== now.engine || !(await mayWrite([file]))) return;
    const [words] = Words.summary({ cells: [{ cell, rows: [row], count: 1 }] });
    if (await write({ [file]: Buffer.from(next, "latin1") }, `Took back: ${words}`)) {
      view.tell({ type: "say", text: `Taken back: ${words}` });
    }
  }

  // ------------------------------------------------------------------- what Virtuoso has written
  // over

  // The text of a file with what was changed in it here before (carry.js). `words`: what that is.
  // The answer is whether it was written
  async function bring(file, text, words, then) {
    if (
      vscode.workspace.textDocuments.some(({ uri, isDirty }) => isDirty && isIn([file])(uri)) ||
      largeWith([file], []).length
    ) {
      return void warn(
        `${path.basename(file)} has edits that are not saved. Save them first, or close it without that.`,
      );
    }
    return (
      (await mayWrite([file])) &&
      Boolean(
        await write(
          { [file]: Buffer.from(text, "latin1") },
          `Brought over ${words.length > 1 ? `${words[0]}, and ${words.length - 1} more` : words[0]}`,
          then,
        ),
      )
    );
  }

  return { back, undo, bring };
}

module.exports = { restoreOf };
