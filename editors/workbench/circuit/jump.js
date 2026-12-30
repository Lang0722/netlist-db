// From the drawing to the schematic in Virtuoso. The way back is in back.js, the connection in connect.js, and what goes to Virtuoso in
// virtuoso.js.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { warn, tellError } = require("./boxes");
const Picked = require("./media/picked");
const Words = require("./media/words");
const { errorIn } = require("./virtuoso");

const missingIn = ({ lib, cell, view = "schematic" }, name, { what, views }) => (!lib ? `The netlist does not say from which library ${name} is, and Virtuoso has no schematic of that name. Is it a cell of the PDK?`
  : what === "library" ? `This Virtuoso does not know the library ${lib}, and no other one has a cell ${cell}. Was it started in another folder?`
    : what === "cell" ? `The library ${lib} has no cell ${cell}.` : `The cell ${cell} in ${lib} has no view ${view}.${views ? ` It has: ${views.join(", ")}.` : ""}`);

// `base`: the netlists as Virtuoso wrote them (base.js); `origins`: which schematic a cell of the netlist is from (origin.js)
function jumpOf({ now, view, base, origins, connection }) {
  const { virtuoso } = connection, { report } = view;

  // Shows the schematic of the level `at` (without it: of the open one), with `what` selected, devices and nets (media/picked.js). Virtuoso
  // does one thing after the other: of all that is asked for while it is at work, only the last one counts, and a double click is one click
  let atWork, after;
  async function toVirtuoso({ at = now.level && (now.draft && !now.draft.isNew ? now.draft : now).level.path, what } = {}) {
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
    const asked = now.engine, shown = at === now.level.path ? now.level : await asked.ask("children", at), { elements } = await asked.ask("around", at, 0, ...Picked.partsOf(what));
    if (asked !== now.engine) return jump({ deck: of, at, what }); // (it was read again meanwhile)
    if (!elements) return; // (it does not have this level any more)
    const file = shown.file || now.deck, name = shown.cell || path.basename(now.deck), said = await origins.at(file, shown.line).catch(() => undefined);
    if (!said && !shown.line) return void warn("The netlist does not say which schematic its top level is. The netlister of Virtuoso writes that above it, in the lines ** Library name, ** Cell name and ** View name.");
    let from = said || { cell: shown.cell };
    const chosen = elements.map((e) => ({ name: e.name, of: e.cell || e.model })), nets = Picked.netsOf(what), other = []; // what is not as the netlist says
    if (!(await connection.allow())) return;
    const ask = (more) => {
      from = { ...from, ...more };
      report(`Virtuoso opens ${from.cell} …`);
      const waiting = setTimeout(() => { report(`Virtuoso has not opened ${from.cell} yet. If a dialog is open in it, answer that first.`); connection.showLight(); }, 3000);
      return virtuoso.jump(from, chosen, nets).finally(() => clearTimeout(waiting));
    };
    try {
      let answer = await ask();
      if (answer.state === "absent" && answer.views && answer.views.includes("schematic") && from.view !== "schematic") { // (an extracted view, a layout)
        other.push(`the netlist was made from its view ${from.view}`);
        answer = await ask({ view: "schematic" });
      }
      if (answer.state === "absent" && answer.libs) {
        report("");
        const lib = await whichLibrary(from, answer);
        if (!lib) return;
        answer = await ask({ lib });
      }
      if (answer.state === "shown") return tellShown(from, answer, other, await writtenAt(file));
      if (answer.state === "failed") return report(`Virtuoso did not open ${from.cell}. Its main window says why.`);
      report("");
      warn(`${missingIn(from, name, answer)}${answer.unreached ? ` ${connection.faultOf(answer.unreached)[0]}, so that one was not asked.` : ""}`);
    } catch (e) {
      report("");
      connection.tellFault(e, { line: () => virtuoso.line(from, chosen, nets), words: "Copied. Paste it into the main window of Virtuoso (the CIW): it shows the schematic without a bridge." });
    } finally {
      connection.showLight();
    }
  }
  // The same cell in other libraries: the netlist can come from a colleague, whose libraries have other names
  async function whichLibrary({ lib, cell }, { libs, what }) {
    const title = !lib ? `The netlist does not say from which library ${cell} is` : what === "library" ? `This Virtuoso does not know the library ${lib}` : `The library ${lib} does not have it`;
    const picked = await vscode.window.showQuickPick(libs.map((label) => ({ label, description: `has a cell ${cell}` })), { title, placeHolder: "Show the one of another library?" });
    return picked && picked.label;
  }
  // When what the netlist says of a cell was written, in seconds. `file`: the one that has the cell. When that does not say it, the
  // netlist to which it belongs can
  async function writtenAt(file) {
    const [own, whole, { mtimeMs }] = await Promise.all([base.writtenAt(file), base.writtenAt(now.deck), fs.promises.stat(file).catch(() => ({ mtimeMs: Infinity }))]);
    return own ?? Math.min(mtimeMs / 1000, whole ?? Infinity);
  }
  function tellShown({ lib, cell }, { found, several, missing, kept, trouble, edited, saved }, other, written) {
    const names = [...new Set((found || []).map(([, name]) => name))];
    if (several) other.push(`${Words.names(several, 4)} have the same name in the netlist`);
    if (missing && names.length) other.push(`not in it: ${Words.names(missing, 4)}`);
    if (kept && !trouble) other.push("its selection filter keeps some of them out");
    if (edited) other.push("it has changes that are not saved");
    else if (saved > written + 60) other.push("it was saved after this netlist was written");
    report(`Virtuoso shows ${cell} of ${lib}${names.length && !trouble ? `, ${Words.names(names, 4)} selected` : ""}${other.length ? ` · ${other.join(" · ")}` : ""}`);
    if (trouble) tellError(`The schematic is open in Virtuoso, but it could not select or show all of it: ${errorIn(trouble).slice(0, 300)}`);
    if (missing && !names.length) warn(`${Words.names(missing, 4)} ${missing.length > 1 ? "are" : "is"} not in the schematic ${cell} in Virtuoso.${saved > written + 60 ? " It was saved after this netlist was written, so it can have changed." : ""}`);
  }

  return { to: toVirtuoso };
}

module.exports = { jumpOf };
