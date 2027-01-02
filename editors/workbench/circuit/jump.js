// From the drawing to the schematic in Virtuoso. The way back is in back.js, the connection in
// connect.js, and what goes to Virtuoso in virtuoso.js.
const path = require("path");
const { warn, tellError } = require("./boxes");
const { missingIn } = require("./library");
const Picked = require("./media/picked");
const Words = require("./media/words");
const { errorIn } = require("./virtuoso");

// `library`: which schematic a cell of the netlist is from (library.js)
function jumpOf({ now, view, library, connection }) {
  const { virtuoso } = connection;
  const { report } = view;

  // Shows the schematic of the level `at` (without it: of the open one), with `what` selected,
  // devices and nets (media/picked.js). Virtuoso does one thing after the other: of all that is
  // asked for while it is at work, only the last one counts, and a double click is one click
  let atWork;
  let after;
  async function toVirtuoso({
    at = now.level && (now.draft && !now.draft.isNew ? now.draft : now).level.path,
    what,
  } = {}) {
    const wish = { deck: now.deck, at, what };
    after = atWork && JSON.stringify(atWork) === JSON.stringify(wish) ? undefined : wish;
    if (atWork) return;
    try {
      while (after) {
        [atWork, after] = [after, undefined];
        await jump(atWork);
      }
    } finally {
      atWork = undefined;
    }
  }
  async function jump({ deck: of, at, what }) {
    if (!now.level || of !== now.deck) return;
    const asked = now.engine;
    const shown = at === now.level.path ? now.level : await asked.ask("children", at);
    const { elements } = await asked.ask("around", at, 0, ...Picked.partsOf(what));
    if (asked !== now.engine) return jump({ deck: of, at, what }); // (it was read again meanwhile)
    if (!elements) return; // (it does not have this level any more)
    const file = shown.file || now.deck;
    const name = shown.cell || path.basename(now.deck);
    let from = await library.schematicOf(shown);
    if (!from) {
      return void warn(
        "The netlist does not say which schematic its top level is. The netlister of Virtuoso writes that above it, in the lines ** Library name, ** Cell name and ** View name.",
      );
    }
    const chosen = elements.map((e) => ({ name: e.name, of: e.cell || e.model }));
    const nets = Picked.netsOf(what);
    const other = []; // what is not as the netlist says
    if (!(await connection.allow())) return;
    const ask = (more) => {
      from = { ...from, ...more };
      report(`Virtuoso opens ${from.cell} …`, true);
      const waiting = setTimeout(() => {
        report(
          `Virtuoso has not opened ${from.cell} yet. If a dialog is open in it, answer that first.`,
        );
        connection.showLight();
      }, 3000);
      return virtuoso.jump(from, chosen, nets).finally(() => clearTimeout(waiting));
    };
    try {
      let answer = await ask();
      if (
        answer.state === "absent" &&
        answer.views &&
        answer.views.includes("schematic") &&
        from.view !== "schematic"
      ) {
        // (an extracted view, a layout)
        other.push(`the netlist was made from its view ${from.view}`);
        answer = await ask({ view: "schematic" });
      }
      if (answer.state === "absent" && answer.libs) {
        report("");
        const lib = await library.choose(from, answer);
        if (!lib) return;
        answer = await ask({ lib });
      }
      if (answer.state === "shown") {
        return tellShown(from, answer, other, await library.writtenAt(file));
      }
      if (answer.state === "failed") {
        return report(`Virtuoso did not open ${from.cell}. Its main window says why.`);
      }
      report("");
      warn(
        `${missingIn(from, name, answer)}${answer.unreached ? ` ${connection.faultOf(answer.unreached)[0]}, so that one was not asked.` : ""}`,
      );
    } catch (e) {
      report("");
      connection.tellFault(e, {
        line: () => virtuoso.line(from, chosen, nets),
        words:
          "Copied. Paste it into the main window of Virtuoso (the CIW): it shows the schematic without a bridge.",
      });
    } finally {
      connection.showLight();
    }
  }
  function tellShown(
    { lib, cell },
    { found, several, missing, kept, trouble, edited, saved },
    other,
    written,
  ) {
    const names = [...new Set((found || []).map(([, name]) => name))];
    if (several) other.push(`${Words.names(several, 4)} have the same name in the netlist`);
    if (missing && names.length) other.push(`not in it: ${Words.names(missing, 4)}`);
    if (kept && !trouble) other.push("its selection filter keeps some of them out");
    if (edited) other.push("it has changes that are not saved");
    else if (saved > written + 60) other.push("it was saved after this netlist was written");
    report(
      `Virtuoso shows ${cell} of ${lib}${names.length && !trouble ? `, ${Words.names(names, 4)} selected` : ""}${other.length ? ` · ${other.join(" · ")}` : ""}`,
    );
    if (trouble) {
      tellError(
        `The schematic is open in Virtuoso, but it could not select or show all of it: ${errorIn(trouble).slice(0, 300)}`,
      );
    }
    if (missing && !names.length) {
      warn(
        `${Words.names(missing, 4)} ${missing.length > 1 ? "are" : "is"} not in the schematic ${cell} in Virtuoso.${saved > written + 60 ? " It was saved after this netlist was written, so it can have changed." : ""}`,
      );
    }
  }

  return { to: toVirtuoso };
}

module.exports = { jumpOf };
