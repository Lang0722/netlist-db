// What the agent does for one question of the person, as the history of the netlist knows it
// (history.js of the circuit plugin): each change is kept with its reason and with that question,
// and when the turn is over, all that it has changed is shown in one go. If that is a new netlist,
// it is opened.
const MOST = 400; // letters of a question

const isLook = ({ parsed_cmd: all }) =>
  Array.isArray(all) &&
  all.length > 0 &&
  // (so a harness calls a command that only reads)
  all.every(({ type }) => /^(read|list_files|search)$/.test(type));
// A command as the person would type it: most of them are for a shell, `["bash", "-c", "sed …"]`
const wordsOf = (command) => {
  const all = [command || []].flat().map(String);
  return /(^|\/)(ba|z|da|k|c|tc)?sh$/.test(all[0]) && /^-\w*c$/.test(all[1]) && all.length > 2
    ? all[2]
    : all.join(" ");
};

// `fullOf(name)`: the path of a file as the agent names it
function turnsOf({ circuit: { history, openNew }, files: { fullOf }, view }) {
  let asked = [];
  let turn;
  // what the person has said for it; the turn that is at work, and what ends it in the circuit
  // plugin
  let over;
  // the files that are written for this question, as far as the agent has told (answers.js): and
  // why, if it has said that
  const told = new Map();
  const running = new Map(); // commands and edits that are at work, by their ids: what ends them
  // what a command is for, by its id: the question whether it may run says it
  const meant = new Map();
  // the files that are new, and nobody was asked about them (else proposed.js has shown them)
  const added = new Set();

  const question = () => {
    const text = asked.join("\n\n");
    return text.length > MOST ? `${text.slice(0, MOST)} …` : text;
  };
  // (without a turn it is an agent that runs elsewhere)
  const about = () => (turn ? { turn, asked: question() } : {});
  function end(id) {
    if (running.has(id)) running.get(id)();
    running.delete(id);
  }
  // What is new is shown now. But not when the netlist that is open was changed, too: then the
  // person sees that (a file to try something would take its place). And if the agent is at work
  // again, it is shown when that is done. `texts`: what was changed
  async function showNew({ texts = {} } = {}) {
    if (turn || !added.size) return;
    const files = [...added];
    added.clear();
    if (!Object.keys(texts).length) await view.keepKeys(() => openNew(files));
  }

  return {
    // The person has said this. It can also be while the agent is at work
    asks(text) {
      if (!turn) asked = [];
      asked.push(text.trim());
    },
    begin() {
      turn = new Date().toISOString();
      over = history.turn({ turn });
    },
    // The answer is a promise: what is different from before the question (`turn` of the circuit
    // plugin)
    end() {
      const done = over;
      // (what goes on behind a conversation has no end that belongs to it)
      [...running.keys()].forEach(end);
      for (const one of [told, meant]) one.clear();
      [turn, over] = [];
      const changed = done && done().catch(() => undefined);
      if (changed) changed.then(showNew).catch(() => {});
      return changed;
    },
    // What the agent says
    hear(m) {
      const { type, call_id: id, source } = m;
      if (type === "exec_approval_request" && m.reason) {
        meant.set(id, m.reason.trim().split("\n")[0]);
      } else if (type === "exec_command_begin" && !isLook(m)) {
        running.set(
          id,
          history.command({
            ...(source === "user_shell" ? { by: "hand" } : about()),
            ...(meant.has(id) && { title: meant.get(id) }),
            text: `$ ${wordsOf(m.command)}`,
          }),
        );
      } // (with `!` the person has typed it)
      else if (type === "patch_apply_begin") {
        const done = history.command({ title: undefined, ...about() });
        const changes = Object.entries(m.changes || {});
        for (const [name, change] of changes) {
          if (m.auto_approved && change.type === "add") added.add(fullOf(name));
        }
        // (an agent of the person's own may not tell it)
        running.set(id, () => done(changes.every(([name]) => told.has(fullOf(name)))));
      } else if (/^(exec_command|patch_apply)_end$/.test(type)) end(id);
    },
    // Who writes this file, for the history. `reason`: what the agent says of it
    who(file, reason = "") {
      const [title, ...more] = String(reason).trim().split("\n");
      told.set(file, title || told.get(file));
      return { by: "agent", title: title || undefined, text: more.join("\n").trim(), ...about() };
    },
    reasonOf: (file) => told.get(file),
  };
}

module.exports = { turnsOf };
