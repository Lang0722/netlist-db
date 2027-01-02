// What has happened to the netlist, in one line above the drawing: who has changed it and why, how
// much is different and where, and what one can do about it. It is there while the agent is at
// work; after that, or after another program, until the person has seen what is different; while
// something is proposed; and while an earlier version is in front, or the comparison with another
// one.
const Changed = (() => {
  const WHO = {
    agent: "by the agent",
    hand: "by hand",
    back: "by hand",
    virtuoso: "by Virtuoso",
    program: "by another program",
  };
  const PICTURES = {
    agent: "spark",
    hand: "hand",
    back: "undo",
    virtuoso: "away",
    program: "file",
    first: "history",
  }; // (dom.js)
  // a title that has only who it was
  const IS_PLAIN = /^(First version here|Changed by |New netlist from )/;
  const SEVERAL = 3; // places that are told one by one
  const BRIEF = 40; // letters: a single parameter or command that is not longer is told itself
  const STEPS = 12;
  // that are told in a tip, and behind the title: the agent can have made hundreds of changes for
  // one question
  const REASONS = 5;

  const when = (time, now) => Words.moment(time, now).replace(/^(?=\d+:)/, "at ");
  const flat = (text) => text.replace(/\s+/g, " ").trim();
  const versionOf = ({ name, time }, now) =>
    name ? `“${name}”` : `the version of ${Words.moment(time, now)}`;
  // Who it was, the one who began first
  const makersOf = (steps) => [
    ...new Set(
      [...steps]
        .reverse()
        .map(({ by }) => WHO[by])
        .filter(Boolean),
    ),
  ];

  // Why: what the person has asked the agent for, or else what has been said of each step. Of a
  // single one it is both
  const reasonOf = ({ asked, title }) =>
    asked ? `“${flat(asked)}”` : IS_PLAIN.test(title) ? "" : title;
  function reasonsOf(steps) {
    const all = [
      ...new Set(
        [
          steps.length === 1 && !IS_PLAIN.test(steps[0].title) && steps[0].title,
          ...[...steps].reverse().map(reasonOf),
        ].filter(Boolean),
      ),
    ];
    return [
      ...all.slice(0, REASONS),
      all.length > REASONS && `and ${Words.whole(all.length - REASONS)} more`,
    ]
      .filter(Boolean)
      .join(" · ");
  }
  // The newest of the steps, one after the other
  const stepWords = ({ time, by, title, text }, now) =>
    [
      `${Words.start(when(time, now))}, ${IS_PLAIN.test(title) ? title : `${WHO[by]}: ${title}`}`,
      text,
    ]
      .filter(Boolean)
      .join("\n");
  function tipOf(all, now) {
    const steps = all.slice(0, STEPS);
    const others = all.length - steps.length;
    return [
      ...new Set(steps.map(({ asked }) => asked && `“${asked}”`)),
      others > 0 && `${Words.some(others, "change")} before these`,
      ...[...steps].reverse().map((one) => stepWords(one, now)),
    ]
      .filter(Boolean)
      .join("\n\n");
  }

  // ------------------------------------------------------------------- how much, and where

  // "4 changes here, 2 in error_amp, a new cell buf and parameter vdd 1.2 → 1.8". `on`: the cell
  // that is open
  function sumOf({ cells, new: added, gone, params, lines }, on) {
    const lineOf = (list, words, what) => {
      const [one = ""] = list.map(words);
      return (
        list.length &&
        (list.length === 1 && one.length <= BRIEF ? one : Words.some(list.length, what))
      );
    };
    const nameOf = ({ cell }) => cell || "the top level";
    const real = cells.filter((one) => one.real > 0);
    const here = real.find((one) => one.definition === on);
    const isNew = added.some((one) => one.definition === on);
    const others = real.filter((one) => one !== here);
    const all = [
      ...(here ? [[here.real, "here"]] : []),
      ...(others.length > SEVERAL
        ? [
            [
              others.reduce((sum, one) => sum + one.real, 0),
              `in ${Words.whole(others.length)} ${here ? "other " : ""}cells`,
            ],
          ]
        : others.map((one) => [one.real, `in ${nameOf(one)}`])),
    ];
    const words = all.map(
      ([n, where], k) => `${k ? Words.whole(n) : Words.some(n, "change")} ${where}`,
    );
    const cellsOf = (list, one, many) =>
      list.length &&
      (list.length > 1 ? `${Words.whole(list.length)} ${many}` : one(nameOf(list[0])));
    if (isNew) words.unshift("This cell is new");
    words.push(
      ...[
        cellsOf(
          added.filter((one) => one.definition !== on),
          (name) => `${isNew ? "another" : "a"} new cell ${name}`,
          `${isNew ? "other " : ""}new cells`,
        ),
        cellsOf(gone, (name) => `the cell ${name} is gone`, "cells are gone"),
        lineOf(params, Words.paramWords, "parameter"),
        lineOf(lines, Words.lineWords, "command"),
      ].filter(Boolean),
    );
    if (!words.length) {
      return cells.length
        ? "Only names, or values of the layout, are different"
        : "The circuit is the same";
    }
    return Words.start(Words.names(words, words.length));
  }
  // All that is different, one after the other, as the list in the panel has it: `[{ change, row
  // }]`, without a `row` for the cell itself. What is only another name, or another value of the
  // layout, is not worth a look
  const placesOf = ({ cells, new: added }) => [
    ...cells.flatMap((change) => [
      ...(change.ports || (change.defaults || []).length ? [{ change }] : []),
      ...change.rows.filter((row) => !Words.isSmall(row)).map((row) => ({ change, row })),
    ]),
    ...added.filter(({ path }) => path).map((change) => ({ change })),
  ];
  // The number of the place where the person is: this part of the cell `on`; -1: at none.
  // `isBefore`: its name is one of the version before
  const placeAt = (places, on, part, isBefore) =>
    part === undefined
      ? -1
      : places.findIndex(
          ({ change, row }) =>
            change.definition === on && row && ((isBefore && row.was) || row.element) === part,
        );
  // The next one from there; `by` -1: the one before. From nowhere it is the first one of the cell
  // `on`, or of all
  function nextPlace(places, k, by, on) {
    if (k >= 0) return (k + by + places.length) % places.length;
    const here = places
      .map(({ change }, n) => (change.definition === on ? n : -1))
      .filter((n) => n >= 0);
    const all = here.length ? here : [...places.keys()];
    return by > 0 ? all[0] : all[all.length - 1];
  }

  // ------------------------------------------------------------------------- the line

  // `about`: what is open in the page, `{ deck: its name, on: the definition of the level, since,
  // draft, changes: if they are of what is drawn }`. The answer is `{ is, picture, title, sum, why,
  // tip, sides, acts }`; undefined: there is nothing to say. `sides`: [words for what it is now,
  // and what each of the two is], if the open cell is different. `against`: for an earlier version,
  // `[what shows its own changes, what shows all since then, is it the second one that is shown]`.
  // `acts`: `{ words, tip, isMain, say }`, and `say` is what the plugin is told then
  function of({ deck, on, since, draft, changes }, now = Date.now()) {
    const act = (words, say, tip, isMain = false) => ({ words, tip, isMain, say });
    const step = (words, what, more, tip, isMain) =>
      act(words, { type: "history", do: what, ...more }, tip, isMain);
    const isHere = changes && changes.cells.some((one) => one.definition === on);
    const sum = changes && sumOf(changes, on);
    const name = changes && changes.name;
    const all = (rest) => ({ ...(sum && { sum }), ...rest });
    // (of a version the list on the left tells it, and how many there are stands between the
    // arrows)
    const isListed = changes && placesOf(changes).length > 0;
    if (draft && draft.past) return ofPast(draft.past);
    if (draft) return ofDraft(draft);
    if (since) return ofSince(since);
    return (
      changes &&
      all({
        is: "compare",
        picture: "compare",
        title: `Compared with ${name}`,
        why: changes.place,
        tip: changes.file,
        sides: isHere && ["Now", `As it is in ${name}`, "As it is in this netlist"],
        acts: [
          act("Stop comparing", { type: "noCompare" }, "Show the netlist without the other one"),
        ],
      })
    );

    function ofPast({ id, was, time, name: own, steps }) {
      const who = makersOf(steps);
      return {
        ...(sum && !isListed && { sum }),
        is: "past",
        picture: "history",
        title: own ? `“${own}”` : Words.start(Words.moment(time, now)),
        why: [Words.names(who, 5), reasonsOf(steps)].filter(Boolean).join(": "),
        tip: tipOf(steps, now),
        against: againstOf(id, was),
        sides: isHere && ["After", `As it was before that: ${name}`, "As it was then"],
        acts: [
          step(
            "Go back to it",
            "back",
            { id },
            "Write this version into the netlist. What came after it stays in the history",
          ),
          step("", "close", {}, "Show the netlist as it is now"),
        ],
      };
    }
    function againstOf(id, was, isNow = false) {
      return [
        { type: "history", do: "show", id, was },
        { type: "history", do: "compare", id, was },
        isNow,
      ];
    }
    function ofDraft({ id, isNew, isDone, isSaved, reason = "" }) {
      if (isSaved) return { is: "done", picture: "ok", title: `${deck} is saved` };
      if (isDone) return { is: "done", picture: "wheel", title: isNew ? "Saving …" : "Applying …" };
      const why = flat(reason.split("\n")[0]);
      const decide = (words, is, tip) => act(words, { type: "decide", id, is }, tip, is);
      if (isNew) {
        return {
          is: "draft",
          picture: "spark",
          title: `${deck} is not saved yet`,
          why,
          tip: reason,
          acts: [
            decide("Save", true, "Write the new netlist"),
            decide("Don't save", false, "Forget it"),
          ],
        };
      }
      return all({
        is: "draft",
        picture: "spark",
        title: `The agent wants to change ${deck}`,
        why,
        tip: reason,
        sides: isHere && [
          "After",
          "The circuit as it is in the netlist",
          "The circuit with this change",
        ],
        acts: [
          decide("Apply", true, "Write this change into the netlist"),
          decide("Don't apply", false, "Leave the netlist as it is"),
        ],
      });
    }
    function ofSince({ id, steps, isAsked, isWork, isNotice, fault, ...base }) {
      const [newest] = steps;
      const who = makersOf(steps);
      const why = reasonsOf(steps);
      const tip = tipOf(steps, now);
      const isMany = steps.length > 1;
      if (isWork) {
        return {
          is: "work",
          picture: "wheel",
          title: `The agent is at work on ${deck}`,
          sum: `${Words.some(steps.length, "change")} until now`,
          why: "What is different is shown when it is done",
          tip,
        };
      }
      const text = step(
        "Text",
        "text",
        { id, isNow: true },
        "The text of the netlist, before and now, side by side",
      );
      const back = (words) =>
        step(
          words,
          "back",
          { id },
          `Make the netlist again what it was ${when(base.time, now)}. This stays in the history, so it can be undone`,
        );
      if (base.of) {
        return {
          ...(sum && !isListed && { sum }),
          is: "compare",
          picture: "history",
          title: "The netlist as it is now",
          why: [Words.names(who, 5), why].filter(Boolean).join(": "),
          tip,
          sides: isHere && ["After", `As it was before: ${versionOf(base, now)}`, "As it is now"],
          acts: [step("", "close", {}, "Show the netlist without these marks")],
        };
      }
      if (isAsked) {
        return {
          ...(sum && !isListed && { sum }),
          is: "compare",
          picture: "history",
          title: `Since ${versionOf(base, now)}`,
          against: againstOf(id, base.was, true),
          why: steps.length
            ? `${Words.some(steps.length, "change")} since then, ${Words.names(who, 5)}${why && `: ${why}`}`
            : "",
          tip,
          sides: isHere && [
            "Now",
            `As it is in ${versionOf(base, now)}`,
            "As it is in this netlist",
          ],
          acts: [
            ...(steps.length ? [back("Go back to it")] : []),
            step("", "close", {}, "Show the netlist as it is now"),
          ],
        };
      }
      const title =
        who.length > 1
          ? `Changed ${Words.names(who, 5)} since ${Words.moment(base.time, now)}`
          : newest.by === "virtuoso"
            ? `New netlist from Virtuoso, ${Words.moment(newest.time, now)}`
            : `Changed ${who[0]} ${when(newest.time, now)}`;
      const line = { picture: who.length > 1 ? "history" : PICTURES[newest.by], title, why, tip };
      const undo = back(isMany ? "Take all back" : "Take it back");
      if (fault) {
        return {
          ...line,
          is: "fault",
          picture: "error",
          title: `${deck} cannot be read now`,
          sum: title,
          why: fault,
          acts: [text, undo],
        };
      }
      if (isNotice) {
        return {
          ...line,
          is: "notice",
          acts: [
            step(
              "Show what is different",
              "compare",
              { id },
              "Compare it with how it was before",
              true,
            ),
            act("", { type: "agree" }, "I know that: hide this line"),
          ],
        };
      }
      return all({
        ...line,
        is: "change",
        sides: isHere && ["Now", `As it was before: ${versionOf(base, now)}`, "As it is now"],
        acts: [
          text,
          undo,
          act(
            "OK",
            { type: "agree" },
            "I have seen it: the marks go away. What was changed stays in the history",
            true,
          ),
        ],
      });
    }
  }

  // The same as nodes of the page. `places`: all that is different, and `k` the one where the
  // person is. `isBefore`: the version before is in front. The page gives the functions of `tell`:
  // say(message), to the plugin; list(), all of it in the panel; step(by), to another place;
  // turn(isBefore)
  function nodesOf(
    { picture, title, sum, why, tip, sides, against, acts = [] },
    { places = [], k = -1, isBefore },
    tell,
  ) {
    const arrow = (by, words, key) =>
      h(
        "button.plain",
        { title: `${words} (${key})`, "aria-label": words, onclick: () => tell.step(by) },
        icon(by > 0 ? "right" : "left"),
      );
    const side = (is, words, title) =>
      h(
        "button.choice",
        { "aria-pressed": String(isBefore === is), title, onclick: () => tell.turn(is) },
        words,
      );
    const isListed = places.length > 0;
    const isAway = isListed && !sides;
    return [
      h(
        "div.said",
        {},
        picture === "wheel" ? h("span.wheel") : icon(picture, `is-${picture}`),
        h("b", { title: tip }, title),
        sum &&
          (isListed
            ? h(
                "button.link.sum",
                { title: `${sum}\nClick: all of them in a list`, onclick: () => tell.list() },
                sum,
              )
            : h("span.sum", { title: sum }, sum)),
        why && h("span.why", { title: tip }, why),
      ),
      h(
        "div.does",
        {},
        isListed &&
          h(
            "span.steps",
            {},
            arrow(-1, "The change before", "P"),
            h(
              "span",
              { title: "All that is different, one after the other" },
              k < 0
                ? Words.whole(places.length)
                : `${Words.whole(k + 1)} of ${Words.whole(places.length)}`,
            ),
            arrow(1, "The next change", "N"),
          ),
        isAway &&
          h(
            "button.answer.second",
            { title: "Go to the first of them (N)", onclick: () => tell.step(1) },
            "Show it",
          ),
        sides &&
          h(
            "span.sides",
            {},
            side(true, "Before", `${sides[1]} (X)`),
            side(false, sides[0], `${sides[2]} (X)`),
          ),
        against &&
          h(
            "span.sides",
            {},
            [
              ["Its changes", "What this version has changed"],
              ["Against now", "What has changed since then"],
            ].map(([words, title], k) =>
              h(
                "button.choice",
                {
                  "aria-pressed": String(against[2] === k > 0),
                  title,
                  onclick: () => against[2] !== k > 0 && tell.say(against[k]),
                },
                words,
              ),
            ),
          ),
        acts.map(({ words, tip: title, isMain, say }) =>
          words
            ? h(
                `button.answer${isMain ? "" : ".second"}`,
                { title, onclick: () => tell.say(say) },
                words,
              )
            : h(
                "button.plain",
                { title, "aria-label": title, onclick: () => tell.say(say) },
                icon("close"),
              ),
        ),
      ),
    ];
  }

  return {
    of,
    sumOf,
    placesOf,
    placeAt,
    nextPlace,
    nodesOf,
    stepWords,
    reasonOf,
    when,
    versionOf,
    WHO,
    PICTURES,
    IS_PLAIN,
  };
})();
