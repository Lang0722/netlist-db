// What was changed in the netlist and is not in the schematics in Virtuoso yet (../sync.js): one line in a corner of the drawing, and a
// tab of the panel. The designer sees there what can go into a schematic from here, what is there already, and what has to be done
// by hand, and asks for each step.
//
// `parts` are the small parts of the panel. The page gives the functions of `tell`: go(path, what), render(), and ahead(step, more) for a
// step: look, change, keep, back, show, done, base, forget.
function Ahead({ section, list, link }, tell) {
  const left = new Map(), folded = new Set(); // the elements whose changes are left out, by the schematic; the schematics that are folded
  const isLeft = (id, name) => (left.get(id) || new Set()).has(name), isOpen = (sheet, row) => row.state === "do" && !row.isDone && !sheet.no;
  const namesOf = (all, most) => Words.names(all.map(({ name }) => name), most), are = (all) => (all.length > 1 ? "are" : "is");
  const DOING = { look: "Looking at", change: "Changing", keep: "Checking and saving", back: "Taking back" };
  const doing = ({ atWork, now }) => (now ? `${DOING[atWork]} ${now} …` : "Asking Virtuoso …");

  // What the designer can answer to schematics that are changed and not saved
  const KEEP = "Check it, and save it, as Check and Save does in Virtuoso", BACK = "Take back all that is not saved in it", idsOf = (all) => ({ ids: all.map(({ id }) => id) });
  const answers = (all) => [h("button.answer", { onclick: () => tell.ahead("keep", idsOf(all)), title: KEEP }, "Check and Save"), h("button.answer.second", { onclick: () => tell.ahead("back", idsOf(all)), title: BACK }, "Take It Back")];

  // The corner of the drawing; undefined: there is nothing to say. `open` shows the tab, `hide` is for one who does not want to know it
  function line(ahead, open, hide) {
    const { count, unsaved, atWork } = ahead;
    if (atWork && (atWork !== "look" || unsaved.length)) return [h("span.wheel"), h("span", {}, doing(ahead))];
    if (unsaved.length) return [icon("away"), h("button.words", { onclick: open, title: "Show what was changed in it" }, h("b", {}, namesOf(unsaved)), ` ${are(unsaved)} changed in Virtuoso, not saved yet`), ...answers(unsaved)];
    if (!count) return undefined;
    return [icon("away"), h("span", { title: "Only the netlist has it: when Virtuoso writes the netlist again, it is gone" }, `${Words.some(count, "change")} ${count > 1 ? "are" : "is"} not in Virtuoso yet`),
      h("button.answer", { onclick: open, title: "See what goes into the schematic, before anything is changed there" }, "Update Virtuoso …"), h("button.plain", { title: "Hide this. It stays in the menu Circuit", "aria-label": "Hide this", onclick: hide }, icon("close"))];
  }

  // ------------------------------------------------------------- the tab

  const card = ([is, title, text]) => (is === "good" ? h("p.good", {}, icon("ok"), h("span", {}, title, text && `. ${text}`)) : h(`div.card.${is}`, {}, icon(is), h("div", {}, h("b", {}, title), text && h("p", {}, text))));
  const small = (...words) => h("span.diff.small", {}, words);

  // One thing that is different in an element, `item` of update.js: from what to what, and how it is in the schematic
  function itemOf(row, { state, what, name, was, now, isNow, words, why, here, note }, isOne) {
    const say = (to) => Words.changes({ kind: row.kind, element: row.element, ...(what === "value" ? { values: [[name, was, to]] } : what === "pin" ? { pins: [[name, was, to, isNow]] } : what === "model" ? { of: [was, to] } : { was }) })[0] || ["Name", was, to];
    const isAll = what === "new" || what === "gone" || what === "device", [title, from, to] = isAll ? [] : words || say(now);
    return [isAll ? row.is !== "changed" && h("span.diff", {}, Words.about(row)) : fromTo(title, from, to),
      state === "other" && small(isAll ? `The schematic has it with ${here}` : `The schematic has ${(words ? here : say(here)[2]) || "nothing"} there`), state === "hand" && small(`By hand: ${why}`), state === "is" && !isOne && small("The schematic has it"), note && small(note)];
  }
  const SAYS = { do: "It goes into the schematic", is: "The schematic has it", other: "Somebody has changed this in the schematic, so it is left as it is", hand: "This cannot be done from here", done: "It is off this list" };
  function element(sheet, row) {
    const { element: name, is, kind, items, isDone } = row, state = isDone ? "is" : row.state, isTicked = isOpen(sheet, row) && !isLeft(sheet.id, name), key = `tick ${sheet.id} ${name}`;
    const choose = ({ target }) => {
      const all = left.get(sheet.id) || new Set();
      if (target.checked) all.delete(name);
      else all.add(name);
      left.set(sheet.id, all);
      tell.render(); // (the button says how many there are)
      if ($(key)) $(key).focus();
    };
    const mark = isOpen(sheet, row) ? h("input", { id: key, type: "checkbox", checked: isTicked, "aria-label": `${name}: put it into the schematic`, onchange: choose }) : { is: icon("ok", "ok"), other: icon("warning", "warning"), hand: icon("note") }[state] || signOf(is);
    const settle = (state === "hand" || state === "other") && !row.items.some((one) => one.state === "do") && small(link([state === "hand" ? "I have done this" : "Leave it so"], () => tell.ahead("done", { id: sheet.id, element: name }), "Take it off this list"));
    return h(`div.change${isOpen(sheet, row) && !isTicked ? ".is-left" : ""}`, { data: { is, part: name, state: state || "" } }, h("span.mark", { title: SAYS[isDone && row.state !== "is" ? "done" : state] }, mark),
      h("span.what", {}, h("button.link", { onclick: () => tell.go(sheet.path, is === "gone" ? undefined : { part: name }), title: is === "gone" ? "Show the cell" : "Show it in the drawing" }, name), h("span.kind", {}, `${Words.tag(kind)}${is === "new" ? " · new" : is === "gone" ? " · goes away" : ""}`)),
      h("span.diffs", {}, items.length ? items.map((one) => itemOf(row, one, items.length === 1)) : is === "changed" || is === "renamed" ? Words.changes(row).map((one) => fromTo(...one)) : h("span.diff", {}, Words.about(row)), settle));
  }

  // Pins that are on other nets there, although nobody has changed the netlist at these
  function others({ check, isLooked }) {
    if (!isLooked || !check || !(check.wrong.length + check.missing.length)) return undefined;
    const rows = [...check.wrong.map(({ name, pin, net, here }) => `${name}, pin ${pin}: ${net} in the netlist, ${here || "nothing"} in the schematic`), ...check.missing.map((name) => `${name} is not in the schematic`)];
    return h("div.card.warning", {}, icon("warning"), h("div", {}, h("b", {}, "The schematic is different in other places, too"), h("p", {}, "It was changed since the netlist was written. That stays as it is."), rows.slice(0, 5).map((text) => h("p", {}, text)), rows.length > 5 && h("p", {}, `… and ${rows.length - 5} more`)));
  }

  function schematic(sheet, isMany) {
    const { id, name, lib, path, rows, why, no, said, check, isUnsaved, isLooked } = sheet, own = ownRows(sheet), n = rows.filter(({ isDone, state }) => !isDone && state !== "is").length + (own.length ? 1 : 0);
    const isSame = isLooked && check && check.isAll && rows.every(({ isDone, state }) => isDone || (isUnsaved && state === "is")), only = (words, step, title) => [" · ", link([words], () => tell.ahead(step, { ids: [id] }), title)];
    const body = h("details.group", { open: !folded.has(id), data: { id } }, h("summary", {}, icon("cell"), h("span.name", {}, name, lib && h("small", {}, ` ${lib}`)), n ? h("span.count", {}, Words.whole(n)) : icon("ok", "ok")),
      h("p.foot", {}, link(["Open it here"], () => tell.go(path)), lib && !(why && isLooked) && [" · ", link(["Show it in Virtuoso"], () => tell.ahead("show", { path }))], isMany && isUnsaved && [only("Check and save it", "keep", KEEP), only("Take it back", "back", BACK)]),
      why && card(["warning", ...why]), no && !isUnsaved && card(["warning", ...no]), said && card(said),
      own.length > 0 && h("div.change", {}, h("span.mark", {}, icon("note")), h("span.what", {}, "The cell itself"), h("span.diffs", {}, own, small("By hand: in the schematic, and in its symbol"))),
      list(`ahead ${id}`, rows, (row) => element(sheet, row), 100), isSame && h("p.good", {}, icon("ok"), `All ${Words.some(check.devices, "device")} are connected as in the netlist.`), others(sheet));
    body.ontoggle = () => (body.open ? folded.delete(id) : folded.add(id));
    return body;
  }

  // What can be done next
  function next(ahead) {
    const { sheets, unsaved, atWork, isSlow, fault, isUnknown, count } = ahead, step = (...all) => h("div.step", {}, all), look = (words, cls = "") => h("p", {}, h(`button.big${cls}`, { id: "ahead-look", onclick: () => tell.ahead("look") }, words));
    if (atWork) return step(h("p.good", { role: "status" }, h("span.wheel"), doing(ahead)), isSlow && h("p.hint", {}, "Virtuoso has not answered yet. If a dialog is open in it, answer that first."));
    if (fault) return step(card(["error", ...fault]), look("Look Again", ".second"));
    const chosen = sheets.map((sheet) => [sheet, sheet.rows.filter((row) => isOpen(sheet, row) && !isLeft(sheet.id, row.element))]).filter(([, rows]) => rows.length), rows = chosen.flatMap(([, all]) => all), isDrawn = rows.some(({ items }) => items.some(({ what }) => /^(new|pin|device)$/.test(what)));
    const change = rows.length > 0 && [h("p", {}, h("button.big", { id: "ahead-change", onclick: () => tell.ahead("change", { skip: Object.fromEntries([...left].map(([id, all]) => [id, [...all]])) }) }, chosen.length > 1 ? `Update ${chosen.length} Schematics` : "Update the Schematic")),
      h("p.hint", {}, `${Words.some(rows.length, "change")} ${rows.length > 1 ? "go" : "goes"} into ${namesOf(chosen.map(([sheet]) => sheet), 4)}. You see it in Virtuoso at once, and nothing is saved before you say so.`),
      isDrawn && h("p.hint", {}, "A pin that gets another net is connected by its name, with a short wire, and a new device stands in a free place.")];
    if (unsaved.length) return step(h("p", {}, h("b", {}, namesOf(unsaved)), ` ${are(unsaved)} changed in Virtuoso, and not saved yet. Look at it there, then:`), h("p.answers", {}, answers(unsaved)), change);
    if (change) return step(change);
    if (isUnknown) return h("p", {}, "This netlist does not say when Virtuoso wrote it, so nobody knows what was changed in it since then.");
    if (sheets.some(({ isLooked }) => !isLooked)) return step(h("p", {}, "These changes are in the netlist only. When Virtuoso writes the netlist again, they are gone."), look("Look in Virtuoso"), h("p.hint", {}, "First you see what can go into the schematic. Nothing is changed there yet."));
    const rest = sheets.flatMap((sheet) => sheet.rows.filter((row) => isOpen(sheet, row)).map(({ element: name }) => ({ name })));
    if (count && !sheets.length) return h("p", {}, "This cannot be done from here:");
    if (count) return step(h("p", {}, rest.length ? `${namesOf(rest)} ${are(rest)} left out. What you tick goes into the schematic.` : "The rest cannot be done from here."), look("Look Again", ".second"));
    return h("p.good", {}, icon("ok"), sheets.length ? "The schematics have all that was changed in this netlist." : "The circuit is as Virtuoso wrote it.");
  }

  // `ahead`: what ../sync.js tells; undefined: Virtuoso has not written the netlist
  function content(ahead) {
    if (!ahead) return [h("p", {}, "This netlist does not say which schematics it was written from, so there is nothing to update in Virtuoso."), h("p.hint", {}, "The netlister of Virtuoso writes that into a netlist, in the lines ** Library name, ** Cell name and ** View name.")];
    const { sheets, new: added, globals, count, made, seen, isSure, isUnknown, unsaved } = ahead, commands = commandRows(ahead), when = (time) => new Date(time).toLocaleString([], { dateStyle: "medium", timeStyle: "short" });
    return [next(ahead), sheets.map((sheet) => schematic(sheet, unsaved.length > 1)),
      added.length > 0 && section("New cells", added.length, h("p.hint", {}, "By hand: draw a schematic and a symbol for them in Virtuoso first."), h("div.chips", {}, added.slice(0, 200).map((one) => link(one.cell, () => tell.go(one.path))))),
      globals.length > 0 && section("Nets of all levels", globals.length, h("p.hint", {}, "By hand: in Virtuoso, such a net has a name with ! at its end."), globalRows(globals)),
      commands.length > 0 && section("Simulation and parameters", commands.length, h("p.hint", {}, "These come from ADE, not from a schematic: set them there."), commands),
      sheets.length > 0 && h("p.hint", {}, "Only the circuit goes into the schematic. Where things are in the drawing here does not."),
      (made || isUnknown) && h("div.basis", {}, made && h("p.hint", {}, `Compared with the netlist as Virtuoso wrote it on ${made}.${isSure ? "" : ` It was opened here first on ${when(seen)}. What had been changed in it before that is not known.`}`),
        h("p", {}, link(["Choose the netlist as Virtuoso wrote it …"], () => tell.ahead("base"), "A copy that nobody has changed"), (sheets.length > 0 || count > 0) && [" · ", link(["Forget these changes …"], () => tell.ahead("forget"), "The netlist is right as it is now, and the schematic too")]))];
  }
  return { line, content, reset() { left.clear(); folded.clear(); } };
}
