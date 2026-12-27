// The plugin's side of a page has these parts: chat.js and terminal.js give those that their page needs, and for all others
// nothing happens. So whoever has to do with the page need not know which one it is.
const nothing = () => {};

const FACE = {
  file: "", // the page, in media/
  take: {}, // what it says to the plugin: `{ type: take(message) }`
  isReady: () => true, // a conversation can begin on it
  left: nothing, // it is gone, and may come back
  place: nothing, // what the person has in front is another place

  // The conversation: another one begins, and `start(options)` begins it, as `agentOf` of talk.js does
  clear: nothing,
  start: nothing,
  // What is told of it: talk.js has the words for this
  event: nothing, asks: nothing, answered: nothing, given: nothing, waits: nothing, busy: nothing, over: nothing,

  // The agent writes a file through the window: `seen(file)` ends when the person has seen the change, then it is `written()`
  seen: async () => {},
  written: nothing,

  // What the commands of the person need: a sign for `cite` goes into the box, `earlier()` lists the saved conversations, and
  // `ask(op)` sends the agent a question of its protocol
  cite: nothing, earlier: nothing, ask: nothing,
  // How a message names the whole netlist, and what stands at its end about a name in it
  whole: () => "the whole netlist",
  noteOf: async () => "",
};

module.exports = { FACE };
