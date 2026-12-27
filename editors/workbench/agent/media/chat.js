// The chat with the agent, for a circuit designer: what the two say, what the agent does meanwhile, and the changes that it
// proposes (cards.js). The box is in write.js. The plugin's side is ../chat.js.
"use strict";
const { grow, fold } = Cards, talk = $("talk"), scroll = $("scroll"), state = $("state");
const PACE = 220, SLOWEST = 0.16, OFTEN = 45; // a text is written out so that it is this many ms behind, with this many letters in a ms at least; ms between two pictures of it
let isOld = false; // what comes now was said before: it is there at once
let isBusy = false, isOver = false, status = "";
const button = ([words, act, title]) => h("button.link", { title, onclick: () => tell("act", { act }) }, words);

// --------------------------------------------------------------------- the end of the page

// The page stays at its end while something comes there, until the person goes up
let isAtEnd = true, moving, last = 0, height = 0; // `last`, `height`: the place and the size of all when that was last looked at
const room = () => scroll.scrollHeight - scroll.clientHeight - scroll.scrollTop;
function follow() {
  if (!isAtEnd || moving) return;
  if (isOld || isCalm()) return void (last = scroll.scrollTop = scroll.scrollHeight);
  let before = performance.now();
  last = scroll.scrollTop;
  moving = requestAnimationFrame(function step(now) {
    const left = room(), part = 1 - Math.exp(-(now - before) / 80);
    before = now;
    moving = isAtEnd && left > 0.5 ? requestAnimationFrame(step) : undefined;
    if (moving) last = scroll.scrollTop += Math.max(Math.min(left, 1), left * part);
  });
}
scroll.onscroll = () => {
  const isDown = scroll.scrollTop >= last - 2, isOther = scroll.scrollHeight !== height; // (what comes or goes moves the page, too)
  height = scroll.scrollHeight;
  if (isAtEnd && (isOther || (moving && isDown))) return follow();
  last = scroll.scrollTop;
  isAtEnd = room() < (isDown ? 30 : 2);
  $("down").hidden = isAtEnd;
};
scroll.onwheel = (e) => { if (e.deltaY < 0 && room() + scroll.clientHeight < scroll.scrollHeight) isAtEnd = false; };
$("down").append(icon("up"));
function toEnd() {
  isAtEnd = true;
  $("down").hidden = true;
  follow();
}
$("down").onclick = toEnd;
const sizes = new ResizeObserver(follow);
for (const one of [talk, state, scroll]) sizes.observe(one);

// ---------------------------------------------------------------------- what the agent says

const inline = (all) => all.map((one) => (typeof one === "string" ? one : one.is === "code" ? h("code", {}, one.text) : one.is === "a" ? h("a", { href: one.url, title: one.url, onclick: (e) => { e.preventDefault(); tell("web", { url: one.url }); } }, inline(one.inside)) : h(one.is, {}, inline(one.inside))));
const words = (text) => inline(Told.inlineOf(text));
const BLOCKS = {
  p: ({ text }) => h("p", {}, words(text)),
  h: ({ level, text }) => h(level < 3 ? "h3" : "h4", {}, words(text)),
  code({ language, text }) {
    const copy = h("button.plain", { title: "Copy it", "aria-label": "Copy it", onclick: () => { tell("copy", { text }); copy.replaceChildren(icon("ok")); setTimeout(() => copy.replaceChildren(icon("copy")), 1500); } }, icon("copy"));
    return h("div.code", { data: { language } }, copy, h("pre", {}, text));
  },
  quote: ({ blocks }) => h("blockquote", {}, blocks.map(blockOf)),
  list: ({ isCounted, from, items }) => h(isCounted ? "ol" : "ul", { start: isCounted && from !== 1 && from }, items.map((blocks) => h("li", {}, blocks.filter(({ is }) => is === "p").length > 1 ? blocks.map(blockOf) : blocks.map((one) => (one.is === "p" ? words(one.text) : blockOf(one)))))),
  table: ({ head, sides, rows }) => h("div.table", {}, h("table", {}, h("thead", {}, h("tr", {}, head.map((text, k) => h("th", { style: sides[k] && `text-align: ${sides[k]}` }, words(text))))), h("tbody", {}, rows.map((row) => h("tr", {}, head.map((_, k) => h("td", { style: sides[k] && `text-align: ${sides[k]}` }, words(row[k] || "")))))))),
  hr: () => h("hr"),
};
const blockOf = (one) => BLOCKS[one.is](one);

// The names in a text that is finished become links into the drawing, if the netlist has them
let asked = 0;
const asking = new Map();
function link(node) {
  const units = [], texts = document.createTreeWalker(node, NodeFilter.SHOW_TEXT);
  while (texts.nextNode()) {
    const text = texts.currentNode, above = text.parentElement, found = above.closest("a, .leads, button") ? [] : Told.namesIn(text.data).slice(0, 400);
    if (found.length) units.push({ text, found, isName: above.tagName === "CODE" && !/\s/.test(text.data.trim()), line: above.closest("p, li, tr, h3, h4, pre, td").textContent.slice(0, 2000) });
  }
  if (!units.length) return;
  asking.set(++asked, units);
  tell("names", { id: asked, units: units.map(({ found, line, isName }) => ({ words: [...new Set(found.map(({ word }) => word))], text: line, isName })) });
}
function named({ id, known }) {
  for (const [k, { text, found, line, isName }] of (asking.get(id) || []).entries()) {
    let end = Infinity;
    for (const { word, at, whole } of [...found].sort((a, b) => b.at - a.at)) {
      const title = known[k][word];
      if (!title || known[k][whole] || at + word.length > end || text.data.substr(at, word.length) !== word) continue;
      const name = text.splitText(at);
      name.splitText(word.length);
      const node = leadsTo(h("span.name", { title }), { word, text: line, isName });
      name.replaceWith(node);
      node.append(name);
      end = at;
    }
  }
  asking.delete(id);
}

// A text of the agent. It comes in pieces, some of them long: they are written out steadily
function textOf() {
  const node = h("div.told"), drawn = []; // its blocks: { source, node }, the last one is drawn anew in its place
  let all = "", shown = 0, isWhole = false, before, at = 0, frame;
  function draw() {
    const isEnd = isWhole && shown >= all.length, blocks = Told.blocksOf(all.slice(0, shown)), tail = blocks[blocks.length - 1];
    if (!isEnd && tail && tail.is === "p" && /(^|\n)\s*(\||[-*+]$|\d+[.)]?$|#+$|`{1,3}$)[^\n]*$/.test(tail.source)) { // (what this becomes is not known yet)
      const kept = tail.source.replace(/(^|\n)[^\n]*$/, "");
      blocks.pop();
      if (kept) blocks.push(...Told.blocksOf(kept));
    }
    blocks.forEach((one, k) => {
      const isLast = !isEnd && k === blocks.length - 1, source = isLast ? Told.closed(one.source) : one.source;
      if (drawn[k] && drawn[k].source === source && drawn[k].isLast === isLast) return;
      if (!drawn[k] || drawn[k].source !== source) {
        if (!drawn[k]) node.append((drawn[k] = { node: h("div") }).node);
        drawn[k].source = source;
        drawn[k].node.replaceChildren(blockOf((isLast && Told.blocksOf(source)[0]) || one));
      }
      drawn[k].isLast = isLast;
      if (!isLast) link(drawn[k].node);
    });
    for (const one of drawn.splice(blocks.length)) one.node.remove();
  }
  function step(now) {
    const left = all.length - shown, ms = Math.min(100, now - (before ?? now - 16));
    before = now;
    shown = Math.min(all.length, shown + Math.max(ms * SLOWEST, left * (1 - Math.exp(-ms / PACE))));
    const isDone = shown >= all.length;
    if (isDone || now - at > OFTEN) { at = now; shown = Math.floor(shown); draw(); }
    frame = isDone ? undefined : requestAnimationFrame(step);
    if (isDone) [before, at] = [undefined, now];
    show();
  }
  const go = () => {
    if (isOld || isCalm() || document.hidden) return end();
    if (!frame) frame = requestAnimationFrame(step);
  };
  function end() { // (something else comes: all of it is there)
    if (frame) cancelAnimationFrame(frame);
    frame = undefined;
    if (shown < all.length || isWhole) { shown = all.length; draw(); }
  }
  return {
    node, end, add(piece) { all += piece; go(); }, set(text) { if (text) all = text; isWhole = true; shown = Math.min(shown, all.length); go(); },
    get isMoving() { return Boolean(frame); }, get isWhole() { return isWhole; }, get text() { return all; },
  };
}

// --------------------------------------------------------------------- what it does meanwhile

// Steps that follow one another are one line, that tells the last one, and afterwards all of them. A click lists them
const cut = (text) => (text.length > 60 ? `${text.slice(0, 56).trim()} …` : text); // (a program can be a whole script)
function stepsOf() {
  const all = [], rows = () => all.map((one) => one.node), box = fold("", () => h("div.list", {}, rows()), { onopen: follow });
  box.classList.add("steps");
  let line = "";
  function add(id, step) {
    const one = { id, ...step, isDone: false, node: h("div.step") };
    all.push(one);
    redraw(one);
    const list = box.querySelector(".list");
    if (list) grow(box, () => list.append(one.node));
    show();
    return one;
  }
  const lead = (one) => (/^(the |what |a )/.test(one.what) || one.isCommand || !one.what ? one.what && h("b", {}, one.what) : leadsTo(h("span.name", {}, one.what), { word: one.what, text: "" }));
  function redraw(one) {
    const body = one.text && (one.isThought ? h("div.thought", {}, Told.blocksOf(one.text).map(blockOf)) : h("pre", {}, one.text));
    one.node.replaceChildren(icon(one.isWrong ? "warning" : one.isDone ? "ok" : "wheel", one.isDone ? (one.isWrong ? "warning" : "") : "wheel"), h("div", {}, h("p", {}, one.isDone ? one.done : one.now, " ", lead(one), one.rest && ` ${one.rest}`), body));
  }
  // "Looked at XLDO and XLDO.XAMP, followed the net pd_n and 2 more steps"
  function sum() {
    const parts = [], real = all.filter((one) => !one.isThought);
    for (const one of real) {
      const before = parts[parts.length - 1], isMore = before && before.done === one.done && !before.rest && !one.rest && one.what;
      if (isMore && one.isCommand) before.what.push(one.what);
      else if (isMore && before.what.length < 4) { if (!before.what.includes(one.what)) before.what.push(one.what); } else parts.push({ done: one.done, what: one.what ? [one.what] : [], rest: one.rest, isCommand: one.isCommand });
    }
    const list = (names) => (names.length > 1 ? `${names.slice(0, -1).join(", ")} and ${names[names.length - 1]}` : names[0] || ""), whatOf = ({ what, isCommand }) => (!isCommand ? list(what) : what.length > 1 ? `${what.length} programs` : cut(what[0]));
    const few = parts.slice(0, parts.length > 4 ? 3 : 4).map((one, k) => [k ? one.done[0].toLowerCase() + one.done.slice(1) : one.done, whatOf(one), one.rest].filter(Boolean).join(" "));
    const more = parts.length - few.length;
    return !real.length ? "Thought about it" : more ? `${few.join(", ")} and ${more} more steps` : list(few);
  }
  function show() {
    const now = isOld || !isBusy ? undefined : [...all].reverse().find((one) => !one.isDone), text = now ? [now.now, now.isCommand ? cut(now.what) : now.what, now.rest].filter(Boolean).join(" ") : sum();
    if (text === line && box.dataset.now === String(Boolean(now))) return;
    line = text;
    box.dataset.now = String(Boolean(now));
    const said = h("span.line", {}, text, now && " …");
    box.line.replaceChildren(said);
  }
  return {
    node: box, add, show, get count() { return all.length; },
    find: (id) => all.find((one) => one.id === id),
    change(one, more) { Object.assign(one, more); redraw(one); show(); },
    end() { for (const one of all) if (!one.isDone) { one.isDone = true; redraw(one); } show(); }, // (the turn is over)
    get isRunning() { return all.some((one) => !one.isDone); },
  };
}

// ----------------------------------------------------------------------- one after another

let text, steps, plan, thought, asksNow = 0; // what the present turn has: the text that comes, the run of steps, the plan
const answers = []; // the texts of this turn
function put(node) {
  if (text) text.end();
  node.classList.toggle("comes", !isOld);
  talk.append(node);
  $("start").hidden = true;
  show();
  return node;
}
function endThought() { // (not every agent tells that it has thought enough)
  const one = thought;
  thought = undefined;
  if (one) ended(one);
}
function endSteps() {
  endThought();
  if (steps && !steps.isRunning) steps = undefined;
}
function stepsNow() {
  if (!steps || talk.lastElementChild !== steps.node) {
    steps = stepsOf();
    put(steps.node);
  }
  return steps;
}
const all = new Map(); // the steps by their ids, `{ steps, one }`
function begun(id, step) {
  if (id !== thought) endThought();
  const run = stepsNow();
  all.set(id, { run, one: run.add(id, step) });
  show();
}
function ended(id, more) {
  const { run, one } = all.get(id) || {};
  if (one) run.change(one, { isDone: true, ...more });
  show();
}
function note(is, message, acts = []) {
  if (!message) return undefined;
  endSteps();
  return put(h(`p.note.${is}`, { role: is === "error" && "alert" }, is !== "quiet" && icon(is), h("span", {}, words(message), acts.length > 0 && " ", acts.map(button))));
}

// The line below all: what the agent is at when nothing else on the page moves
function show() {
  const isQuiet = !isBusy || Cards.isOpen() || (text && text.isMoving) || (steps && steps.isRunning);
  state.hidden = !isBusy;
  state.classList.toggle("is-quiet", Boolean(isQuiet));
  const now = status || "Thinking";
  if (state.dataset.now !== now) { state.dataset.now = now; state.replaceChildren(icon("wheel", "wheel"), h("span", {}, `${now} …`)); }
  Write.waits(Cards.isOpen());
  Write.hint(isOver ? "Ask, and the conversation begins again" : Cards.isOpen(true) ? "Or say what it should do instead" : undefined);
}
function busy(is) {
  if (is === isBusy) return;
  isBusy = is;
  status = "";
  document.body.classList.toggle("is-busy", is);
  Write.busy(is);
  if (!is) {
    if (text) text.set("");
    for (const one of new Set([...all.values()].map(({ run }) => run))) one.end();
    all.clear();
    steps = text = thought = plan = undefined;
  } else answers.length = 0;
  show();
}

function said(message) {
  const parts = Told.partsOf(message);
  steps = text = undefined;
  put(h("div.said", {}, parts.map((one) => (typeof one === "string" ? one : signOf(one)))));
  toEnd();
}
const command = (m) => (m.command || []).length > 2 && /^-\w*c$/.test(m.command[1]) ? m.command[2] : (m.command || []).join(" ");
const EVENTS = {
  session_configured({ initial_messages: old = [] }) {
    clear();
    if (!old.length) return;
    isOld = true;
    document.body.classList.add("is-old");
    for (const one of old) (EVENTS[one.type] || (() => {}))(one, "");
    busy(false);
    now();
  },
  user_message: ({ message }, helper) => { if (!helper) said(message); }, // (a helper gets its work from the agent)
  task_started: (m, helper) => { if (!helper) { status = ""; busy(!isOld); } },
  agent_message_delta({ delta }, helper) {
    if (helper || !delta) return;
    if (!text || text.isWhole) { if (!delta.trim()) return; endSteps(); const one = textOf(); put(one.node); text = one; }
    status = "";
    text.add(delta);
    show();
  },
  agent_message({ message }, helper) {
    if (helper) return void (message && (begun(`said ${asked++} ${helper}`, { now: "", done: "A helper answered", what: "", text: message, isThought: true }), ended([...all.keys()].pop())));
    if (!message && !text) return;
    if (!text || text.isWhole) { endSteps(); const one = textOf(); put(one.node); text = one; }
    text.set(message);
    answers.push(message);
    show();
  },
  agent_reasoning_delta({ delta }, helper) {
    if (helper || !delta) return;
    if (!thought) { thought = `thought ${++asked}`; begun(thought, { now: "Thinking", done: "Thought about it", what: "", text: "", isThought: true }); }
    const { run, one } = all.get(thought);
    run.change(one, { text: one.text + delta });
  },
  agent_reasoning({ text: whole }, helper) {
    if (helper || !whole) return;
    if (!thought) begun((thought = `thought ${++asked}`), { now: "Thinking", done: "Thought about it", what: "", text: "", isThought: true });
    ended(thought, { text: whole });
    thought = undefined;
  },
  agent_reasoning_section_break() { if (thought) EVENTS.agent_reasoning_delta({ delta: "\n\n" }, ""); },
  tool_call_begin: (m) => { status = ""; begun(m.call_id, Told.stepOf(m)); },
  tool_call_end: (m) => ended(m.call_id, { isWrong: Boolean(m.is_error), ...(m.is_error && { text: m.result }) }),
  exec_command_begin: (m) => { status = ""; begun(m.call_id, Told.stepOf(m)); },
  exec_command_output_delta({ call_id: id, chunk }) {
    const { run, one } = all.get(id) || {};
    if (one && one.isCommand) run.change(one, { text: ((one.text || "") + chunk).slice(-4000) });
  },
  exec_command_end({ call_id: id, exit_code: code, aggregated_output: out = "" }) {
    const { one } = all.get(id) || {};
    ended(id, { isWrong: Boolean(code), ...((one && one.isCommand) || code ? { text: out.slice(-4000).trim() || (code ? `It ended with code ${code}` : "") } : {}) });
  },
  collab_tool_call({ call_id: id, tool, status: is, prompt = "" }) {
    const [now, done] = { spawn_agent: ["Asking a helper", "Asked a helper"], send_input: ["Telling a helper", "Told a helper"], wait: ["Waiting for the helpers", "The helpers are done"], resume_agent: ["Asking a helper again", "Asked a helper again"], close_agent: ["Ending a helper", "Ended a helper"] }[tool] || ["Asking the helpers", "Asked the helpers"];
    if (!all.has(id)) begun(id, { now, done, what: "", text: prompt, isThought: true });
    if (is && is !== "in_progress") ended(id, { isWrong: is === "failed" });
  },
  sub_agent_activity: ({ kind, agent_path: name }) => { begun(`helper ${++asked}`, { now: "", done: `The helper ${String(name).split("/").pop()} ${{ started: "has begun", completed: "is done", interrupted: "was stopped" }[kind] || "got a message"}`, what: "" }); ended(`helper ${asked}`); },
  plan_update({ explanation, plan: list = [] }) {
    const SIGN = { completed: "ok", in_progress: "forward" }, node = h("div.card.plan", {}, explanation && h("p", {}, explanation), h("ol", {}, list.map((one) => h("li", { data: { is: one.status } }, icon(SIGN[one.status] || "wait"), h("span", {}, one.step)))));
    if (plan && plan.isConnected) { plan.replaceWith(node); plan = node; } else { endSteps(); plan = put(node); }
  },
  patch_apply_begin(m, helper, of) {
    status = "";
    const card = Cards.get(of || m.call_id);
    if (card) return card.show("applying");
    endSteps();
    put(Cards.change({ ...m, call_id: of || m.call_id }, helper).node);
  },
  patch_apply_end(m, helper, of) {
    const card = Cards.get(of || m.call_id);
    if (card) card.show(m.success ? "applied" : "failed", m.success ? undefined : String(m.stderr || m.stdout || "").trim());
  },
  stream_error: ({ message }) => { status = (message || "").replace(/\s*(…|\.\.\.)$/, ""); show(); },
  background_event: ({ message }) => { status = (message || "").replace(/\s*(…|\.\.\.)$/, ""); show(); },
  warning: ({ message }) => note("warning", message),
  error: ({ message = "" }) => note("error", message.replace(/ Set another one with .*/, ""), /key for Claude/.test(message) ? [["Set the key", "key", "Ask for an API key, and keep it on this computer"]] : []),
  mcp_startup_update: ({ server, status: is, error }) => is === "failed" && note("warning", `The tools of ${server} are not there: ${error || "they did not start"}`),
  turn_aborted: (m, helper) => { if (helper) return; busy(false); note("quiet", isRefused ? "" : "Stopped"); isRefused = false; },
  task_complete({ last_agent_message: message }, helper) {
    if (helper) return;
    if (message && !answers.length && !isOld) EVENTS.agent_message({ message }, "");
    busy(false);
  },
};
let isRefused = false; // the turn ends since the person has said no
const QUESTIONS = ["apply_patch_approval_request", "exec_approval_request", "elicitation_request", "selection_request"];
function event({ m, helper, of, key }) {
  if (QUESTIONS.includes(m.type)) {
    endSteps();
    status = "";
    put(Cards.ask(key, m, helper).node);
    return show();
  }
  if (EVENTS[m.type]) EVENTS[m.type](m, helper, of);
}

function clear() {
  busy(false);
  isOver = false;
  Cards.clear();
  asking.clear();
  all.clear();
  steps = text = thought = plan = undefined;
  answers.length = 0;
  talk.replaceChildren();
  $("start").hidden = false;
  toEnd();
  show();
}
// What was said before is there
function now() {
  for (const node of talk.querySelectorAll(".comes")) node.classList.remove("comes");
  isOld = false;
  document.body.classList.remove("is-old");
  last = scroll.scrollTop = scroll.scrollHeight;
  show();
}

// ------------------------------------------------------------------- before anything is said

let place = { here: [] };
function start() {
  const { netlist, here, checks } = place, selected = here.find((one) => one.kind !== "netlist"), it = selected || here[0];
  const big = (name, words, act, title) => h("button", { onclick: act, title }, icon(name), h("span", {}, words));
  const act = (name) => () => tell("act", { act: name });
  $("start").replaceChildren(
    h("h2", {}, netlist ? ["What do you want to know about ", h("b", {}, netlist), "?"] : "Which circuit is it about?"),
    ...(netlist ? [
      big("spark", "Explain the whole circuit", () => Write.send([{ kind: "netlist", name: netlist, full: netlist, words: "the whole netlist" }])),
      ...(selected ? [big({ block: "cell", cell: "cell", net: "net" }[selected.kind] || "device", `What does ${selected.name} do?`, () => Write.send(["What does ", selected, " do?"]), `${selected.full}: ${selected.words}`)] : []),
      big("checks", checks ? `Go through the ${Words.some(checks, "check")} of this netlist` : "Is anything wrong in it?", act("checks")),
      big("play", `Write a test bench${it && it.kind !== "netlist" && it.kind !== "net" && it.kind !== "device" ? ` for ${it.name}` : ""}`, act("testbench")),
      h("p", {}, "Ask in your own words. To speak of a part of the circuit, type ", h("kbd", {}, "@"), " and its name, or select it in the drawing and press ", h("kbd", {}, "Ctrl+I"), "."),
    ] : [big("open", "Open a netlist", act("openNetlist")), big("play", "Open the example", act("example"))]));
}

// ------------------------------------------------------------------------- other messages

// The conversations that were before
function list({ sessions }) {
  const box = $("list"), close = () => { box.hidden = true; Write.focus(); };
  const day = (time) => { const at = new Date(time), days = Math.floor((new Date().setHours(0, 0, 0, 0) - new Date(at).setHours(0, 0, 0, 0)) / 864e5); return Number.isNaN(+at) ? "" : days < 1 ? at.toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" }) : days < 2 ? "yesterday" : days < 7 ? at.toLocaleDateString([], { weekday: "long" }) : at.toLocaleDateString([], { day: "numeric", month: "short", year: at.getFullYear() === new Date().getFullYear() ? undefined : "numeric" }); };
  const title = (one) => Told.wordsOf((one.title || "").replace(/\s*\((From the netlist|I have (undone|made)|\S+(?: to \d+)? is a place).*$/, "")) || "Without a title";
  box.replaceChildren(h("header", {}, h("b", {}, "Earlier conversations"), h("button.plain", { title: "Close (Esc)", "aria-label": "Close", onclick: close }, icon("close"))),
    !sessions ? h("p", {}, icon("wheel", "wheel"), " …") : sessions.length ? h("div", {}, sessions.map((one) => h("button", { onclick: () => { close(); tell("resume", { id: one.id }); } }, h("span", {}, title(one)), h("small", {}, day(one.updated_at))))) : h("p", {}, "There are none yet for this folder."));
  box.hidden = false;
  box.onkeydown = (e) => {
    const rows = [...box.querySelectorAll("div button")], k = rows.indexOf(document.activeElement);
    if (e.key === "Escape") close();
    else if (e.key === "ArrowDown" || e.key === "ArrowUp") (rows[(k + (e.key === "ArrowDown" ? 1 : rows.length - 1)) % rows.length] || box).focus();
    else return;
    e.preventDefault();
  };
  (box.querySelector("div button") || box.querySelector("button")).focus();
}
let saying;
function hintOf(message) { // a word above the box, for a moment
  clearTimeout(saying);
  const node = h("p.word.comes", { role: "status" }, message);
  document.querySelector(".word")?.remove();
  $("waits").before(node);
  saying = setTimeout(() => node.remove(), 7000);
}
const TAKE = {
  all({ log, isBusy: is }) {
    isOld = true;
    document.body.classList.add("is-old");
    clear();
    for (const { type, ...one } of log) if (type !== "begin") TAKE[type](one);
    if (is) busy(true);
    else if (isBusy) busy(false);
    now();
  },
  begin: () => clear(),
  event,
  given({ text: message }) { said(message); busy(true); },
  facts: ({ of, ...facts }) => { const card = Cards.get(of); if (card) card.take(facts); },
  answered({ key, is }) {
    const card = Cards.get(key);
    if (card) card.answered(is);
    if (/^(abort|cancel)$/.test(is)) isRefused = true;
    show();
  },
  is: ({ of, is }) => { const card = Cards.get(of); if (card) card.show(is); },
  busy: ({ is }) => { if (is) isRefused = false; busy(is); },
  over({ text: message, acts }) { busy(false); isOver = true; note("error", message, acts); show(); },
  place(more) { place = more; Write.place(more); start(); },
  waits({ all: rows }) {
    $("waits").replaceChildren(...rows.map((message, k) => h("p", {}, icon("clock"), h("span", { title: "The agent gets it when it is done" }, Told.wordsOf(message)), h("button.plain", { title: "Take it back", "aria-label": "Take it back", onclick: () => tell("unsay", { k }) }, icon("close")))));
    $("waits").hidden = !rows.length;
  },
  notice({ text: message, acts = [] }) {
    $("notice").replaceChildren(message || "", " ", ...acts.map(button));
    $("notice").hidden = !message;
  },
  names: named, found: Write.found, list,
  cite: ({ cite }) => { $("list").hidden = true; Write.put(cite); },
  said: ({ text: message }) => hintOf(message),
};
window.addEventListener("message", ({ data: { type, ...more } }) => TAKE[type] && TAKE[type](more));
Write.onsend = toEnd;
Write.onenter = () => isOver && tell("act", { act: "again" });

// The keyboard belongs to the box, unless something else on the page has it
let hasMouse = false;
window.addEventListener("mousedown", () => { hasMouse = true; setTimeout(() => (hasMouse = false), 200); });
// One entry of a list is marked, by the mouse or by the keyboard
document.addEventListener("mouseover", ({ target }) => {
  const LIST = ".choices, #list > div", over = target.closest(`:is(${LIST}) button`), had = document.activeElement && document.activeElement.closest(`:is(${LIST}) button`);
  if (over && had && over !== had && over.closest(LIST) === had.closest(LIST)) over.focus({ preventScroll: true });
});
window.addEventListener("focus", () => { tell("keys", { has: true }); if (!hasMouse && (document.activeElement === document.body || !document.activeElement)) Write.focus(); });
window.addEventListener("blur", () => { tell("keys", { has: false }); light(); });
document.addEventListener("keydown", (e) => {
  if (e.target.closest("#write, #list, input, select")) return;
  if (e.key === "Escape" && isBusy) tell("act", { act: "stop" });
  else if (e.key.length === 1 && !e.ctrlKey && !e.metaKey && !e.altKey && e.key !== " ") Write.focus(); // (what is typed goes into the box)
});
Object.assign(ICONS, { wait: "M8 5.5a2.5 2.5 0 1 0 0 5a2.5 2.5 0 1 0 0-5" });
start();
show();
tell("ready");
