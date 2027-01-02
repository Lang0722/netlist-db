// The schematic as the designer has drawn it in Virtuoso, in place of the drawing that this program
// makes. While the person wants that, the page asks for it for each level that it draws
// (media/copied.js). It gets the copy that is kept (copies.js), fitted to the netlist (drawn.js),
// and meanwhile Virtuoso is asked whether it is still the same. When it is not, or was never
// copied, it is copied then, and the page hears of it. Virtuoso only reads for this: nothing is
// selected, shown or changed there.
const vscode = require("vscode");
const path = require("path");
const { Copies, idOf } = require("./copies");
const { drawnFrom } = require("./drawn");
const { missingIn, elsewhere } = require("./library");
const Words = require("./media/words");
const { simOf } = require("./sync");
const { errorIn } = require("./virtuoso");

const SOON = 600;
// milliseconds: so long the page waits for a copy before it draws in its own way; so long one
// counts as the same
const SAME = 5000;
const NOT_YET = "It is not copied from Virtuoso yet";

// `library`: which schematic a cell of the netlist is from (library.js)
function copyingOf({ context, now, view, library, connection }) {
  const { virtuoso } = connection;
  const copies = new Copies(
    path.join(context.globalStorageUri.fsPath, "schematics"),
    virtuoso.version,
  );
  const seen = new Map();
  // of a schematic, by `idOf`: when Virtuoso was asked for it the last time, and why it could not
  // be copied then: [what it is, what to do]
  const faults = new Map();
  let isThere = false;
  let lost = 0; // a Virtuoso that can be asked; when one did not answer the last time

  // -------------------------------------------------------------------- it is copied

  // Virtuoso does one thing after the other. Of the schematics that wait for it only the last one
  // counts: that is where the person is now. `wish`: { from, file: that of the netlist, name: that
  // of the cell in it, isAsked: the person has just asked for it }. true: there is something new to
  // show
  let atWork;
  let after;
  function fetch(wish) {
    const same = [atWork, after].find(
      (one) => one && idOf(one.from) === idOf(wish.from) && (one.isAsked || !wish.isAsked),
    );
    if (same) return same.done;
    if (after) after.end(false);
    after = { ...wish };
    after.done = new Promise((done) => {
      after.end = done;
    });
    const { done } = after;
    if (!atWork) work();
    return done;
  }
  async function work() {
    while (after) {
      [atWork, after] = [after, undefined];
      const { from, end } = atWork;
      const why = () => JSON.stringify(faults.get(idOf(from)));
      const was = why();
      const isNew = await copy(atWork).catch(
        (e) => void faults.set(idOf(from), ["This program has a fault", e.message]),
      );
      end(!!isNew || why() !== was);
    }
    atWork = undefined;
  }
  async function copy(wish) {
    const { from, file, name, isAsked } = wish;
    const id = idOf(from);
    const kept = await copies.of(id);
    const sim = await simOf(file);
    const own = { ...from, view: (kept && kept.view) || from.view || "schematic" };
    const ask = (more, known) => virtuoso.copy(Object.assign(own, more), known, sim);
    if (isAsked && !kept) view.report(`Copying the schematic ${own.cell} from Virtuoso …`, true);
    const waiting =
      isAsked &&
      setTimeout(() => {
        view.report(
          `Virtuoso has not told yet how ${own.cell} is drawn. If a dialog is open in it, answer that first.`,
        );
        connection.showLight();
      }, 5000);
    try {
      let answer = await ask({}, kept && kept.files);
      if (
        answer.state === "absent" &&
        answer.views &&
        answer.views.includes("schematic") &&
        own.view !== "schematic"
      ) {
        answer = await ask({ view: "schematic" });
      } // (the netlist was made from an extracted view, or a layout)
      if (answer.state === "absent" && answer.libs && isAsked) {
        view.report("");
        const lib = await library.choose(own, answer);
        if (lib) {
          library.keep(from, lib);
          await copy({ ...wish, from: { ...from, lib } });
          return true;
        }
      }
      return keep(id, own, name, kept, answer);
    } catch (e) {
      if (!e.kind) throw e;
      faults.set(id, connection.faultOf(e));
      lost = Date.now();
      if (isAsked) {
        view.report("");
        connection.tellFault(e);
      }
    } finally {
      clearTimeout(waiting);
      seen.set(id, Date.now());
      if (isAsked) connection.showLight();
    }
  }
  function keep(id, own, name, kept, answer) {
    const { state, libs, trouble, unreached } = answer;
    if (state === "same" || state === "copied") faults.delete(id);
    else if (state === "failed") {
      faults.set(id, ["Virtuoso did not open it", "Its main window says why."]);
    } else {
      faults.set(
        id,
        libs
          ? [elsewhere(own, answer), `There is a cell ${own.cell} in ${Words.names(libs, 4)}.`]
          : [
              missingIn(own, name, answer),
              unreached ? `${connection.faultOf(unreached)[0]}, so that one was not asked.` : "",
            ],
      );
    }
    if (state === "same") kept.seen = Date.now();
    if (state !== "copied") return false;
    if (trouble) {
      view.report(`Not all of ${own.cell} could be copied: ${errorIn(trouble).slice(0, 200)}`);
    }
    return copies.keep(id, own, answer).number !== (kept && kept.number);
  }

  // -------------------------------------------------------------------- the page asks for it

  // The answer for the level `at` of what is in front, or, `isBefore`, of the version that it is
  // compared with: `{ copy, isLooking, isStill }`, how it is drawn, whether Virtuoso is being asked
  // if that is so now, and whether it has said just now that it is; `{ waits }`, it is being
  // copied; or `{ why: [what it is, what to do] }`. What Virtuoso says later the page hears as
  // well, also that nothing is new (`isStill`). `isAsked`: the person has just said that they want
  // it. Otherwise nobody is asked anything. `isOther`: that of another library than the one they
  // have chosen. `rows`: the elements that are not in both versions, as `drawnFrom` needs them
  async function answerFor({ path: at, isBefore, isAsked, isOther, rows }) {
    const { shown } = now;
    const isOpen = !isBefore && shown.level && shown.level.path === at;
    if (!shown.deck) return { why: ["No netlist is open", ""] };
    const level = isOpen
      ? shown.level
      : await (now.draft || now.engine).ask(...(isBefore ? ["was"] : []), "children", at);
    if (level.error) return { why: ["This level cannot be read", level.error] };
    if (level.count > level.elements.length) {
      return {
        why: [
          "This level is too large for it",
          `It has ${Words.whole(level.count)} elements. Only the part that you select is drawn.`,
        ],
      };
    }
    const file = level.file || shown.deck;
    const name = level.cell || path.basename(shown.deck);
    let from = await library.schematicOf(level);
    if (!from) {
      return {
        why: [
          "The netlist does not say which schematic this is",
          "The netlister of Virtuoso writes it above each cell, in the lines ** Library name, ** Cell name and ** View name.",
        ],
      };
    }
    if (isOther) library.forget(from);
    if (isOther) from = await library.schematicOf(level);
    const kept = await copies.of(idOf(from));
    const mayAsk = isAsked ? await connection.allow() : connection.isAllowed() && isThere;
    const isOld = isAsked || Date.now() - (seen.get(idOf(from)) || 0) > SAME;
    const coming = mayAsk && isOld ? fetch({ from, file, name, isAsked }) : undefined;
    let isLooking = coming !== undefined;
    let isStill = false;
    if (
      coming &&
      (kept ||
        (await Promise.race([
          coming.then(() => false),
          new Promise((done) => setTimeout(done, SOON, true)),
        ])))
    ) {
      coming.then((isNew) => {
        [isLooking, isStill] = [false, !isNew && !!kept];
        view.tell({ type: "copied", at, isStill });
      });
      if (!kept) return { waits: true };
    } else isLooking = false;
    from = await library.schematicOf(level); // (they can have chosen another library)
    const copy = await copies.of(idOf(from));
    if (!copy) {
      return {
        why: faults.get(idOf(from)) || [
          NOT_YET,
          !connection.isAllowed()
            ? "You have not allowed this program to speak to Virtuoso."
            : isThere
              ? ""
              : "Virtuoso is not connected now.",
        ],
      };
    }
    return { copy: await fitted(copy, from, level, file, { rows, isBefore }), isLooking, isStill };
  }
  // The copy as the drawing of a level, with what is known of it besides. `file`: that of the
  // netlist which has the cell
  const fitted = async (copy, from, level, file, versions) => ({
    ...drawnFrom(copy, level, versions),
    number: copy.number,
    isNewer: copy.saved > (await library.writtenAt(file)) + 60,
    said: from.said,
    fault: faults.get(idOf(from)),
  });
  async function answer({ id, ...question }) {
    const is = await answerFor(question).catch((e) => ({
      why: ["This program has a fault", e.message],
    }));
    view.tell({ type: "answer", id, answer: is });
  }

  // For a file with all schematics: `reader()(level, rows)` tells how that level is drawn there;
  // undefined, if nobody knows it. What was never copied is copied now, one after the other, as
  // long as Virtuoso answers
  function reader() {
    const start = Date.now();
    const deck = now.deck;
    let last = Promise.resolve();
    const read = async (level, rows) => {
      const from = await library.schematicOf({ file: deck, ...level });
      if (!from) return undefined;
      const file = level.file || deck;
      const known = () => copies.of(idOf(from));
      if (!(await known()) && isThere && lost < start && connection.isAllowed()) {
        await fetch({ from, file, name: level.cell || path.basename(deck) });
      }
      const copy = await known();
      const drawn = copy && (await fitted(copy, from, level, file, { rows }));
      return drawn && drawn.parts.some(({ is }) => is === "part") ? drawn : undefined;
    };
    return (...of) => (last = last.then(() => read(...of)).catch(() => undefined));
  }

  // -------------------------------------------------------------------- it can be different by now

  // The person comes back from Virtuoso, or a Virtuoso is there that was not there before
  async function lookAgain() {
    const { level, deck } = now.shown;
    if (!view.look.isCopied || !view.isSeen || !level || !isThere || !connection.isAllowed()) {
      return;
    }
    const from = await library.schematicOf(level);
    const file = level.file || deck;
    const isOld = from && Date.now() - (seen.get(idOf(from)) || 0) > SAME;
    if (isOld && (await fetch({ from, file, name: level.cell || path.basename(deck) }))) {
      view.tell({ type: "copied", at: level.path });
    }
  }
  context.subscriptions.push(
    vscode.window.onDidChangeWindowState(({ focused }) => focused && lookAgain()),
  );

  return {
    answer,
    reader,
    // `all`: those that have answered just now (connect.js)
    enter(all) {
      const was = isThere;
      isThere = all.some(({ isStuck }) => !isStuck);
      if (isThere && !was) lookAgain();
    },
  };
}

module.exports = { copyingOf };
