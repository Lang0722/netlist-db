// The page of the agent in the window (media/page.js): it is loaded here, what it and the plugin
// say to each other goes through here, and so does the keyboard. The page has a terminal, and above
// it a line with the place that the agent sees.
const vscode = require("vscode");
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const { fail, inform } = require("./boxes");

// `media`: the folder of the page
function viewOf({ circuit, media }) {
  let page;
  let load; // its place in the window, and what loads it there
  let isHere = false;
  let isReady = false;
  let hasKeys = false;
  let wantsKeys = false; // it is there, its terminal is, too, it has the keyboard, or gets it then
  let keeping = 0;
  let typed = 0; // how much is being shown for the agent now; when the person was last on the page
  let isBusy = false;
  let waiting = 0; // the agent is at work; messages that wait until it is done

  const tell = (type, more) => page && isHere && page.webview.postMessage({ type, ...more });

  // ------------------------------------------------------------------- the keyboard

  const leaveKeys = () => circuit.leaveKeys(keeping ? Infinity : typed);
  // What is shown for the agent, or for a link on its page, leaves the keyboard where the person
  // has it
  async function keepKeys(act) {
    const had = hasKeys;
    const began = Date.now();
    keeping++;
    leaveKeys();
    try {
      return await act();
    } finally {
      keeping--;
      leaveKeys();
      // (VS Code can take it. After a longer time the person can be elsewhere)
      if (had && page && Date.now() - began < 1000) page.show(false);
    }
  }
  function isTyping() {
    typed = Date.now();
    leaveKeys();
  }
  function focus() {
    wantsKeys = !isReady; // (VS Code cannot give the keyboard to a page that is not there yet)
    return vscode.commands.executeCommand("agent.page.focus");
  }

  // Shows it, or closes it if it is there
  const turn = () =>
    page && page.visible ? vscode.commands.executeCommand("workbench.action.closePanel") : focus();

  // ----------------------------------------------------------------------- the page

  const HEARS = {
    // what the page says, and what is done then: `{ type: take(message) }`. The other parts have
    // theirs in extension.js
    here: () => (isHere = true),
    keys(m) {
      hasKeys = m.has;
      if (hasKeys) isTyping();
    },
    copy: (m) => vscode.env.clipboard.writeText(m.text),
    paste: async () => tell("paste", { text: await vscode.env.clipboard.readText() }),
    web: (m) => /^https?:/.test(m.url) && vscode.env.openExternal(vscode.Uri.parse(m.url)),
  };
  function resolveWebviewView(view) {
    page = view;
    view.webview.options = { enableScripts: true, localResourceRoots: [media] };
    view.webview.onDidReceiveMessage(async ({ type, ...m }) => {
      // (the page before can still say something)
      const take = view === page && (isHere || type === "here") && HEARS[type];
      if (take) await Promise.resolve(take(m)).catch((e) => fail(e.message));
    });
    const gone = () => (isHere = isReady = hasKeys = false);
    view.onDidChangeVisibility(() => view === page && circuit.makeRoom(view.visible));
    circuit.makeRoom(true);
    view.onDidDispose(() => view === page && ((page = undefined), gone()));
    load = () => {
      const nonce = crypto.randomBytes(16).toString("hex");
      const given = {
        media: view.webview.asWebviewUri(media),
        source: view.webview.cspSource,
        nonce,
      };
      gone();
      view.webview.html = fs
        .readFileSync(vscode.Uri.joinPath(media, "page.html").fsPath, "utf8")
        .replace(/{{(\w+)}}/g, (all, name) => String(given[name]));
    };
    // (VS Code can lose a page on its way: the circuit plugin tells about it)
    const again = (patience) =>
      setTimeout(() => {
        if (view !== page || isHere || patience > 100000) return;
        if (view.visible) load();
        again(view.visible ? patience * 2 : patience);
      }, patience);
    load();
    again(10000);
  }
  // The line above the terminal: the netlist, the level, and what is selected in it, with buttons
  // (`act` in commands.js) for that
  function place() {
    const now = circuit.state();
    if (!now) {
      return tell("place", { parts: ["No netlist is open"], title: "Open a netlist", acts: [] });
    }
    const {
      deck,
      level,
      selected: { parts, nets },
    } = now;
    const what = circuit.library().Words.names([...parts, ...nets.map(({ net }) => net)], 3);
    return tell("place", {
      parts: [path.basename(deck), level.path || "top level", ...(what ? [what] : [])],
      title: "The agent sees this place. Click to show it",
      acts: isBusy
        ? [["Stop", "stop", "Stop the agent (Esc)", "stop"]]
        : [
            ["Explain", "explain", `Explain ${what || level.path || "the netlist"} (Ctrl+F9)`],
            ["Checks", "checks", "Go through what may be a mistake in the netlist"],
          ],
    });
  }

  return {
    get isHere() {
      return isHere;
    },
    get isReady() {
      return isReady;
    },
    tell,
    keepKeys,
    isTyping,
    focus,
    turn,
    place,
    hears: (all) => Object.assign(HEARS, all),
    // Its terminal is there: from now on the page can be used
    ready() {
      isReady = true;
      if (wantsKeys) page.show(false);
      wantsKeys = false;
      place();
    },
    // The agent is at work, or no longer
    busy(is) {
      isBusy = is;
      vscode.commands.executeCommand("setContext", "agent.isBusy", is);
      place();
    },
    // So many messages of the commands wait until the agent is done
    waits(count) {
      if (count > waiting) inform("The agent does this when it is done with the last question");
      waiting = count;
    },
    // The agent waits for so many answers
    count(answers) {
      circuit.setWaiting(answers);
      if (page) {
        page.badge = { value: answers, tooltip: answers ? "The agent waits for your answer" : "" };
      } // (VS Code 1.89 takes 0 away, and not `undefined`)
    },
    // The agent asks something: whoever does not see the page gets a note
    async call() {
      if (page && page.visible) return;
      if (
        await vscode.window.showInformationMessage(
          "The agent asks you something before it goes on.",
          "Show",
        )
      ) {
        focus();
      }
    },
    provider: { resolveWebviewView },
  };
}

module.exports = { viewOf };
