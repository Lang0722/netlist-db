// The plugin's side of the page that has the agent in a terminal (media/page.js): the program agenttui draws the conversation, and
// asks what the person has to decide. The other page is chat.js; both have the same parts.
const path = require("path");
const { terminal } = require("./talk");

const KEPT = 4 * 2 ** 20; // letters of the terminal, for a page that begins anew

// `window`: what the pages need of the plugin (the end of extension.js)
function terminalOf({ circuit, programs, base, environment, version, texts, tell, conversation, begin, isTyping, readClipboard, pageIsReady }) {
  let kept = "", size, number = 0; // what the terminal shows; its columns and lines
  function out(text) {
    kept += text;
    const clear = kept.lastIndexOf("\x1b[3J"); // (then all of it is written again)
    if (clear > 0) kept = kept.slice(clear);
    if (kept.length > KEPT) kept = kept.slice(kept.indexOf("\n", kept.length - KEPT) + 1);
    tell("out", { text });
  }
  return {
    file: "page.html",
    isReady: () => size !== undefined,
    clear() {
      kept = "";
      tell("clear");
      tell("begin");
    },
    start: ({ env: agentEnv, tell, ...options }) => terminal({
      ...options, tools: { agent: programs.agent, page: programs.page }, socket: `${base}.${++number}.tui.sock`, size, agentEnv, tell: { ...tell, out },
      env: { ...environment(), TERM: "xterm-256color", COLORTERM: "truecolor", TERM_PROGRAM: "vscode", TERM_PROGRAM_VERSION: version },
    }),
    asks: (m) => m.type === "apply_patch_approval_request" && texts.show(m.call_id, m.changes).catch(() => {}), // (the page shows the difference, too)
    place(isBusy) {
      const now = circuit.state();
      if (!now) return tell("place", { parts: ["No netlist is open"], title: "Open a netlist", acts: [] });
      const { deck, level, selected } = now, what = selected && (selected.part || selected.net);
      tell("place", {
        parts: [path.basename(deck), level.path || "top level", ...(what ? [what] : [])], title: "The agent sees this place. Click to show it",
        acts: isBusy ? [["Stop", "stop", "Stop the agent (Esc)", "stop"]] : [["Explain", "explain", `Explain ${what || level.path || "the netlist"} (Ctrl+F9)`], ["Checks", "checks", "Go through what may be a mistake in the netlist"]],
      });
    },
    cite: ({ full }) => conversation() && conversation().type(`${full} `),
    earlier: () => begin(""),
    take: {
      ready(m) {
        size = m.size;
        pageIsReady();
        if (!conversation()) return begin();
        tell("out", { text: kept });
        conversation().resize(...size);
      },
      size(m) {
        size = m.size;
        if (conversation()) conversation().resize(...size);
      },
      input(m) {
        isTyping();
        if (conversation()) conversation().type(m.text);
      },
      paste: async () => tell("paste", { text: await readClipboard() }),
    },
  };
}

module.exports = { terminalOf };
