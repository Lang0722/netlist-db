// The agent behind the page, and what the two say to each other. All of that goes through here: so the plugin knows what the
// agent does, and can put in a message. The agent is a program, `circuit-agent serve` or another one, that speaks the protocol of
// agenttui: JSON lines, one message each, on its input and output.
//
//     media/chat.js ⇄ chat.js ⇄ agentOf ⇄ the agent
//     media/page.js ⇄ circuit-agent pty ⇄ agenttui ⇄ circuit-agent relay ⇄ terminal ⇄ agentOf ⇄ the agent
const { spawn } = require("child_process");
const fs = require("fs");
const net = require("net");
const { eachLine, parse, send, listen } = require("./lines");

const QUESTIONS = { exec_approval_request: (m) => m.call_id, apply_patch_approval_request: (m) => m.call_id, elicitation_request: (m) => `${m.server_name}\t${m.request_id}`, selection_request: (m) => `choice\t${m.id}` };
const ANSWERS = { exec_approval: (m) => m.call_id, patch_approval: (m) => m.call_id, resolve_elicitation: (m) => `${m.server_name}\t${m.request_id}`, selection_response: (m) => `choice\t${m.id}` };
const keyOf = (m) => (QUESTIONS[m.type] ? QUESTIONS[m.type](m) : undefined); // what a question and its answer have in common
const END = 4000; // ms that a program has to end by itself

function end(child) {
  if (child.isGone || child.isEnding) return;
  child.isEnding = true;
  child.stdin.end();
  const timer = setTimeout(() => child.kill("SIGKILL"), END);
  child.on("close", () => clearTimeout(timer));
}

// `command`: the agent, with its environment `env`. `earlier`: the saved conversation with this id comes first.
//
// `tell` has: event(message, helper) of the agent, or of one of its helpers; asks(message, helper) and answered(key, message, left)
// when the person has to decide; busy(isBusy); given(shown, sent) when a message of the plugin goes to the agent, and
// waits(all) for those that do not yet; over(why) at the end. line(text): all that it says, as it says it.
function agentOf({ command, cwd, env, earlier, tell }) {
  let isOver = false, isBusy = false, isReady = false, session = "", lost = "", late, first;
  let echoes = []; // the last messages of the plugin. (Some agents say again what the person has said, and the page has it)
  const queue = [], open = new Map(); // messages that wait for the end of a turn; questions that the person has not answered, with the helper that asks

  const agent = spawn(command[0], command.slice(1), { cwd, env, stdio: ["pipe", "pipe", "pipe"] });
  agent.stdin.on("error", () => {});
  agent.stderr.on("data", (text) => (lost = (lost + text).slice(-600)));
  const gone = (why) => {
    agent.isGone = true;
    if (isOver) return;
    dispose();
    tell.over(why);
  };
  agent.on("error", (e) => gone(e.code === "ENOENT" ? `there is no program ${command[0]}` : e.message));
  agent.on("close", (code) => !agent.isGone && gone(lost.trim() || (code ? `code ${code}` : "")));
  eachLine(agent.stdout, (line) => {
    const { msg, session_id: other, thread_id: helper = "" } = parse(line), m = msg || {};
    if (isOver || (!helper && isEcho(m)) || isBefore(m)) return;
    if (tell.line) tell.line(line);
    hear(m, helper, other);
  });

  // The saved conversation comes after the new one that each agent begins with: that one is not told, unless the other cannot be opened
  function isBefore(m) {
    if (earlier && m.type === "session_configured") {
      first = m;
      send(agent.stdin, { type: "resume_session", id: earlier });
      earlier = undefined;
      return true;
    }
    if (!first) return false;
    if (m.type === "error") hear(first, "");
    if (m.type === "error" || m.type === "session_configured") first = undefined;
    return false;
  }
  // An agent can have helpers with turns of their own (`thread_id`). It can also have other conversations that go on behind this
  // one (`session_id`): nothing of them is on the page
  function hear(m, helper, other) {
    if (other && session && other !== session && m.type !== "session_configured") return;
    const isEnd = m.type === "task_complete" || m.type === "turn_aborted", key = keyOf(m);
    if (key !== undefined && (isBusy || m.type !== "selection_request")) { // (a list that comes without a turn is one that the person has asked for: /model)
      open.set(key, helper);
      tell.asks(m, helper);
    } else if (m.type === "session_configured") {
      session = m.session_id || "";
      isReady = true;
      echoes = []; // (what comes now rebuilds the page)
      forget();
      busy(false);
    } else if (isEnd || m.type === "thread_closed") {
      forget(isEnd ? helper : m.thread_id);
      if (isEnd && !helper) busy(false);
    } else if (m.type === "task_started" && !helper) busy(true);
    tell.event(m, helper);
  }
  // The questions of a turn that has ended are over. Without `helper`: all of them
  function forget(helper) {
    for (const [key, of] of [...open]) if (helper === undefined || of === helper) { open.delete(key); tell.answered(key, undefined, open.size); }
  }
  function isEcho({ type, message }) {
    const k = type === "user_message" ? echoes.indexOf(String(message).trim()) : -1;
    if (k >= 0) echoes.splice(k, 1);
    return k >= 0;
  }
  function busy(is) {
    clearTimeout(late);
    if (is !== isBusy) tell.busy((isBusy = is));
    if (!is) setTimeout(next, 50); // (what was typed meanwhile goes first)
  }
  function give({ shown, sent }) {
    tell.given(shown, sent);
    send(agent.stdin, { type: "user_input", text: sent });
    echoes = [...echoes, sent.trim()].slice(-5);
  }
  const waits = () => tell.waits && tell.waits(queue.map(({ shown }) => shown));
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
    // A message of the page, or its line
    send(op) {
      const m = typeof op === "string" ? parse(op) : op, key = ANSWERS[m.type] && ANSWERS[m.type](m);
      if (key !== undefined && open.has(key)) {
        open.delete(key);
        tell.answered(key, m, open.size);
      }
      send(agent.stdin, op);
    },
    // A message to the agent as if it was typed: it waits for the end of a turn, or `joins` the one that runs. `sent`: what the
    // agent gets, if it is not what the page shows
    say(shown, sent = shown, joins = false) {
      if (joins && isBusy && isReady && !queue.length) return void give({ shown, sent });
      queue.push({ shown, sent });
      next();
      waits();
    },
    // One that waits is taken back
    unsay(k) {
      queue.splice(k, 1);
      waits();
    },
    stop() {
      drop();
      send(agent.stdin, { type: "interrupt" });
    },
    helperOf: (key) => open.get(key), // the one that has asked this; undefined: it is answered
    get isBusy() { return isBusy; },
    get waiting() { return queue.map(({ shown, sent }) => [shown, sent]); }, // (for another one that goes on with this conversation)
    get session() { return session; },
    dispose,
  };
}

// The same for the page of agenttui, a program that draws the conversation in a terminal. `tools`: the programs `{ agent, page }`.
// `socket`: a file that the two meet at. `agentEnv`: the environment of the agent. `earlier`: a list of the saved conversations
// comes first, or the one with this id. `tell` has in addition: out(text) for the terminal
function terminal({ tools, socket, command, cwd, env, agentEnv, size, earlier, tell }) {
  let page, link, agent, server, isOver = false, said = "";
  const early = []; // messages, until the agent is there

  function begin(one) {
    if (link || isOver) return one.destroy();
    link = one;
    link.on("error", () => {});
    link.on("close", () => agent.dispose()); // (the page ended)
    const message = (type, message) => send(link, { id: "", msg: { type, message } });
    agent = agentOf({
      command, cwd, env: agentEnv, tell: {
        ...tell, line: (line) => send(link, line), given: (shown) => message("user_message", shown), // (it draws only what was typed there)
        over(why) {
          if (isOver || link.destroyed) return;
          message("error", `The agent has ended${why ? `: ${why}` : "."}`);
          link.end(); // (and so the page ends)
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
    page = spawn(tools.agent, ["pty", tools.page, ...which, "-steer", "-notify=false", "--", tools.agent, "relay", socket], { cwd, env: { ...env, COLUMNS: String(size[0]), LINES: String(size[1]) }, stdio: ["pipe", "pipe", "pipe"] });
    page.stdin.on("error", () => {});
    page.stderr.on("data", (text) => (said = (said + text).slice(-600)));
    page.stdout.setEncoding("utf8");
    page.stdout.on("data", (text) => !isOver && tell.out(text));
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

  return {
    type: (text) => page && send(page.stdin, { input: text }),
    resize(columns, lines) {
      size = [columns, lines];
      if (page) send(page.stdin, { resize: size });
    },
    say: (...all) => (agent ? agent.say(...all) : void early.push(all)),
    stop: () => agent && agent.stop(),
    get isBusy() { return Boolean(agent && agent.isBusy); },
    get waiting() { return agent ? agent.waiting : early.map(([shown, sent]) => [shown, sent]); },
    get session() { return agent ? agent.session : ""; },
    dispose,
  };
}

module.exports = { agentOf, terminal, keyOf };
