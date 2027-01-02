// The history of the netlist on the left, in place of the blocks: its page (media/history.js), and
// what that and the plugin say to each other. It has the versions (history.js), and which one of
// them is in front: its drawing, or the comparison with it.
const vscode = require("vscode");
const { htmlOf } = require("./view");

const AGAIN = 3; // times that the page is loaded once more when a file of it has not come

// `step(what, more)`: what the page asks for, as the one with the drawing does. `moved`: the person
// goes elsewhere in the drawing. `seen`: is called when it is there now, or not any more
function sideOf({ context, now, view, moved, step, seen }) {
  let page;
  let isReady = false;
  let lost = 0;
  let versions = { type: "history" };
  let timer;
  let told; // `versions`: the last message with them; `told`: the changes that the page has
  const tell = (message) => void (page && isReady && page.webview.postMessage(message));

  // The version that is in front, `{ id, was, isAgainst: it is compared with what is there now }`;
  // undefined: none
  function frontOf() {
    const past = now.draft && now.draft.past;
    const { since } = now;
    if (past) return { id: past.id, was: past.was };
    if (now.draft || !since || !since.isAsked) return undefined;
    return since.of || { id: since.id, was: since.was, isAgainst: true };
  }
  function sendFront() {
    if (!page || !isReady) return;
    const front = frontOf();
    const { level, changes: all } = now.shown;
    const { at, parts = [] } = now.picked || {};
    const changes = front && all;
    const isSame = changes !== undefined && changes === told;
    told = changes;
    tell({
      type: "front",
      front,
      ...(isSame ? { isSame } : { changes }),
      isOpen: level !== undefined,
      cell: level ? level.cell || "" : undefined,
      definition: level && level.definition,
      parts: level && at === level.path ? parts : [],
    });
  }
  const renew = () => {
    clearTimeout(timer);
    timer = setTimeout(sendFront);
  }; // (several things change in one go)

  const TAKE = {
    ready() {
      [isReady, told] = [true, undefined];
      tell(versions);
      sendFront();
    },
    broken: () => {
      if (lost++ < AGAIN) load();
    },
    open: () => vscode.commands.executeCommand("circuit.openNetlist"),
    copy: ({ text }) => vscode.env.clipboard.writeText(text),
    place: ({ cell, element, is }) => view.tell({ type: "place", cell, element, is }),
    history: ({ do: what, ...more }) => step(what, more),
  };
  function load() {
    isReady = false;
    page.webview.html = htmlOf(context, page.webview, "history.html");
  }
  function resolveWebviewView(own) {
    [page, lost] = [own, 0];
    own.webview.options = {
      enableScripts: true,
      localResourceRoots: [vscode.Uri.joinPath(context.extensionUri, "media")],
    };
    own.webview.onDidReceiveMessage((m) => own === page && m.type in TAKE && TAKE[m.type](m));
    own.onDidChangeVisibility(tellSeen);
    own.onDidDispose(() => {
      if (own !== page) return;
      [page, isReady] = [undefined, false];
      tellSeen();
    });
    load();
    tellSeen();
  }
  const isSeen = () => Boolean(page && page.visible);
  function tellSeen() {
    // (what each version has changed is found out while somebody sees the list)
    step("look", { is: isSeen() });
    seen();
  }

  context.subscriptions.push(
    vscode.window.registerWebviewViewProvider(
      "circuit.history",
      { resolveWebviewView },
      { webviewOptions: { retainContextWhenHidden: true } },
    ),
    moved.event(renew),
  );
  return {
    get isSeen() {
      return isSeen();
    },
    renew,
    show: () => vscode.commands.executeCommand("workbench.view.extension.circuit-history"),
    // What the page with the drawing is told, this one can need, too
    hears(message) {
      if (message.type === "history") tell((versions = message));
      if (/^(history|level|changes|draft)$/.test(message.type)) renew();
    },
  };
}

module.exports = { sideOf };
