// The conversation on the page, one at a time. It begins when the page is there; with other settings, or on the other page, the same
// one goes on; and what is said to it meanwhile waits. talk.js has the programs behind it, and what they say.

// `isServed`: a promise. Then the agent can ask about the circuit
function conversationOf({ files, names, setup, texts, view, isServed }) {
  let one, hasSaid = false, beginning = 0; // the conversation, something was said in it
  let goesOn, isComing = false; // the saved conversation that comes first, and one is on its way
  let isDue = false; // it is to go on with other settings when the agent has done what it was told
  const queue = []; // messages for it, until it is there

  // `earlier`: this saved conversation comes first. (In the terminal "" is the list of them)
  async function begin(earlier = goesOn) {
    const mine = ++beginning;
    if (one) one.dispose();
    one = undefined;
    goesOn = earlier;
    hasSaid = false;
    isComing = true;
    view.count(0);
    view.face.clear();
    await isServed;
    const env = await setup.agentEnvironment();
    if (mine !== beginning || !view.face.isReady()) return;
    const cwd = files.workIn(), missing = setup.missing();
    if (missing) return over(`${missing} is not there: this plugin was built without its programs (see editors/workbench/build.sh)`);
    const { given, waits } = view.face, own = (one = view.face.start({
      cwd, earlier, env, command: setup.command(),
      tell: Object.fromEntries(Object.entries({ asks, answered, busy, event, over, given, waits }).map(([name, act]) => [name, (...all) => own === one && act(...all)])),
    }));
    goesOn = undefined;
    isComing = false;
    for (const all of queue.splice(0)) one.say(...all);
    setup.notice();
  }
  // What the next one goes on with: the conversation, and the messages that wait for the end of a turn
  function kept() {
    if (!one) return goesOn;
    queue.push(...one.waiting);
    return hasSaid && one.session ? one.session : undefined;
  }
  // The same conversation with other settings, or with a key
  const renew = async () => { if (one) await begin(kept()); };
  function renewWhenDone() {
    isDue = Boolean(one && (one.isBusy || one.waiting.length));
    if (!isDue) renew();
  }
  // The same one on the other page: that begins it
  function turnTo(face) {
    const session = kept();
    if (one) one.dispose();
    one = undefined;
    beginning++;
    view.face.clear();
    goesOn = session;
    view.turnTo(face);
  }

  // ------------------------------------------------------------------ what is told of it

  function over(why) {
    if (one) one.dispose();
    one = goesOn = undefined;
    isComing = false;
    view.count(0);
    busy(false);
    view.face.over({ text: why ? `The agent has ended: ${why}.` : "The conversation has ended.", acts: [["Start again", "again", "Enter does it, too"], ["Earlier conversations", "earlier"]] });
  }
  function busy(is) {
    if (is) hasSaid = true;
    else texts.end();
    view.busy(is);
    if (!is && isDue) queueMicrotask(renewWhenDone); // (the page gets the last event of the turn first)
  }
  function event(m, helper) {
    const { type, message = "", cwd } = m;
    names.hear(m, helper);
    if (/^session_(configured|updated)$/.test(type) && cwd) files.workIn(cwd);
    if (type === "session_configured" && (m.initial_messages || []).length) hasSaid = true; // (it is a saved one)
    if (/^(error|warning)$/.test(type) && message.includes("Set the Key for Claude")) setup.notice(message);
    view.face.event(m, helper);
  }
  function asks(m, helper) {
    view.count(1);
    view.face.asks(m, helper);
    return view.call();
  }
  function answered(key, op, left) {
    view.count(left);
    view.face.answered(key, op);
  }

  return {
    begin, renew, renewWhenDone, turnTo,
    anew() {
      goesOn = undefined;
      return begin();
    },
    // A message to the agent. `sent`: what it gets, if the page shows something else; `joins`: it does not wait for the end of a turn
    speak(shown, sent = shown, joins = false) {
      if (one) return one.say(shown, sent, joins);
      queue.push([shown, sent]);
      if (view.isHere && !isComing) begin(); // (else the page does it)
    },
    stop: () => one && one.stop(),
    get now() { return one; }, // what talk.js gives for it; undefined: there is none
    get isBusy() { return Boolean(one && one.isBusy); },
    get hasSaid() { return hasSaid; },
    dispose() {
      beginning++; // (one that is about to begin does not)
      if (one) one.dispose();
    },
  };
}

module.exports = { conversationOf };
