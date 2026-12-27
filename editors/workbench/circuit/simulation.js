// The operating point of a simulation. HSPICE prints it into its listing, `ldo.lis` for `ldo.sp`. A listing that lies beside its netlist
// is found, and the user can choose another one (kept.js).
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { ENDINGS, startOf, watcher } = require("./files");
const Words = require("./media/words");

const LARGE = 200 * 2 ** 20; // bytes: such a listing is read only when the user has chosen it
const besides = (file) => [...new Set([file.replace(/\.[^./\\]*$/, ""), file])].map((name) => `${name}.lis`);
const newest = async (all) => Math.max(0, ...(await Promise.all(all.map((file) => fs.promises.stat(file).then((s) => s.mtimeMs, () => 0)))));

// `openFirst`: asks for a netlist when none is open. `openNetlist`: opens one
function simulationOf({ context, now, kept, view, lists, drawing, proposals, openFirst, openNetlist }) {
  let points = 0, refused = ""; // counts how often one was opened; why the last listing was not taken

  function listingsFor(file) {
    const { file: chosen, isHidden } = kept.listingOf(file);
    return isHidden ? [] : chosen ? [chosen] : besides(file);
  }

  // Has `reader` read the listing of the netlist `file`, and opens the point that was open. Undefined: there is none
  async function pointOf(reader, file) {
    const { file: chosen, point } = kept.listingOf(file);
    for (const one of listingsFor(file)) {
      const about = await fs.promises.stat(one).catch(() => undefined);
      if (!about || (!chosen && about.size > LARGE)) continue;
      let answer = await reader.ask("results", one);
      if ((refused = answer.error || "")) continue;
      const k = point === undefined ? -1 : Words.points(answer.points).indexOf(point), other = k >= 0 && k !== answer.open && (await reader.ask("point", k));
      if (other && !other.error) answer = other;
      const files = await reader.ask("files"), isOld = Array.isArray(files) && (await newest(files.slice(0, 200))) > about.mtimeMs + 3000;
      return { ...answer, name: path.basename(one), id: ++points, isOld };
    }
    return undefined;
  }
  // The open level gets the values of `next`, or none
  async function takePoint(next) {
    now.result = next;
    watch();
    vscode.commands.executeCommand("setContext", "circuit.hasPoint", now.result !== undefined);
    lists.showBlocks();
    if (now.level) await drawing.go(now.level.path, { again: true });
    if (now.draft && !now.draft.isNew) await proposals.again();
  }

  // `file`: the listing; without one the user chooses it
  async function openListing(file) {
    if (!now.level) return openFirst("First open the netlist that was simulated, then the listing of the simulation.");
    const was = kept.listingOf(now.deck), own = now.deck, asked = now.engine;
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: `Choose the Listing That HSPICE Has Written for ${path.basename(now.deck)}`, openLabel: "Show Its Values", defaultUri: vscode.Uri.file(path.dirname(was.file || now.deck)), filters: { "Listings of HSPICE": ["lis", "list", "out", "log"], "All files": ["*"] } })) || [];
      if (!picked) return;
      file = picked.fsPath;
    }
    const name = path.basename(file);
    view.open();
    await kept.keepListing(own, { file, point: undefined, isHidden: false });
    const next = await vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `Reading ${name}` }, () => pointOf(asked, own));
    if (asked !== now.engine) return;
    if (next) {
      await takePoint(next);
      return view.tell({ type: "say", text: `The operating point of ${name} is shown: ${Words.points(next.points)[next.open]}` });
    }
    await kept.putListing(own, was); // (what is shown stays)
    const why = /another circuit/.test(refused) ? "it is the simulation of another circuit. Its nets and devices have other names." : /hspice/i.test(await startOf(file).catch(() => "")) ? "it has no operating point. Write the command .op into the netlist, and simulate it again." : "it is not a listing of HSPICE. That is the file with the ending .lis.";
    if (await vscode.window.showErrorMessage(`${name} has nothing to show: ${why}`, "Choose Another File")) openListing();
  }
  // The one that was hidden, or lies beside the netlist
  async function showListing() {
    if (!now.level || now.result) return;
    const asked = now.engine;
    await kept.keepListing(now.deck, { isHidden: false });
    const next = await pointOf(asked, now.deck);
    if (asked === now.engine) await (next ? takePoint(next) : openListing());
  }
  async function hideListing() {
    if (!now.result) return;
    await kept.keepListing(now.deck, { isHidden: true });
    await now.engine.ask("results", "");
    await takePoint();
  }
  async function openPoint(number) {
    const asked = now.engine, answer = now.result && (await asked.ask("point", number));
    if (!answer || asked !== now.engine) return;
    if (answer.error) return pointAgain(); // (the listing was changed)
    await kept.keepListing(now.deck, { point: Words.points(answer.points)[number] });
    await takePoint({ ...now.result, ...answer, id: ++points });
  }
  // The simulator has written the listing anew. While it has no operating point yet, the values that it had before stay
  async function pointAgain() {
    const asked = now.engine, next = asked && (await pointOf(asked, now.deck));
    if (asked !== now.engine) return;
    if (next) await takePoint(next);
    else if (now.result) view.tell({ type: "result", result: (now.result = { ...now.result, isBusy: true }) });
  }

  // A listing that is opened like a netlist: its netlist lies beside it
  async function openWithNetlist(file) {
    const start = file.slice(0, -4), own = [start, ...ENDINGS.map((one) => `${start}.${one}`)].find((one) => fs.existsSync(one) && fs.statSync(one).isFile());
    if (!own || (now.level && own === now.deck)) return openListing(file);
    await kept.keepListing(own, { file, isHidden: false });
    await openNetlist(own);
  }

  const watchAll = watcher(3500, pointAgain), watch = () => watchAll(listingsFor(now.deck));
  context.subscriptions.push({ dispose: () => watchAll([]) });
  return { pointOf, open: openListing, openWithNetlist, show: showListing, hide: hideListing, choose: openPoint, watch };
}

module.exports = { simulationOf };
