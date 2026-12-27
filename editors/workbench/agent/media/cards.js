// The cards of the chat: a change of the netlist in the words of the circuit, and what else the agent asks before it goes on.
"use strict";
const Cards = (() => {
const SIGNS = { changed: ["~", "It is different"], new: ["+", "It is new"], gone: ["−", "It is gone"], renamed: ["=", "It has another name"] };
const FEW = 8; // rows of a list, until all are wanted
const all = new Map(); // the cards of the conversation, by the keys of their questions
const TIME = { duration: 220, easing: "cubic-bezier(0.2, 0.7, 0.2, 1)" };

// `node` becomes higher or lower at `change()`: it glides there
function grow(node, change) {
  const was = node.getBoundingClientRect().height;
  for (const one of node.getAnimations()) if (one.id === "grow") one.cancel();
  change();
  if (isCalm() || !node.isConnected || document.body.classList.contains("is-old")) return;
  const now = node.getBoundingClientRect().height;
  if (!was || Math.abs(now - was) < 1) return;
  node.classList.add("grows");
  const run = node.animate([{ height: `${was}px` }, { height: `${now}px` }], { ...TIME, id: "grow" });
  run.onfinish = run.oncancel = () => node.getAnimations().some((one) => one.id === "grow") || node.classList.remove("grows");
}
// A line that a click opens. `body()` is made then
function fold(line, body, { isOpen = false, title = "", onopen } = {}) {
  const inside = h("div.inside"), key = h("button.fold", { title, "aria-expanded": String(isOpen), onclick: () => open(key.getAttribute("aria-expanded") !== "true") }, icon("more"), h("span", {}, line)), node = h("div.folds", {}, key, inside);
  function open(is) {
    key.setAttribute("aria-expanded", String(is));
    grow(node, () => inside.replaceChildren(...(is ? [body()].flat() : [])));
    if (is && onopen) onopen();
  }
  if (isOpen) inside.append(...[body()].flat());
  return Object.assign(node, { line: key.lastChild, open });
}
// The first rows of a list, and a line for the rest
function some(rows, make, words) {
  const node = h("div.rows", {}, rows.slice(0, rows.length > FEW + 1 ? FEW : rows.length).map(make));
  if (rows.length > FEW + 1) {
    const more = h("button.link", { onclick: () => grow(node, () => more.replaceWith(...rows.slice(FEW).map(make))) }, `${Words.whole(rows.length - FEW)} more ${words}`);
    node.append(more);
  }
  return node;
}
const key = (words, act, { is = "second", title } = {}) => h(`button.answer.${is}`, { onclick: act, title }, words);
const answer = (of, given) => tell("answer", { key: of, ...given });
const inlineText = (text) => Told.inlineOf(text).map(function node(one) { return typeof one === "string" ? one : one.is === "code" ? h("code", {}, one.text) : one.is === "a" ? one.inside : h(one.is, {}, one.inside.map(node)); });
const nameOf = (file) => file.split("/").pop();
const list = (names) => (names.length > 1 ? `${names.slice(0, -1).join(", ")} and ${names[names.length - 1]}` : names[0] || "");

// ---------------------------------------------------------------- a change of the netlist

const sign = (is) => h(`span.sign.${is}`, { title: SIGNS[is][1] }, SIGNS[is][0]);
const fromTo = (words, was, now) => h("span.diff", {}, `${words} `, was && h("s", {}, was), was && now && " → ", now && h("b", {}, now), !now && was && " is gone", !was && now && " is new");
function elementOf(cell, one) {
  const { is, kind } = one, diffs = is === "new" || is === "gone" ? [h("span.diff", {}, Words.about(one))] : [...Words.changes(one).map((row) => (row[0] === "Name" ? h("span.diff", {}, "was ", h("s", {}, one.was)) : fromTo(...row))), one.layout && h("span.diff", {}, "values of the layout")];
  return leadsTo(h("button.row", { title: is === "gone" ? "Show where it was" : `Show it in ${cell.path || "the top level"}` }, sign(is), h("b", {}, one.element), h("small", {}, Words.tag(kind)), h("span.diffs", {}, diffs)), { at: cell.path, what: is === "gone" ? undefined : { part: one.element } });
}
function cellOf(cell) {
  const { ports, defaults = [] } = cell, own = [...defaults.map((row) => fromTo(...row)), ...(ports ? [...ports.new.map((pin) => fromTo("Pin", "", pin)), ...ports.gone.map((pin) => fromTo("Pin", pin, "")), ...(ports.renamed || []).map(([, was, now]) => fromTo("Pin", was, now)), ports.order && h("span.diff", {}, "The pins are in another order")] : [])].filter(Boolean);
  return h("section", {},
    h("h4", {}, icon("cell"), leadsTo(h("button.name", { title: `Show ${cell.path || "the top level"}` }, cell.cell || "The top level"), { at: cell.path }), cell.cell && h("small", {}, cell.path, cell.copies > 1 && `, ${Words.used(cell.copies)}`)),
    own.length > 0 && h("div.row", {}, sign("changed"), h("b", {}, "The cell itself"), h("span.diffs", {}, own)), some(cell.rows, (one) => elementOf(cell, one), "elements"));
}
// The checks that are gone with it, or that come with it
const checksOf = (rows, isGood) => rows.map((one) => leadsTo(h(`button.check.${isGood ? "good" : one.level}`, { title: one.more }, icon(isGood ? "ok" : one.level), h("span", {}, isGood ? "This corrects: " : "", h("b", {}, one.title), !isGood && one.more && `. ${one.more}`)), { at: one.at || "", what: one.element ? { part: one.element } : undefined }));
// What the plugin found out about it by trying it in the drawing
function factsOf({ why, changes, worse = [], better = [], made }) {
  if (why) return [];
  if (made) {
    const kinds = new Map();
    for (const { kind } of made.elements) kinds.set(kind, (kinds.get(kind) || 0) + 1);
    const counts = [...kinds].map(([kind, n]) => Words.some(n, Words.kind(kind), kind === "k" ? "coupled inductors" : undefined));
    return [
      h("p", {}, made.isLibrary ? "It has cells that no circuit uses yet." : [`${list(counts)}${made.count > made.elements.length ? ", and more" : ""}`, made.others.length > 0 && `what ${list(made.others)} has`].filter(Boolean).join(", beside ").replace(/^what/, "What") + "."),
      !made.isLibrary && some(made.elements, (one) => leadsTo(h("button.row", {}, sign("new"), h("b", {}, one.name), h("small", {}, Words.tag(one.kind)), h("span.diffs", {}, h("span.diff", {}, [one.of, one.about].filter(Boolean).join(" ")))), { at: "", what: { part: one.name } }), "elements"),
      (made.analyses || []).map(({ text }) => { const [what, how] = Words.analysis(text); return h("div.row", {}, icon("play"), h("b", {}, what), h("span.diffs", {}, how)); }), (made.measures || []).length > 0 && h("div.row", {}, icon("point"), h("b", {}, "Measured"), h("span.diffs", {}, made.measures.slice(0, 12).map(({ text }) => h("span.diff", {}, Words.measure(text)[0])))),
      checksOf(worse),
    ];
  }
  if (!changes) return [];
  const { cells, params, lines, new: added, gone } = changes, line = (was, now, ...words) => h("div.row", {}, sign(was && now ? "changed" : now ? "new" : "gone"), h("span.diffs", {}, words));
  const isSame = !cells.length && !added.length && !gone.length && !params.length && !lines.length;
  return [
    isSame && h("p", {}, "Only the text changes. The circuit stays the same."), cells.map(cellOf),
    added.length > 0 && h("div.row", {}, sign("new"), h("b", {}, added.length > 1 ? "New cells" : "New cell"), h("span.diffs", {}, added.slice(0, 20).map((one) => leadsTo(h("button.name", {}, one.cell), { at: one.path || "" })))),
    gone.length > 0 && h("div.row", {}, sign("gone"), h("b", {}, gone.length > 1 ? "Cells that go" : "A cell that goes"), h("span.diffs", {}, list(gone.slice(0, 20).map((one) => one.cell)))),
    params.map(([name, was, now]) => line(was, now, fromTo(name, was, now))), lines.map(([was, now]) => line(was, now, was && h("span.diff", {}, h("s", {}, was)), now && h("span.diff", {}, h("b", {}, now)))),
    checksOf(better, true), checksOf(worse),
  ];
}
const linesOf = (change) => h("pre.lines", {}, Told.linesOf(change).slice(0, 400).map(([is, text, number]) => h("div", { data: { is: { "+": "new", "-": "gone", "…": "far" }[is] || "" } }, h("i", {}, number || ""), is === "…" ? "…" : `${is} ${text}`)));

// `m`: the event that has it. `isAsked`: the person decides about it
function change(m, helper, isAsked) {
  const id = m.call_id, files = Object.entries(m.changes || {}), isNew = files.length > 0 && files.every(([, { type }]) => type === "add"), names = list(files.map(([file]) => nameOf(file)));
  const head = h("header"), facts = h("div.facts"), foot = h("footer"), node = h("article.card.change", {}, head, h("p.reason", { hidden: !m.reason }, inlineText(m.reason || "")), facts);
  const lines = files.map(([file, one]) => (one.type === "delete" ? h("p", {}, `${nameOf(file)} is removed.`) : fold(isNew ? `The text of ${nameOf(file)}` : `The lines in ${nameOf(file)}`, () => [linesOf(one), h("button.link", { onclick: () => tell("lines", { of: id }) }, "Show them in the text column")])));
  node.append(...lines, foot);
  const STATES = {
    asks: ["spark", isNew ? "Proposed: a new netlist" : "Proposed change"], applying: ["wheel", isNew ? "Writing it …" : "Applying the change …"], applied: ["ok", isNew ? "New netlist" : "Changed"],
    failed: ["error", "This could not be written"], refused: ["close", isNew ? "Not written" : "Not changed"], undone: ["back", "Taken back"],
  };
  const keys = {
    asks: () => [
      key(isNew ? "Save it" : "Apply", () => answer(id, { decision: "approved" }), { is: "first", title: isNew ? "The file is written" : "The netlist is changed" }), key(isNew ? "Don't save" : "Don't apply", () => answer(id, { decision: "abort" }), { title: "Nothing changes, and you can say what it should do instead" }),
      h("button.link", { onclick: () => answer(id, { decision: "approved_for_session" }), title: "In this conversation the agent changes these files without a question. You can take each change back" }, isNew ? "Save it, and don't ask again" : "Apply, and don't ask again"),
    ],
    applied: () => !isNew && files.every(([, one]) => one.type === "update") && [h("button.link.undo", { onclick: () => undo(), title: "The netlist is as it was before this change" }, icon("back"), "Undo")],
    undone: () => [h("button.link.undo", { onclick: () => undo(true) }, icon("forward"), "Apply it again")],
  };
  const undo = (isAgain) => !document.body.classList.contains("is-busy") && tell("undo", { of: id, isAgain });
  const card = {
    id, node, is: undefined,
    show(is, why) {
      if (is === card.is) return;
      card.is = is;
      const [sign, words] = STATES[is], given = keys[is] && keys[is]();
      grow(node, () => {
        node.dataset.is = is;
        head.replaceChildren(icon(sign, sign === "wheel" ? "wheel" : ""), h("b", {}, words), h("span.file", { title: files.map(([file]) => file).join("\n") }, names), helper ? h("small", {}, "by a helper") : "");
        foot.replaceChildren(...(why ? [h("p.why", {}, why)] : []), ...(given || []));
      });
    },
    // (they come a moment later than the card)
    take(more) {
      const made = factsOf(more).flat(Infinity).filter(Boolean);
      if (more.why && lines.length === 1 && lines[0].open) lines[0].open(true); // (what it is in the circuit is not known: so the text has to do)
      if (made.length) grow(node, () => { facts.replaceChildren(...made); facts.classList.add("comes"); });
    },
    // `is`: what the person has said; "": the question is over without that
    answered: (is) => card.show(/^approved/.test(is) ? "applying" : "refused"),
  };
  all.set(id, card);
  card.show(isAsked ? "asks" : "applying");
  return card;
}

// ------------------------------------------------------------------- other questions

const said = (icon, words) => ({ icon, words });
function question(of, m, helper, { name, title, body, keys, after }) {
  const foot = h("footer", {}, keys), node = h(`article.card.ask${m.type === "selection_request" ? ".choice" : ""}`, {}, h("header", {}, icon(name), h("b", {}, title), helper && h("small", {}, "asked by a helper")), body, foot);
  const card = {
    node, is: "asks", isChoice: m.type === "selection_request",
    answered(is) {
      card.is = "answered";
      const { icon: sign, words } = after(is);
      grow(node, () => { node.dataset.is = "answered"; foot.replaceChildren(h("p.why", {}, icon(sign), words)); });
    },
  };
  all.set(of, card);
  return card;
}
const ofAnswer = (yes, no) => (is) => (/^(approved|accept)/.test(is) ? said("ok", yes) : said("close", is ? no : "Not answered"));
function command(of, m, helper) {
  const text = (m.command || []).length > 2 && /^-\w*c$/.test(m.command[1]) ? m.command[2] : (m.command || []).join(" "), first = (m.proposed_prefix || []).join(" ");
  return question(of, m, helper, {
    name: "play", title: "The agent wants to run a program", body: [m.reason && h("p", {}, inlineText(m.reason)), h("pre", {}, text)], after: ofAnswer("You have allowed it", "It was not run"),
    keys: [key("Run it", () => answer(of, { decision: "approved" }), { is: "first" }), key("Don't run it", () => answer(of, { decision: "abort" })), first && h("button.link", { onclick: () => answer(of, { decision: "approved_for_prefix", prefix: m.proposed_prefix }), title: `The agent does not ask again before a command that begins with ${first}` }, `Always run “${first} …”`)],
  });
}
const valueOf = (value) => (typeof value === "string" ? value : JSON.stringify(value));
function permission(of, m, helper) {
  const { properties, required = [] } = m.requested_schema || {}, persist = m.persist || [], fields = Object.entries(properties || {}).map(([name, one]) => {
    const words = one.title || name, value = one.default, many = one.enum || (one.oneOf || []).map((x) => x.const);
    const field = one.type === "boolean" ? h("input", { type: "checkbox", checked: value === true }) : many.length ? h("select", {}, many.map((x, k) => h("option", { value: x, selected: x === value }, (one.enumNames || [])[k] || ((one.oneOf || [])[k] || {}).title || x))) : h("input", { type: /^(number|integer)$/.test(one.type) ? "number" : "text", step: "any", value: value ?? "" });
    return { name, isWanted: required.includes(name), node: h("label", {}, h("span", {}, words, one.description && h("small", {}, one.description)), field), get: () => (one.type === "boolean" ? field.checked : /^(number|integer)$/.test(one.type) ? (field.value === "" ? undefined : +field.value) : field.value || undefined) };
  });
  function take() {
    const content = Object.fromEntries(fields.map(({ name, get }) => [name, get()]).filter(([, value]) => value !== undefined)), missing = fields.find(({ name, isWanted }) => isWanted && content[name] === undefined);
    if (missing) return missing.node.lastChild.focus();
    answer(of, { action: "accept", content });
  }
  const params = (m.tool_params || []).filter(({ value }) => value !== undefined && value !== "");
  return question(of, m, helper, {
    name: fields.length ? "text" : "spark", title: fields.length ? "The agent asks" : "The agent asks for your permission", after: ofAnswer(fields.length ? "Answered" : "You have allowed it", fields.length ? "Not answered" : "Not allowed"),
    body: [h("p", {}, inlineText(m.message || "")), params.length > 0 && h("dl", {}, params.map((one) => [h("dt", {}, one.display_name || one.name), h("dd", {}, valueOf(one.value))])), fields.length > 0 && h("form", { onsubmit: (e) => { e.preventDefault(); take(); } }, fields.map(({ node }) => node), h("input", { type: "submit", hidden: true }))],
    keys: fields.length ? [key("Answer", take, { is: "first" }), key("Don't answer", () => answer(of, { action: "decline" }))]
      : [key("Allow", () => answer(of, { action: "accept" }), { is: "first" }), key("Don't allow", () => answer(of, { action: "decline" })), persist.includes("session") && h("button.link", { onclick: () => answer(of, { action: "accept", persist: "session" }) }, "Allow it in this conversation"), persist.includes("always") && h("button.link", { onclick: () => answer(of, { action: "accept", persist: "always" }) }, "Always allow it")],
  });
}
function choice(of, m, helper) {
  const items = m.items || [], own = m.allow_freeform && h("input", { type: "text", placeholder: "Or something else …", "aria-label": "Your own answer" });
  return question(of, m, helper, {
    name: "more", title: m.title || "Choose", after: (is) => (items[is] ? said("ok", items[is].name) : is && own && own.value ? said("ok", own.value) : said("close", "Nothing was chosen")),
    body: [m.subtitle && h("p", {}, m.subtitle), h("div.choices", {}, items.map((one, k) => h("button", { "aria-current": one.current && "true", onclick: () => answer(of, { index: k }) }, h("b", {}, one.name), one.description && h("small", {}, one.description), one.current && icon("ok")))), own && h("form", { onsubmit: (e) => { e.preventDefault(); if (own.value.trim()) answer(of, { index: -1, text: own.value.trim() }); } }, own)],
    keys: [key("Cancel", () => answer(of, { index: -1 }))],
  });
}
const KINDS = { exec_approval_request: command, elicitation_request: permission, selection_request: choice };

return {
  grow, fold, change, get: (of) => all.get(of), clear: () => all.clear(),
  ask: (of, m, helper) => (KINDS[m.type] ? KINDS[m.type](of, m, helper) : change(m, helper, true)),
  isOpen: (isAboutWork) => [...all.values()].some(({ is, isChoice }) => is === "asks" && !(isAboutWork && isChoice)), // a question waits
};
})();
Object.assign(ICONS, { wheel: "M8 2a6 6 0 1 1-6 6" });
