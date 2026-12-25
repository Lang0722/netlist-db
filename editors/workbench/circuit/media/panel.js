// The panel on the right: what the selected thing is, and what looks like a mistake in the netlist.
//
// `at` is what is open: { deck, level, drawing, selection, group, net, checks }. The page gives the functions of `tell`:
// go(path, what), pick(what), copy(text, words), text(line, file), uses(definition), follow(what), close().
function Panel(tell) {
  const side = $("side");
  let tab = "properties", isHere = false, at = {}, current; // `isHere`: only the checks of the open level; `current`: the check that was picked
  const shown = new Map(); // the lists of which more was asked for, by their key
  let checksAt = 0; // how far the checks were moved

  // ----------------------------------------------------------- small parts

  const link = (text, onclick, title) => h("button.link", { onclick, title }, text);
  const copier = (text, title = "Copy") => h("button.plain", { title, "aria-label": title, onclick: () => tell.copy(text) }, icon("copy"));
  const head = (picture, name, words, path) => h("div.head", {}, h("span.picture", {}, picture),
    h("div", {}, h("h2", { title: name }, name), h("p", {}, words), path && h("p.path", {}, h("bdi", { title: path }, path), copier(path, "Copy the path"))));
  const facts = (rows) => h("dl", {}, rows.filter(Boolean).map(([words, value, title]) => [h("dt", { title }, words), h("dd", {}, value)]));
  const section = (title, count, ...children) => h("section", {}, h("h3", {}, title, count !== undefined && h("span.count", {}, Words.whole(count))), children);
  const fold = (title, ...children) => h("details", {}, h("summary", {}, title), children);

  // The first rows of a list; the others at a click
  function list(key, rows, make, most = 60) {
    const n = shown.get(key) || most;
    return [h("div.rows", {}, rows.slice(0, n).map(make)), rows.length > n && h("button.more", { onclick: () => { shown.set(key, n * 5); render(); } }, `Show more of ${Words.whole(rows.length)}`)];
  }
  const row = (props, ...cells) => h("button.row", props, cells);

  // ----------------------------------------------------------- properties

  const WAYS = { in: ["forward", "input"], out: ["back", "output"], inout: ["net", "input and output"], supply: ["supply", "supply"] };
  const netRow = (words, net, way, title, shown = net) => row({ onclick: () => tell.pick({ net }), title: title || `Show the net ${net}`, data: { net } },
    h("span.what", {}, words), way !== undefined && h("span.way", { title: (WAYS[way] || [])[1] }, WAYS[way] ? icon(WAYS[way][0]) : ""), h("span.net", {}, shown));

  function valuesOf(kind, element) {
    const { main, more } = Words.values(kind, element);
    return [main.length > 0 && facts(main.map(([words, text, name]) => [words, text, name])), more.length > 0 && fold(`More values (${more.length})`, facts(more.map(([words, text, name]) => [words, text, name])))];
  }

  const textLink = (line, file) => h("p.foot", {}, link([icon("text"), `Show in the netlist, line ${Words.whole(line)}`], () => tell.text(line, file)));
  const checksOf = (test) => (at.checks ? at.checks.rows.filter((c) => c.definition === at.level.definition && test(c)) : []);
  const card = (c) => h(`div.card.${c.level}`, {}, icon(c.level), h("div", {}, h("b", {}, c.title), h("p", {}, c.more)));

  function element(name) {
    const e = at.level.elements.find((one) => one.name === name);
    if (!e) return level();
    const kind = Schematic.kindOf(e), path = at.level.path ? `${at.level.path}.${name}` : name, isTop = path === e.cell, mine = checksOf((c) => c.element === name);
    const mates = at.group.filter((one) => one !== name), whatOf = (n) => () => tell.pick({ part: n });
    const together = mates.length > 0 && section("Drawn together with", mates.length, h("p.hint", {}, "They are alike and have the same connections."), h("div.chips", {}, mates.slice(0, 60).map((n) => link(n, whatOf(n))), mates.length > 60 && `… and ${mates.length - 60} more`));
    if (kind !== "block") {
      return [head(Symbols.sample(kind), name, [Words.start(Words.kind(kind)), e.model || e.cell ? ` · ${e.model || e.cell}` : ""], path), mine.map(card), valuesOf(kind, e),
        section("Connections", undefined, h("div.rows", {}, e.pins.map(([pin, net]) => netRow(Words.pin(kind, pin), net)))), together, textLink(e.line, e.file)];
    }
    return [head(Symbols.sample("block"), name, [isTop ? "Top cell" : "Block", isTop ? "" : ` · cell ${e.cell || e.model || "?"}`], path),
      e.cell && h("p", {}, h("button.big", { onclick: () => tell.go(path) }, icon("into"), "Go in", h("kbd", {}, "E"))),
      mine.map(card), e.cell && facts([["Transistors inside", Words.whole(e.mosfets)]]),
      Object.keys({ ...e.given, ...e.passed, ...(e.cell ? {} : e.params) }).length > 0 && section("Values given to it", undefined, valuesOf(kind, e)),
      (e.pins || []).length > 0 && section("Pins", e.pins.length, list(`pins ${path}`, e.pins, ([pin, net, way]) => netRow(pin, net, way || ""))), together, e.line && textLink(e.line, e.file)];
  }

  // The open level: the cell, its pins, and what is in it
  function level() {
    const { level: open } = at, isTop = open.path === open.top, name = open.path ? open.path.split(".").pop() : at.deck;
    const values = { ...open.defaults, ...open.passed }, isUsed = open.path && !isTop;
    const kinds = open.elements.map((e) => [Schematic.kindOf(e), e]), blocks = kinds.filter(([kind]) => kind === "block"), devices = kinds.filter(([kind]) => kind !== "block");
    const words = (kind, e) => (kind === "block" ? e.cell || `${e.model || "its cell"} is missing` : Words.values(kind, e).main.slice(0, 2).map(([, text]) => text).join(" / ") || Words.kind(kind));
    const rows = (key, all) => list(`${key} ${open.path}`, all, ([kind, e]) => row({ onclick: () => tell.pick({ part: e.name }), ondblclick: () => e.cell && kind === "block" && tell.go(open.path ? `${open.path}.${e.name}` : e.name), title: Words.start(Words.kind(kind)), data: { part: e.name } },
      h("span.what", {}, e.name), h("span.kind", {}, kind === "block" ? "" : kind.toUpperCase().slice(0, 4)), h("span.net", {}, words(kind, e))));
    const copies = open.copies;
    return [head(Symbols.sample("block"), isTop ? open.cell : name, open.path ? [isTop ? "Top cell" : `Cell ${open.cell}`] : "Top level", open.path && !isTop && open.path),
      facts([["Transistors", Words.whole(open.mosfets)], isUsed && [`Used in the ${open.top ? "file" : "chip"}`, copies === 1 ? "once" : `${Words.whole(copies)} times`]]),
      isUsed && fold("Where it is used", uses(open)),
      Object.keys(values).length > 0 && section("Values", undefined, facts(Object.entries(values).map(([key, value]) => [key, [String(value), open.passed && key in open.passed ? "" : h("small", {}, " default")]]))),
      open.ports.length > 0 && section(isTop ? "Pins" : "Pins, and their nets one level up", open.ports.length, list(`ports ${open.path}`, open.ports, ([pin, above, way]) => netRow(pin, pin, way, above ? `${pin} is the net ${above}` : `Show the net ${pin}`, above ? above.split(".").pop() : (WAYS[way] || [])[1] || "pin"))),
      open.count > open.elements.length ? h("p.hint", {}, `${Words.whole(open.count)} elements: too many to list. Find one by its name.`) : [
        blocks.length > 0 && section("Blocks", blocks.length, rows("blocks", blocks)),
        devices.length > 0 && section("Devices", devices.length, rows("devices", devices)),
        open.elements.length > 0 && h("p.foot", {}, link([icon("copy"), "Copy as a table"], () => tell.copy(table(kinds), "The table is copied: paste it into a spreadsheet")))],
      open.line && textLink(open.line, open.file)];
  }

  // For a spreadsheet: columns between tabs
  function table(kinds) {
    const names = [...new Set(kinds.flatMap(([, e]) => Object.keys({ ...e.params, ...e.given, ...e.passed })))];
    const text = (value) => (value === undefined ? "" : String(value)), pins = Math.max(0, ...kinds.filter(([kind]) => kind !== "block").map(([, e]) => e.pins.length));
    const lines = [["name", "type", "model or cell", ...names, ...Array.from({ length: pins }, (_, k) => `net ${k + 1}`)]];
    for (const [kind, e] of kinds) lines.push([e.name, kind, e.model || e.cell || "", ...names.map((name) => text({ ...e.params, ...e.given, ...e.passed }[name])), ...(kind === "block" ? [] : e.pins.map((p) => p[1]))]);
    return lines.map((cells) => cells.join("\t")).join("\n");
  }

  function uses(open) {
    const place = h("div.rows", {}, "…");
    tell.uses(open.definition).then((answer) => place.replaceChildren(...(answer.rows || []).map((use) => row({ onclick: () => tell.go(use.path, { part: use.name }), title: use.path || "top level" },
      h("span.what", {}, use.name), h("span.net", {}, use.cell ? `in ${use.cell}` : "at the top level", use.copies > 1 && h("small", {}, ` ×${Words.short(use.copies)}`)))),
      ...(answer.total > (answer.rows || []).length ? [h("p.hint", {}, `… of ${Words.whole(answer.total)}`)] : [])));
    return place;
  }

  // ------------------------------------------------------------------ a net

  const ENDS = [["drives", "Drains, sources, supplies"], ["gates", "Gates"], ["passives", "Resistors, capacitors, diodes"], ["bulks", "Bulks"], ["unknowns", "Blocks without a cell"]];
  function net(name) {
    const bits = (at.drawing && at.drawing.buses.get(name)) || [], full = tell.nameOf(name);
    if (bits.length) return [head(icon("net"), name, `Bus of ${bits.length} nets`), section("Its nets", bits.length, list(`bits ${name}`, bits, (bit) => netRow(bit, bit)))];
    const answer = at.net && at.net.asked === name ? at.net : undefined, mine = checksOf((c) => c.net === name);
    const top = [head(icon("net"), name, "Net", full), mine.map(card)];
    if (!answer) return top;
    if (answer.error) return [...top, h("p.hint", {}, answer.error)];
    const { counts, kind, home } = answer, sum = ENDS.reduce((all, [key]) => all + counts[key], 0), isAbove = kind === "net" && home !== at.level.path || (kind === "pin" && home !== at.level.path);
    const about = kind === "ground" ? "The ground, node 0 of the simulator: it is the same in all levels." : kind === "global" ? "A global net: it has this name in all levels."
      : isAbove && home.length < at.level.path.length ? ["It comes from above: ", link(answer.name, () => tell.go(home, { net: answer.name }), "Go there"), ` in ${home ? home.split(".").pop() : "the top level"}.`] : "";
    return [...top, about && h("p.about", {}, about), facts([["Connections", `${Words.whole(sum)}, in all levels`]]),
      ENDS.filter(([key]) => counts[key] > 0).map(([key, title]) => section(title, counts[key], byPlace(key, answer.ends[key]), counts[key] > answer.ends[key].length && h("p.hint", {}, `The first ${answer.ends[key].length} are listed.`)))];
  }

  // The pins on a net, under the block that has them
  function byPlace(key, ends) {
    const places = new Map();
    for (const end of ends) places.set(end.path, [...(places.get(end.path) || []), end]);
    const isBelow = (path) => !at.level.path || path.startsWith(at.level.path + "."), inside = (path) => (at.level.path && isBelow(path) ? path.slice(at.level.path.length + 1) : path);
    const order = [...places].sort(([a], [b]) => (b === at.level.path) - (a === at.level.path));
    return order.map(([path, all]) => h("div.place", {}, h("p.where", { title: path || "top level" }, path === at.level.path ? "in this level" : isBelow(path) ? `inside ${inside(path)}` : `in ${path || "the top level"}`, path !== at.level.path && all[0].cell && h("small", {}, ` ${all[0].cell}`)),
      h("div.rows", {}, all.map((end) => row({ onclick: () => tell.go(end.path, { part: end.name }), title: `Go to ${end.path ? end.path + "." : ""}${end.name}` }, h("span.what", {}, end.name), h("span.kind", {}, end.kind === "instance" ? "" : end.kind.toUpperCase().slice(0, 4)), h("span.net", {}, Words.pin(end.kind, end.pin).toLowerCase()))))));
  }

  // --------------------------------------------------------------- checks

  const TITLES = {
    no_file: "Files that are missing", no_cell: "Cells that are missing", pin_count: "Wrong number of pins", no_model: "Device models that are missing", size: "Sizes that fit no model",
    no_driver: "Nets that nothing drives", open_gate: "Open gates", open_bulk: "Open bulks", open_input: "Open inputs", wrong_bulk: "Bulks on the wrong supply", text: "Other problems",
    one_end: "Devices with an open end", unused: "Pins that are not used", models: "About this netlist",
  };
  function checks() {
    if (!at.checks) return [h("p.hint", {}, "Checking …")];
    const all = at.checks, here = all.rows.filter((c) => c.definition === at.level.definition), rows = isHere ? here : all.rows, total = all.errors + all.warnings + all.notes;
    const groups = new Map();
    for (const c of rows) groups.set(`${c.level} ${c.kind}`, [...(groups.get(`${c.level} ${c.kind}`) || []), c]);
    const choice = (words, n, is) => h("button.choice", { "aria-pressed": String(isHere === is), onclick: () => { isHere = is; render(); } }, words, h("span.count", {}, Words.whole(n)));
    return [h("div.choices", {}, choice("Whole netlist", total, false), choice("Only in this cell", here.length, true)),
      all.errors + all.warnings === 0 && h("p.good", {}, icon("ok"), "No mistakes were found."),
      [...groups].map(([key, list_]) => {
        const [level, kind] = key.split(" "), body = h("details.group", { open: level !== "note" || shown.has(`open ${key}`) || list_.includes(current), data: { kind } },
          h("summary", {}, icon(level, level), h("span", {}, TITLES[kind] || TITLES.text), h("span.count", {}, Words.whole(list_.length))), list(key, list_, checkRow, 40));
        body.ontoggle = () => (body.open ? shown.set(`open ${key}`, 40) : shown.delete(`open ${key}`));
        return body;
      }),
      !isHere && total > all.rows.length && h("p.hint", {}, `The first ${Words.whole(all.rows.length)} of ${Words.whole(total)} are listed.`),
      h("p.hint", {}, "What is checked: files, cells and models that are missing, wrong numbers of pins, open gates, inputs and bulks, nets that nothing drives, and bulks on the wrong supply. It does not replace LVS or ERC.")];
  }
  function checkRow(c) {
    const place = c.cell ? [`in ${c.cell}`, c.copies > 1 && ` ×${Words.short(c.copies)}`] : c.path === "" ? "at the top level" : c.file ? `${c.file.split("/").pop()}, line ${c.line}` : "";
    return h("button.check", { onclick: () => pickCheck(c), "aria-current": c === current ? "true" : undefined, title: c.path !== undefined ? `Show it in ${c.path || "the top level"}` : undefined }, h("b", {}, c.title), h("span", {}, c.more), h("small", {}, place));
  }
  function pickCheck(c) {
    current = c;
    if (c.path !== undefined) tell.go(c.path, c.element ? { part: c.element } : { net: c.net }, c);
    else if (c.file) tell.text(c.line, c.file);
    render();
  }

  // ------------------------------------------------------------------- all

  // (a list that was moved stays where it is when only its content is new)
  function render() {
    if (!at.level) return void side.replaceChildren();
    const body = side.querySelector(".body"), was = body && body.dataset.key === keyOf() ? body.scrollTop : 0;
    if (body && body.dataset.tab === "checks") checksAt = body.scrollTop;
    const worst = !at.checks ? "" : at.checks.errors ? "error" : at.checks.warnings ? "warning" : "";
    const tabOf = (id, words, extra) => h("button.tab", { role: "tab", "aria-selected": String(tab === id), onclick: () => show(id) }, words, extra);
    const { selection } = at, content = tab === "checks" ? checks() : selection && selection.part !== undefined ? element(selection.part) : selection ? net(selection.net) : level();
    side.replaceChildren(h("div.tabs", { role: "tablist" }, tabOf("properties", "Properties"), tabOf("checks", "Checks", at.checks && at.checks.errors + at.checks.warnings > 0 && h(`span.count.${worst}`, {}, Words.short(at.checks.errors + at.checks.warnings))),
      h("button.plain", { title: "Close the panel", "aria-label": "Close the panel", onclick: () => tell.close() }, icon("close"))), h("div.body", { data: { key: keyOf(), tab } }, content));
    side.querySelector(".body").scrollTop = tab === "checks" ? checksAt : was;
  }
  const keyOf = () => (tab === "checks" ? "checks" : JSON.stringify([at.level.path, at.selection]));
  function show(id) {
    tab = id;
    render();
  }
  return { show, tab: () => tab, update(next) { at = next; render(); }, reset() { shown.clear(); current = undefined; isHere = false; checksAt = 0; } };
}
