// The plugin's side of the chat (media/chat.js), the page for whoever does not like terminals. What the agent does goes to the page as it comes,
// and is kept for a page that begins anew. A change that the agent proposes goes into the drawing, too, before it is written
// (`propose` of the circuit plugin), and the page gets what it changes in the circuit. The other page is terminal.js.
const path = require("path");
const { changed, reversed } = require("./change");
const { FACE } = require("./face");
const { agentOf, keyOf } = require("./talk");
const { differenceOf } = require("./tools");

const LATEST = 3000; // ms that a change which nobody is asked about waits at most until it is drawn
const NEEDS_POINT = ["bulk_current", "saturation"]; // checks of simulated values: those of other sizes are not known
const PIECES = { agent_message_delta: "delta", agent_reasoning_delta: "delta", exec_command_output_delta: "chunk" }, WHOLE = { agent_message: "agent_message_delta", agent_reasoning: "agent_reasoning_delta", exec_command_end: "exec_command_output_delta" };
const MOST = 20000; // letters of what a program has printed
const OWN = ["model", "approvals", "permissions", "compact", "init", "review"]; // commands that an agent usually knows
const wait = (ms) => new Promise((done) => setTimeout(done, ms));
const list = (all) => (all.length > 1 ? `${all.slice(0, -1).join(", ")} and ${all[all.length - 1]}` : all[0]);

function chatOf({ circuit, cites, commands, conversation, files: { fullOf, put, textOf }, links, pageIsReady, texts, tools, view: { isTyping, tell } }) {
  let log = [], isReady = false, announced = [];
  const cards = new Map(); // the changes of this conversation, by their ids: { id, changes, is, begun, drawn }, `is` as the page has it
  const questions = new Map(); // what the person has not answered: { m, helper }
  const late = []; // for a page that is not there yet

  function keep(type, more) {
    log.push({ type, ...more });
    tell(type, more);
  }
  function clear() {
    log = [];
    cards.clear();
    questions.clear();
    keep("begin");
  }

  // ------------------------------------------------------------------ what the agent says

  function event(m, helper) {
    const { type } = m, last = log[log.length - 1], piece = PIECES[type];
    if (type === "session_list") return tell("list", { sessions: m.sessions || [] });
    if (type === "error" && /^There is no key/.test(m.message)) m = { ...m, message: "The agent needs a key for Claude before it can answer." }; // (the page has a button for it)
    if (type === "slash_commands") return void (announced = (m.commands || []).map(({ name }) => name));
    if (type === "session_configured") {
      clear();
      const old = (m.initial_messages || []).map((one) => (one.type === "user_message" ? { ...one, message: shortOf(one.message) } : slim(one)));
      for (const one of old) if (one.type === "patch_apply_begin") cards.set(one.call_id, { id: one.call_id, changes: one.changes, is: "applied", begun: one.call_id });
      return keep("event", { m: { ...m, initial_messages: old }, helper });
    }
    if (piece && last && last.type === "event" && last.m.type === type && last.helper === helper && last.m.call_id === m.call_id) {
      last.m = { ...last.m, [piece]: `${last.m[piece]}${m[piece]}`.slice(type === "exec_command_output_delta" ? -MOST : 0) };
      return tell("event", { m, helper });
    }
    if (WHOLE[type]) log = log.filter((one) => !(one.type === "event" && one.m.type === WHOLE[type] && one.helper === helper && one.m.call_id === m.call_id));
    const card = type === "patch_apply_begin" ? begun(m) : type === "patch_apply_end" ? [...cards.values()].find((one) => one.begun === m.call_id) : undefined, key = keyOf(m);
    if (key !== undefined && !questions.has(key)) questions.set(key, { m, helper }); // (a list that the person has asked for)
    keep("event", { m: slim(m), helper, ...(key !== undefined && { key }), ...(card && { of: card.id }) });
    if (type === "patch_apply_end" && card) ended(card, m.success);
  }
  // Without what nobody reads there
  function slim(m) {
    if (m.type === "tool_call_end") return { ...m, result: m.is_error ? String(m.result).slice(0, 1000) : "" };
    return m.type === "exec_command_end" ? { ...m, stdout: undefined, stderr: undefined, aggregated_output: String(m.aggregated_output || `${m.stdout || ""}${m.stderr || ""}`).slice(-MOST) } : m;
  }
  // (an agent that does not know our commands gets their whole text)
  function shortOf(text) {
    const one = tools.prompts.find((prompt) => text.startsWith(prompt.text));
    return one ? `/${one.name} ${text.slice(one.text.length).trim()}`.trim() : text;
  }

  // ------------------------------------------------------------------- its changes

  const filesOf = ({ changes }) => Object.keys(changes).map(fullOf);
  // The new texts; undefined: they do not fit what is in the files now
  async function newTexts({ changes }) {
    const all = await Promise.all(Object.entries(changes).map(async ([name, one]) => [fullOf(name), one.type === "add" ? one.content : one.type === "update" ? changed(await textOf(fullOf(name)), one.unified_diff) : undefined]));
    return all.every(([, text]) => text !== undefined) ? Object.fromEntries(all) : undefined;
  }
  function draw(card) {
    const { id } = card;
    card.drawn = circuit.propose({
      id, isDecided: card.is !== "asks", texts: () => newTexts(card), showText: () => texts.show(id, card.changes), hideText: () => texts.hide(id),
      decide: (is) => answer({ key: id, decision: is ? "approved" : "abort" }), // (in the drawing)
    }).catch((e) => ({ why: e.message })).then((facts) => {
      if (cards.get(id) !== card) return circuit.endProposal(id); // (another conversation has begun)
      if (card.is !== "asks") circuit.endProposal(id, card.is === "applying" || card.is === "applied");
      keep("facts", { of: id, ...factsOf(facts, filesOf(card)) });
    });
  }
  // What the page tells of it. Of a new netlist, `files` has its own file: what it takes from others is only named
  function factsOf({ why, changes, checks, was, isNew, top, simulation }, files) {
    if (why) return { why };
    const { added, gone } = differenceOf(was || {}, checks), isOwn = ({ file }) => !file || files.includes(fullOf(file)), few = (all) => all.filter(({ kind }) => !NEEDS_POINT.includes(kind)).slice(0, 8).map(({ level, title, more, path: at, element }) => ({ level, title, more, at, element }));
    if (!isNew) return { worse: few(added), better: few(gone), changes: { ...changes, cells: changes.cells.slice(0, 20).map((cell) => ({ ...cell, rows: cell.rows.slice(0, 60) })) } };
    const { Words, Schematic: { kindOf } } = circuit.library(), own = top.elements.filter(isOwn), others = new Set(top.elements.filter((e) => !isOwn(e)).map(({ file }) => path.basename(file)));
    return {
      worse: few(added.filter(isOwn)), made: {
        elements: own.slice(0, 200).map((e) => ({ name: e.name, kind: kindOf(e), of: e.model || e.cell, about: Words.brief(kindOf(e), e) })), count: own.length, others: [...others], isLibrary: top.definitions,
        analyses: (simulation.analyses || []).filter(isOwn), measures: (simulation.measures || []).filter(isOwn),
      },
    };
  }
  function add(m, is) {
    const card = { id: m.call_id, changes: m.changes, is };
    cards.set(card.id, card);
    draw(card);
    return card;
  }
  // The agent begins to write: a change that the person has allowed, or one that it does not ask about
  function begun(m) {
    const names = (changes) => Object.keys(changes).sort().join("\n"), asked = [...cards.values()].reverse().find((one) => one.is === "applying" && !one.begun && names(one.changes) === names(m.changes));
    return Object.assign(asked || add(m, "applying"), { begun: m.call_id });
  }
  function ended(card, isDone) {
    card.is = isDone ? "applied" : "failed";
    if (!isDone) circuit.endProposal(card.id);
    else circuit.openDraft(false); // (if it is a new netlist)
  }
  // Before a file is written through the window: a change that nobody was asked about is seen first. (The agent tells of it on
  // another way than it writes, so either can come first)
  async function seen(file) {
    const find = () => [...cards.values()].reverse().find((one) => one.is === "applying" && !one.isSeen && filesOf(one).includes(file));
    for (let k = 0; !find() && k < 20; k++) await wait(25);
    const card = find();
    if (!card) return;
    card.isSeen = true;
    await Promise.race([card.drawn, wait(LATEST)]);
  }

  // Takes a change back, or makes it again. The agent hears of that with the next message
  async function undo({ of, isAgain }) {
    const card = cards.get(of), files = [];
    for (const [name, one] of Object.entries(card.changes)) {
      const file = fullOf(name), now = one.type === "update" ? await textOf(file).catch(() => undefined) : undefined, text = now === undefined ? undefined : changed(now, isAgain ? one.unified_diff : reversed(one.unified_diff));
      if (text === undefined) return tell("said", { text: `${path.basename(file)} was changed at this place since then. Ask the agent to do it.` });
      files.push([file, text]);
    }
    for (const [file, text] of files) await put(file, text);
    card.is = isAgain ? "applied" : "undone";
    keep("is", { of, is: card.is });
  }
  function remarks() {
    const all = [...cards.values()].filter((one) => (one.is === "undone") !== Boolean(one.isToldUndone)), names = (isUndone) => [...new Set(all.filter((one) => (one.is === "undone") === isUndone).flatMap(filesOf))].map((file) => path.basename(file));
    for (const one of all) one.isToldUndone = one.is === "undone";
    return [[names(true), "undone your change of", ""], [names(false), "made your change of", " again"]].map(([files, words, end]) => (files.length ? `\n\n(I have ${words} ${list(files)}${end}.)` : "")).join("");
  }

  // -------------------------------------------------------------------- questions

  function asks(m, helper) {
    questions.set(keyOf(m), { m, helper });
    if (m.type === "apply_patch_approval_request") add(m, "asks");
  }
  function answered(key, op) {
    questions.delete(key);
    keep("answered", { key, is: op ? op.decision || op.action || String(op.index) : "" });
    const card = cards.get(key), isWanted = Boolean(op && /^approved/.test(op.decision));
    if (!card) return;
    card.is = isWanted ? "applying" : "refused";
    texts.answered(key, isWanted);
    circuit.endProposal(key, isWanted);
  }
  // `given` has what the person says: `decision` (and `prefix`), `action` (`content`, `persist`), or `index` (`text`)
  function answer({ key, ...given }) {
    const { m, helper } = questions.get(key) || {}, one = conversation.now;
    if (!m || !one) return;
    const [type, of] = { apply_patch_approval_request: ["patch_approval", { call_id: m.call_id }], exec_approval_request: ["exec_approval", { call_id: m.call_id }], elicitation_request: ["resolve_elicitation", { server_name: m.server_name, request_id: m.request_id }], selection_request: ["selection_response", { id: m.id }] }[m.type];
    one.send({ type, ...of, ...given, ...(helper && { thread_id: helper }), session_id: one.session });
    if (questions.has(key)) answered(key, given);
  }

  // ------------------------------------------------------------------- the person

  // A message is the answer to a question that waits: the change is not made, and the agent hears what to do instead
  function send(shown, sent = shown) {
    const open = [...questions], more = remarks();
    for (const [key, { m }] of open) answer({ key, ...(m.type === "elicitation_request" ? { action: "cancel" } : m.type === "selection_request" ? { index: -1 } : { decision: "abort" }) });
    conversation.speak(shown + more, sent + more, !open.length);
  }
  async function say({ parts }) {
    const text = cites.textOf(parts), [, name, rest = ""] = /^\/(\w+)(?:\s+([^]*))?$/.exec(text) || [], one = conversation.now;
    if (!text) return undefined;
    if (/^(new|clear)$/.test(name)) return conversation.anew();
    if (/^(resume|earlier)$/.test(name)) return earlier();
    if (tools.prompts.some((prompt) => prompt.name === name)) return commands.run(name, rest);
    if (one && [...OWN, ...announced].includes(name)) return one.send({ type: "slash_command", name, args: rest, session_id: one.session });
    return send(text);
  }
  function earlier() {
    tell("list", {}); // (it comes)
    ask({ type: "list_sessions" });
  }
  // (the conversation can still be on its way)
  async function ask(op) {
    if (!conversation.now) conversation.begin();
    for (let k = 0; !(conversation.now && conversation.now.session) && k < 200; k++) await wait(50);
    if (conversation.now) conversation.now.send({ ...op, session_id: conversation.now.session });
  }

  let looks = 0, checked = {}, places = 0; // `checked`: how many checks there are, for this version of the netlist and these values of a simulation
  async function place() {
    const now = circuit.state(), mine = ++places, of = now && `${now.version} ${now.result ? now.result.id : "none"}`;
    if (now && checked.of !== of) {
      const { errors, warnings } = await circuit.ask("checks");
      checked = { of, count: (errors || 0) + (warnings || 0) };
    }
    const here = await cites.here();
    if (mine === places) tell("place", { here, netlist: now && path.basename(now.deck), checks: now ? checked.count : 0 });
  }

  return {
    ...FACE, file: "chat.html",
    clear, event, asks, answered, place, seen, earlier, ask,
    start: (options) => agentOf(options),
    given: (shown) => keep("given", { text: shown }),
    waits: (all) => tell("waits", { all }),
    over: (more) => keep("over", more),
    busy(is) {
      tell("busy", { is });
      if (!is) circuit.openDraft(true);
    },
    written: () => circuit.openDraft(false),
    cite(one) {
      if (isReady) tell("cite", { cite: one });
      else late.push(one);
    },
    left: () => (isReady = false),
    whole: () => path.basename(circuit.state().deck),
    async noteOf(name) { const one = await cites.named(name); return one ? cites.noteOf([one]) : ""; },
    take: {
      ready() {
        isReady = true;
        pageIsReady();
        if (!conversation.now && !log.some(({ type }) => type === "over")) conversation.begin();
        tell("all", { log, isBusy: conversation.isBusy });
        if (conversation.now) tell("waits", { all: conversation.now.waiting.map(([shown]) => shown) });
        for (const one of late.splice(0)) tell("cite", { cite: one });
      },
      say, answer, undo, typing: isTyping, act: commands.act, open: links.open,
      unsay: ({ k }) => conversation.now && conversation.now.unsay(k),
      resume: ({ id }) => ask({ type: "resume_session", id }),
      lines: ({ of }) => cards.has(of) && texts.show(of, cards.get(of).changes),
      find: async ({ id, text }) => tell("found", { id, rows: await cites.find(text) }),
      names: async ({ id, units }) => { const known = []; for (const { words, text, isName } of units) known.push(await links.known(words, text, isName)); tell("names", { id, known }); },
      async glance(m) { // the mouse is on a name: the drawing shows where that is
        const mine = ++looks, one = m.isOver ? undefined : await links.placeOf(m);
        if (mine === looks) circuit.glance(one && one.at, one && one.what);
      },
    },
  };
}

module.exports = { chatOf };
