// The page with the drawing (media/page.js): its place in the window, what it and the plugin say to
// each other, and who has the keyboard.
const vscode = require("vscode");
const crypto = require("crypto");
const fs = require("fs");
const { fail, inform } = require("./boxes");

// The frame of a page, with the addresses of its files
function htmlOf(context, webview, name) {
  const media = vscode.Uri.joinPath(context.extensionUri, "media");
  const frame = fs.readFileSync(vscode.Uri.joinPath(media, name).fsPath, "utf8");
  const nonce = crypto.randomBytes(16).toString("hex");
  return frame
    .replace(/{{media}}/g, String(webview.asWebviewUri(media)))
    .replace(/{{source}}/g, webview.cspSource)
    .replace(/{{nonce}}/g, nonce);
}

// `hears`: gets all that the page is told, also when there is none. `take`: what the page asks the
// other parts for, `{ type: act }`. `begin`: a page listens from now on, and knows nothing yet.
// `end`: it was closed. `title`: that of a new page, if something is open already
function viewOf({ context, take, begin, end, title, hears }) {
  let panel;
  let isHere = false;
  let isReady = false; // its page has begun; it listens
  let hasKeys = false;
  let gotKeys = 0;
  // it has the keyboard; when it got it; since when it waits for it (it gets it as soon as it
  // listens)
  let wantsKeys = 0;
  // when the person was last in the page of another plugin. Infinity: the keyboard stays where it
  // is
  let elsewhere = 0;
  let wanted;
  // until it listens: what to select, `{ what, isAlone, isFromText }` as in drawing.js; and what
  // else it was told
  let late = [];
  let look = context.globalState.get("look", {}); // as the user likes the page
  const tell = (message) => {
    hears(message);
    if (isReady) panel.webview.postMessage(message);
    // (`ready` sends all the rest)
    else if (message.type === "say" || message.type === "changes") late.push(message);
  };
  const TAKE = {
    // what the page says
    here: () => void (isHere = true),
    broken: () => renew(),
    ready() {
      isReady = true;
      if (wantsKeys > elsewhere) panel.reveal();
      wantsKeys = 0;
      tell({ type: "look", look });
      begin();
      late.splice(0).forEach(tell);
    },
    look: (m) => keepLook(m.look),
    keys(m) {
      hasKeys = m.has;
      if (!hasKeys) return;
      gotKeys = Date.now();
      passKeys();
    },
    copy: (m) => vscode.env.clipboard.writeText(m.text),
    ...take,
  };
  function keepLook(more) {
    look = { ...look, ...more };
    return context.globalState.update("look", look);
  }
  function setLook(more) {
    // (the page does not know it yet)
    keepLook(more);
    tell({ type: "look", look });
  }

  // Something that has happened is said where the user looks: on the drawing, or in a box if that
  // is not in front. `isOnTheWay`: what comes of it is said as well, so this needs no box. "": what
  // was said is over
  const report = (text, isOnTheWay) =>
    panel && panel.visible
      ? tell({ type: "say", text })
      : void (text && !isOnTheWay && inform(text));

  // `act` takes a while. That is said in the page, or in a box if that is not in front
  async function working(title, act) {
    tell({ type: "working", title });
    try {
      return await vscode.window.withProgress(
        {
          location:
            panel && panel.visible
              ? vscode.ProgressLocation.Window
              : vscode.ProgressLocation.Notification,
          title,
        },
        act,
      );
    } finally {
      tell({ type: "working" });
    }
  }

  // `restored`: the panel of the last session, in its place. `column`: where, if it takes the place
  // of another one (`renew`)
  function open(restored, column) {
    if (panel) return restored ? restored.dispose() : panel.reveal(undefined, true);
    if (!column) patience = 10000;
    const media = vscode.Uri.joinPath(context.extensionUri, "media");
    const options = { enableScripts: true, localResourceRoots: [media] };
    if (restored) restored.webview.options = options;
    const own = (panel =
      restored ||
      vscode.window.createWebviewPanel(
        "circuit.schematic",
        "Circuit",
        { viewColumn: column || vscode.ViewColumn.One, preserveFocus: elsewhere === Infinity },
        { ...options, retainContextWhenHidden: true },
      ));
    own.iconPath = vscode.Uri.joinPath(media, "circuit.svg");
    const name = title();
    if (name) own.title = name;
    isHere = isReady = hasKeys = false;
    [wanted, late] = [undefined, []];
    // (no hand is as fast as that: the text came right after the keyboard)
    own.onDidChangeViewState(() => Date.now() - gotKeys < 200 && setTimeout(passKeys, 100));
    own.onDidDispose(() => {
      if (own !== panel) return;
      panel = undefined;
      isReady = false;
      end();
    });
    own.webview.onDidReceiveMessage((m) =>
      Promise.resolve(own === panel && m.type in TAKE && TAKE[m.type](m)).catch((e) =>
        fail(e.message),
      ),
    );
    own.webview.html = htmlOf(context, own.webview, "page.html");
    watchPage(own);
  }

  // VS Code brings a page and its files through a worker that all windows share. If an answer is
  // lost there, the window stays empty. Then another page takes the place of this one: when a file
  // has not come, or when the page has not begun after `patience` milliseconds. That is longer each
  // time: the computer can be slow
  let patience;
  function watchPage(own) {
    setTimeout(
      () => own === panel && !isHere && (own.visible ? renew() : watchPage(own)),
      patience,
    ); // (it begins when it is seen)
  }
  function renew() {
    if (patience > 100000) {
      return fail(
        "The page of the schematic does not load. Close this window and start the program again.",
      );
    }
    const own = panel;
    const kept = [wanted, late, wantsKeys];
    patience *= 2;
    panel = undefined;
    // (first the new one: a group of editors without a tab closes)
    open(undefined, own.viewColumn || vscode.ViewColumn.One);
    [wanted, late, wantsKeys] = kept;
    own.dispose();
  }

  // ------------------------------------------------------------------- the keyboard

  // The keyboard goes to the page, if it is not there: VS Code takes it away for a moment, and a
  // key that is pressed then is lost
  function focus() {
    wantsKeys = isReady ? 0 : Date.now(); // (then it gets it in `ready`)
    if (!panel.active || !hasKeys) panel.reveal();
  }
  // The same after VS Code has taken it away, if the page `had` it
  function giveBack(had) {
    if (had && isReady) panel.reveal();
    else wantsKeys = had ? Date.now() : 0;
  }

  // `act` shows something beside the page. VS Code can make that the active editor: the keys of a
  // person who is in the page would go there
  async function keepKeys(act) {
    const had = hasKeys;
    try {
      return await act();
    } finally {
      if (had && hasKeys && panel && !panel.active) panel.reveal();
    }
  }

  // When the box of `Ctrl+P` closes, VS Code gives the keyboard back to the page and then opens the
  // text. On a busy computer the page takes it last: the text is in front, and what is typed goes
  // to a page that nobody sees. The text gets it
  function passKeys() {
    if (panel && !panel.visible && elsewhere < Infinity && vscode.window.activeTextEditor) {
      vscode.commands.executeCommand("workbench.action.focusActiveEditorGroup");
    }
  }

  // A command of the page: from a key, the menu or the command palette
  async function command(name) {
    const isOpened = !panel;
    if (isOpened) open();
    focus();
    for (let k = 0; k < 100 && !isReady; k++) await new Promise((done) => setTimeout(done, 50));
    // (or the find box has the keyboard, and loses it)
    for (let k = 0; k < 20 && !hasKeys; k++) await new Promise((done) => setTimeout(done, 20));
    tell({ type: "do", command: name, isOpened });
  }

  return {
    get isOpen() {
      return Boolean(panel);
    },
    get isSeen() {
      return Boolean(panel && panel.visible);
    },
    get isReady() {
      return isReady;
    },
    get column() {
      return panel && panel.viewColumn;
    },
    get look() {
      return look;
    },
    get elsewhere() {
      return elsewhere;
    },
    get wanted() {
      return wanted;
    },
    set wanted(one) {
      wanted = one;
    },
    set title(text) {
      if (panel) panel.title = text;
    },
    tell,
    report,
    working,
    keepLook,
    setLook,
    open,
    focus,
    giveBack,
    keepKeys,
    command,
    reveal: () => panel && panel.reveal(),
    leaveKeys: (since) => void (elsewhere = since),
  };
}

module.exports = { viewOf, htmlOf };
