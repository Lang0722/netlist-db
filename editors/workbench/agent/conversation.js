// The conversation on the page, one at a time. It begins when the page is there; with other
// settings the same one goes on; and what is said to it meanwhile waits. talk.js has the programs
// behind it, screen.js what the terminal shows of it, and turns.js what the history of the netlist
// gets to know.
const { screenOf } = require("./screen");
const { namesUs } = require("./setup");
const { terminal } = require("./talk");

// `isServed`: a promise. Then the agent can ask about the circuit
function conversationOf({ files, names, proposed, setup, turns, view, isServed }) {
  const screen = screenOf(view);
  let one;
  let hasSaid = false;
  let beginning = 0; // the conversation, something was said in it
  let goesOn;
  let chosen = "";
  // until it is there: the saved conversation that comes first, and the model that the person has
  // just chosen for it
  let isComing = false;
  let isDue = false; // it is to go on with other settings when the agent has done what it was told
  // by a command, for the message that the person writes, until they can write one
  let written = "";
  const queue = []; // messages for it, until it is there

  // `earlier`: this saved conversation comes first, or with "" the list of them
  async function begin(earlier = goesOn) {
    const mine = ++beginning;
    leave();
    goesOn = earlier;
    isComing = true;
    screen.clear();
    await isServed;
    const agentEnv = await setup.agentEnvironment();
    if (mine !== beginning || !view.isReady) return;
    const cwd = files.workIn();
    const missing = setup.missing();
    if (missing) {
      return over(
        `${missing} is not there: this plugin was built without its programs (see editors/workbench/build.sh)`,
      );
    }
    const own = (one = terminal({
      cwd,
      earlier,
      agentEnv,
      command: setup.command(),
      tools: setup.programs,
      socket: setup.pageSocket(),
      size: screen.size,
      env: setup.pageEnvironment(),
      names: { fullOf: files.fullOf, shortOf: files.shortOf, reasonOf: turns.reasonOf },
      tell: Object.fromEntries(
        Object.entries({
          asks,
          answered,
          busy,
          event,
          out: screen.out,
          over,
          said: turns.asks,
          waits: view.waits,
        }).map(([name, act]) => [name, (...all) => (own === one ? act(...all) : undefined)]),
      ),
    }));
    if (!goesOn) goesOn = undefined; // (the list is there now)
    isComing = false;
    for (const all of queue.splice(0)) one.say(...all);
    setup.notice();
  }
  // It is no longer there, and nothing waits for it
  function leave() {
    if (one) one.dispose();
    one = undefined;
    hasSaid = isDue = false;
    view.count(0);
    busy(false);
  }
  // What the next one goes on with: the conversation, and the messages that wait for the end of a
  // turn
  function kept() {
    if (one) queue.push(...one.waiting);
    return hasSaid && one.session ? one.session : goesOn;
  }
  // The same conversation with other settings. `model`: with this one, that the person has just
  // chosen
  async function renew(model = "") {
    if (!one && !isComing) return;
    chosen = model || chosen;
    await begin(kept());
  }
  function renewWhenDone() {
    isDue = Boolean(one && (one.isBusy || one.waiting.length));
    if (!isDue) renew();
  }

  // ------------------------------------------------------------------ what is told of it

  function over(why) {
    leave();
    [goesOn, chosen, isComing] = [undefined, "", false];
    view.tell("over", {
      text: why ? `The agent has ended: ${why}.` : "The conversation has ended.",
      acts: [
        ["Start again", "again", "Enter does it, too"],
        ["Earlier conversations", "earlier"],
      ],
    });
  }
  // At the end of a turn the answer is what it has changed, for the terminal
  function busy(is) {
    if (is) {
      hasSaid = true;
      turns.begin();
    } else proposed.end();
    view.busy(is);
    if (!is && isDue) queueMicrotask(goOn);
    return is ? undefined : turns.end();
  }
  async function goOn() {
    const own = one;
    if (own) await own.settled(); // (the terminal shows the end of the turn first)
    if (own === one && isDue) renewWhenDone();
  }
  function event(m, helper) {
    const { type, message = "", cwd } = m;
    names.hear(m, helper);
    turns.hear(m);
    if (/^session_(configured|updated)$/.test(type) && cwd) files.workIn(cwd);
    if (type === "session_configured") {
      if ((m.initial_messages || []).length) hasSaid = true; // (it is a saved one)
      if (!goesOn || m.session_id === goesOn) {
        if (chosen) one.choose(chosen); // (a saved one has a model of its own)
        [goesOn, chosen] = [undefined, ""];
      }
      write();
    }
    if (type === "task_started") setup.notice(); // (what was wrong may be over)
    if (/^(error|warning)$/.test(type) && namesUs(message)) setup.notice(message);
  }
  // The answer to a question about a change is what that does to the circuit, for the terminal
  function asks(m, waiting) {
    view.count(waiting);
    view.call();
    return m.type === "apply_patch_approval_request"
      ? proposed.asked(
          m,
          async (isWanted) => (one && (await one.decide(m.call_id, isWanted))) || view.focus(),
        )
      : undefined; // (else they have to answer in the terminal)
  }
  function answered(key, op, waiting) {
    view.count(waiting);
    proposed.answered(key, Boolean(op && /^approved/.test(op.decision)));
    write();
  }
  // (a question would take the letters for its answer)
  function write(more = "") {
    written += more;
    if (!written || !one || !one.isFree) return;
    one.type(written);
    written = "";
  }

  return {
    begin,
    renew,
    renewWhenDone,
    anew() {
      goesOn = undefined;
      return begin();
    },
    // The page is there, with a terminal of this size: it begins on it, or goes on
    onPage(size) {
      screen.size = size;
      if (!one) return void begin();
      screen.again();
      one.resize(...size);
    },
    resize(size) {
      screen.size = size;
      if (one) one.resize(...size);
    },
    // A message to the agent. `sent`: what it gets, if the page shows something else
    speak(shown, sent = shown) {
      if (one) return one.say(shown, sent);
      queue.push([shown, sent]);
      if (view.isReady && !isComing) begin(); // (else the page does it)
    },
    type: (text) => one && one.type(text), // by the person
    write,
    stop: () => one && one.stop(),
    get isThere() {
      return Boolean(one);
    },
    get hasSaid() {
      return hasSaid;
    },
    dispose() {
      beginning++; // (one that is about to begin does not)
      if (one) one.dispose();
    },
  };
}

module.exports = { conversationOf };
