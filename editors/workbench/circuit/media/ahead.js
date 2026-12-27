// What was changed in the netlist and is not in the schematics in Virtuoso yet (../sync.js): one line in a corner of the drawing, and
// a tab of the panel. The designer sees there what of it can go into a schematic from here, what is there already, and what has to be
// done by hand, and asks for each step.
//
// `tell` has the functions of the page: go(path, what), and ahead(step, more) for a step: look, change, keep, back, show, base, forget.
function Ahead({ section, list, link }, tell) {
  const left = new Map(); // the elements whose changes the designer leaves out, by the id of the schematic
  const isLeft = (id, name) => (left.get(id) || new Set()).has(name);
  const namesOf = (all) => (all.length > 2 ? `${all[0].name} and ${all.length - 1} others` : all.map(({ name }) => name).join(" and ")), are = (all) => (all.length > 1 ? "are" : "is");
  const answer = (words, act, cls = "", title) => h(`button.answer${cls}`, { onclick: act, title }, words);
  const DOING = { look: "Looking at", change: "Changing", keep: "Checking and saving", back: "Taking back" };
  const doing = ({ atWork, now }) => (now ? `${DOING[atWork]} ${now}${atWork === "look" ? " in Virtuoso" : ""} …` : "Asking Virtuoso …");

  // What the designer can answer to a schematic that is changed and not saved
  const KEEP = "Check the schematic, and save it, as Check and Save does in Virtuoso", BACK = "Take back all that is not saved in it";
  const answers = (all) => [answer("Check and Save", () => tell.ahead("keep", { ids: all.map(({ id }) => id) }), "", KEEP), answer("Take It Back", () => tell.ahead("back", { ids: all.map(({ id }) => id) }), ".second", BACK)];

  // The corner of the drawing; undefined: there is nothing to say
  function line(ahead, open, hide) {
    const { count, unsaved, atWork } = ahead;
    if (atWork && atWork !== "look") return [h("span.wheel"), h("span", {}, doing(ahead))];
    if (unsaved.length) return [icon("away"), h("span", {}, h("b", {}, namesOf(unsaved)), ` ${are(unsaved)} changed in Virtuoso, not saved yet`), ...answers(unsaved)];
    if (!count) return undefined;
    return [icon("away"), h("span", { title: "It is only in the netlist: the next netlisting from Virtuoso writes the netlist anew, without it" }, `${Words.some(count, "change")} ${count > 1 ? "are" : "is"} not in Virtuoso yet`), answer("Update Virtuoso …", open, "", "See what goes into the schematic, before anything is changed there"),
      h("button.plain", { title: "Hide this. The menu Circuit has it, too", "aria-label": "Hide this", onclick: hide }, icon("close"))];
  }

  // ------------------------------------------------------------- the tab

  const card = ([is, title, text]) => (is === "good" ? h("p.good", {}, icon("ok"), h("span", {}, title, text && `. ${text}`)) : h(`div.card.${is}`, {}, icon(is), h("div", {}, h("b", {}, title), text && h("p", {}, text))));

  // An item of a change in words: [what it is, was, now], and what the schematic has in its place
  function wordsOf(row, { what, name, was, now, here, words }) {
    if (what === "new" || what === "gone" || what === "device") return undefined;
    const say = (to) => Words.changes({ kind: row.kind, element: row.element, ...(what === "value" ? { values: [[name, was, to]] } : what === "pin" ? { pins: [[name, was, to]] } : what === "model" ? { of: [was, to] } : { was }) })[0] || ["Name", was, to];
    return [...(words || say(now)), here && (words ? here : say(here)[2])];
  }
  function itemOf(row, item, isPart) {
    const { state, why, here, note } = item, words = wordsOf(row, item);
    return [words ? fromTo(...words.slice(0, 3)) : h("span.diff", {}, row.is === "changed" ? "" : Words.about(row)), state === "other" && h("span.diff.warning", {}, words ? `The schematic has ${words[3]}` : `The schematic has it with ${here}`),
      state === "hand" && h("span.diff.byhand", {}, `By hand: ${why}`), state === "is" && isPart && h("span.diff.byhand", {}, "The schematic has it"), note && h("span.diff.byhand", {}, note)];
  }
  function element(sheet, row) {
    const { element: name, is, kind, items, state, isDone } = row, isOpen = state === "do" && !sheet.no;
    const choose = (e) => {
      const all = left.get(sheet.id) || new Set();
      if (e.target.checked) all.delete(name);
      else all.add(name);
      left.set(sheet.id, all);
      tell.render();
    };
    const mark = isOpen ? h("input", { type: "checkbox", checked: !isLeft(sheet.id, name), "aria-label": `Change ${name} in the schematic`, title: "It goes into the schematic", onchange: choose }) : state === "is" ? icon("ok") : state === "other" ? icon("warning", "warning") : state === "hand" ? icon("note") : signOf(is);
    const diffs = items.length ? items.map((one) => itemOf(row, one, items.length > 1)) : [...(is === "changed" || is === "renamed" ? Words.changes(row).map((one) => fromTo(...one)) : [h("span.diff", {}, Words.about(row))]), sheet.why === undefined && !row.isKnown && state === "hand" && h("span.diff.byhand", {}, "By hand")];
    const says = { is: isDone ? "The schematic has it" : sheet.isUnsaved ? "The schematic has it now, not saved" : "The schematic has it already", other: "Somebody has changed this in the schematic, so it is left as it is" }[state];
    return h(`div.change${isOpen && isLeft(sheet.id, name) ? ".is-left" : ""}`, { data: { is, part: name, state: isDone ? "done" : state || "" } }, h("span.mark", { title: says }, mark),
      h("span.what", {}, h("button.link", { onclick: () => tell.go(is === "gone" ? sheet.path : sheet.path, is === "gone" ? undefined : { part: name }), title: is === "gone" ? "Show the cell" : "Show it in the drawing" }, name), h("span.kind", {}, `${Words.tag(kind)}${is === "new" ? " · new" : is === "gone" ? " · goes away" : ""}`)), h("span.diffs", {}, diffs));
  }

  // Pins that are on other nets there, although nobody has changed the netlist at these
  function others({ check, isLooked }) {
    if (!isLooked || !check || !(check.wrong.length + check.missing.length)) return undefined;
    const rows = [...check.wrong.map(({ name, pin, net, here }) => `${name} ${Words.pin("", pin)}: ${net} in the netlist, ${here || "nothing"} in the schematic`), ...check.missing.map((name) => `${name} is not in the schematic`)];
    return h("div.card.warning", {}, icon("warning"), h("div", {}, h("b", {}, "The schematic was changed since the netlist was written"), h("p", {}, "Here, too, they are not the same:"), rows.slice(0, 5).map((text) => h("p", {}, text)), rows.length > 5 && h("p", {}, `… and ${rows.length - 5} more`)));
  }

  function schematic(sheet, isMany) {
    const { id, name, lib, path, rows, why, no, said, check, isUnsaved, isLooked } = sheet, own = ownRows(sheet), n = rows.filter(({ isDone, state }) => !isDone && state !== "is").length + (own.length ? 1 : 0), isSame = isLooked && check && check.isAll && (isUnsaved || rows.every(({ isDone }) => isDone));
    return h("details.group", { open: true, data: { id } }, h("summary", {}, icon("cell"), h("span.name", {}, name, lib && h("small", {}, ` ${lib}`)), h("span.count", {}, n ? Words.whole(n) : "✓")),
      h("p.foot", {}, link(["Open it here"], () => tell.go(path)), lib && [" · ", link(["Show it in Virtuoso"], () => tell.ahead("show", { path }))], isMany && isUnsaved && [" · ", link(["Save only this one"], () => tell.ahead("keep", { ids: [id] }), KEEP), " · ", link(["Take only this one back"], () => tell.ahead("back", { ids: [id] }), BACK)]),
      why && card(["warning", ...why]), no && !isUnsaved && card(["warning", ...no]), said && card(said),
      own.length > 0 && h("div.change", {}, h("span.mark", {}, icon("note")), h("span.what", {}, "The cell itself"), h("span.diffs", {}, own, h("span.diff.byhand", {}, "By hand: in the schematic, and in its symbol"))),
      list(`ahead ${id}`, rows, (row) => element(sheet, row), 100), isSame && h("p.good", {}, icon("ok"), `All ${Words.some(check.devices, "device")} are connected as in the netlist.`), others(sheet));
  }

  // What can be done next
  function status(ahead) {
    const { sheets, unsaved, atWork, isSlow, fault, isUnknown, count } = ahead, again = (words) => h("p", {}, h("button.big.second", { onclick: () => tell.ahead("look") }, words));
    if (atWork) return h("div.step", { role: "status" }, h("p.good", {}, h("span.wheel"), doing(ahead)), isSlow && h("p.hint", {}, "Virtuoso has not answered yet. If a dialog is open in it, answer that first."));
    const chosen = sheets.map((sheet) => [sheet, sheet.no ? 0 : sheet.rows.filter(({ element: name, state }) => state === "do" && !isLeft(sheet.id, name)).length]).filter(([, n]) => n), n = chosen.reduce((sum, [, k]) => sum + k, 0), open = sheets.filter(({ isLooked }) => !isLooked);
    const change = n > 0 && h("div.step", {}, h("p", {}, h("button.big", { id: "ahead-change", onclick: () => tell.ahead("change", { skip: Object.fromEntries([...left].map(([id, all]) => [id, [...all]])) }) }, chosen.length > 1 ? `Change ${chosen.length} Schematics` : "Change the Schematic")),
      h("p.hint", {}, `${Words.some(n, "change")} ${n > 1 ? "go" : "goes"} into ${chosen.map(([{ name }]) => name).join(", ")}. You see it in Virtuoso at once, and nothing is saved before you say so.`));
    if (fault) return h("div.step", {}, card(["error", ...fault]), again("Look Again"));
    if (unsaved.length) return h("div.step", {}, h("p", {}, h("b", {}, namesOf(unsaved)), ` ${are(unsaved)} changed in Virtuoso, and not saved yet. Look at it there.`), h("p.answers", {}, answers(unsaved)), change);
    if (change) return change;
    if (isUnknown) return h("p", {}, "This netlist does not say when Virtuoso wrote it, so nobody knows what was changed in it since then.");
    if (open.length) return h("div.step", {}, h("p", {}, "These changes are in the netlist only. The next netlisting from Virtuoso writes the netlist anew, without them."), h("p", {}, h("button.big", { id: "ahead-look", onclick: () => tell.ahead("look") }, "Look in Virtuoso")), h("p.hint", {}, "First you see what can go into the schematic. Nothing is changed there yet."));
    if (count) return h("div.step", {}, h("p", {}, sheets.some(({ rows }) => rows.some(({ state }) => state === "do")) ? "No change is chosen." : "What is left has to be done in Virtuoso by hand."), again("Look Again"));
    return h("p.good", {}, icon("ok"), sheets.length ? "The schematics have all changes of this netlist." : "The circuit is as Virtuoso wrote it.");
  }

  function content(ahead) {
    const { sheets, new: added, made, seen, isSure, isUnknown, unsaved } = ahead, commands = commandRows(ahead), when = (time) => new Date(time).toLocaleString([], { dateStyle: "medium", timeStyle: "short" });
    return [status(ahead), sheets.map((sheet) => schematic(sheet, unsaved.length > 1)),
      added.length > 0 && section("New cells", added.length, h("p.hint", {}, "By hand: first draw a schematic and a symbol for them in Virtuoso."), h("div.chips", {}, added.slice(0, 200).map((one) => link(one.cell, () => tell.go(one.path))))),
      commands.length > 0 && section("Simulation and parameters", commands.length, h("p.hint", {}, "These come from ADE, not from a schematic: set them there."), commands),
      (made !== undefined || isUnknown) && h("div.basis", {}, made && h("p.hint", {}, `Compared with the netlist as Virtuoso wrote it on ${made}.${isSure ? "" : ` It was opened here first on ${when(seen)}. What had been changed in it before that is not known.`}`),
        h("p", {}, link(["Choose the netlist as Virtuoso wrote it …"], () => tell.ahead("base"), "A copy that nobody has changed"), sheets.length > 0 && [" · ", link(["Forget these changes …"], () => tell.ahead("forget"), "The netlist is right as it is now, and the schematic too")])),
      sheets.length > 0 && h("p.hint", {}, "Only the circuit goes into the schematic. Where things are in this drawing is not brought over.")];
  }
  return { line, content, reset: () => left.clear() };
}
