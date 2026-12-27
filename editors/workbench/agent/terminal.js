// The plugin's side of the page that has the agent in a terminal (media/page.js): the program agenttui draws the conversation, and
// asks what the person has to decide. The other page is chat.js.
const path = require("path");
const { FACE } = require("./face");
const { terminal } = require("./talk");

const KEPT = 4 * 2 ** 20; // letters of the terminal, for a page that begins anew

// `note(text)`: a line for a moment, for what this page cannot show
function terminalOf({ circuit, commands, conversation, links, note, pageIsReady, readClipboard, setup, texts, version, view: { isTyping, tell } }) {
  let kept = "", size, number = 0, waiting = 0; // what the terminal shows; its columns and lines; messages that wait for the end of a turn
  function out(text) {
    kept += text;
    const clear = kept.lastIndexOf("\x1b[3J"); // (then all of it is written again)
    if (clear > 0) kept = kept.slice(clear);
    if (kept.length > KEPT) kept = kept.slice(kept.indexOf("\n", kept.length - KEPT) + 1);
    tell("out", { text });
  }
  return {
    ...FACE, file: "page.html",
    isReady: () => size !== undefined,
    clear() {
      kept = "";
      tell("clear");
      tell("begin");
    },
    start: ({ env: agentEnv, tell, ...options }) => terminal({
      ...options, tools: setup.programs, socket: `${setup.base}.${++number}.tui.sock`, size, agentEnv, tell: { ...tell, out },
      env: { ...setup.environment(), TERM: "xterm-256color", COLORTERM: "truecolor", TERM_PROGRAM: "vscode", TERM_PROGRAM_VERSION: version },
    }),
    asks: (m) => m.type === "apply_patch_approval_request" && texts.show(m.call_id, m.changes).catch(() => {}), // (the page shows the difference, too)
    answered: (key, op) => texts.answered(key, Boolean(op && /^approved/.test(op.decision))),
    waits({ length }) {
      if (length > waiting) note("The agent does this when it is done with the last question");
      waiting = length;
    },
    over: (more) => tell("over", more),
    place() {
      const now = circuit.state();
      if (!now) return tell("place", { parts: ["No netlist is open"], title: "Open a netlist", acts: [] });
      const { deck, level, selected } = now, what = selected && (selected.part || selected.net);
      tell("place", {
        parts: [path.basename(deck), level.path || "top level", ...(what ? [what] : [])], title: "The agent sees this place. Click to show it",
        acts: conversation.isBusy ? [["Stop", "stop", "Stop the agent (Esc)", "stop"]] : [["Explain", "explain", `Explain ${what || level.path || "the netlist"} (Ctrl+F9)`], ["Checks", "checks", "Go through what may be a mistake in the netlist"]],
      });
    },
    cite: ({ full }) => conversation.now && conversation.now.type(`${full} `),
    earlier: () => conversation.begin(""),
    take: {
      ready(m) {
        size = m.size;
        pageIsReady();
        if (!conversation.now) return conversation.begin();
        tell("out", { text: kept });
        conversation.now.resize(...size);
      },
      size(m) {
        size = m.size;
        if (conversation.now) conversation.now.resize(...size);
      },
      input(m) {
        isTyping();
        if (conversation.now) conversation.now.type(m.text);
      },
      paste: async () => tell("paste", { text: await readClipboard() }),
      again: conversation.anew, act: commands.act, open: links.open,
      names: async ({ id, words, text }) => tell("names", { id, known: await links.known(words, text) }),
    },
  };
}

module.exports = { terminalOf };
