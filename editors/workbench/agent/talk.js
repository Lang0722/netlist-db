// The programs behind the page. The agent is one of them, `circuit-agent serve` or another one: it
// speaks the protocol of agenttui, JSON lines, one message each, on its input and output. agenttui
// itself draws the conversation in a terminal. All that the two say to each other goes through
// here: so the plugin knows what the agent does, and can put in a message.
//
//     media/page.js ⇄ circuit-agent pty ⇄ agenttui ⇄ circuit-agent relay ⇄ terminal ⇄ agentOf ⇄ the
//       agent
//
// What the agent says of its edits is shown in another way than agenttui would do it (edits.js).
// All else goes on as it is.
const { spawn } = require("child_process");
const fs = require("fs");
const net = require("net");
const { editsOf } = require("./edits");
const { eachLine, parse, send, listen } = require("./lines");

const QUESTIONS = {
  exec_approval_request: (m) => m.call_id,
  apply_patch_approval_request: (m) => m.call_id,
  elicitation_request: (m) => `${m.server_name}\t${m.request_id}`,
  selection_request: (m) => `choice\t${m.id}`,
};
const ANSWERS = {
  exec_approval: (m) => m.call_id,
  patch_approval: (m) => m.call_id,
  resolve_elicitation: (m) => `${m.server_name}\t${m.request_id}`,
  selection_response: (m) => `choice\t${m.id}`,
};
// what a question and its answer have in common
const keyOf = (m) => (QUESTIONS[m.type] ? QUESTIONS[m.type](m) : undefined);
const SAID = {
  user_input: (m) => String(m.text || ""),
  slash_command: (m) => `/${m.name} ${m.args || ""}`.trim(),
}; // what the person types for the agent
const isEnd = ({ type }) => type === "task_complete" || type === "turn_aborted";
const END = 4000; // ms that a program has to end by itself
const TAKES = 400; // ms that agenttui needs at most until a key has done something
const ASKS = "Would you like to make";
// so it begins a question about a change, and so many ms it has until that is there
const LATE = 2000;
const pause = (ms) => new Promise((done) => setTimeout(done, ms));

function end(child) {
  if (child.isGone || child.isEnding) return;
  child.isEnding = true;
  child.stdin.end();
  const timer = setTimeout(() => child.kill("SIGKILL"), END);
  child.on("close", () => clearTimeout(timer));
}

// `command`: the agent, with its environment `env`.
//
// `tell` has: line(text, message, helper, told), all that the agent says, as it says it;
// event(message, helper) of the agent, or of one of its helpers; asks(message, waiting) and
// answered(key, message, waiting) when the person has to decide, with how many questions wait then;
// busy(isBusy). (`told`: what `asks` or `busy(false)` has answered to this line, a promise: the
// window has something to say to it.) said(text): the person has said this to the agent.
// given(shown) when a message of the plugin goes to it, and waits(count) for those that do not yet;
// over(why) at the end.
function agentOf({ command, cwd, env, tell }) {
  let isOver = false;
  let isBusy = false;
  let isReady = false;
  let session = "";
  let lost = "";
  let late;
  // the last messages of the plugin. (Some agents say again what the person has said, and agenttui
  // has it)
  let echoes = [];
  const queue = [];
  // messages that wait for the end of a turn; questions without an answer, by their keys: `{
  // helper, isOwn }`, the helper that asks, or a list that the person has asked for
  const open = new Map();
  const waiting = () => [...open.values()].filter(({ isOwn }) => !isOwn).length;

  const agent = spawn(command[0], command.slice(1), { cwd, env, stdio: ["pipe", "pipe", "pipe"] });
  agent.stdin.on("error", () => {});
  agent.stderr.on("data", (text) => (lost = (lost + text).slice(-600)));
  const gone = (why) => {
    agent.isGone = true;
    if (isOver) return;
    dispose();
    tell.over(why);
  };
  agent.on("error", (e) =>
    gone(e.code === "ENOENT" ? `there is no program ${command[0]}` : e.message),
  );
  agent.on("close", (code) => !agent.isGone && gone(lost.trim() || (code ? `code ${code}` : "")));
  eachLine(agent.stdout, (line) => {
    const { msg, session_id: other, thread_id: helper = "" } = parse(line);
    const m = msg || {};
    if (isOver || (!helper && isEcho(m))) return;
    if (other && session && other !== session && m.type !== "session_configured") {
      return void tell.line(line);
    } // (another conversation that goes on behind this one: nothing of it is told)
    const isFirst = isEnd(m) || keyOf(m) !== undefined;
    // (the line may wait for what the window has to say to it)
    const told = isFirst ? hear(m, helper) : undefined;
    tell.line(line, m, helper, told);
    if (!isFirst) hear(m, helper);
  });

  // An agent can have helpers with turns of their own (`thread_id`). The answer is what the window
  // has to say to this
  function hear(m, helper) {
    const key = keyOf(m);
    let told;
    if (key !== undefined) {
      const isOwn = !isBusy && m.type === "selection_request"; // (it comes without a turn: /model)
      open.set(key, { helper, isOwn });
      if (!isOwn) told = tell.asks(m, waiting());
    } else if (m.type === "session_configured") {
      session = m.session_id || "";
      isReady = true;
      echoes = []; // (what comes now rebuilds the page)
      forget();
      busy(false);
    } else if (isEnd(m) || m.type === "thread_closed") {
      forget(isEnd(m) ? helper : m.thread_id);
      if (isEnd(m) && !helper) told = busy(false);
    } else if (m.type === "task_started" && !helper) busy(true);
    tell.event(m, helper);
    return told;
  }
  // The questions of a turn that has ended are over. Without `helper`: all of them
  function forget(helper) {
    for (const [key, of] of [...open]) {
      if (helper === undefined || of.helper === helper) answered(key);
    }
  }
  function answered(key, m) {
    open.delete(key);
    tell.answered(key, m, waiting());
  }
  function isEcho({ type, message }) {
    const k = type === "user_message" ? echoes.indexOf(String(message).trim()) : -1;
    if (k >= 0) echoes.splice(k, 1);
    return k >= 0;
  }
  function busy(is) {
    clearTimeout(late);
    const told = is === isBusy ? undefined : tell.busy((isBusy = is));
    if (!is) setTimeout(next, 50); // (what was typed meanwhile goes first)
    return told;
  }
  function give({ shown, sent }) {
    tell.said(shown);
    tell.given(shown);
    send(agent.stdin, { type: "user_input", text: sent });
    echoes = [...echoes, sent.trim()].slice(-5);
  }
  const waits = () => tell.waits(queue.length);
  function drop() {
    queue.length = 0;
    waits();
  }
  function next() {
    if (!isReady || isBusy || isOver || !queue.length) return;
    give(queue.shift());
    waits();
    isBusy = true;
    tell.busy(true);
    late = setTimeout(() => busy(false), 5000); // no turn began: another agent can do so
  }
  function dispose() {
    if (isOver) return;
    isOver = true;
    clearTimeout(late);
    drop();
    end(agent);
  }

  return {
    // A line of the page
    send(line) {
      const m = parse(line);
      const key = ANSWERS[m.type] && ANSWERS[m.type](m);
      if (key !== undefined && open.has(key)) answered(key, m);
      if (!m.thread_id && SAID[m.type]) tell.said(SAID[m.type](m));
      send(agent.stdin, line);
    },
    // A message to the agent as if it was typed: it waits for the end of a turn. `sent`: what the
    // agent gets, if it is not what is shown
    say(shown, sent = shown) {
      queue.push({ shown, sent });
      next();
      waits();
    },
    stop() {
      drop();
      send(agent.stdin, { type: "interrupt" });
    },
    // from now on this one answers in this conversation
    choose: (model) => send(agent.stdin, { type: "slash_command", name: "model", args: model }),
    // for the answer to this question, and to no other
    waitsFor: (key) => open.size === 1 && open.has(key),
    get isFree() {
      return isReady && !isOver && !open.size;
    }, // the person can write a message
    get isBusy() {
      return isBusy;
    },
    get waiting() {
      return queue.map(({ shown, sent }) => [shown, sent]);
    }, // (for another one that goes on with this conversation)
    get session() {
      return session;
    },
    dispose,
  };
}

// The agent, and agenttui that draws its conversation. `tools`: the programs `{ agent, page }`.
// `size`: that of the terminal, its columns and lines. `socket`: a file that the two meet at.
// `agentEnv`: the environment of the agent. `earlier`: a list of the saved conversations comes
// first, or the one with this id. `names`: those of files (edits.js). `tell` has what agentOf has
// but for `line` and `given`, and out(text) for the terminal
function terminal({ tools, socket, command, cwd, env, agentEnv, size, earlier, names, tell }) {
  let page;
  let link;
  let agent;
  let server;
  let edits;
  let isOver = false;
  let said = "";
  let asked = 0; // (when the last question about a change went to agenttui; 0: it is there)
  const early = []; // messages, until the agent is there

  function begin(one) {
    if (link || isOver) return one.destroy();
    link = one;
    link.on("error", () => {});
    link.on("close", () => agent.dispose()); // (agenttui has ended)
    edits = editsOf({
      pass(line) {
        if (line.includes("apply_patch_approval_request")) asked = Date.now();
        send(link, line);
      },
      names,
    });
    const message = (type, message) =>
      edits.line(JSON.stringify({ id: "", msg: { type, message } }), { type });
    agent = agentOf({
      command,
      cwd,
      env: agentEnv,
      tell: {
        ...tell,
        line: edits.line,
        given: (shown) => message("user_message", shown), // (it draws only what was typed there)
        async over(why) {
          await edits.settled();
          if (isOver || link.destroyed) return;
          message("error", `The agent has ended${why ? `: ${why}` : "."}`);
          link.end(); // (and so agenttui ends)
        },
      },
    });
    eachLine(link, (line) => agent.send(line));
    for (const all of early.splice(0)) agent.say(...all);
  }
  async function start() {
    server = net.createServer(begin);
    await listen(server, socket);
    if (isOver) return server.close();
    const which = earlier === undefined ? [] : ["resume", ...(earlier ? ["-id", earlier] : [])];
    page = spawn(
      tools.agent,
      ["pty", tools.page, ...which, "-steer", "-notify=false", "--", tools.agent, "relay", socket],
      {
        cwd,
        env: { ...env, COLUMNS: String(size[0]), LINES: String(size[1]) },
        stdio: ["pipe", "pipe", "pipe"],
      },
    );
    page.stdin.on("error", () => {});
    page.stderr.on("data", (text) => (said = (said + text).slice(-600)));
    page.stdout.setEncoding("utf8");
    page.stdout.on("data", (text) => {
      if (text.includes(ASKS)) asked = 0;
      if (!isOver) tell.out(text);
    });
    page.on("error", (e) => over(e.message));
    page.on("close", () => over(said.trim()));
  }
  function over(why) {
    if (page) page.isGone = true;
    if (isOver) return;
    dispose();
    tell.over(why);
  }
  function dispose() {
    if (isOver) return;
    isOver = true;
    if (server) server.close();
    fs.rmSync(socket, { force: true });
    if (page) end(page);
    if (link) link.end();
    if (agent) agent.dispose();
  }
  start().catch((e) => over(e.message));

  const type = (text) => page && send(page.stdin, { input: text });
  return {
    type,
    // The answer to a question about a change, with the key that agenttui has for it. Tells whether
    // it is answered then: another question would take the key for its own answer, so it is not
    // typed, and what else can be in front there takes it, too
    async decide(key, isWanted) {
      if (edits) await edits.settled(); // (it has the question now)
      // (until it shows that, a key would be a letter of the next message)
      while (Date.now() - asked < LATE) await pause(20);
      if (!agent || !agent.waitsFor(key)) return false;
      type(isWanted ? "y" : "n");
      await pause(TAKES);
      return !agent.waitsFor(key);
    },
    resize(columns, lines) {
      size = [columns, lines];
      if (page) send(page.stdin, { resize: size });
    },
    say: (...all) => (agent ? agent.say(...all) : void early.push(all)),
    stop: () => agent && agent.stop(),
    settled: async () => edits && edits.settled(), // it shows all that the agent has said until now
    choose: (model) => agent && agent.choose(model),
    get isBusy() {
      return Boolean(agent && agent.isBusy);
    },
    get isFree() {
      return Boolean(agent && agent.isFree);
    },
    get waiting() {
      return agent ? agent.waiting : early.map(([shown, sent]) => [shown, sent]);
    },
    get session() {
      return agent ? agent.session : "";
    },
    dispose,
  };
}

module.exports = { terminal };
