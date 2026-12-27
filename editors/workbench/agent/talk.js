// A conversation on the terminal page: the program that draws the page (agenttui), the agent behind it, and what they say to
// each other. All of that goes through here: so the plugin knows what the agent does, and can put in a message.
//
//     page.js ⇄ circuit-agent pty ⇄ agenttui ⇄ circuit-agent relay ⇄ this ⇄ the agent: circuit-agent serve, or another program
//
// (the protocol of the two is that of agenttui)
const { spawn } = require("child_process");
const fs = require("fs");
const net = require("net");
const { eachLine, parse, send, listen } = require("./lines");

const QUESTIONS = { exec_approval_request: (m) => m.call_id, apply_patch_approval_request: (m) => m.call_id, elicitation_request: (m) => `${m.server_name}\t${m.request_id}`, selection_request: (m) => `choice\t${m.id}` };
const ANSWERS = { exec_approval: (m) => m.call_id, patch_approval: (m) => m.call_id, resolve_elicitation: (m) => `${m.server_name}\t${m.request_id}`, selection_response: (m) => `choice\t${m.id}` };
const END = 4000; // ms that a program has to end by itself

// `tools`: the programs `{ agent, page }`. `socket`: a file that the two meet at. `command`: the agent, with its environment
// `agentEnv`. `earlier`: a list of the saved conversations comes first, or the one with this id.
//
// `tell` has: out(text) for the terminal; event(message, helper) of the agent, or of one of its helpers; asks(message) and
// answered(key, message) when the person has to decide; busy(isBusy); over(why) at the end.
function talk({ tools, socket, command, cwd, env, agentEnv, size, earlier, tell }) {
  let page, agent, link, server, isOver = false, isBusy = false, isReady = false, session = "", said = "", late;
  let echo; // the message that the agent got last from here: the page has shown it
  const queue = [], open = new Map(); // messages for the agent; questions that the person has not answered, with the helper that asks

  // ------------------------------------------------------------------ the agent
  function begin(one) {
    if (link || isOver) return one.destroy();
    link = one;
    link.on("error", () => {});
    link.on("close", () => agent && end(agent)); // (the page ended)
    agent = spawn(command[0], command.slice(1), { cwd, env: agentEnv, stdio: ["pipe", "pipe", "pipe"] });
    let lost = "";
    agent.stdin.on("error", () => {});
    agent.stderr.on("data", (text) => (lost = (lost + text).slice(-600)));
    const gone = (why) => {
      agent.isGone = true;
      if (isOver || link.destroyed) return;
      send(link, { id: "", msg: { type: "error", message: `The agent has ended${why ? `: ${why}` : "."}` } });
      link.end(); // (and so the page ends)
    };
    agent.on("error", (e) => gone(e.code === "ENOENT" ? `there is no program ${command[0]}` : e.message));
    agent.on("close", (code) => !agent.isGone && gone(lost.trim() || (code ? `code ${code}` : "")));
    eachLine(link, (line) => {
      fromPage(parse(line));
      send(agent.stdin, line);
    });
    eachLine(agent.stdout, (line) => {
      const { msg, session_id: other, thread_id: helper = "" } = parse(line), m = msg || {};
      if (!helper && isEcho(m)) return;
      send(link, line);
      fromAgent(m, helper, other);
    });
  }
  function fromPage(op) {
    const keyOf = ANSWERS[op.type], key = keyOf && keyOf(op);
    if (key === undefined || !open.delete(key)) return;
    tell.answered(key, op, open.size);
  }
  // An agent can have helpers with turns of their own (`thread_id`). It can also have other conversations that go on behind this
  // one (`session_id`): nothing of them is on the page
  function fromAgent(m, helper, other) {
    if (other && session && other !== session && m.type !== "session_configured") return;
    const isEnd = m.type === "task_complete" || m.type === "turn_aborted";
    if (QUESTIONS[m.type] && (isBusy || m.type !== "selection_request")) { // (a list that comes without a turn is one that the person has asked for: /model)
      open.set(QUESTIONS[m.type](m), helper);
      tell.asks(m);
    } else if (m.type === "session_configured") {
      session = m.session_id || "";
      isReady = true;
      echo = undefined; // (what comes now rebuilds the page)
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
  // Some agents say again what the person has said. A message that was sent from here is on the page already, in its short form
  function isEcho({ type, message }) {
    if (echo === undefined || type !== "user_message" || String(message).trim() !== echo.trim()) return false;
    echo = undefined;
    return true;
  }
  function busy(is) {
    clearTimeout(late);
    if (is !== isBusy) tell.busy((isBusy = is));
    if (!is) setTimeout(next, 50); // (what was typed meanwhile goes first)
  }
  function next() {
    if (!isReady || isBusy || isOver || !queue.length || !link) return;
    const { text, sent } = queue.shift();
    send(link, { id: "", msg: { type: "user_message", message: text } }); // the page draws only what was typed there
    send(agent.stdin, { type: "user_input", text: sent });
    echo = sent;
    isBusy = true;
    tell.busy(true);
    late = setTimeout(() => busy(false), 5000); // no turn began: another agent can do so
  }

  // ------------------------------------------------------------------- the page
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
  function end(child) {
    if (child.isGone || child.isEnding) return;
    child.isEnding = true;
    child.stdin.end();
    const timer = setTimeout(() => child.kill("SIGKILL"), END);
    child.on("close", () => clearTimeout(timer));
  }
  function dispose() {
    if (isOver) return;
    isOver = true;
    clearTimeout(late);
    if (server) server.close();
    fs.rmSync(socket, { force: true });
    if (page) end(page);
    if (link) link.end();
    if (agent) end(agent);
  }
  start().catch((e) => over(e.message));

  return {
    type: (text) => page && send(page.stdin, { input: text }),
    resize(columns, lines) {
      size = [columns, lines];
      if (page) send(page.stdin, { resize: size });
    },
    // A message to the agent as if it was typed. `sent`: what the agent gets, if it is not what the page shows
    say(text, sent = text) {
      queue.push({ text, sent });
      next();
      return !isBusy || queue.length === 0; // false: it waits for the end of a turn
    },
    stop() {
      queue.length = 0;
      if (agent) send(agent.stdin, { type: "interrupt" });
    },
    get isBusy() { return isBusy; },
    get session() { return session; },
    dispose,
  };
}

module.exports = { talk };
