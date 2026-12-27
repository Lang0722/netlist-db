// The place of the page in the window: it loads the page there, carries what the page and the plugin say to each other, and knows
// who has the keyboard. Which of the two pages that is does not matter here: `face` is the plugin's side of it (face.js).
const vscode = require("vscode");
const crypto = require("crypto");
const fs = require("fs");
const { fail } = require("./boxes");

// `media`: the folder of the pages; `shared`: that of the circuit plugin, whose words and signs they use
function viewOf({ circuit, media, shared }) {
  let face, page, load; // the plugin's side of the page that is shown, the place for it in the window, and what loads it there
  let isHere = false, hasKeys = false, wantsKeys = false; // the page is there, it has the keyboard, or gets it then
  let keeping = 0, typed = 0; // how much is being shown for the agent now; when the person was last on the page

  const tell = (type, more) => page && isHere && page.webview.postMessage({ type, ...more });
  const place = () => page && face.place();

  // ------------------------------------------------------------------- the keyboard

  const leaveKeys = () => circuit.leaveKeys(keeping ? Infinity : typed);
  // What is shown for the agent, or for a link on its page, leaves the keyboard where the person has it
  async function keepKeys(act) {
    const had = hasKeys, began = Date.now();
    keeping++;
    leaveKeys();
    try {
      return await act();
    } finally {
      keeping--;
      leaveKeys();
      if (had && page && Date.now() - began < 1000) page.show(false); // (VS Code can take it. After a longer time the person can be elsewhere)
    }
  }
  function isTyping() {
    typed = Date.now();
    leaveKeys();
  }
  function focus() {
    wantsKeys = !isHere || !face.isReady(); // (VS Code cannot give the keyboard to a page that is not there yet)
    return vscode.commands.executeCommand("agent.page.focus");
  }

  // ----------------------------------------------------------------------- the page

  const TAKE = { // what both pages say
    here: () => (isHere = true),
    keys(m) {
      hasKeys = m.has;
      if (hasKeys) isTyping();
    },
    copy: (m) => vscode.env.clipboard.writeText(m.text),
    web: (m) => /^https?:/.test(m.url) && vscode.env.openExternal(vscode.Uri.parse(m.url)),
  };
  function resolveWebviewView(view) {
    page = view;
    view.webview.options = { enableScripts: true, localResourceRoots: [media, shared] };
    view.webview.onDidReceiveMessage(async ({ type, ...m }) => {
      const take = view === page && (isHere || type === "here") && (face.take[type] || TAKE[type]); // (the page before can still say something)
      if (take) await Promise.resolve(take(m)).catch((e) => fail(e.message));
    });
    const gone = () => { isHere = hasKeys = false; face.left(); };
    view.onDidDispose(() => view === page && (page = undefined, gone()));
    load = () => {
      const nonce = crypto.randomBytes(16).toString("hex"), given = { media: view.webview.asWebviewUri(media), circuit: view.webview.asWebviewUri(shared), source: view.webview.cspSource, nonce };
      gone();
      view.webview.html = fs.readFileSync(vscode.Uri.joinPath(media, face.file).fsPath, "utf8").replace(/{{(\w+)}}/g, (all, name) => String(given[name]));
    };
    // (VS Code can lose a page on its way: the circuit plugin tells about it)
    const again = (patience) => setTimeout(() => { if (view !== page || isHere || patience > 100000) return; if (view.visible) load(); again(view.visible ? patience * 2 : patience); }, patience);
    load();
    again(10000);
  }

  return {
    get face() { return face; },
    get isHere() { return isHere; },
    tell, keepKeys, isTyping, focus,
    // The page is this one from now on
    turnTo(other) {
      face = other;
      if (page) load();
    },
    // The page can be used now
    ready() {
      if (wantsKeys) page.show(false);
      wantsKeys = false;
    },
    // What the person has in front is another place. (While there is no page, nobody needs to know it)
    place,
    // The agent is at work, or no longer
    busy(is) {
      face.busy(is);
      vscode.commands.executeCommand("setContext", "agent.isBusy", is);
      place();
    },
    // The agent waits for so many answers
    count(waiting) {
      if (page) page.badge = { value: waiting, tooltip: waiting ? "The agent waits for your answer" : "" }; // (VS Code 1.89 takes 0 away, and not `undefined`)
    },
    // The agent asks something: whoever does not see the page gets a note
    async call() {
      if (page && page.visible) return;
      if (await vscode.window.showInformationMessage("The agent asks you something before it goes on.", "Show")) focus();
    },
    provider: { resolveWebviewView },
  };
}

module.exports = { viewOf };
