// The history of the netlist as Git lists its commits: each state that it has had here is a version
// (../history.js), with who made it, when and why, and what was different in the circuit then. All
// that the agent has done for one question of the person is one entry, and its versions are a
// branch of that.
//
// The page (history.js) gives the functions of `tell`: history(step, more), what the plugin is
// asked for; place(cell, row) in the drawing; only(is): those of the open cell; copy(text); open(),
// a netlist; and render().
const Versions = (() => {
  const MANY = 40; // versions of one question, until the person wants to see more
  const ROWS = 100; // elements of a cell that are listed
  // cells of which that is listed: a change of a large netlist can be in thousands, and the list is
  // made anew at each step in the drawing
  const CELLS = 60;
  const MAKERS = {
    agent: "Agent",
    hand: "You",
    back: "You",
    virtuoso: "Virtuoso",
    program: "Other program",
  };

  // `versions`: as the plugin tells them, the newest first, and `before`: the id of the one that is
  // older than all of them. The answer is `[{ id: of the newest one in it, was: of the version
  // before all of them, versions, words: what is different, if it is known }]`
  function entriesOf(versions, before) {
    const all = [];
    for (const one of versions) {
      const last = all[all.length - 1];
      const turn = one.by === "agent" ? one.turn : undefined;
      if (turn && last && last.turn === turn) last.versions.push(one);
      else all.push({ turn, versions: [one] });
    }
    return all.map(({ versions: own }, k) => {
      const each = own.flatMap(({ words = [] }) => words);
      const isMany = own.length > 1;
      return {
        id: own[0].id,
        was: all[k + 1] ? all[k + 1].versions[0].id : before,
        versions: own,
        words:
          isMany && own[0].together
            ? own[0].together
            : each.length
              ? [...new Set(each)]
              : undefined,
      };
    });
  }
  const low = (text) => String(text).toLowerCase();
  // "ldo: R1 R 100 → 120 kΩ" => ["ldo", "R1 R 100 → 120 kΩ"]
  const split = (text) => {
    const [, cell, what] = /^([^:→]{1,60}): (.*)$/s.exec(text) || [];
    return cell === undefined ? [undefined, text] : [cell, what];
  };
  // What an entry is about, in one line: the question, or what was said of it, or else what it has
  // changed
  function titleOf({ versions, words }, isPart) {
    const [{ title, asked }] = versions;
    if (asked && !isPart) return asked;
    if (!Changed.IS_PLAIN.test(title) || !words || !words.length) return title;
    return `${split(words[0])[1]}${words.length > 1 ? `, and ${Words.whole(words.length - 1)} more` : ""}`;
  }
  // Where it has changed something: `{ cells: their names, counts: { changed, new, gone } }`;
  // undefined: nobody knows. An element that several of its versions have changed counts once
  function placesOf({ versions }) {
    if (!versions.some(({ touched }) => touched)) return undefined;
    const cells = new Map();
    const all = new Map();
    const counts = { changed: 0, new: 0, gone: 0 };
    for (const { touched = [] } of [...versions].reverse()) {
      // (the oldest one first)
      for (const { cell, rows, count } of touched) {
        if (cell !== undefined) cells.set(low(cell), cell || "top level");
        for (const [element, is] of rows) {
          const key = `${low(cell)}\n${low(element)}`;
          const was = all.get(key);
          if (was === "new" && is === "gone") {
            all.delete(key);
          } // (it was there only in between)
          else {
            all.set(key, was === "new" ? "new" : was === "gone" && is === "new" ? "changed" : is);
          }
        }
        counts.changed += Math.max(0, count - rows.length);
      }
    }
    for (const is of all.values()) counts[is]++;
    return { cells: [...cells.values()], counts };
  }
  // Has it changed this cell? What nobody has compared can have
  const isAbout = ({ versions }, cell) =>
    versions.some(({ touched, by }) =>
      touched
        ? touched.some((one) => one.cell !== undefined && low(one.cell) === low(cell))
        : by !== "first",
    );

  // Is all of an entry in front, or only one version of a question? (Of the newest one of them only
  // `was` tells that)
  const isWhole = (one, { id, was }) =>
    one.id === id && (one.versions.length < 2 || was !== undefined || one.was === undefined);

  function Column(tell) {
    // so many versions of a question are listed: the id of the oldest one => how many
    const more = new Map();
    const link = (words, onclick, title) => h("button.link", { onclick, title }, words);
    const hint = (...words) => h("p.hint", {}, words);

    const countOf = ({ counts }) =>
      [
        ["changed", "~", "different"],
        ["new", "+", "new"],
        ["gone", "−", "gone"],
      ]
        .filter(([is]) => counts[is])
        .map(([is, sign, words]) =>
          h(
            `span.count.${is}`,
            { title: `${Words.whole(counts[is])} ${words}` },
            `${sign}${Words.short(counts[is])}`,
          ),
        );
    function entry(one, { isNow, isVirtuoso, isShown }) {
      const { id, was, versions } = one;
      const [{ time, by, name, isBroken, title }] = versions;
      const places = placesOf(one);
      const what = titleOf(one);
      const isMany = versions.length > 1;
      const about = [MAKERS[by], Words.clock(time), places && Words.names(places.cells, 3)]
        .filter(Boolean)
        .join(" · ");
      return h(
        `button.version${isShown ? ".is-shown" : ""}`,
        {
          role: "option",
          "aria-selected": String(isShown),
          data: { id, by },
          onclick: () => tell.history("show", { id, was: isMany ? was : undefined }),
          title: [
            what,
            what !== title && !isMany && title,
            name && `“${name}”`,
            isBroken && "Nobody can read this version: a click shows its text",
          ]
            .filter(Boolean)
            .join("\n"),
        },
        h("span.maker", {}, icon(Changed.PICTURES[by] || "history")),
        h(
          "span.what",
          {},
          h("b", {}, what),
          isNow && h("span.label.now", { title: "The netlist is like this now" }, "Now"),
          isVirtuoso &&
            h(
              "span.label.virtuoso",
              { title: "The last netlist that Virtuoso has written" },
              "Virtuoso",
            ),
          name && h("span.label", {}, name),
        ),
        h("span.by", {}, h("span", {}, about), places && countOf(places)),
      );
    }
    // The versions of a question, as a branch beside the others
    function branchOf({ versions }, shown) {
      const { id: key } = versions[versions.length - 1];
      const most = Math.max(
        more.get(key) || MANY,
        versions.findIndex(({ id }, k) => k && id === shown) + 1,
      );
      const step = (one) => {
        const isShown = one.id === shown;
        return h(
          `button.version.step${isShown ? ".is-shown" : ""}`,
          {
            role: "option",
            "aria-selected": String(isShown),
            data: { id: one.id },
            title: [one.title, one.text].filter(Boolean).join("\n"),
            onclick: () => tell.history("show", { id: one.id }),
          },
          h("b", {}, titleOf({ versions: [one], words: one.words }, true)),
        );
      };
      return h(
        "div.branch",
        {},
        versions.slice(0, most).map(step),
        versions.length > most &&
          h(
            "button.more",
            {
              onclick: () => {
                more.set(key, most * 5);
                tell.render();
              },
            },
            `Show more of ${Words.whole(versions.length)}`,
          ),
      );
    }

    // What is different in the cells, as `changes` of the engine tells it: a click on a row goes to
    // its place
    function changesOf(changes, { definition, parts }) {
      const isHere = (change) => change.definition === definition;
      const rowOf = (change, row) => {
        const isPicked = isHere(change) && parts.includes(row.element);
        return h(
          `button.row${isPicked ? ".is-shown" : ""}`,
          {
            onclick: () => tell.place(change.cell, row),
            title: row.is === "gone" ? "Show where it was" : "Show it in the drawing",
          },
          signOf(row.is),
          h(
            "span.diffs",
            {},
            h("b", {}, row.element),
            " ",
            row.is === "changed"
              ? Words.steps(row).map((one, k) => [k ? ", " : "", fromTo(...one)])
              : h("span.diff", {}, Words.about(row)),
          ),
        );
      };
      const cell = (change) => {
        const rows = change.rows.filter((row) => !Words.isSmall(row));
        const own = ownRows(change);
        const left =
          change.count - (change.rows.length - rows.length) - Math.min(rows.length, ROWS);
        return (
          (rows.length > 0 || own.length > 0 || left > 0) &&
          h(
            "section",
            {},
            h(
              "h3",
              {},
              h(
                "button",
                { onclick: () => tell.place(change.cell), title: "Open this cell" },
                change.cell || "Top level",
              ),
            ),
            own.length > 0 &&
              h(
                "div.row",
                {},
                signOf("changed"),
                h(
                  "span.diffs",
                  {},
                  own.map((one, k) => [k ? ", " : "", one]),
                ),
              ),
            rows.slice(0, ROWS).map((row) => rowOf(change, row)),
            left > 0 && hint(`and ${Words.whole(left)} more`),
          )
        );
      };
      const names = (title, list, is, isOpen) =>
        list.length > 0 &&
        h(
          "section",
          {},
          h("h3", {}, title),
          list
            .slice(0, ROWS)
            .map((one) =>
              isOpen && one.path
                ? h(
                    "button.row",
                    { onclick: () => tell.place(one.cell), title: "Open this cell" },
                    signOf(is),
                    one.cell,
                  )
                : h("div.row", {}, signOf(is), one.cell || "Top level"),
            ),
        );
      const commands = commandRows(changes);
      const real = changes.cells
        .filter(
          (change) =>
            change.count > change.rows.filter(Words.isSmall).length || ownRows(change).length > 0,
        )
        .sort((a, b) => isHere(b) - isHere(a));
      const told = [
        ...real.slice(0, CELLS).map(cell).filter(Boolean),
        real.length > CELLS &&
          hint(
            `and ${Words.whole(real.length - CELLS)} more cells: the arrows above the drawing lead to each of them`,
          ),
        names("New cells", changes.new, "new", true),
        names("Cells that are gone", changes.gone, "gone"),
        commands.length > 0 &&
          h("section.commands", {}, h("h3", {}, "Simulation and parameters"), commands),
      ].filter(Boolean);
      return told.length
        ? told
        : [
            hint(
              "The circuit is the same: only the text, names or values of the layout are different.",
            ),
          ];
    }

    // Below the list: the version that is in front, with its reason and what it has changed
    function aboutOf(entries, { front, changes, ...here }, { place, shortPlace, versions }) {
      const one =
        front && entries.find((entry) => entry.versions.some(({ id }) => id === front.id));
      if (!one) {
        return [
          hint(
            "Click on a version: the schematic shows what it has changed, and the netlist beside it shows the lines. Nothing is lost when you go back to one: that is a version, too.",
          ),
          place &&
            versions.length > 0 &&
            h(
              "p.hint.path",
              {},
              "Git keeps them: ",
              h(
                "bdi",
                { title: `${place}\ngit log, git diff and git clone work with it` },
                shortPlace,
              ),
              h(
                "button.plain",
                {
                  title: "Copy the path of the repository",
                  "aria-label": "Copy the path of the repository",
                  onclick: () => tell.copy(place),
                },
                icon("copy"),
              ),
            ),
        ];
      }
      const isAll = isWhole(one, front);
      const own = isAll
        ? one
        : { id: front.id, versions: [one.versions.find(({ id }) => id === front.id)] };
      const [{ id, by, time, title, text, name, asked }] = own.versions;
      const n = own.versions.length;
      const what = titleOf({ ...own, words: own.words || own.versions[0].words }, !isAll);
      const why =
        n > 1
          ? ""
          : [asked && isAll && title !== what && !Changed.IS_PLAIN.test(title) && title, text]
              .filter(Boolean)
              .join("\n");
      return [
        h("h2", {}, what),
        h(
          "p.who",
          {},
          [MAKERS[by], Words.start(Words.moment(time)), n > 1 && Words.some(n, "edit")]
            .filter(Boolean)
            .join(" · "),
          " · ",
          link(name ? "Change its name …" : "Give it a name …", () => tell.history("name", { id })),
        ),
        why && h("p.why", {}, why),
        front.isAgainst && h("p.against", {}, "What has changed since then:"),
        changes ? changesOf(changes, here) : hint("There is nothing to compare it with."),
      ];
    }

    // `history`: the versions as the plugin tells them. `state`: `{ front: { id, was, isAgainst },
    // changes, cell, definition, parts, isOpen }`. `isHere`: only those that have changed the open
    // cell
    function content(history, state, isHere) {
      const { versions = [], before, isMore, isOff, fault, file } = history;
      const { front, cell, isOpen } = state;
      if (isOff) {
        return {
          list: [
            hint("The history of netlists is switched off."),
            hint(
              "The setting “circuit.history” keeps it: each change is a version then, whoever makes it.",
            ),
          ],
          about: [],
        };
      }
      if (!file && !isOpen) {
        return {
          list: [
            hint("The versions of a netlist are listed here."),
            h("button.big", { onclick: () => tell.open() }, "Open Netlist"),
          ],
          about: [],
        };
      }
      const now = Date.now();
      const all = entriesOf(versions, before);
      const virtuoso = all.find((one) => one.versions[0].by === "virtuoso");
      const shown = front && front.id;
      const isIn = (one) => one.versions.some(({ id }) => id === shown);
      const some =
        isHere && cell !== undefined ? all.filter((one) => isIn(one) || isAbout(one, cell)) : all;
      const days = new Map();
      for (const one of some) {
        const day = Words.day(one.versions[0].time, now);
        days.set(day, [...(days.get(day) || []), one]);
      }
      const isStep = (one) => isIn(one) && !isWhole(one, front);
      const list = [
        fault && h("div.fault", {}, h("b", {}, "The history is not kept"), h("p", {}, fault)),
        !versions.length && !fault && hint("There is no version of this netlist yet."),
        some.length > 0 &&
          h(
            "div.rail",
            {},
            [...days].map(([day, own]) => [
              h("h3.day", {}, Words.start(day)),
              own.map((one) => [
                entry(one, {
                  isNow: one === all[0],
                  isVirtuoso: one === virtuoso,
                  isShown: isIn(one) && !isStep(one),
                }),
                one.versions.length > 1 &&
                  isIn(one) &&
                  branchOf(one, isStep(one) ? shown : undefined),
              ]),
            ]),
          ),
        versions.length > 0 &&
          !some.length &&
          hint(`None of these versions has changed ${cell || "the top level"}.`),
        isMore && h("button.more", { onclick: () => tell.history("more") }, "Show older versions"),
      ].filter(Boolean);
      const choice = (words, is, title) =>
        h(
          "button.choice",
          { "aria-pressed": String(isHere === is), title, onclick: () => tell.only(is) },
          words,
        );
      return {
        choices:
          versions.length > 1 && cell !== undefined
            ? [
                choice("Whole netlist", false, "All versions"),
                choice(
                  `Only ${cell || "the top level"}`,
                  true,
                  "The versions that have changed the cell that is open",
                ),
              ]
            : undefined,
        list,
        about: versions.length ? aboutOf(all, state, history) : [],
      };
    }
    return { content };
  }

  // What has happened to one element, `{ found: [{ version, row }], unknown }` (../history.js), for
  // its properties. `show(id)`: a version
  const ofElement = ({ found, unknown }, show) =>
    [
      ...found.map((one) => stepOf(one, show)),
      unknown > 0
        ? h(
            "p.hint",
            {},
            `Not known for ${Words.some(unknown, "version")}: the netlist is large, or very much was different then. A click on a version in the list “History” shows what.`,
          )
        : !found.length && h("p.hint", {}, "It is as it was in the first version here."),
    ].filter(Boolean);
  function stepOf({ version, row }, show) {
    const { id, time, by } = version;
    const why = Changed.reasonOf(version);
    const lines =
      row.is === "changed"
        ? Words.steps(row).map(([what, was, now]) => fromTo(what, was, now))
        : [
            h(
              "span.diff",
              {},
              row.is === "new"
                ? `New: ${Words.about(row)}`
                : row.was
                  ? ["was ", h("s", {}, row.was)]
                  : "",
            ),
          ];
    return h(
      "button.change",
      { onclick: () => show(id), title: "Show this version in the drawing", data: { id } },
      h("span.maker", {}, icon(Changed.PICTURES[by] || "history")),
      h("span.what", {}, h("span.diffs", {}, lines)),
      h(
        "span.diffs",
        {},
        h("small", {}, `${Words.start(Words.moment(time))} ${Changed.WHO[by] || ""}`),
        why && h("small", {}, why),
      ),
    );
  }
  return { entriesOf, titleOf, placesOf, ofElement, Column };
})();
