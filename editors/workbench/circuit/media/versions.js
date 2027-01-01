// The history of the netlist, for the panel: each state that it has had here is a version (../history.js), with who made it, when and why, and what was
// different in the circuit then. All that the agent has done for one question of the person is one entry, which unfolds into its versions.
//
// `parts` are the small parts of the panel. The page gives the functions of `tell`: history(step, more), what the plugin is asked for; menu(items, node),
// below this node; copy(text, words); and render().
const Versions = (() => {
const LINES = 5; // of what was different, in an entry

// `versions`: as the plugin tells them, the newest first, and `before`: the id of the one that is older than all of them. The answer is `[{ id: of the newest one
// in it, was: of the version before all of them, versions, words: what is different, if it is known }]`
function entriesOf(versions, before) {
  const all = [];
  for (const one of versions) {
    const last = all[all.length - 1], turn = one.by === "agent" ? one.turn : undefined;
    if (turn && last && last.turn === turn) last.versions.push(one);
    else all.push({ turn, versions: [one] });
  }
  return all.map(({ versions: own }, k) => {
    const each = own.flatMap(({ words = [] }) => words), isMany = own.length > 1;
    return { id: own[0].id, was: all[k + 1] ? all[k + 1].versions[0].id : before, versions: own, words: isMany && own[0].together ? own[0].together : each.length ? [...new Set(each)] : undefined };
  });
}
// An entry in words: `{ title, why, about }`. `isPart`: it is one of several for a question, which stands above them
function wordsOf({ versions }, now, isPart) {
  const [{ time, by, title, text, asked }] = versions, isMany = versions.length > 1, question = !isPart && asked && `“${asked}”`, isPlain = Changed.IS_PLAIN.test(title);
  return { title: question || title, why: [question && !isMany && !isPlain && title, !isMany && text].filter(Boolean).join("\n"), about: [Words.clock(time), !(isPlain && !question) && Changed.WHO[by], isMany && Words.some(versions.length, "change")].filter(Boolean).join(" · ") };
}

function Tab({ link, card, list }, tell) {
  const open = new Set(); // the entries that are unfolded, by the `id` of the oldest version in them: the agent can add others to it

  // What was different, a line for each place: "ldo: M1 W 50 → 60 µm"
  function linesOf(words) {
    if (!words) return undefined;
    const line = (text) => { const [, where, what] = /^([^:→]{1,60}): (.*)$/s.exec(text) || []; return h("span.diff", {}, where !== undefined ? [h("span.in-cell", {}, `${where}: `), what] : text); };
    return h("span.diffs", {}, words.slice(0, words.length > LINES ? LINES - 1 : LINES).map(line), words.length > LINES && h("span.diff", {}, h("small", {}, `and ${Words.whole(words.length - LINES + 1)} more`)));
  }
  // `isNow`: the netlist is like that now. `isShown`: it is in front
  function entry(one, { isNow, isShown, isPart }) {
    const { id, was, versions } = one, [{ name, by, isBroken }] = versions, isMany = versions.length > 1, { title, why, about } = wordsOf(one, Date.now(), isPart), go = (step, more) => () => tell.history(step, { id, ...more });
    const whole = isMany && was ? { was } : {}, show = go("show", whole), named = [name ? "Change its name …" : "Give it a name …", go("name")];
    const acts = [!isNow && !isBroken && ["Compare with now", go("compare")], !isNow && ["Go back to it", go("back")], named, ["Show the text", go("text", whole)]].filter(Boolean);
    const row = h(`button.change${isShown ? ".is-shown" : ""}`, { onclick: show, title: isBroken ? "Nobody can read this version: show its text" : "Show it in the drawing, with what was different then", data: { id, by }, "aria-current": isShown ? "true" : undefined },
      h("span.maker", {}, icon(Changed.PICTURES[by] || "history")), h("span.what", {}, h("b", {}, title)), h("span.diffs", {}, h("small", {}, about, isNow && h("span.now", {}, "now"), name && h("span.named", {}, name)), why && h("span.why", {}, why)), linesOf(one.words));
    const more = h("button.plain.more-acts", { title: "What one can do with it", "aria-label": "What one can do with it", onclick: (e) => tell.menu(acts, e.currentTarget) }, icon("more"));
    return h(`div.version${isPart ? ".is-part" : ""}`, {}, row, more, (isShown || (isNow && !isPart)) && h("p.foot", {}, acts.flatMap(([words, act], k) => [k ? " · " : "", link([words], act)])));
  }
  // (the agent can have made hundreds of them for one question: so they are there only when somebody looks at them)
  function foldOf(one, about) {
    const { versions } = one, { id } = versions[versions.length - 1], rows = () => h("div", {}, list(`steps ${id}`, versions, (version) => entry({ id: version.id, versions: [version], words: version.words }, { ...about(version), isPart: true }), 40));
    let hasRows = open.has(id);
    const body = h("details", { open: hasRows }, h("summary", {}, `${Words.some(versions.length, "change")}, one by one`), hasRows && rows());
    body.ontoggle = () => {
      if (!body.open) return void open.delete(id);
      open.add(id);
      if (!hasRows) body.append(rows());
      hasRows = true;
    };
    return body;
  }

  // `history`: what the plugin tells. `shown`: the id of the version that is in front, or that the netlist is compared with
  function content({ versions = [], before, isMore, isOff, fault, place, shortPlace } = {}, shown) {
    if (isOff) return [h("p", {}, "The history of netlists is switched off."), h("p.hint", {}, "The setting “circuit.history” keeps it: each change is a version then, whoever makes it.")];
    const entries = entriesOf(versions, before), days = new Map(), now = Date.now(), about = ({ id }) => ({ isNow: versions.length > 0 && id === versions[0].id, isShown: id === shown });
    for (const one of entries) { const day = Words.day(one.versions[0].time, now); days.set(day, [...(days.get(day) || []), one]); }
    return [fault && card({ level: "error", title: "The history is not kept", more: fault }), !versions.length && !fault && h("p.hint", {}, "There is no version of this netlist yet."),
      ...[...days].map(([day, all]) => h("section.day", {}, h("h3", {}, Words.start(day)), all.map((one) => [entry(one, { ...about(one), isShown: one.versions.length < 2 && one.id === shown }), one.versions.length > 1 && foldOf(one, about)]))),
      isMore && h("button.more", { onclick: () => tell.history("more") }, "Show older versions"),
      h("p.hint", {}, "Each change is kept by itself, whoever makes it: the agent, you, Virtuoso, or another program. A click shows how the circuit was then. Nothing is lost when you go back: that is a version, too."),
      place && h("div.basis", {}, h("p.hint", {}, "Git keeps them, in a repository of its own. ", h("code", {}, "git log"), ", ", h("code", {}, "git diff"), " and ", h("code", {}, "git clone"), " work with it:"), h("p.path", {}, h("bdi", { title: place }, shortPlace), h("button.plain", { title: "Copy the path of the repository", "aria-label": "Copy the path of the repository", onclick: () => tell.copy(place) }, icon("copy"))))];
  }
  // What has happened to one element, `{ found: [{ version, row }], unknown }` (../history.js), for its properties
  const ofElement = ({ found, unknown }) => [...found.map(stepOf), unknown > 0 ? h("p.hint", {}, `Not known for ${Words.some(unknown, "version")}: the netlist is large, or very much was different then. A click on a version in the tab “History” shows what.`) : !found.length && h("p.hint", {}, "It is as it was in the first version here.")].filter(Boolean);
  function stepOf({ version, row }) {
    const { id, time, by } = version, why = Changed.reasonOf(version), lines = row.is === "changed" ? Words.steps(row).map(([what, was, now]) => fromTo(what, was, now)) : [h("span.diff", {}, row.is === "new" ? `New: ${Words.about(row)}` : row.was ? ["was ", h("s", {}, row.was)] : "")];
    return h("button.change", { onclick: () => tell.history("show", { id }), title: "Show this version in the drawing", data: { id } }, h("span.maker", {}, icon(Changed.PICTURES[by] || "history")), h("span.what", {}, h("span.diffs", {}, lines)), h("span.diffs", {}, h("small", {}, `${Words.start(Words.moment(time))} ${Changed.WHO[by] || ""}`), why && h("small", {}, why)));
  }
  return { content, ofElement, reset: () => open.clear() };
}
return { entriesOf, wordsOf, Tab };
})();
