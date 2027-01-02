// The names in the text of the agent that are in the circuit, and what they mean: the terminal
// makes links of them.
//
// An answer is full of short names: those of the level that it is about. When somebody clicks on
// one, the drawing can show another level, with an `mm1` of its own. So each question keeps what
// was said, and the levels that the agent looked at.
const { parse } = require("./lines");

// (so a line of the terminal is found in the Markdown that it was made of)
const lettersOf = (text) => String(text || "").replace(/[^\p{L}\p{N}]+/gu, "");
const CODE = /`([^`\s]+)`/g; // so the agent writes a name
const MOST = 12; // levels that a name is looked for in
// The place that a call of a circuit tool was about, as the agent wrote it
function placeIn({ server, tool = "", arguments: given }) {
  if (server !== "circuit" && !tool.startsWith("circuit_")) return undefined;
  const { path, name, names, net, text } = parse(given);
  return [path, name, tool.endsWith("show") ? [names].flat()[0] : undefined, net, text].find(
    (one) => typeof one === "string",
  );
}

function namesOf(circuit, places) {
  // the questions of the conversation, `{ helper, said, code, looked }`, the last one first.
  // looked: paths of levels, too
  let asked = [];

  // An event of the agent, or of a helper that it has. `isOld`: it is of a conversation that was
  // opened again
  function hear(m, helper = "", isOld = false) {
    const one = asked.find((x) => x.helper === helper) || asked[0];
    if (m.type === "session_configured") {
      asked = [];
      for (const old of m.initial_messages || []) hear(old, "", true);
    } else if (m.type === "task_started" || m.type === "user_message") {
      const now = !isOld && circuit.state();
      asked.unshift({
        helper,
        said: "",
        code: new Set(),
        looked: [...(now ? [now.level.path] : []), ...(one ? one.looked.slice(0, MOST) : [])],
      });
    } else if (one && m.type === "tool_call_begin") {
      const place = placeIn(m);
      if (place !== undefined && circuit.state()) {
        one.looked.unshift(places.known(place).then((found) => found && found.level));
      } // (a promise: what it means now, where the drawing is now)
    } else if (one && m.type === "tool_call_end") one.said += lettersOf(m.result);
    else if (one && m.type === "agent_message") {
      one.said += lettersOf(m.message);
      for (const [, name] of String(m.message).matchAll(CODE)) one.code.add(name);
    }
  }

  // The question whose answer has this line. (A table breaks the text of its cells, and what is
  // still being written is not there yet)
  function questionOf(line) {
    const all = lettersOf(line);
    const words = line.split(/\s+/).map(lettersOf);
    return (
      asked.find(({ said }) => said.includes(all)) ||
      asked.find(({ said }) => words.every((word) => said.includes(word))) ||
      asked[0] || { code: new Set(), looked: [] }
    );
  }

  // What the words of a line name: `{ word: { at, what, title } }`. A plain word is only a name if
  // a cell or an element has it, or if the agent has written it as one
  async function known(words, line) {
    const found = {};
    if (!circuit.state()) return found;
    const { code, looked } = questionOf(line);
    const levels = [
      ...new Set([...(await Promise.all(looked.slice(0, MOST))), circuit.state().level.path]),
    ].filter((at) => at !== undefined);
    const wanted = words.filter((word) => !/^[\d.+-]+(e[+-]?\d+)?[a-z%]*$/i.test(word));
    const all = await Promise.all(
      wanted.map((word) => places.known(word, levels, !code.has(word) && !/[.\d_!<]/.test(word))),
    );
    for (const [k, one] of all.entries()) {
      if (one) {
        found[wanted[k]] = { at: one.at, what: one.what, title: `Show ${places.wordsFor(one)}` };
      }
    }
    return found;
  }
  return { hear, known };
}

module.exports = { namesOf };
