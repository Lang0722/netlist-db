// What the agent does for one question of the person, as the history of the netlist knows it (history.js of the circuit plugin): each change is
// kept with its reason and with that question, and when the turn is over, all that it has changed is shown in one go.
const MOST = 400; // letters of a question

const isLook = ({ parsed_cmd: all }) => Array.isArray(all) && all.length > 0 && all.every(({ type }) => /^(read|list_files|search)$/.test(type)); // (so a harness calls a command that only reads)
// A command as the person would type it: most of them are for a shell, `["bash", "-c", "sed …"]`
const wordsOf = (command) => { const all = [command || []].flat().map(String); return /(^|\/)(ba|z|da|k|c|tc)?sh$/.test(all[0]) && /^-\w*c$/.test(all[1]) && all.length > 2 ? all[2] : all.join(" "); };

// `fullOf(name)`: the path of a file as the agent names it
function turnsOf({ circuit: { history }, files: { fullOf } }) {
  let asked = [], turn, over; // what the person has said for it; the turn that is at work, and what ends it in the circuit plugin
  const told = new Map(); // the files that are written for this question, as far as the agent has told (answers.js): and why, if it has said that
  const running = new Map(); // commands and edits that are at work, by their ids: what ends them
  const meant = new Map(); // what a command is for, by its id: the question whether it may run says it

  const question = () => { const text = asked.join("\n\n"); return text.length > MOST ? `${text.slice(0, MOST)} …` : text; };
  const about = () => (turn ? { turn, asked: question() } : {}); // (without a turn it is an agent that runs elsewhere)
  function end(id) {
    if (running.has(id)) running.get(id)();
    running.delete(id);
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
    // The answer is a promise: what is different from before the question (`turn` of the circuit plugin)
    end() {
      const done = over;
      [...running.keys()].forEach(end); // (what goes on behind a conversation has no end that belongs to it)
      for (const one of [told, meant]) one.clear();
      [turn, over] = [];
      return done && done().catch(() => undefined);
    },
    // What the agent says
    hear(m) {
      const { type, call_id: id, source } = m;
      if (type === "exec_approval_request" && m.reason) meant.set(id, m.reason.trim().split("\n")[0]);
      else if (type === "exec_command_begin" && !isLook(m)) running.set(id, history.command({ ...(source === "user_shell" ? { by: "hand" } : about()), ...(meant.has(id) && { title: meant.get(id) }), text: `$ ${wordsOf(m.command)}` })); // (with `!` the person has typed it)
      else if (type === "patch_apply_begin") {
        const done = history.command({ title: undefined, ...about() });
        running.set(id, () => done(Object.keys(m.changes || {}).every((name) => told.has(fullOf(name))))); // (an agent of the person's own may not tell it)
      }
      else if (/^(exec_command|patch_apply)_end$/.test(type)) end(id);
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
