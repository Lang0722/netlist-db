// The list of what is different from another version of the netlist, for the panel: by cells, as
// the engine has compared them (src/view/changes.h). Another name of a device or a net, and another
// order of the lines, are no difference in the circuit.
//
// `parts` are the small parts of the panel. The page gives the functions of `tell`: go(path, what),
// before(change, what) shows the cell as the other version has it, compare() asks for another file,
// noCompare() ends it, undo(change, row) takes one change back.
const SIGNS = {
  changed: ["~", "It is different"],
  new: ["+", "It is new"],
  gone: ["−", "It is gone"],
  renamed: ["=", "It has another name"],
};
const signOf = (is) => h(`span.sign.${is}`, { title: SIGNS[is][1] }, SIGNS[is][0]);
const fromTo = (words, was, now) =>
  h(
    "span.diff",
    {},
    `${words} `,
    was && h("s", {}, was),
    was && now && " → ",
    now && h("b", {}, now),
    !now && was && " is gone",
    !was && now && " is new",
  );
// What is different in the cell itself: its parameters and its pins
function ownRows({ ports: all, defaults = [] }) {
  const rows = [...defaults.map(([name, was, now]) => fromTo(name, was, now))];
  if (all) {
    for (const pin of all.new) rows.push(fromTo("Pin", "", pin));
    for (const pin of all.gone) rows.push(fromTo("Pin", pin, ""));
    for (const [, was, now] of all.renamed || []) rows.push(fromTo("Pin", was, now));
    if (all.order) rows.push(h("span.diff", {}, "The pins are in another order"));
  }
  return rows;
}
// `name=1u` of the netlist, and its commands: [[name, was, now]], [[was, now]]
function commandRows({ params, lines }) {
  const line = (was, now, ...words) =>
    h(
      "div.change",
      {},
      signOf(was && now ? "changed" : now ? "new" : "gone"),
      h("span.diffs", {}, words),
    );
  return [
    ...params.map(([name, was, now]) => line(was, now, fromTo(name, was, now))),
    ...lines.map(([was, now]) =>
      line(
        was,
        now,
        was && h("span.diff", {}, h("s", {}, was)),
        now && h("span.diff", {}, h("b", {}, now)),
      ),
    ),
  ];
}
// Nets that are of all levels in only one of the two: lines `.global vdd!`
const isGlobal = ([was, now]) => /^\.global /i.test(was || now);
const globalRows = (lines) =>
  commandRows({
    params: [],
    lines: lines.map((both) => both.map((line) => line.replace(/^\.global /i, ""))),
  });

function Changes({ section, list, link }, tell) {
  const nameOf = (one) => one.cell || "The top level";
  const at = (change) =>
    change.path ? [`${change.path}`, change.copies > 1 && ` ×${Words.short(change.copies)}`] : "";
  let now = {}; // what `content` was given

  function element(change, one) {
    const { is, kind } = one;
    const what = { part: one.element };
    const isHere =
      now.part !== undefined &&
      change.definition === now.here &&
      ((now.isBefore && one.was) || one.element) === now.part;
    const diffs = [
      ...Words.changes(one).map((row) =>
        row[0] === "Name" ? h("span.diff", {}, "was ", h("s", {}, one.was)) : fromTo(...row),
      ),
      one.layout && h("span.diff", {}, "Values of the layout (ad, as, pd, ps …)"),
    ];
    const row = h(
      `button.change${isHere ? ".is-shown" : ""}`,
      {
        onclick: () => (is === "gone" ? tell.before(change, what) : tell.go(change.path, what)),
        title: is === "gone" ? "Show where it was" : `Show it in ${change.path || "the top level"}`,
        data: { is, part: one.element },
        "aria-current": isHere ? "true" : undefined,
      },
      signOf(is),
      h("span.what", {}, h("b", {}, one.element), h("span.kind", {}, Words.tag(kind))),
      h(
        "span.diffs",
        {},
        is === "new" || is === "gone" ? h("span.diff", {}, Words.about(one)) : diffs,
      ),
    );
    return now.since && !Words.isSmall(one)
      ? h(
          "div.undoable",
          {},
          row,
          h(
            "button.plain",
            {
              title: `Take this change back, and leave the others`,
              "aria-label": `Take the change of ${one.element} back`,
              onclick: () => tell.undo(change, one),
            },
            icon("undo"),
          ),
        )
      : row;
  }

  function ports(change) {
    const rows = ownRows(change);
    return (
      rows.length > 0 &&
      h(
        "div.change",
        {},
        h("span.sign.changed", {}, "~"),
        h("span.what", {}, "The cell itself"),
        h("span.diffs", {}, rows),
      )
    );
  }

  // A group that stays as the user has left it
  function group(open, key, isOpen, tag, summary, ...children) {
    const body = h(
      tag,
      { open: open.has(key) ? open.get(key) : isOpen },
      h("summary", {}, summary),
      children,
    );
    body.ontoggle = () => open.set(key, body.open);
    return body;
  }

  // Devices of which only the name, or only values of the layout, are different: they are counted,
  // and listed at a click
  function cell(change, open, isOpen) {
    const rows = change.rows.filter((one) => !Words.isSmall(one));
    const small = change.rows.filter(Words.isSmall);
    const n = change.count - small.length;
    const key = `change ${change.cell}`;
    const words = small.every((one) => one.is === "renamed")
      ? "another name only"
      : "another name or other layout values only";
    return group(
      open,
      key,
      isOpen,
      "details.group",
      [
        icon("cell"),
        h("span.name", {}, nameOf(change), change.was && h("small", {}, ` was ${change.was}`)),
        h("span.count", {}, Words.whole(n || small.length)),
      ],
      h(
        "p.foot",
        {},
        link(["Open it"], () => tell.go(change.path)),
        change.cell && h("small", {}, " ", at(change)),
      ),
      ports(change),
      list(key, rows, (one) => element(change, one), 100),
      small.length > 0 &&
        group(
          open,
          `${key} small`,
          false,
          "details",
          `${Words.some(small.length, "element")} with ${words}`,
          list(`${key} small`, small, (one) => element(change, one), 100),
        ),
      change.count > change.rows.length &&
        h(
          "p.hint",
          {},
          `The first ${Words.whole(change.rows.length)} of ${Words.whole(change.count)} are listed.`,
        ),
    );
  }

  // Who it was and why, step by step, in the order in which it was done. (A step that says only who
  // it was says no more than the title)
  function story(newestFirst) {
    const steps = [...newestFirst].reverse();
    const asked = [...new Set(steps.map((one) => one.asked).filter(Boolean))];
    const told = steps.filter(({ title, text }) => text || !Changed.IS_PLAIN.test(title));
    const isMany = steps.length > 1;
    return [
      asked.map((text) => h("p.asked", {}, `“${text}”`)),
      list(
        "story",
        isMany && told.length ? steps : told,
        ({ time, by, title, text }) =>
          h(
            "div.step-of",
            {},
            h("small", {}, Words.clock(time)),
            h(
              "div",
              {},
              h(
                "p",
                {},
                title,
                isMany &&
                  !Changed.IS_PLAIN.test(title) &&
                  by !== "agent" &&
                  h("small", {}, ` ${Changed.WHO[by] || ""}`),
              ),
              text && h("p.hint", {}, text),
            ),
          ),
        8,
      ),
    ];
  }
  // What it is that is listed here
  function top(changes, { deck, draft, since, here }) {
    const { title } = Changed.of({ deck, on: here, draft, since, changes }) || {};
    if (draft && draft.past) {
      return h(
        "div.versions",
        {},
        h("p", {}, h("b", {}, title)),
        story(draft.past.steps),
        h("p.hint", {}, `What was changed then, after ${changes.name}:`),
      );
    }
    if (draft) {
      return [
        h("p", {}, "This is proposed. The netlist does not have it yet."),
        draft.reason && h("p.asked", {}, draft.reason),
      ];
    }
    if (since) {
      return h(
        "div.versions",
        {},
        h("p", {}, h("b", {}, title)),
        since.isAsked && since.steps.length > 0 && h("p.hint", {}, "What has happened since then:"),
        story(since.steps),
      );
    }
    return h(
      "div.versions",
      {},
      h("p", {}, "This netlist, compared with"),
      h(
        "p",
        {},
        h("b", { title: changes.file }, changes.name),
        h("small", {}, ` ${changes.place}`),
      ),
      h(
        "p",
        {},
        link(["Choose another file …"], () => tell.compare()),
        " · ",
        link(["Stop comparing"], () => tell.noCompare()),
      ),
    );
  }

  // `changes`: the answer of the engine, with the `name` and the `place` of the other file.
  // `about`: `{ deck, draft, since }` as the page has them; `open`: which groups are open; `here`:
  // the number of the cell that is open, `part`: what is selected in it, and `isBefore`: in the
  // version before
  return function content(changes, about) {
    now = about;
    const { open, here } = about;
    const { cells, params, lines } = changes;
    const { new: added, gone } = changes;
    const isSame =
      !cells.length && !added.length && !gone.length && !params.length && !lines.length;
    const sum = [
      [cells.length, "different"],
      [added.length, "new"],
      [gone.length, "gone"],
      [changes.same, "the same"],
    ]
      .filter(([n]) => n > 0)
      .map(
        ([n, is], k) =>
          `${k ? Words.whole(n) : Words.some(n, "cell")} ${n === 1 ? "is" : "are"} ${is}`,
      );
    const commands = commandRows({ params, lines: lines.filter((line) => !isGlobal(line)) });
    const globals = globalRows(lines.filter(isGlobal));
    return [
      top(changes, about),
      isSame
        ? h("p.good", {}, icon("ok"), "The circuit is the same.")
        : h("p.sum", {}, `${sum.join(", ")}.`),
      commands.length > 0 && section("Simulation and parameters", commands.length, commands),
      globals.length > 0 && section("Nets of all levels", globals.length, globals),
      cells.map((change) => cell(change, open, cells.length < 7 || change.definition === here)),
      added.length > 0 &&
        section(
          "New cells",
          added.length,
          h(
            "div.chips",
            {},
            added
              .slice(0, 200)
              .map((one) =>
                link(
                  nameOf(one),
                  () => tell.go(one.path),
                  !one.path ? "" : one.copies ? `Used in ${one.path}` : "Nothing uses it",
                ),
              ),
          ),
        ),
      gone.length > 0 &&
        section(
          "Cells that are gone",
          gone.length,
          h(
            "div.chips",
            {},
            gone.slice(0, 200).map((one) => h("span", {}, nameOf(one))),
          ),
        ),
      h(
        "p.hint",
        {},
        "Compared is the circuit, not the text: names of devices and nets, the order of the lines, and other ways to write a number make no difference.",
      ),
    ];
  };
}
