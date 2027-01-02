// What the terminal shows of the changes that the agent makes. It can change files many times until
// it is done: so each time is one short line there, and at the end of the turn comes all that is
// different from before the question, in one go: in the texts, and in words of the circuit.
// agenttui would draw each edit with its difference, whichever agent makes it. So what the agent
// says goes through here on its way there (talk.js).
const fs = require("fs");
const { countsOf, fitting, joined } = require("./change");
const { parse } = require("./lines");

const MOST = 120;
// lines of the differences at the end: with more of them the answer of the agent would be far
// above. And so many are worth to begin with a file
const FEW = 8;
const LONG = 160; // letters of a reason
// ms that a line waits for what this window has to say to it
const PATIENCE = { question: 1500, end: 8000 };
const DONE = { add: "Added", delete: "Deleted", update: "Edited" };

const isEnd = ({ type }) => type === "task_complete" || type === "turn_aborted";
const info = (message) => ({ type: "background_event", message });
const counted = (change) => {
  const [more, less] = countsOf(change);
  return `(+${more} -${less})`;
}; // (as agenttui has it)
const realOf = (file) => {
  try {
    return fs.realpathSync(file);
  } catch {
    return file;
  }
};
// What a promise gives; undefined: it takes longer, or there is nothing
const soon = (promise, ms) =>
  new Promise((done) => {
    const timer = setTimeout(done, ms);
    promise.then((what) => {
      clearTimeout(timer);
      done(what || undefined);
    });
  });

// The edits of one turn. `names`: `fullOf(name)`, the path of a file as the agent names it;
// `shortOf(file)`, its name for the person; `reasonOf(file)`, why it is changed, if somebody has
// said so
function turnOf({ fullOf, shortOf, reasonOf }) {
  const open = new Map();
  const made = []; // those that are being made, by their ids; and `[file, change]`, in their order
  const nameOf = (name) => shortOf(fullOf(name));

  function lineOf(changes) {
    const reason = reasonOf(fullOf(changes[0][0])) || "";
    const what =
      changes.length > 3
        ? `Edited ${changes.length} files`
        : changes
            .map(
              ([name, change]) =>
                `${DONE[change.type] || DONE.update} ${nameOf(name)} ${counted(change)}`,
            )
            .join(", ");
    return info(
      `${what}${reason && ": "}${reason.length > LONG ? `${reason.slice(0, LONG)} …` : reason}`,
    );
  }
  // What is different in the end in the files that are not `known`, `[[file, change]]`, as the
  // edits tell it. (A file can have another name then)
  function others(known) {
    const files = new Map();
    const isKnown = new Set([...known, ...known.map(realOf)]);
    for (const [name, change] of made) {
      const file = fullOf(name);
      const { from = file, changes = [] } = files.get(file) || {};
      files.delete(file);
      files.set(change.move_path ? fullOf(change.move_path) : file, {
        from,
        changes: [...changes, change],
      });
    }
    return [...files]
      .filter(([file]) => !isKnown.has(file) && !isKnown.has(realOf(file)))
      .map(([file, { from, changes }]) => {
        const one = joined(changes);
        return from === file || (one && one.type === "add")
          ? [file, one]
          : [from, { type: "update", unified_diff: "", ...one, move_path: file }];
      })
      .filter(([, one]) => one);
  }

  return {
    // What is shown in place of this message of the agent; undefined: nothing. (Most of them are
    // about something else, and stay)
    shown(m) {
      if (m.type === "patch_apply_begin") {
        return void open.set(m.call_id, Object.entries(m.changes || {}));
      }
      const changes = m.type === "patch_apply_end" && open.get(m.call_id);
      if (!changes) return m;
      open.delete(m.call_id);
      if (!m.success) {
        return {
          ...m,
          stderr: [changes.map(([name]) => nameOf(name)).join(", "), m.stderr]
            .filter(Boolean)
            .join(": "),
        };
      }
      made.push(...changes);
      return changes.length ? lineOf(changes) : undefined;
    },
    // All of it, `[message, …]`. The circuit plugin knows `words`, what is different in the
    // circuit, or `fault`, why nobody can read the netlist now; and `texts`, what is different in
    // `files`, those of the netlist, also where a command has changed them. `isAborted`: an edit
    // that has no end was not made
    total({ words, fault, texts = {}, files = [] } = {}, isAborted = false) {
      // (not every agent says when it is done)
      if (!isAborted) for (const changes of open.values()) made.push(...changes);
      const all = [...Object.entries(texts), ...others(files)];
      const said = [];
      const shown = {};
      const more = [];
      let room = MOST;
      for (const [file, change] of all) {
        const isLong = change.content === undefined && change.unified_diff === undefined;
        // (of a very long one the plugin tells only that it is there)
        const [part, left] = isLong || room < FEW ? [] : fitting(change, room);
        if (part) {
          shown[file] = part;
          room -= (part.content || part.unified_diff).split("\n").length;
        } else more.push(`${shortOf(file)} ${isLong ? "(many lines)" : counted(change)}`);
        if (left) more.push(`${left} more ${left > 1 ? "lines" : "line"} of ${shortOf(file)}`);
      }
      if (Object.keys(shown).length) {
        said.push(
          { type: "patch_apply_begin", call_id: "all", auto_approved: true, changes: shown },
          { type: "patch_apply_end", call_id: "all", success: true },
        );
      }
      if (more.length) {
        said.push(
          info(
            `Not shown here: ${more.join(", ")}.${Object.keys(texts).length ? " “Text” above the drawing shows all of the netlist." : ""}`,
          ),
        );
      }
      // (what a person wants to know first is last: it stands right above the place where they
      // type)
      if (fault) {
        said.push({ type: "warning", message: `The netlist cannot be read now: ${fault}` });
      } else if (words && words.length) {
        said.push(info(`In the circuit:${words.length > 1 ? "\n" : " "}${words.join("\n")}`));
      } else if (words && Object.keys(texts).length) {
        said.push(info("The circuit is the same: only the text of the netlist is different."));
      }
      if (made.length && !all.length) {
        said.push(info("The files are as they were before the question."));
      }
      return said;
    },
  };
}

// What a saved conversation shows when it is opened again: each of its turns in the same way. (What
// the circuit plugin had said is not there any more)
function replayed(all, names) {
  const out = [];
  let turn = turnOf(names);
  for (const m of all) {
    if (m.type === "user_message" || isEnd(m)) {
      out.push(...turn.total());
      turn = turnOf(names);
    }
    const shown = turn.shown(m);
    if (shown) out.push(shown);
  }
  return [...out, ...turn.total()];
}

// `pass(line)`: to agenttui. `names`: see above
function editsOf({ pass, names }) {
  let turn;
  // the turn that is at work, and whether the agent has done more in it than to answer
  let hasActed = false;
  let waiting;
  let last; // the lines that have come while one before them waits; and the end of that

  const put = (m, helper) =>
    pass(JSON.stringify({ id: "", ...(helper && { thread_id: helper }), msg: m }));
  // Until `told` is there, all that comes waits behind this line: so everything stays in its order
  function hold(told, patience, act) {
    waiting = [];
    last = soon(told, patience).then((what) => {
      const all = waiting;
      waiting = undefined;
      act(what);
      for (const one of all) line(...one);
    });
  }

  // A line of the agent. `m`: what it says; `helper`: one of its helpers, if that says it; `told`:
  // a promise, what this window has to say to it: to a question about a change, what that does to
  // the circuit; to the end of a turn, what is different now
  function line(text, m = {}, helper = "", told = undefined) {
    if (told) told = Promise.resolve(told).catch(() => undefined);
    if (waiting) return void waiting.push([text, m, helper, told]);
    if (m.type === "session_configured") {
      turn = undefined;
      const all = m.initial_messages || [];
      return pass(
        all.some(({ type }) => type === "patch_apply_begin")
          ? JSON.stringify({
              ...parse(text),
              msg: { ...m, initial_messages: replayed(all, names) },
            })
          : text,
      );
    }
    if (m.type === "task_started" && !helper && !turn) [turn, hasActed] = [turnOf(names), false];
    if (/_begin$/.test(m.type)) hasActed = true;
    if (m.type === "apply_patch_approval_request" && told) {
      return hold(told, PATIENCE.question, (words = []) =>
        words.length
          ? put(
              {
                ...m,
                reason: `${m.reason || "(none was given)"}\nIn the circuit: ${words.join("\n")}`,
              },
              helper,
            )
          : pass(text),
      );
    }
    if (isEnd(m) && !helper && turn) {
      const over = turn;
      const end = (what) => {
        for (const one of over.total(what, m.type === "turn_aborted")) put(one);
        pass(text);
      };
      turn = undefined;
      return told && hasActed ? hold(told, PATIENCE.end, end) : end();
    }
    const shown = turn ? turn.shown(m) : m;
    if (shown === m) return pass(text);
    if (!shown) return;
    put(shown, helper);
    // (an edit would bring the line “Working” back. This does so, and says nothing)
    put({ type: "stream_error", message: "" }, helper);
  }

  return {
    line,
    // All that has come is passed on
    async settled() {
      while (waiting) await last;
    },
  };
}

module.exports = { editsOf };
