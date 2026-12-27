// The box where the person writes. Between the words can stand what the message cites, as small signs: a click on what is selected
// in the drawing puts one there, and `@` finds any other part of the netlist by its name.
"use strict";
const tell = (type, more) => api.postMessage({ type, ...more });
const isCalm = () => document.body.classList.contains("vscode-reduce-motion") || matchMedia("(prefers-reduced-motion: reduce)").matches;

// Where a click on something of the page leads in the drawing or in the text, as the plugin takes it: `{ full }`, `{ word, text }`
// or `{ at, what }`. While the mouse is on it, the drawing lights that up
const leads = new WeakMap(), leadsTo = (node, to) => { node.classList.add("leads"); leads.set(node, to); return node; };
let lit, resting;
function light(node) {
  if (node === lit) return;
  lit = node;
  clearTimeout(resting);
  resting = setTimeout(() => tell("glance", node ? leads.get(node) : { isOver: true }), node ? 120 : 40);
}
document.addEventListener("mouseover", (e) => light(e.target.closest(".leads") || undefined));
document.documentElement.addEventListener("mouseleave", () => light());
document.addEventListener("click", (e) => { const node = e.target.closest(".leads"); if (node && !String(getSelection())) tell("open", leads.get(node)); });

// What a message cites, as a sign: `{ kind, name, full, words }` (cite.js)
const SIGNS = { netlist: "file", block: "cell", cell: "cell", net: "net", text: "text", device: "device" };
const signOf = (cite, tag = "button") => leadsTo(h(`${tag}.cite`, { title: `${cite.full}: ${cite.words}`, contenteditable: tag === "span" && "false", data: { kind: cite.kind } }, icon(SIGNS[cite.kind]), cite.name), { full: cite.full });

const Write = (() => {
const box = $("write"), near = $("near"), list = $("found");
const cites = new WeakMap(); // what the signs in the box stand for
const HINT = "Ask about the circuit. @ cites a part of it";
// What is asked most, by the kind of what is cited: `~` stands for it
const QUESTIONS = {
  netlist: ["What does ~ do?", "How is ~ built?", "Is anything wrong in ~?"],
  block: ["What does ~ do?", "How does ~ work?", "Is anything wrong in ~?", "Write a test bench for ~"],
  device: ["What does ~ do here?", "Why does ~ have this size?"],
  net: ["What drives ~?", "What does ~ control?"],
  text: ["What do these lines do?", "Is anything wrong here?"],
};
QUESTIONS.cell = QUESTIONS.block;
let here = [], isBusy = false, isWaiting = false; // what the person has in front; the agent is at work; it waits for an answer

// ------------------------------------------------------------------- what is in it

function parts() {
  const out = [""];
  const walk = (node) => {
    for (const one of node.childNodes) {
      if (cites.has(one)) out.push(cites.get(one), "");
      else if (one.nodeType === Node.TEXT_NODE) out[out.length - 1] += one.data.replace(/\u00a0/g, " ");
      else if (one.tagName === "BR") out[out.length - 1] += "\n";
      else walk(one);
    }
  };
  walk(box);
  out[0] = out[0].replace(/^\s+/, "");
  out[out.length - 1] = out[out.length - 1].replace(/\s+$/, "");
  return out.filter((one) => one !== "");
}
const signs = () => [...box.querySelectorAll(".cite")].map((node) => cites.get(node)).filter(Boolean);
function select(range) {
  const now = getSelection();
  now.removeAllRanges();
  now.addRange(range);
}
// Where the next letter comes: the place of the cursor, or the end
let last;
document.addEventListener("selectionchange", () => {
  const now = getSelection();
  if (now.rangeCount && box.contains(now.anchorNode)) last = now.getRangeAt(0).cloneRange();
  search();
});
function cursor() {
  if (last && box.contains(last.startContainer)) return last;
  const end = document.createRange();
  end.selectNodeContents(box);
  end.collapse(false);
  return end;
}
function textAround(range) {
  const to = document.createRange(), from = document.createRange();
  to.selectNodeContents(box);
  to.setEnd(range.startContainer, range.startOffset);
  from.selectNodeContents(box);
  from.setStart(range.endContainer, range.endOffset);
  return [String(to), String(from)];
}
function put(cite, at = cursor()) {
  at.deleteContents();
  const [before, after] = textAround(at), sign = signOf(cite, "span"), space = document.createTextNode(/^\s/.test(after) ? "" : " ");
  cites.set(sign, cite);
  at.insertNode(space);
  at.insertNode(sign);
  if (/\S$/.test(before)) sign.before(" ");
  at.setStartAfter(space);
  at.collapse(true);
  box.focus();
  select(at);
  changed();
}
function set(all) {
  box.replaceChildren(...all.map((one) => { if (typeof one === "string") return one; const sign = signOf(one, "span"); cites.set(sign, one); return sign; }));
  last = undefined;
  select(cursor());
  changed();
}
function changed() {
  if (!signs().length && !box.textContent.trim() && !/\n./.test(box.textContent)) if (!box.textContent) box.replaceChildren(); // (Chromium leaves a line there)
  showKeys();
  showNear();
  search();
}

// ------------------------------------------------------------------ what can be cited

// The part of a name behind an `@` before the cursor
function wanted() {
  const { anchorNode: node, anchorOffset: to, isCollapsed } = getSelection();
  if (!isCollapsed || !node || node.nodeType !== Node.TEXT_NODE || !box.contains(node)) return undefined;
  const m = /(?:^|[\s(])@([^\s@]*)$/.exec(node.data.slice(0, to));
  return m ? { node, from: to - m[1].length - 1, to, text: m[1] } : undefined;
}
let asked = 0, askedFor, rows = [], chosen = 0, closedAt; // the question that is under way, and its text; what was found; `closedAt`: the person does not want the list for this
function search() {
  const now = document.activeElement === box ? wanted() : undefined;
  if (!now) closedAt = undefined;
  if (!now || now.text === closedAt) return close();
  if (askedFor === now.text) return;
  askedFor = now.text;
  tell("find", { id: ++asked, text: now.text });
}
function close() {
  asked++;
  askedFor = undefined;
  list.hidden = true;
  box.removeAttribute("aria-activedescendant");
}
function found({ id, rows: all }) {
  if (id !== asked) return;
  [rows, chosen] = [all, 0];
  list.replaceChildren(...(rows.length ? rows.map((one, k) => h("button", { id: `found-${k}`, role: "option", tabindex: "-1", title: one.full, onmousedown: (e) => { e.preventDefault(); choose(k); }, onmousemove: () => mark(k) }, icon(SIGNS[one.kind]), h("b", {}, one.name), h("span", {}, one.where)))
    : [h("p", {}, askedFor ? `Nothing in the netlist is called ${askedFor}.` : "No netlist is open.")]));
  const { left, width, top } = $("box").getBoundingClientRect();
  Object.assign(list.style, { left: `${left}px`, width: `${width}px`, bottom: `${innerHeight - top + 6}px`, maxHeight: `${Math.min(330, top - 16)}px` });
  list.hidden = false;
  mark(0);
}
function mark(k) {
  if (!rows.length) return;
  chosen = (k + rows.length) % rows.length;
  [...list.children].forEach((node, j) => node.setAttribute("aria-selected", String(j === chosen)));
  list.children[chosen].scrollIntoView({ block: "nearest" });
  box.setAttribute("aria-activedescendant", `found-${chosen}`);
}
function choose(k) {
  const now = wanted(), one = rows[k];
  if (!now || !one) return close();
  const at = document.createRange();
  at.setStart(now.node, now.from);
  at.setEnd(now.node, now.to);
  close();
  put(one, at);
}
function type(text) {
  const at = cursor(), [before] = textAround(at);
  box.focus();
  select(at);
  document.execCommand("insertText", false, `${/\S$/.test(before) ? " " : ""}${text}`);
}

// The line above the box: what is selected in the drawing, to cite it; and when something is cited, what one can ask about it
let nearNow = "";
function showNear() {
  const all = parts(), cited = signs(), one = cited[cited.length - 1], isAlone = one && all.every((part) => typeof part !== "string" || !part.trim()), left = here.filter(({ full }) => !cited.some((x) => x.full === full)), key = JSON.stringify([isAlone && one, left]);
  if (key === nearNow) return;
  nearNow = key;
  near.replaceChildren(
    ...(isAlone ? QUESTIONS[one.kind].map((words) => { const [a, b] = words.split("~"); return h("button.ask", { onclick: () => send(b === undefined ? [one, ` ${a}`] : [a, one, b]) }, words.replace("in ~?", "in it?").replace(/~/, "it")); }) : []),
    ...left.slice(0, isAlone ? 0 : 3).map((cite) => { const sign = signOf(cite); sign.classList.add("offered"); sign.classList.remove("leads"); sign.title = `Cite it: ${sign.title}`; sign.prepend(icon("plus")); sign.onmousedown = (e) => e.preventDefault(); sign.onclick = () => put(cite); return sign; }));
}

// ----------------------------------------------------------------------- the keys

const said = []; // the last messages, to take one again
let again = 0;
function send(all = parts()) {
  if (!all.length) return;
  said.push(all);
  again = 0;
  tell("say", { parts: all });
  set([]);
  hint();
  Write.onsend();
}
const isEmpty = () => !parts().length;
function showKeys() {
  const isStop = isBusy && !isWaiting && isEmpty(), key = $("send");
  box.classList.toggle("is-empty", !box.textContent && !signs().length);
  key.replaceChildren(icon(isStop ? "stop" : "send"));
  key.className = isStop ? "is-stop" : "";
  key.disabled = !isStop && isEmpty();
  key.title = isStop ? "Stop the agent (Esc)" : isWaiting ? "Tell the agent what to do instead (Enter)" : isBusy ? "Tell it to the agent while it works (Enter)" : "Ask (Enter)";
}
const hint = (text = HINT) => (box.dataset.hint = text);
Object.assign(ICONS, { send: "M8 13.5v-11M3.5 7 8 2.5 12.5 7", stop: "M4.5 4.5h7v7h-7Z", at: "M10.6 8a2.6 2.6 0 1 1-5.2 0a2.6 2.6 0 1 1 5.2 0v1a1.6 1.6 0 0 0 3.2 0v-1a5.8 5.8 0 1 0-2.4 4.7" });

$("send").onclick = () => (isBusy && !isWaiting && isEmpty() ? tell("act", { act: "stop" }) : send());
$("cite").replaceChildren(icon("at"), "Cite");
$("cite").onmousedown = (e) => e.preventDefault();
$("cite").onclick = () => { closedAt = undefined; if (!wanted()) type("@"); else search(); };
$("box").onclick = (e) => { if (e.target === $("box") || e.target === $("keys")) box.focus(); };
box.oninput = () => {
  changed();
  typing();
};
let typed = 0;
function typing() { // (a netlist that is read meanwhile leaves the keyboard here)
  if (Date.now() - typed < 500) return;
  typed = Date.now();
  tell("typing");
}
box.onkeydown = (e) => {
  if (e.isComposing || e.keyCode === 229) return; // (letters that are put together from several keys)
  const isList = !list.hidden && rows.length > 0, take = () => e.preventDefault();
  if (isList && (e.key === "ArrowDown" || e.key === "ArrowUp")) { take(); mark(chosen + (e.key === "ArrowDown" ? 1 : -1)); }
  else if (isList && (e.key === "Enter" || e.key === "Tab") && !e.shiftKey) { take(); choose(chosen); }
  else if (!list.hidden && e.key === "Escape") { take(); closedAt = askedFor; close(); }
  else if (e.key === "Enter" && !e.shiftKey) { take(); if (isEmpty()) Write.onenter(); else send(); }
  else if (e.key === "Escape" && isBusy) { take(); tell("act", { act: "stop" }); }
  else if (e.key === "ArrowUp" && said.length > again && (isEmpty() || again)) { take(); set(said[said.length - ++again]); }
  else if (e.key === "ArrowDown" && again) { take(); set(--again ? said[said.length - again] : []); }
  else if (e.key === "Backspace") { // (a sign goes as a whole)
    const { anchorNode: node, anchorOffset: k, isCollapsed } = getSelection(), before = !isCollapsed ? undefined : node === box ? box.childNodes[k - 1] : k === 0 && node ? node.previousSibling : undefined;
    if (before && cites.has(before)) { take(); before.remove(); changed(); }
  }
  if (!/^Arrow/.test(e.key)) again = 0;
};
box.onblur = () => setTimeout(() => document.activeElement !== box && close(), 100);
hint();

return {
  put, set, send, found, hint, parts, focus: () => box.focus(), onsend() {}, onenter() {}, said,
  place(now) { here = now.here; showNear(); },
  waits(is) { isWaiting = is; showKeys(); },
  busy(is) { isBusy = is; showKeys(); },
};
})();
