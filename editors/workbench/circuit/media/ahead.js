// What was changed in the netlist and is not in the schematics in Virtuoso yet (../sync.js): one
// line in a corner of the drawing, and a tab of the panel. The designer sees there what can go into
// a schematic from here, what is there already, and what has to be done by hand, and asks for each
// step. When Virtuoso has written the netlist anew before that, both say what it lacks now.
//
// `parts` are the small parts of the panel. The page gives the functions of `tell`: go(path, what),
// render(), and ahead(step, more) for a step: look, change, keep, back, show, done, base, forget,
// bring, drop, way.
function Ahead({ section, list, link }, tell) {
  const left = new Map();
  const over = new Map();
  // by the schematic: the elements whose changes are left out, and those that are written over; the
  // schematics that are folded
  const folded = new Set();
  const isIn = (all, { id }, key) => (all.get(id) || new Set()).has(key);
  const turn = (all, { id }, key, is) => {
    const own = all.get(id) || new Set();
    if (is) own.add(key);
    else own.delete(key);
    all.set(id, own);
  };
  // Can a change go into the schematic from here? And one that somebody has made otherwise there,
  // can it be written over? That is wanted for just what the schematic has now, and not for what
  // somebody puts there later
  const isOpen = (sheet, row) => row.state === "do" && !row.isDone && !sheet.no;
  const others = ({ items }) => items.filter(({ state }) => state === "other");
  const isFree = (sheet, row) =>
    !row.isDone && !sheet.no && others(row).length > 0 && others(row).every((one) => one.isFree);
  const overKey = (row) =>
    JSON.stringify([row.element, ...others(row).map(({ what, name, here }) => [what, name, here])]);
  // (one that was left out, and that somebody has changed there since then, has to be asked for
  // anew)
  const isLeft = (sheet, row) => isOpen(sheet, row) && isIn(left, sheet, row.element);
  const isOver = (sheet, row) =>
    isFree(sheet, row) && !isLeft(sheet, row) && isIn(over, sheet, overKey(row));
  const goes = (sheet, row) => (isOpen(sheet, row) && !isLeft(sheet, row)) || isOver(sheet, row);
  const namesOf = (all, most) =>
    Words.names(
      all.map(({ name }) => name),
      most,
    );
  const are = (all) => (all.length > 1 ? "are" : "is");
  const DOING = {
    look: "Looking at",
    change: "Changing",
    keep: "Checking and saving",
    back: "Discarding the edits in",
  };
  const doing = ({ atWork, now }) => (now ? `${DOING[atWork]} ${now} …` : "Asking Virtuoso …");

  // What the designer can answer to schematics that are changed and not saved
  const KEEP = "Check it, and save it, as the button Check and Save does in Virtuoso";
  const BACK =
    "The schematic is then as it was saved the last time, as with Discard Edits in Virtuoso";
  const idsOf = (all) => ({ ids: all.map(({ id }) => id) });
  const answers = (all) => [
    h(
      "button.answer",
      { onclick: () => tell.ahead("keep", idsOf(all)), title: KEEP },
      "Check and save",
    ),
    h(
      "button.answer.second",
      { onclick: () => tell.ahead("back", idsOf(all)), title: BACK },
      "Discard edits",
    ),
  ];

  // What was changed here before Virtuoso wrote this netlist, and is missing in it: `count` changes
  // can go into it, and those of `left` cannot. `found`: what is open or wrong then, as both sides
  // have changed something there. Whoever brings them over sees that first
  const lacks = ({ count, left: others }) => {
    const n = count || others.length;
    return `${Words.some(n, "change")} made here ${n > 1 ? "are" : "is"} not in this new netlist`;
  };
  const DROP = "They are still in the history";
  const bring = ({ count, words }, isShort) =>
    count > 0 &&
    h(
      "button.answer",
      {
        onclick: () => tell.ahead("bring", { isShort }),
        title: `Put ${count > 1 ? "them" : "it"} into this netlist, too:\n${words.join("\n")}`,
      },
      count > 1 ? "Bring them over" : "Bring it over",
    );
  function lost(missing) {
    const { count, words, left: others, found = [] } = missing;
    const few = (all) => [
      ...all.slice(0, 8).map((text) => h("p", {}, text)),
      all.length > 8 && h("p", {}, `… and ${Words.whole(all.length - 8)} more`),
    ];
    const rest = few(
      others.map(
        ({ cell, element: name, why, words: what }) =>
          `${[cell, [name, what].filter(Boolean).join(" ")].filter(Boolean).join(": ")}. ${Words.start(why)}`,
      ),
    );
    return h(
      "div.card.warning.lost",
      {},
      icon("warning"),
      h(
        "div",
        {},
        h("b", {}, lacks(missing)),
        few(words),
        !count && rest,
        found.length > 0 && [
          h("p", {}, "Virtuoso has changed something there, too. Look at this afterwards:"),
          few(found.map(({ cell, title, more }) => `${cell && `${cell}: `}${title}. ${more}`)),
        ],
        h(
          "p.answers",
          {},
          bring(missing),
          h(
            "button.answer.second",
            { onclick: () => tell.ahead("drop"), title: DROP },
            !count ? "OK" : count + others.length > 1 ? "Leave them out" : "Leave it out",
          ),
        ),
        count > 0 &&
          others.length > 0 && [
            h("p", {}, `${others.length > 1 ? "These do" : "This does"} not fit into it:`),
            rest,
          ],
      ),
    );
  }

  // The corner of the drawing; undefined: there is nothing to say. `open` shows the tab, `hide` is
  // for one who does not want to know it
  function line(ahead, open, hide) {
    const { count, unsaved, atWork, missing } = ahead;
    if (atWork && (atWork !== "look" || unsaved.length)) {
      return [h("span.wheel"), h("span", {}, doing(ahead))];
    }
    if (unsaved.length) {
      return [
        icon("away"),
        h(
          "button.words",
          { onclick: open, title: "Show what was changed in it" },
          h("b", {}, namesOf(unsaved)),
          ` ${are(unsaved)} changed in Virtuoso, not saved yet`,
        ),
        ...answers(unsaved),
      ];
    }
    if (missing) {
      return [
        icon("warning", "warning"),
        h("button.words", { onclick: open, title: "Show what it lacks" }, lacks(missing)),
        (!missing.found && bring(missing, true)) || h("button.answer", { onclick: open }, "Show"),
        h(
          "button.plain",
          {
            title: `Leave this out. ${DROP}`,
            "aria-label": "Leave this out",
            onclick: () => tell.ahead("drop"),
          },
          icon("close"),
        ),
      ].filter(Boolean);
    }
    if (!count) return undefined;
    const isByHand = ahead.sheets.every(
      (sheet) =>
        sheet.isLooked &&
        !sheet.no &&
        !sheet.rows.some((row) => !row.isDone && (row.state === "do" || isFree(sheet, row))),
    );
    const [words, title, act] = isByHand
      ? [
          `${Words.some(count, "change")} ${count > 1 ? "are" : "is"} left to do by hand in Virtuoso`,
          "Show what these are",
          "Show",
        ]
      : [
          `${Words.some(count, "change")} ${count > 1 ? "are" : "is"} not in Virtuoso yet`,
          "See what goes into the schematic, before anything is changed there",
          "Update Virtuoso …",
        ];
    return [
      icon("away"),
      h(
        "span",
        { title: "Only the netlist has it. The next one that Virtuoso writes does not" },
        words,
      ),
      h("button.answer", { onclick: open, title }, act),
      h(
        "button.plain",
        {
          title: "Hide this. It stays in the menu Circuit",
          "aria-label": "Hide this",
          onclick: hide,
        },
        icon("close"),
      ),
    ];
  }

  // ------------------------------------------------------------- the tab

  const typed = (text) =>
    // (a command for a terminal)
    text.split(/(virtuoso-bridge \w+)/).map((one, k) => (k % 2 ? h("code", {}, one) : one));
  const card = ([is, title, text]) =>
    is === "good"
      ? h("p.good", {}, icon("ok"), h("span", {}, title, text && `. ${text}`))
      : h(
          `div.card.${is}`,
          {},
          icon(is),
          h(
            "div",
            {},
            h("b", {}, title),
            (text || "").split("\n").map((one) => one && h("p", {}, typed(one))),
          ),
        );
  const small = (...words) => h("span.diff.small", {}, words);

  // One thing that is different in an element, `item` of update.js: from what to what, and how it
  // is in the schematic
  function itemOf(row, { state, what, name, was, now, isNow, words, why, here, note }, isWritten) {
    const say = (to) =>
      Words.changes({
        kind: row.kind,
        element: row.element,
        ...(what === "value"
          ? { values: [[name, was, to]] }
          : what === "pin"
            ? { pins: [[name, was, to, isNow]] }
            : what === "model"
              ? { of: [was, to] }
              : { was }),
      })[0] || ["Name", was, to];
    const isAll = what === "new" || what === "gone" || what === "device";
    const [title, from, to] = isAll ? [] : words || say(now);
    return [
      isAll
        ? row.is !== "changed" && h("span.diff", {}, Words.about(row))
        : fromTo(title, from, to),
      state === "other" &&
        h(
          "span.diff.small.is-other",
          {},
          icon("warning", "warning"),
          h(
            "span",
            {},
            isAll
              ? `The schematic has it with ${here}`
              : `The schematic has ${(words ? here : say(here)[2]) || "nothing"} there`,
            isWritten && ", and that is written over",
          ),
        ),
      state === "hand" && small(`By hand: ${why}`),
      state === "is" && row.state !== "is" && small("The schematic has it"),
      note && small(note),
    ];
  }
  const SAYS = {
    do: "It goes into the schematic",
    is: "The schematic has it",
    other: "Somebody has changed this in the schematic, so it is left as it is",
    hand: "This cannot be done from here",
    done: "It is off this list",
  };
  function element(sheet, row) {
    const { element: name, is, kind, items, isDone } = row;
    const state = isDone ? "is" : row.state;
    const isTicked = goes(sheet, row);
    const key = `tick ${sheet.id} ${name}`;
    const isWritten = isOver(sheet, row);
    const isOnly = state === "other" && isFree(sheet, row);
    const choose = (all, one, isAll) => {
      turn(all, sheet, one, isAll);
      tell.render();
      if ($(key)) $(key).focus();
    }; // (the button says how many there are)
    const tick = (title, onchange) =>
      h("input", {
        id: key,
        type: "checkbox",
        checked: isTicked,
        title,
        "aria-label": `${name}: put it into the schematic`,
        onchange,
      });
    const mark = isOpen(sheet, row)
      ? tick(undefined, ({ target }) => choose(left, name, !target.checked))
      : isOnly
        ? tick(
            "Somebody has changed this in the schematic. Tick it to write over that",
            ({ target }) => choose(over, overKey(row), target.checked),
          )
        : { is: icon("ok", "ok"), other: icon("warning", "warning"), hand: icon("note") }[state] ||
          signOf(is);
    const done =
      (state === "hand" || state === "other") &&
      !items.some((one) => one.state === "do") &&
      !isWritten &&
      link(
        [state === "hand" ? "I have done this" : "Leave it so"],
        () => tell.ahead("done", { id: sheet.id, element: name }),
        "Take it off this list",
      );
    const write =
      isFree(sheet, row) &&
      link(
        [isWritten ? "Don’t write over it" : "Write over it"],
        () => {
          if (!isWritten) turn(left, sheet, name, false);
          choose(over, overKey(row), !isWritten);
        },
        isWritten
          ? "Leave it as it is in the schematic"
          : "The schematic gets what the netlist has",
      );
    const settle = (write || done) && small(write, write && done && " · ", done);
    return h(
      `div.change${isOpen(sheet, row) && !isTicked ? ".is-left" : ""}`,
      { data: { is, part: name, state: state || "" } },
      h(
        "span.mark",
        { title: isOnly ? undefined : SAYS[isDone && row.state !== "is" ? "done" : state] },
        mark,
      ),
      h(
        "span.what",
        {},
        h(
          "button.link",
          {
            onclick: () => tell.go(sheet.path, is === "gone" ? undefined : { part: name }),
            title: is === "gone" ? "Show the cell" : "Show it in the drawing",
          },
          name,
        ),
        h(
          "span.kind",
          {},
          `${Words.tag(kind)}${is === "new" ? " · new" : is === "gone" ? " · goes away" : ""}`,
        ),
      ),
      h(
        "span.diffs",
        {},
        items.length
          ? items.map((one) => itemOf(row, one, isWritten))
          : is === "changed" || is === "renamed"
            ? Words.changes(row).map((one) => fromTo(...one))
            : h("span.diff", {}, Words.about(row)),
        settle,
      ),
    );
  }

  // Pins that are on other nets there, although nobody has changed the netlist at these
  function elsewhere({ check, isLooked }) {
    if (!isLooked || !check || !(check.wrong.length + check.missing.length)) return undefined;
    const rows = [
      ...check.wrong.map(
        ({ name, pin, net, here }) =>
          `${name}, pin ${pin}: ${net} in the netlist, ${here || "nothing"} in the schematic`,
      ),
      ...check.missing.map((name) => `${name} is not in the schematic`),
    ];
    return h(
      "div.card.warning",
      {},
      icon("warning"),
      h(
        "div",
        {},
        h("b", {}, "The schematic is different in other places, too"),
        h("p", {}, "It was changed since the netlist was written. That stays as it is."),
        rows.slice(0, 5).map((text) => h("p", {}, text)),
        rows.length > 5 && h("p", {}, `… and ${rows.length - 5} more`),
      ),
    );
  }

  function schematic(sheet, isMany) {
    const { id, name, lib, path, rows, why, no, said, check, isUnsaved, isLooked } = sheet;
    const own = ownRows(sheet);
    const n =
      rows.filter(({ isDone, state }) => !isDone && state !== "is").length + (own.length ? 1 : 0);
    const isSame =
      isLooked &&
      check &&
      check.isAll &&
      rows.every(({ isDone, state }) => isDone || (isUnsaved && state === "is"));
    const only = (words, step, title) => [
      " · ",
      link([words], () => tell.ahead(step, { ids: [id] }), title),
    ];
    const body = h(
      "details.group",
      { open: !folded.has(id), data: { id } },
      h(
        "summary",
        {},
        icon("cell"),
        h("span.name", {}, name, lib && h("small", {}, ` ${lib}`)),
        n ? h("span.count", {}, Words.whole(n)) : icon("ok", "ok"),
      ),
      h(
        "p.foot",
        {},
        link(["Open it here"], () => tell.go(path)),
        lib &&
          !(why && isLooked) && [
            " · ",
            link(["Show it in Virtuoso"], () => tell.ahead("show", { path })),
          ],
        isMany &&
          isUnsaved && [
            only("Check and save it", "keep", KEEP),
            only("Discard edits", "back", BACK),
          ],
      ),
      why && card(["warning", ...why]),
      no && !isUnsaved && card(["warning", ...no]),
      said && card(said),
      own.length > 0 &&
        h(
          "div.change",
          {},
          h("span.mark", {}, icon("note")),
          h("span.what", {}, "The cell itself"),
          h("span.diffs", {}, own, small("By hand: in the schematic, and in its symbol")),
        ),
      list(`ahead ${id}`, rows, (row) => element(sheet, row), 100),
      isSame &&
        h(
          "p.good",
          {},
          icon("ok"),
          `All ${Words.some(check.devices, "device")} are connected as in the netlist.`,
        ),
      elsewhere(sheet),
    );
    body.ontoggle = () => (body.open ? folded.delete(id) : folded.add(id));
    return body;
  }

  // (something of it is not in the schematic)
  const isLacking = ({ rows }) => rows.some(({ isDone, state }) => !isDone && state !== "is");
  const way = (words) => [
    words.replace("...", " …").replace(/(Machine|Address|Key)(?= …)/, (one) => one.toLowerCase()),
    () => tell.ahead("way", { words }),
  ]; // (out of a fault: ../connect.js)
  // What can be done next
  function next(ahead) {
    const { sheets, unsaved, atWork, isSlow, fault, ways = [], isUnknown, count } = ahead;
    const step = (...all) => h("div.step", {}, all);
    const look = (words, cls = "") =>
      h(
        "p",
        {},
        h(`button.big${cls}`, { id: "ahead-look", onclick: () => tell.ahead("look") }, words),
      );
    if (atWork) {
      return step(
        h("p.good", { role: "status" }, h("span.wheel"), doing(ahead)),
        isSlow &&
          h(
            "p.hint",
            {},
            "Virtuoso has not answered yet. If a dialog is open in it, answer that first.",
          ),
      );
    }
    if (fault) {
      const other = ways.slice(-1);
      const all = [
        ...ways.slice(0, -1).map(way),
        ["Look again", () => tell.ahead("look"), "ahead-look"],
        ...other.map(way),
      ]; // (the last one leads to another machine)
      return step(
        card(["error", ...fault]),
        h(
          "p.answers",
          {},
          all.map(([words, onclick, id], k) =>
            h(k || !ways.length ? "button.big.second" : "button.big", { id, onclick }, words),
          ),
        ),
        ways.length > 0 &&
          h("p.hint", {}, "As soon as Virtuoso answers, the list goes on by itself."),
      );
    }
    const chosen = sheets
      .map((sheet) => [sheet, sheet.rows.filter((row) => goes(sheet, row))])
      .filter(([, rows]) => rows.length);
    const rows = chosen.flatMap(([, all]) => all);
    const isDrawn = rows.some(({ items }) =>
      items.some(({ what }) => /^(new|pin|device)$/.test(what)),
    );
    const update = (isKept) => {
      const named = (pick) =>
        Object.fromEntries(
          sheets
            .map((sheet) => [
              sheet.id,
              sheet.rows.filter((row) => pick(sheet, row)).map(({ element: name }) => name),
            ])
            .filter(([, all]) => all.length),
        );
      tell.ahead("change", { skip: named(isLeft), over: named(isOver), isKept });
      over.clear(); // (the next time somebody has to say it again)
    };
    const change = rows.length > 0 && [
      h(
        "p.answers",
        {},
        h(
          "button.big",
          { id: "ahead-change", onclick: () => update(false) },
          chosen.length > 1 ? `Update ${chosen.length} schematics` : "Update the schematic",
        ),
        h(
          "button.big.second",
          {
            id: "ahead-both",
            title: "Then it is checked, too, and saved if the check of Virtuoso finds no error",
            onclick: () => update(true),
          },
          "Update and save",
        ),
      ),
      h(
        "p.hint",
        {},
        `${Words.some(rows.length, "change")} ${rows.length > 1 ? "go" : "goes"} into ${namesOf(
          chosen.map(([sheet]) => sheet),
          4,
        )}. You see it in Virtuoso at once, and nothing is saved there before you say so.`,
      ),
      isDrawn &&
        h(
          "p.hint",
          {},
          "A pin that gets another net is connected by its name, with a short wire, and a new device stands in a free place.",
        ),
    ];
    if (unsaved.length) {
      return step(
        h(
          "p",
          {},
          h("b", {}, namesOf(unsaved)),
          ` ${are(unsaved)} changed in Virtuoso, and not saved yet. Look at it there, then:`,
        ),
        h("p.answers", {}, answers(unsaved)),
        change,
      );
    }
    if (change) return step(change);
    if (isUnknown) {
      return h(
        "p",
        {},
        "This netlist does not say when Virtuoso wrote it, so nobody knows what was changed in it since then.",
      );
    }
    if (sheets.some(({ isLooked }) => !isLooked)) {
      return step(
        h(
          "p",
          {},
          "These changes are in the netlist only. The next one that Virtuoso writes does not have them.",
        ),
        look("Look in Virtuoso"),
        h(
          "p.hint",
          {},
          "First you see what can go into the schematic. Nothing is changed there yet.",
        ),
      );
    }
    const rest = sheets.flatMap((sheet) =>
      sheet.rows
        .filter((row) => isOpen(sheet, row) || isFree(sheet, row))
        .map(({ element: name }) => ({ name })),
    );
    const done = sheets.filter((sheet) => sheet.rows.some(({ isDone }) => isDone));
    const n = done.flatMap((sheet) => sheet.rows.filter(({ isDone }) => isDone)).length;
    const absent = sheets.filter(({ isAbsent }) => isAbsent);
    if (count && !sheets.length) return h("p", {}, "This cannot be done from here:");
    if (count) {
      return step(
        n > 0 &&
          h(
            "p.good",
            {},
            icon("ok"),
            h(
              "span",
              {},
              `${Words.some(n, "change")} ${n > 1 ? "are" : "is"} in ${namesOf(done, 4)}, and saved.`,
            ),
          ),
        h(
          "p",
          {},
          rest.length
            ? `${namesOf(rest, 4)} ${are(rest)} left out. What you tick goes into the schematic.`
            : sheets.some(({ no }) => no)
              ? "Nothing can be changed there now."
              : absent.length && sheets.filter(isLacking).length === absent.length
                ? `Virtuoso could not open ${namesOf(absent, 4)}. The list says why.`
                : `${Words.start(Words.some(count, n ? "other change" : "change"))} ${count > 1 ? "are" : "is"} to be made by hand in Virtuoso. The list says why.`,
        ),
        look("Look again", ".second"),
      );
    }
    return h(
      "p.good",
      {},
      icon("ok"),
      sheets.length
        ? "The schematics have all that was changed in this netlist."
        : "The circuit is as Virtuoso wrote it.",
    );
  }

  // `ahead`: what ../sync.js tells; undefined: Virtuoso has not written the netlist
  function content(ahead) {
    if (!ahead) {
      return [
        h(
          "p",
          {},
          "This netlist does not say which schematics it was written from, so there is nothing to update in Virtuoso.",
        ),
        h(
          "p.hint",
          {},
          "The netlister of Virtuoso writes that into a netlist, in the lines ** Library name, ** Cell name and ** View name.",
        ),
      ];
    }
    const {
      sheets,
      new: added,
      globals,
      count,
      made,
      seen,
      isSure,
      isUnknown,
      unsaved,
      missing,
    } = ahead;
    const commands = commandRows(ahead);
    return [
      missing && lost(missing),
      (!missing || count + unsaved.length > 0 || ahead.atWork || ahead.fault) && next(ahead),
      sheets.map((sheet) => schematic(sheet, unsaved.length > 1)),
      added.length > 0 &&
        section(
          "New cells",
          added.length,
          h("p.hint", {}, "By hand: draw a schematic and a symbol for them in Virtuoso first."),
          h(
            "div.chips",
            {},
            added.slice(0, 200).map((one) => link(one.cell, () => tell.go(one.path))),
          ),
        ),
      globals.length > 0 &&
        section(
          "Nets of all levels",
          globals.length,
          h("p.hint", {}, "By hand: in Virtuoso, such a net has a name with ! at its end."),
          globalRows(globals),
        ),
      commands.length > 0 &&
        section(
          "Simulation and parameters",
          commands.length,
          h("p.hint", {}, "These come from ADE, not from a schematic: set them there."),
          commands,
        ),
      sheets.some(isLacking) &&
        h(
          "p.hint",
          {},
          "Only the circuit goes into the schematic. Where things are in the drawing here does not.",
        ),
      (made || isUnknown) &&
        h(
          "div.basis",
          {},
          made &&
            h(
              "p.hint",
              {},
              `Compared with the netlist as Virtuoso wrote it on ${made}.${isSure ? "" : ` It was opened here first on ${Words.when(seen)}. What had been changed in it before that is not known.`}`,
            ),
          h(
            "p",
            {},
            link(
              ["Choose the netlist as Virtuoso wrote it …"],
              () => tell.ahead("base"),
              "A copy that nobody has changed",
            ),
          ),
          (sheets.length > 0 || count > 0) &&
            h(
              "p",
              {},
              link(
                ["Forget these changes …"],
                () => tell.ahead("forget"),
                "The netlist is right as it is now, and the schematic too",
              ),
            ),
        ),
    ];
  }
  return {
    line,
    content,
    reset() {
      for (const all of [left, over, folded]) all.clear();
    },
  };
}
