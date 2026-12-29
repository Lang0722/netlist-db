// The real schematic, in Virtuoso: from the drawing to it. The way back is in back.js, and the way to Virtuoso itself in virtuoso.js.
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { warn, tellError } = require("./boxes");
const { short, startOf } = require("./files");
const Picked = require("./media/picked");
const Words = require("./media/words");
const { startLine } = require("./starter");
const { Virtuoso, errorIn } = require("./virtuoso");

const ASKED = 20; // seconds
const HOW = "Circuit Workbench speaks to Virtuoso through virtuoso-bridge-lite, version 1.1 or later. In a terminal, on this machine or on the computer where you have the bridge, type: virtuoso-bridge start. It prints a line that begins with load: paste that into the main window of Virtuoso (the CIW).";
const FAULTS = {
  off: ["Virtuoso is not connected", `${HOW} If that is done already: Virtuoso has to run on the same machine as this program, which is ${os.hostname()}.`],
  token: ["The bridge in Virtuoso does not know this program", `It was started by another user, or with another key, or it is too old. ${HOW}`],
  busy: ["Virtuoso is busy", "It is still at work, or a dialog is open in it: answer that first."],
  slow: [`Virtuoso did not answer within ${ASKED} seconds`, "It can still show the schematic later. If a dialog is open in it, answer that."],
};
const faultOf = (e) => FAULTS[e.kind] || (e.kind === "elsewhere" ? ["Virtuoso is not connected", `The bridge was last started on ${e.message}, and this program runs on ${os.hostname()}. If Virtuoso still runs on ${e.message}, start Circuit Workbench there as well. If it runs here now, type in a terminal: virtuoso-bridge start, and paste the line that it prints into the main window of Virtuoso (the CIW).`] : ["Virtuoso reports an error", e.message.slice(0, 300)]);

// (while it waits at a dialog, or works for long, it takes nothing)
const isStuck = ({ daemon: { lane, server_time_ms: time } }) => Boolean(lane) && (!/^(idle|busy)$/.test(lane.state) || (lane.state === "busy" && time - lane.since_ms > 2500));
const placeOfVirtuoso = ({ far, folder, port }) => [far ? `on ${far}` : "on this machine", folder && `started in ${short(folder)}`, `port ${port}`].filter(Boolean).join(", ");
const missingIn = ({ lib, cell, view = "schematic" }, name, { what, views }) => (!lib ? `The netlist does not say from which library ${name} is, and Virtuoso has no schematic of that name. Is it a cell of the PDK?`
  : what === "library" ? `This Virtuoso does not know the library ${lib}, and no other one has a cell ${cell}. Was it started in another folder?`
    : what === "cell" ? `The library ${lib} has no cell ${cell}.` : `The cell ${cell} in ${lib} has no view ${view}.${views ? ` It has: ${views.join(", ")}.` : ""}`);

// `origins`: which schematic a cell of the netlist is from (origin.js). `seen`: these are there, and can be told something
function jumpOf({ context, now, view, recent, origins, seen }) {
  const virtuoso = new Virtuoso(context.asAbsolutePath("virtuoso.il"), { post: path.join(context.globalStorageUri.fsPath, "virtuoso", "wanted"), start: startLine(vscode.env.appRoot) });
  const isAllowed = () => context.globalState.get("virtuoso", false);
  const tellFault = (e) => {
    if (!e.kind) throw e;
    (/^(skill|line)$/.test(e.kind) ? tellError : warn)(faultOf(e).join(". "));
  };
  // What happens there is said where the user looks: below the drawing, or in the line at the bottom of the window
  const report = (text) => (view.isSeen ? view.tell({ type: "say", text }) : vscode.window.setStatusBarMessage(text, 10000));

  // The light on the button. Nobody asks for Virtuoso before the user has allowed it. While another window is in front it is asked
  // now and then: a new one gets the entry for the way back (back.js) also when nobody comes here first
  let light, asked = 0;
  async function showLight() {
    if (!isAllowed() || (Date.now() - asked < 15000 && !(view.isSeen && vscode.window.state.focused))) return;
    asked = Date.now();
    const all = await virtuoso.all().catch(() => []), [one] = all, next = { is: !one ? "off" : isStuck(one) ? "stuck" : "on", where: one && placeOfVirtuoso(one) };
    seen(all.filter((bridge) => !isStuck(bridge)));
    if (JSON.stringify(next) === JSON.stringify(light)) return;
    light = next;
    view.tell({ type: "light", light });
  }
  const lighting = setInterval(showLight, 3000);
  context.subscriptions.push({ dispose: () => clearInterval(lighting) }, vscode.window.onDidChangeWindowState(showLight));

  // The first time the user is asked: a program that can give commands to Virtuoso should not do it unasked
  async function allow() {
    if (isAllowed()) return true;
    const [one] = await virtuoso.all(true);
    if (!one) return true; // (`jump` says how to connect it)
    const detail = `Found: Virtuoso ${placeOfVirtuoso(one)}.\n\nCircuit Workbench opens schematics in it for reading, selects devices and nets, and zooms to them. In Virtuoso, a right click on a symbol gets the entry "Show in Circuit Workbench", and the toolbar of a schematic the button "HSPICE Netlist", which writes the netlist and opens it here. A schematic is changed only when you choose that, and you are asked before the first time.`;
    const isWanted = await vscode.window.showInformationMessage("Show schematics in Virtuoso?", { modal: true, detail }, "Connect");
    if (isWanted) await context.globalState.update("virtuoso", true).then(recent.send);
    return isWanted;
  }

  // For somebody who has no bridge. (Nobody waits for the answer: the box can stay open while the user goes on)
  function offerLine(text, line, words) {
    warn(text, "Copy a Line for Virtuoso").then(async (isWanted) => {
      if (!isWanted) return;
      await vscode.env.clipboard.writeText(line);
      report(words);
    });
  }
  const isAway = ({ kind }) => /^(off|elsewhere)$/.test(kind);
  // Virtuoso gets the button and the entry for the way back. Nothing has to be open here for that
  async function connect() {
    const all = await virtuoso.some().catch((e) => e);
    if (isAway(all)) return offerLine(`${faultOf(all).join(". ")} Or without a bridge: a line that you paste there gives Virtuoso the button "HSPICE Netlist", which opens the netlist of a schematic here.`, virtuoso.always(), "Copied. Paste it into the main window of Virtuoso (the CIW). In the file .cdsinit it gives each Virtuoso the button from its start.");
    if (!Array.isArray(all)) return tellFault(all);
    if (!(await allow())) return;
    asked = 0;
    await showLight();
    const isWanted = await vscode.window.showInformationMessage(`Connected: Virtuoso ${placeOfVirtuoso(all[0])}. The toolbar of a schematic has the button "HSPICE Netlist" there, and a right click the entry "Show in Circuit Workbench". With a line in your .cdsinit, each Virtuoso has both from its start.`, "Copy This Line");
    if (!isWanted) return;
    await vscode.env.clipboard.writeText(virtuoso.always());
    report("Copied. Put it at the end of the file .cdsinit that Virtuoso reads: in the folder where you start it, or in your home.");
  }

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
    if (!(await allow())) return;
    const ask = (more) => {
      from = { ...from, ...more };
      report(`Virtuoso opens ${from.cell} …`);
      const waiting = setTimeout(() => { report(`Virtuoso has not opened ${from.cell} yet. If a dialog is open in it, answer that first.`); showLight(); }, 3000);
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
      warn(missingIn(from, name, answer));
    } catch (e) {
      report("");
      if (!isAway(e)) return void tellFault(e);
      offerLine(faultOf(e).join(". "), virtuoso.line(from, chosen, nets), "Copied. Paste it into the main window of Virtuoso (the CIW): it shows the schematic without a bridge.");
    } finally {
      showLight();
    }
  }
  // The same cell in other libraries: the netlist can come from a colleague, whose libraries have other names
  async function whichLibrary({ lib, cell }, { libs, what }) {
    const title = !lib ? `The netlist does not say from which library ${cell} is` : what === "library" ? `This Virtuoso does not know the library ${lib}` : `The library ${lib} does not have it`;
    const picked = await vscode.window.showQuickPick(libs.map((label) => ({ label, description: `has a cell ${cell}` })), { title, placeHolder: "Show the one of another library?" });
    return picked && picked.label;
  }
  // When the netlist was written, in seconds: it says so itself, and a copy of it has a newer date
  async function writtenAt(file) {
    const said = Date.parse((/^\*\*? Generated on: *(.*\d)\s*$/m.exec(await startOf(now.deck).catch(() => "")) || [])[1]), { mtimeMs } = await fs.promises.stat(file).catch(() => ({ mtimeMs: Infinity })); // (it is written anew just now)
    return Math.min(mtimeMs, Number.isNaN(said) ? Infinity : said) / 1000;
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

  return {
    virtuoso, isAllowed, allow, connect, faultOf, tellFault, report, to: toVirtuoso, showLight,
    // A page that knows nothing yet needs it as well
    begin() {
      [light, asked] = [undefined, 0];
      showLight();
    },
  };
}

module.exports = { jumpOf };
