// The netlist that is open is compared with another version of it.
const vscode = require("vscode");
const path = require("path");
const { ENDINGS, short, startOf, whyNot } = require("./files");

// `openFirst`: asks for a netlist when none is open. `watch`: looks after the files of the netlist, and after the other version
function comparisonOf({ now, view, drawing, proposals, openFirst, watch }) {
  // `file`: the other version; without one the user chooses it. `again`: one of the two was read again
  async function compare(file, again) {
    if (!now.engine) return openFirst("First open the netlist, then choose the version to compare it with.");
    if (!file) {
      const [picked] = (await vscode.window.showOpenDialog({ title: `Choose the Version to Compare ${path.basename(now.deck)} With`, openLabel: "Compare", defaultUri: vscode.Uri.file(path.dirname(now.other || now.deck)), filters: { "All files": ["*"], Netlists: ENDINGS } })) || [];
      if (!picked) return;
      file = picked.fsPath;
    }
    const name = path.basename(file), asked = now.engine, what = `${path.basename(now.deck)} was not compared with ${name}`;
    const say = async (why, more) => {
      view.tell({ type: "say", text: what });
      if (await vscode.window.showErrorMessage(`${what}: ${why}${more ? `. ${more}` : ""}`, "Choose Another File")) compare();
    };
    if (file === now.deck) return say("it is the netlist that is open");
    if (!again) {
      if (now.draft) await proposals.end(now.draft.id);
      view.open();
      view.tell({ type: "say", text: `Comparing with ${name} …` });
    }
    const why = whyNot(await startOf(file).catch(() => ""));
    if (why) return again ? undefined : say(...why); // (it is being written)
    const answer = await vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `Comparing with ${name}` }, () => asked.ask("compare", file));
    if (asked !== now.engine) return;
    if (answer.error) return again ? undefined : say(answer.error);
    now.other = file;
    now.changes = { ...answer, name, place: short(path.dirname(file)), version: now.version };
    watch();
    drawing.tellChanges(!again);
  }
  function noCompare() {
    [now.other, now.changes] = [];
    watch();
    drawing.tellChanges();
  }

  return { compare, again: () => now.other && compare(now.other, true), end: noCompare };
}

module.exports = { comparisonOf };
