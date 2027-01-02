// The panel on the right: what the selected thing is, and what looks like a mistake in the netlist.
//
// `at` is what is open: { deck, level, drawing, only, selection, group, net, around, checks,
// content, simulation, extra, result,
// changes, since, now, draft, history, ahead }. If there is a `now`, `level` is the one of the
// other version that the netlist is compared with. The page gives the functions of `tell`: go(path,
// what), pick(what), copy(text, words), text(line, file), uses(definition), past(element), table({
// isDeep, filter }), addFile(), leaveFile(path), close(), shown() when another tab is, and
// version(id) shows an earlier one, and those of changes.js and ahead.js. For several things:
// more(what) selects one more or one less, glance(what) lights it, reveal(what) shows its place,
// only() draws
// only what is selected, all() draws all again, virtuoso(), inText(), copyPaths(), and offered(),
// what other plugins do with it.
function Panel(tell) {
  const side = $("side");
  let tab = "properties";
  let isHere = false;
  let at = {};
  let current; // `isHere`: only the checks of the open level; `current`: the check that was picked
  const shown = new Map(); // the lists of which more was asked for, by their key
  let open = new Map();
  // the groups of the changes that are open; how far the lists of the tabs were moved
  let moved = {};

  // ----------------------------------------------------------- small parts

  const link = (text, onclick, title) => h("button.link", { onclick, title }, text);
  const copier = (text, title = "Copy") =>
    h("button.plain", { title, "aria-label": title, onclick: () => tell.copy(text) }, icon("copy"));
  const head = (picture, name, words, path, copy = path && copier(path, "Copy the path")) =>
    h(
      "div.head",
      {},
      h("span.picture", {}, picture),
      h(
        "div",
        {},
        h("h2", { title: name }, name),
        h("p", {}, words),
        path && h("p.path", {}, h("bdi", { title: path }, path), copy),
      ),
    );
  const facts = (rows) =>
    h(
      "dl",
      {},
      rows
        .filter(Boolean)
        .map(([words, value, title]) => [h("dt", { title }, words), h("dd", {}, value)]),
    );
  const section = (title, count, ...children) =>
    h(
      "section",
      {},
      h("h3", {}, title, count !== undefined && h("span.count", {}, Words.whole(count))),
      children,
    );
  // What can be folded stays as the person has left it, also when the netlist is read again.
  // `isOpen`: how it is at first
  const left = new Map();
  const foldable = (node, key, isOpen = false) => {
    node.open = left.get(key) ?? isOpen;
    node.ontoggle = () => left.set(key, node.open);
    return node;
  };
  const fold = (title, ...children) =>
    // (behind it is how many there are)
    foldable(h("details", {}, h("summary", {}, title), children), title.replace(/ \(.*$/, ""));
  const missing = () =>
    link(
      [icon("open"), "Choose the file that has them …"],
      () => tell.addFile(),
      "The program reads it together with this netlist",
    );

  // The rows of a list. What stands behind the names begins at one line: they get the room of the
  // longest of them. If there is nothing but names and values, it is the line at which the values
  // of `facts` begin
  const rowsOf = (nodes) => {
    const all = nodes.map((one) => one.querySelector(".what")).filter(Boolean);
    const least = nodes.some((one) => one.querySelector(".kind, .way")) ? 46 : 90;
    return h(
      "div.rows",
      {
        style: `--names: ${Math.ceil(Math.max(least, ...all.map(({ textContent }) => Schematic.style.measure(textContent, 13) + 1)))}px`,
      },
      nodes,
    );
  };
  // The first rows of a list; the others at a click
  function list(key, rows, make, most = 60) {
    const n = shown.get(key) || most;
    return [
      rowsOf(rows.slice(0, n).map(make)),
      rows.length > n &&
        h(
          "button.more",
          {
            onclick: () => {
              shown.set(key, n * 5);
              render();
            },
          },
          `Show more of ${Words.whole(rows.length)}`,
        ),
    ];
  }
  const row = (props, ...cells) => h("button.row", props, cells);
  const isMore = (event) => event.ctrlKey || event.metaKey || event.shiftKey;
  // The one of a net. Of several that are followed each has its colour, as in the drawing
  const rowOf = (net, props, ...cells) => {
    const sign = tell.signOf(net);
    return row(
      { ...props, style: sign && `--sign: ${sign}`, data: { net, ...(sign && { lit: "" }) } },
      cells,
    );
  };
  const changesOf = Changes({ section, list, link }, tell);
  const ahead = Ahead({ section, list, link }, { ...tell, render: () => render() });

  // ----------------------------------------------------------- properties

  const WAYS = {
    in: ["forward", "input"],
    out: ["back", "output"],
    inout: ["net", "input and output"],
    supply: ["supply", "supply"],
  };
  // `current`: what flows into the pin
  const netRow = (words, net, way, title, shown = net, current) =>
    rowOf(
      net,
      {
        onclick: (event) => (isMore(event) ? tell.more : tell.pick)({ net }),
        title: `${title || `Show the net ${net}`}\nCtrl+click: ${tell.isFollowed(net) ? "stop following it" : "follow it too"}`,
      },
      h("span.what", {}, words),
      way !== undefined &&
        h("span.way", { title: (WAYS[way] || [])[1] }, WAYS[way] ? icon(WAYS[way][0]) : ""),
      h("span.net", {}, shown),
      voltOf(net) !== undefined &&
        h(
          "span.volt",
          { title: `Voltage: ${Words.volts(voltOf(net))}` },
          Words.volts(voltOf(net), 3),
        ),
      current !== undefined &&
        h(
          "span.volt",
          {
            title:
              current === null
                ? "The simulator prints no current of something in it"
                : `Current into this pin: ${Words.amperes(current)}`,
          },
          current === null ? "?" : Words.amperes(current, 3),
        ),
    );

  // ---- the operating point of a simulation

  const voltOf = (net) =>
    (at.level.volts || {})[net] ?? (at.net && at.net.asked === net ? at.net.volts : undefined);
  const sumHint = () =>
    at.level.sum_of !== undefined &&
    h(
      "p.hint",
      {},
      `The currents are the sum of ${Words.whole(at.level.sum_of)} instances that are alike.`,
    );
  // What a block takes: `{ supplies: [[net, current]], sum }`; NaN: something in it is not known
  function supplyOf(e) {
    const supplies =
      at.drawing && e.op && e.op.into
        ? Schematic.supplyOf(e, Schematic.suppliesOf(at.drawing))
        : [];
    return { supplies, sum: supplies.length ? supplies.reduce((sum, [, x]) => sum + x, 0) : NaN };
  }
  // The current of an element in a list, as it stands in the drawing: that of a source has a sign
  function currentOf(e) {
    if (!e.op) return undefined;
    const x = e.op.into ? supplyOf(e).sum : (e.op.id ?? e.op.ic ?? e.op.i);
    return x === undefined || Number.isNaN(x)
      ? undefined
      : e.op.into || (x === e.op.i && e.kind !== "resistor")
        ? x
        : Math.abs(x);
  }
  const isBulk = (kind, e) =>
    // most of it does not flow through the channel
    e.op !== undefined && Schematic.bulkOf(e.op, kind === "pmos") > Math.abs(e.op.id);
  const amps = (x, title) =>
    at.level.volts && h("span.volt", { title }, x === undefined ? "" : Words.amperes(x, 3));
  function pointOf(kind, e) {
    if (!e.op) return undefined;
    const { main, more } = Words.point(kind, e, Schematic.bulkOf(e.op, kind === "pmos"));
    return (
      main.length > 0 &&
      section(
        "Operating point",
        undefined,
        Object.assign(facts(main), { className: "pairs" }),
        more.length > 0 && fold(`More of it (${more.length})`, facts(more)),
        sumHint(),
      )
    );
  }
  // A block, or the level itself with the names that its pins have in it
  function powerOf({ pins, op }, voltsOf) {
    const { supplies, sum } = supplyOf({ pins, op });
    const into = (op && op.into) || [];
    const power = pins.reduce(
      (all, [, net], k) => all + (voltsOf(net) ?? NaN) * (into[k] ?? NaN),
      0,
    );
    if (!supplies.length) return undefined;
    const known = supplies.filter(([, x]) => !Number.isNaN(x));
    return section(
      "Operating point",
      undefined,
      facts([
        [
          "Supply current",
          Number.isNaN(sum) ? "not known" : Words.amperes(sum),
          "What it takes from the power supplies",
        ],
        ...(known.length > 1 || known.length < supplies.length
          ? known.map(([net, x]) => [`from ${net}`, Words.amperes(x)])
          : []),
        !Number.isNaN(power) &&
          !op.shared && [
            "Power",
            Words.amount(Math.abs(power), "W"),
            "What stays in it, and becomes heat",
          ],
      ]),
      sumHint(),
    );
  }

  const withFormula = (text, formula) => [text, h("small", {}, ` = ${formula}`)];
  function valuesOf(kind, element) {
    const { main, more } = Words.values(kind, element);
    const rows = (all) =>
      facts(
        all.map(([words, text, name, formula]) => [
          words,
          formula ? withFormula(text, formula) : text,
          name,
        ]),
      );
    return [
      main.length > 0 && rows(main),
      more.length > 0 && fold(`More values (${more.length})`, rows(more)),
    ];
  }

  const textLink = (line, file) =>
    !at.now &&
    h(
      "p.foot",
      {},
      link([icon("text"), `Show in the netlist, line ${Words.whole(line)}`], () =>
        tell.text(line, file),
      ),
    );
  const checksOf = (test) =>
    at.checks && !at.now
      ? at.checks.rows.filter((c) => c.definition === at.level.definition && test(c))
      : [];
  // What is different in an element of the open level: what it was, and what it is
  const DRAFT = {
    new: "Proposed: a new one",
    gone: "Proposed: it goes away",
    changed: "Proposed",
    renamed: "Proposed: another name",
  };
  function changeOf(kind, name) {
    const cell = tell.changeHere();
    const one =
      cell &&
      cell.rows.find((r) =>
        at.now
          ? r.is !== "new" && (r.was || r.element) === name
          : r.is !== "gone" && r.element === name,
      );
    if (!one) return undefined;
    const rows = Words.changes(one);
    const { draft, now, since } = at;
    const than = at.changes.name;
    const title =
      draft && !draft.past
        ? DRAFT[one.is]
        : one.is === "new"
          ? `Not in ${than}`
          : one.is === "gone"
            ? draft
              ? "Not there any more"
              : "Not in this netlist any more"
            : now
              ? "It is different after that"
              : `Different from ${than}`;
    return h(
      `section.was.${one.is}`,
      {},
      h("h3", {}, title),
      rows.length > 0 &&
        facts(
          rows.map(([words, was, is]) => [
            words,
            [was ? h("s", {}, was) : "nothing", " → ", h("b", {}, is || "nothing")],
          ]),
        ),
      one.layout && h("p.hint", {}, "Other values of the layout (ad, as, pd, ps …)"),
      since &&
        !draft &&
        !Words.isSmall(one) &&
        h(
          "p.foot",
          {},
          link(
            [icon("undo"), "Take it back"],
            () => tell.undo(cell, one),
            "Only this change: the others stay",
          ),
        ),
    );
  }
  // What has happened to it in all versions. It is asked for when somebody opens it
  let isPast = false;
  // (it can still be that of the netlist before)
  const historyHere = () => (at.history && at.history.file === at.file ? at.history : undefined);
  function pastOf(name) {
    const { isOff, versions: all = [] } = historyHere() || {};
    if (at.now || at.draft || isOff || all.length < 2) return undefined;
    const place = h("div.rows", {});
    const body = h(
      "details",
      { open: isPast, id: "past" },
      h("summary", {}, "What has happened to it"),
      place,
    );
    const fill = () => {
      place.replaceChildren(h("p.hint", {}, "…"));
      tell
        .past(name)
        .then((answer) => place.replaceChildren(...Versions.ofElement(answer, tell.version)));
    };
    if (isPast) fill();
    body.ontoggle = () => {
      if (isPast !== body.open) {
        isPast = body.open;
        if (isPast) fill();
      }
    };
    return body;
  }
  // (no new line between a number and its unit)
  const tied = (text) => String(text || "").replace(/(\d) (?=[a-zµΩ]{1,3}\b|[µΩ])/gi, "$1\u00a0");
  const card = (c) =>
    h(
      `div.card.${c.level}`,
      {},
      icon(c.level),
      h("div", {}, h("b", {}, c.title), h("p", {}, tied(c.more))),
    );

  // The transistors that have to match a transistor: the ratios of the widths, and the sizes
  function matchesOf(name) {
    return (at.level.matches || [])
      .filter(({ branches }) => branches.some(({ names }) => names.includes(name)))
      .map((one) => {
        const { title, branches } = Words.match(one);
        const currents = branches.map(([names]) =>
          names.reduce((sum, n) => sum + (currentOf(partOf(n) || {}) ?? NaN), 0),
        );
        const first = currents[0];
        return section(
          title,
          undefined,
          rowsOf(
            branches.map(([names, ratio, isWrong], k) =>
              h(
                "button.row.branch",
                {
                  onclick: () => tell.pick({ part: names[0] }),
                  "aria-current": names.includes(name) ? "true" : undefined,
                  title: names.join(", "),
                },
                h(
                  "span.what",
                  {},
                  names[0],
                  names.length > 1 && h("small", {}, ` + ${names.length - 1}`),
                ),
                h("span.kind", {}, ratio),
                !Number.isNaN(currents[k]) && amps(currents[k], "Current in the simulation"),
                h(
                  `span.net${isWrong ? ".wrong" : ""}`,
                  {},
                  briefOf(names[0]),
                  one.kind === "mirror" &&
                    k > 0 &&
                    first > 0 &&
                    !Number.isNaN(currents[k]) &&
                    ` · ${+(currents[k] / first).toPrecision(3)} × the current`,
                ),
              ),
            ),
          ),
        );
      });
  }
  const partOf = (name) => at.level.elements.find((one) => one.name === name);
  const briefOf = (name) => {
    const e = partOf(name);
    return e ? Words.brief(Schematic.kindOf(e), e) : "";
  };
  const tipOf = (kind, e) =>
    [Words.start(Words.kind(kind)), kind !== "block" && Words.brief(kind, e)]
      .filter(Boolean)
      .join(", "); // (the list can be too narrow for all of it)
  // An element in a list: its tag, its cell or its sizes, and its current
  const cellsOf = (kind, e) => [
    h("span.what", {}, e.name),
    h("span.kind", {}, Words.tag(kind)),
    h(
      "span.net",
      {},
      kind === "block"
        ? e.cell || `${e.model || "its cell"} is missing`
        : Words.brief(kind, e) || e.model || Words.kind(kind),
    ),
    amps(
      ...(isBulk(kind, e)
        ? [Schematic.bulkOf(e.op, kind === "pmos"), "Through its bulk"]
        : [
            currentOf(e),
            kind === "block" ? "What it takes from the power supplies" : "Its current",
          ]),
    ),
  ];

  function element(name) {
    const e = partOf(name);
    if (!e) return level();
    const kind = Schematic.kindOf(e);
    const path = at.level.path ? `${at.level.path}.${name}` : name;
    const isTop = path === e.cell;
    const mine = checksOf((c) => c.element === name);
    const chosen = new Set(at.group);
    const mates = at.level.elements.filter((one) => one !== e && chosen.has(one.name));
    const netsOf = (one) =>
      (one.pins || [])
        .map(([, net]) => net)
        .sort()
        .join(" ");
    const isArray = mates.some((one) => netsOf(one) !== netsOf(e));
    const together =
      mates.length > 0 &&
      section(
        "Drawn together with",
        mates.length,
        h(
          "p.hint",
          {},
          isArray
            ? "They are alike, and each one is on its own bits of the buses."
            : "They are alike and have the same connections.",
        ),
        h(
          "div.chips",
          {},
          mates.slice(0, 60).map((one) => link(one.name, () => tell.pick({ part: one.name }))),
          mates.length > 60 && `… and ${mates.length - 60} more`,
        ),
      );
    if (kind !== "block") {
      return [
        head(
          Symbols.sample(kind),
          name,
          [Words.start(Words.kind(kind)), e.model || e.cell ? ` · ${e.model || e.cell}` : ""],
          path,
        ),
        changeOf(kind, name),
        mine.map(card),
        valuesOf(kind, e),
        pointOf(kind, e),
        matchesOf(name),
        section(
          "Connections",
          undefined,
          rowsOf(e.pins.map(([pin, net]) => netRow(Words.pin(kind, pin), net))),
        ),
        together,
        pastOf(name),
        textLink(e.line, e.file),
      ];
    }
    return [
      head(
        Symbols.sample("block"),
        name,
        [isTop ? "Top cell" : "Block", isTop ? "" : ` · cell ${e.cell || e.model || "?"}`],
        path,
      ),
      e.cell &&
        h(
          "p",
          {},
          h(
            "button.big",
            { onclick: () => tell.into(name) },
            icon("into"),
            "Go in",
            h("kbd", {}, "E"),
          ),
        ),
      changeOf(kind, name),
      mine.map(card),
      !e.cell &&
        h(
          "p",
          {},
          h(
            "button.big",
            { onclick: () => tell.addFile() },
            icon("open"),
            "Choose the file that has its cell …",
          ),
        ),
      e.cell && facts([["Transistors inside", Words.whole(e.mosfets)]]),
      e.op && powerOf(e, voltOf),
      Object.keys({ ...e.given, ...(e.cell ? {} : e.params) }).length > 0 &&
        section("Values given to it", undefined, valuesOf(kind, e)),
      (e.pins || []).length > 0 &&
        section(
          "Pins",
          e.pins.length,
          list(`pins ${path}`, e.pins, ([pin, net, way], k) =>
            netRow(
              pin,
              net,
              way || "",
              undefined,
              net,
              e.op && e.op.into ? e.op.into[k] : undefined,
            ),
          ),
        ),
      together,
      pastOf(name),
      e.line && textLink(e.line, e.file),
    ];
  }

  // The open level: the cell, its pins, and what is in it
  function level() {
    const { level: open } = at;
    const isTop = open.path === open.top;
    const name = open.path ? open.path.split(".").pop() : at.deck;
    const values = Words.parameters(open);
    const isUsed = open.path && !isTop;
    const kinds = open.elements.map((e) => [Schematic.kindOf(e), e]);
    const blocks = kinds.filter(([kind]) => kind === "block");
    const devices = kinds.filter(([kind]) => kind !== "block");
    const rows = (key, all) =>
      list(`${key} ${open.path}`, all, ([kind, e]) =>
        row(
          {
            onclick: (event) => (isMore(event) ? tell.more : tell.pick)({ part: e.name }),
            ondblclick: () => tell.into(e.name),
            title: `${tipOf(kind, e)}\nCtrl+click: select it too`,
            data: { part: e.name },
          },
          cellsOf(kind, e),
        ),
      );
    const copies = open.copies;
    return [
      head(
        Symbols.sample("block"),
        isTop ? open.cell : name,
        open.path
          ? [!isTop ? `Cell ${open.cell}` : copies ? "Top cell" : "Cell that nothing uses"]
          : "Top level",
        open.path && !isTop && open.path,
      ),
      facts([
        ["Transistors", Words.whole(open.mosfets)],
        isUsed && [
          `Used in the ${open.top ? "file" : "chip"}`,
          copies === 0 ? "nowhere" : copies === 1 ? "once" : `${Words.whole(copies)} times`,
        ],
      ]),
      isUsed && fold("Where it is used", uses(open)),
      open.op &&
        powerOf({ pins: open.ports.map(([pin, , way]) => [pin, pin, way]), op: open.op }, voltOf),
      made(open),
      matching(open),
      !open.path && simulation(),
      values.length > 0 &&
        section(
          "Values",
          undefined,
          facts(
            values.map(([name, text, isDefault, number]) => [
              name,
              [
                number === undefined ? text : withFormula(Words.amount(number), text),
                isDefault && h("small", {}, " default"),
              ],
            ]),
          ),
        ),
      open.ports.length > 0 &&
        section(
          isTop ? "Pins" : "Pins, and their nets one level up",
          open.ports.length,
          list(`ports ${open.path}`, open.ports, ([pin, above, way], k) =>
            netRow(
              pin,
              pin,
              way,
              above ? `${pin} is the net ${above}` : `Show the net ${pin}`,
              above ? above.split(".").pop() : (WAYS[way] || [])[1] || "pin",
              open.op ? open.op.into[k] : undefined,
            ),
          ),
        ),
      open.count > open.elements.length
        ? h(
            "p.hint",
            {},
            `${Words.whole(open.count)} elements: too many to list. Find one by its name.`,
          )
        : [
            blocks.length > 0 && section("Blocks", blocks.length, rows("blocks", blocks)),
            devices.length > 0 && section("Devices", devices.length, rows("devices", devices)),
          ],
      h(
        "p.foot",
        {},
        link([icon("table"), "All sizes in a table"], () =>
          tell.table({ isDeep: undefined, filter: "" }),
        ),
      ),
      open.line && textLink(open.line, open.file),
    ];
  }

  // The models in the level and in all that is below it. (Once it was opened, it is open in each
  // level)
  let isMade = false;
  const ORDER = [
    "nmos",
    "pmos",
    "mosfet",
    "npn",
    "pnp",
    "bjt",
    "jfet",
    "diode",
    "resistor",
    "capacitor",
    "inductor",
  ];
  const rank = ({ kind }) => ORDER.indexOf(kind) + 1 || 99;
  function made(open) {
    if (!at.content || !at.content.rows.length) return undefined;
    const rows = [...at.content.rows].sort((a, b) => rank(a) - rank(b) || b.count - a.count);
    const node = h(
      "details",
      { open: isMade, id: "made" },
      h("summary", {}, `What it is made of${at.content.cells ? ", with all levels below" : ""}`),
      list(
        `made ${open.path}`,
        rows,
        ({ kind, model, count }) =>
          row(
            {
              onclick: () =>
                tell.table({ isDeep: true, filter: model ? `model=${model}` : Words.kind(kind) }),
              title: "Show them in a table",
            },
            h("span.what", {}, model || Words.start(Words.kind(kind))),
            h("span.kind", {}, model ? Words.tag(kind) : ""),
            h("span.net", {}, Words.whole(count)),
          ),
        30,
      ),
    );
    node.ontoggle = () => (isMade = node.open);
    return node;
  }

  // The current mirrors and differential pairs of the level
  let isMatching = false;
  function matching({ path, matches = [] }) {
    if (!matches.length) return undefined;
    const node = h(
      "details",
      { open: isMatching, id: "matching" },
      h("summary", {}, "Current mirrors and pairs"),
      list(
        `matching ${path}`,
        matches,
        (one) => {
          const { title, tag, names, ratio, branches } = Words.match(one);
          return row(
            { onclick: () => tell.pick({ part: branches[0][0][0] }), title: `${title}: ${names}` },
            h("span.what", {}, names),
            h("span.kind", {}, tag),
            h(`span.net${branches.some(([, , isWrong]) => isWrong) ? ".wrong" : ""}`, {}, ratio),
          );
        },
        30,
      ),
    );
    node.ontoggle = () => (isMatching = node.open);
    return node;
  }

  // What the netlist simulates
  function simulation() {
    const {
      analyses = [],
      measures = [],
      params = [],
      temperatures = [],
      libraries = [],
    } = at.simulation || {};
    const at_ =
      ({ line, file }) =>
      () =>
        tell.text(line, file);
    if (!analyses.length && !measures.length && !params.length && !libraries.length) {
      return undefined;
    }
    const rows = (key, all, wordsOf) =>
      list(
        key,
        all,
        (one) => {
          const [what, how] = wordsOf(one);
          return row(
            { onclick: at_(one), title: one.name ? "Show it in the netlist" : one.text },
            h("span.what", {}, what),
            h("span.net", {}, how),
          );
        },
        12,
      );
    const corners = libraries.map((one) => [
      "Library",
      link(Words.corner(one), at_(one), one.library),
      "The section of the library: the corner of the process",
    ]);
    return [
      analyses.length + corners.length > 0 &&
        section(
          "Simulation",
          undefined,
          rows("analyses", analyses, (one) => Words.analysis(one.text)),
          facts([
            ["Temperature", temperatures.map((t) => Words.amount(t, "°C")).join(", ")],
            ...corners,
          ]),
        ),
      params.length > 0 &&
        section(
          "Parameters",
          params.length,
          rows("params", params, ({ name, text }) => [name, text]),
        ),
      measures.length > 0 &&
        section(
          "Measures",
          measures.length,
          rows("measures", measures, (one) => Words.measure(one.text)),
        ),
    ];
  }

  function uses(open) {
    const place = h("div.rows", {}, "…");
    tell.uses(open.definition).then((answer) =>
      place.replaceChildren(
        ...(answer.rows || []).map((use) =>
          row(
            {
              onclick: () => tell.go(use.path, { part: use.name }),
              title: use.path || "top level",
            },
            h("span.what", {}, use.name),
            h(
              "span.net",
              {},
              use.cell ? `in ${use.cell}` : "at the top level",
              use.copies !== 1 &&
                h("small", {}, use.copies ? ` ×${Words.short(use.copies)}` : ", not used"),
            ),
          ),
        ),
        ...(answer.total > (answer.rows || []).length
          ? [h("p.hint", {}, `… of ${Words.whole(answer.total)}`)]
          : []),
      ),
    );
    return place;
  }

  // -------------------------------------------------------- several things

  const unfolded = new Set(); // the elements of the selection that are open, by their names
  function group() {
    const { level: open, selection, around: told, only } = at;
    const chosen = new Set(at.group);
    const elements = open.elements.filter((e) => chosen.has(e.name));
    const nets = Picked.netsOf(selection);
    const n = elements.length + nets.length;
    const isAlone =
      only && only.names.length === elements.length && only.names.every((name) => chosen.has(name));
    const isWhole = !Only.isLarge(open);
    const button = (words, key, onclick, cls = "") =>
      h(`button.big${cls}`, { onclick }, words, key && h("kbd", {}, key));
    const words = [
      elements.length > 0 && Words.kinds(elements.map((e) => Schematic.kindOf(e))),
      nets.length > 0 && Words.some(nets.length, "net"),
    ]
      .filter(Boolean)
      .join(" · ");
    const offers = tell.offered();
    return [
      head(
        icon("part"),
        `${Words.whole(n)} selected`,
        words,
        open.path || "Top level",
        h(
          "button.plain",
          {
            title: "Copy their paths, one in each line",
            "aria-label": "Copy their paths",
            onclick: () => tell.copyPaths(),
          },
          icon("copy"),
        ),
      ),
      h(
        "div.acts",
        {},
        isAlone
          ? isWhole && button("Show all", "O", () => tell.all())
          : button("Show only these", only ? "" : "O", () => tell.only()),
        !at.now && button("Virtuoso", "V", () => tell.virtuoso(), ".second"),
      ),
      elements.length > 0 &&
        section("Selected", elements.length, list(`group ${open.path}`, elements, memberOf)),
      nets.length > 0 &&
        section("Selected nets", nets.length, rowsOf(nets.map((net) => endOf(net, undefined, "")))),
      told && !told.error ? betweenOf(elements, told.nets, new Set(nets)) : [],
      !at.now &&
        h(
          "p.foot",
          {},
          link([icon("text"), "Show in the netlist"], () => tell.inText()),
        ),
      offers.map(([title, onclick]) => h("p.foot", {}, link([icon("spark"), title], onclick))),
    ];
  }
  // One of the selected elements. It opens in its place, so that nothing else gets lost
  function memberOf(e) {
    const kind = Schematic.kindOf(e);
    const what = { part: e.name };
    const content = h("div.member");
    const out = h(
      "button.plain",
      {
        title: "Take it out of the selection",
        "aria-label": `Take ${e.name} out of the selection`,
        onclick: (event) => {
          event.preventDefault();
          tell.more(what);
        },
      },
      icon("close"),
    );
    const fill = () =>
      content.replaceChildren(
        ...[
          valuesOf(kind, e),
          pointOf(kind, e),
          rowsOf(
            (e.pins || []).map(([pin, net, way]) =>
              endOf(net, kind === "block" ? way : undefined, net, Words.pin(kind, pin)),
            ),
          ),
          kind === "block" && e.cell && link([icon("into"), "Go in"], () => tell.into(e.name)),
        ]
          .flat(9)
          .filter(Boolean),
      );
    const node = h(
      "details",
      {
        open: unfolded.has(e.name),
        data: { part: e.name },
        onmouseenter: () => tell.glance(what),
        onmouseleave: () => tell.glance(),
      },
      h("summary.row", { title: tipOf(kind, e) }, cellsOf(kind, e), out),
      content,
    );
    if (node.open) fill();
    node.ontoggle = () => {
      if (node.open === unfolded.has(e.name)) return;
      if (!node.open) return void unfolded.delete(e.name);
      unfolded.add(e.name);
      fill();
      tell.reveal(what);
    };
    return node;
  }
  // A net on them. A click selects it as well, and the next one takes it out again, as it does with
  // one that is lit already. `where`: what it leads to
  function endOf(net, way, where, words = net, title = where) {
    const isChosen = Picked.netsOf(at.selection).includes(net) || tell.isFollowed(net);
    return rowOf(
      net,
      {
        onclick: () => tell.more({ net }),
        onmouseenter: () => tell.glance({ net }),
        onmouseleave: () => tell.glance(),
        "aria-pressed": String(isChosen),
        title: [
          title,
          isChosen ? "Click: take it out of the selection" : "Click: select this net too",
        ]
          .filter(Boolean)
          .join("\n"),
      },
      h("span.what", {}, words),
      way !== undefined &&
        h("span.way", { title: (WAYS[way] || [])[1] }, WAYS[way] ? icon(WAYS[way][0]) : ""),
      h("span.net", {}, where),
      voltOf(net) !== undefined &&
        h(
          "span.volt",
          { title: `Voltage: ${Words.volts(voltOf(net))}` },
          Words.volts(voltOf(net), 3),
        ),
    );
  }
  // How the elements are connected with each other, and with the rest of the level. `all`: the nets
  // on them, as the engine tells them (its question `around`)
  function betweenOf(elements, all, chosen) {
    const on = new Map();
    const pins = new Set(at.level.ports.map(([pin]) => pin));
    const supplied = new Set(
      at.drawing
        ? at.drawing.supplies.flatMap(({ net }) => at.drawing.buses.get(net) || [net])
        : [],
    );
    for (const e of elements) {
      for (const [, net] of e.pins || []) on.set(net, (on.get(net) || new Set()).add(e.name));
    }
    const nets = all.filter(({ net, mine }) => mine > 0 || !chosen.has(net));
    const isSupply = ({ net, way }) => way === "supply" || supplied.has(net);
    const others = nets.filter((one) => !isSupply(one));
    const leadsOut = ({ net, others }) => others > 0 || pins.has(net);
    const awayOf = ({ net, others: n, names }) =>
      [
        pins.has(net) && "a pin of this cell",
        n > 0 &&
          Words.names(
            n > names.length ? [...names, ...Array(n - names.length).fill("")] : names,
            Math.min(4, names.length + 1),
          ),
      ]
        .filter(Boolean)
        .join(", ");
    const rows = (key, those, wordsOf, wayOf = () => undefined) =>
      list(
        `${key} ${at.level.path}`,
        asBuses(those, (one) => `${wordsOf(one)}\t${wayOf(one)}`),
        (one) =>
          endOf(
            one.bus || one.net,
            wayOf(one),
            wordsOf(one),
            undefined,
            one.names.length > 3
              ? `${one.names.join(", ")}${one.others > one.names.length ? " …" : ""}`
              : wordsOf(one),
          ),
        30,
      );
    const inside = others.filter((one) => !leadsOut(one) && one.mine > 1);
    const outside = others.filter(leadsOut);
    const ends = others.filter((one) => !leadsOut(one) && one.mine < 2);
    const feeds = nets.filter(isSupply);
    return [
      inside.length > 0 &&
        section(
          "Only between them",
          inside.length,
          rows("inside", inside, ({ net }) => Words.names([...on.get(net)], 4)),
        ),
      outside.length > 0 &&
        section(
          "To the rest of the circuit",
          outside.length,
          rows("outside", outside, awayOf, ({ way }) => way || ""),
        ),
      ends.length > 0 &&
        section(
          "With nothing else on it",
          ends.length,
          rows("ends", ends, ({ net }) => [...(on.get(net) || [])].join(", ")),
        ),
      feeds.length > 0 && facts([["Supplies", feeds.map(({ net }) => net).join(", ")]]),
    ];
  }
  // The nets of a bus as one, where they are alike in all that `keyOf` tells of a net
  function asBuses(nets, keyOf) {
    const by = new Map(nets.map((one) => [one.net, one]));
    for (const [bus, bits] of at.drawing ? at.drawing.buses : []) {
      const first = by.get(bits[0]);
      if (!first || !bits.every((bit) => by.has(bit) && keyOf(by.get(bit)) === keyOf(first))) {
        continue;
      }
      for (const bit of bits.slice(1)) by.delete(bit);
      by.set(bits[0], { ...first, bus });
    }
    return [...by.values()];
  }

  // ------------------------------------------------------------------ a net

  const ENDS = [
    ["drives", "Drains, sources, supplies"],
    ["gates", "Gates"],
    ["passives", "Resistors, capacitors, diodes"],
    ["bulks", "Bulks"],
    ["unknowns", "Blocks without a cell"],
  ];
  function net(name) {
    const bits = (at.drawing && at.drawing.buses.get(name)) || [];
    const full = tell.nameOf(name);
    if (bits.length) {
      return [
        head(icon("net"), name, `Bus of ${bits.length} nets`),
        section(
          "Its nets",
          bits.length,
          list(`bits ${name}`, bits, (bit) => netRow(bit, bit)),
        ),
      ];
    }
    const answer = at.net && at.net.asked === name ? at.net : undefined;
    const mine = checksOf((c) => c.net === name);
    const top = [head(icon("net"), name, "Net", full), mine.map(card)];
    if (!answer) return top;
    if (answer.error) return [...top, h("p.hint", {}, answer.error)];
    const { counts, kind, home } = answer;
    const sum = ENDS.reduce((all, [key]) => all + counts[key], 0);
    const isAbove =
      (kind === "net" && home !== at.level.path) || (kind === "pin" && home !== at.level.path);
    const about =
      kind === "ground"
        ? "The ground, node 0 of the simulator: it is the same in all levels."
        : kind === "global"
          ? "A global net: it has this name in all levels."
          : isAbove && home.length < at.level.path.length
            ? [
                "It comes from above: ",
                link(answer.name, () => tell.go(home, { net: answer.name }), "Go there"),
                ` in ${home ? home.split(".").pop() : "the top level"}.`,
              ]
            : "";
    return [
      ...top,
      about && h("p.about", {}, about),
      facts([
        voltOf(name) !== undefined && [
          "Voltage",
          h("span.volt", {}, Words.volts(voltOf(name))),
          "At the operating point",
        ],
        ["Connections", `${Words.whole(sum)}, in all levels`],
      ]),
      ENDS.filter(([key]) => counts[key] > 0).map(([key, title]) =>
        section(
          title,
          counts[key],
          byPlace(key, answer.ends[key]),
          counts[key] > answer.ends[key].length &&
            h("p.hint", {}, `The first ${answer.ends[key].length} are listed.`),
        ),
      ),
    ];
  }

  // The pins on a net, under the block that has them
  function byPlace(key, ends) {
    const places = new Map();
    for (const end of ends) places.set(end.path, [...(places.get(end.path) || []), end]);
    const isBelow = (path) => !at.level.path || path.startsWith(at.level.path + ".");
    const inside = (path) =>
      at.level.path && isBelow(path) ? path.slice(at.level.path.length + 1) : path;
    const order = [...places].sort(([a], [b]) => (b === at.level.path) - (a === at.level.path));
    return order.map(([path, all]) =>
      h(
        "div.place",
        {},
        h(
          "p.where",
          { title: path || "top level" },
          path === at.level.path
            ? "in this level"
            : isBelow(path)
              ? `inside ${inside(path)}`
              : `in ${path || "the top level"}`,
          path !== at.level.path && all[0].cell && h("small", {}, ` ${all[0].cell}`),
        ),
        rowsOf(
          all.map((end) =>
            row(
              {
                onclick: () => tell.go(end.path, { part: end.name }),
                title: `Go to ${end.path ? end.path + "." : ""}${end.name}`,
              },
              h("span.what", {}, end.name),
              h("span.kind", {}, Words.tag(end.kind)),
              h("span.net", {}, Words.pin(end.kind, end.pin).toLowerCase()),
            ),
          ),
        ),
      ),
    );
  }

  // --------------------------------------------------------------- checks

  const TITLES = {
    no_file: "Files that are missing",
    no_cell: "Cells that are missing",
    pin_count: "Wrong number of pins",
    no_model: "Device models that are missing",
    size: "Sizes that fit no model",
    no_driver: "Nets that nothing drives",
    open_gate: "Open gates",
    open_bulk: "Open bulks",
    open_input: "Open inputs",
    wrong_bulk: "Bulks on the wrong supply",
    bulk_current: "Bulks that conduct",
    saturation: "Not in saturation",
    matching: "Mirrors and pairs that do not match",
    text: "Other problems",
    one_end: "Devices with an open end",
    unused: "Pins that are not used",
    models: "About this netlist",
  };
  function checks() {
    if (!at.checks) return [h("p.hint", {}, "Checking …")];
    const all = at.checks;
    const here = all.rows.filter((c) => c.definition === (at.now || at.level).definition);
    const rows = isHere ? here : all.rows;
    const total = all.errors + all.warnings + all.notes;
    const groups = new Map();
    for (const c of rows) {
      groups.set(`${c.level} ${c.kind}`, [...(groups.get(`${c.level} ${c.kind}`) || []), c]);
    }
    const choice = (words, n, is) =>
      h(
        "button.choice",
        {
          "aria-pressed": String(isHere === is),
          onclick: () => {
            isHere = is;
            render();
          },
        },
        words,
        h("span.count", {}, Words.whole(n)),
      );
    return [
      h(
        "div.choices",
        {},
        choice("Whole netlist", total, false),
        choice("This cell", here.length, true),
      ),
      all.errors + all.warnings === 0 && h("p.good", {}, icon("ok"), "No mistakes were found."),
      [...groups].map(([key, list_]) => {
        const [level, kind] = key.split(" ");
        return foldable(
          h(
            "details.group",
            { data: { kind } },
            h(
              "summary",
              {},
              icon(level, level),
              h("span", {}, TITLES[kind] || TITLES.text),
              h("span.count", {}, Words.whole(list_.length)),
            ),
            /^no_(cell|file|model)$/.test(kind) && h("p.foot", {}, missing()),
            list(key, list_, checkRow, 40),
          ),
          `checks ${key}`,
          level !== "note",
        );
      }),
      !isHere &&
        total > all.rows.length &&
        h(
          "p.hint",
          {},
          `The first ${Words.whole(all.rows.length)} of ${Words.whole(total)} are listed.`,
        ),
      at.extra &&
        at.extra.length > 0 &&
        section(
          "Also read, for what is missing",
          undefined,
          h(
            "div.rows",
            {},
            at.extra.map((file) =>
              h(
                "div.row",
                { title: file },
                h("span.what", {}, file.split("/").pop()),
                h(
                  "button.plain",
                  {
                    title: "Read the netlist without this file",
                    "aria-label": "Leave it out",
                    onclick: () => tell.leaveFile(file),
                  },
                  icon("close"),
                ),
              ),
            ),
          ),
        ),
      h(
        "p.hint",
        {},
        `What is checked: files, cells and models that are missing, wrong numbers of pins, open gates, inputs and bulks, nets that nothing drives, bulks on the wrong supply, and current mirrors and differential pairs whose transistors do not match${at.result ? "; and in the simulation, mirrors and pairs that are not in saturation, and bulks that conduct" : ""}. It does not replace LVS or ERC.`,
      ),
    ];
  }
  function checkRow(c) {
    const place = c.cell
      ? [`in ${c.cell}`, c.copies > 1 && ` ×${Words.short(c.copies)}`]
      : c.path === ""
        ? "at the top level"
        : c.file
          ? `${c.file.split("/").pop()}, line ${c.line}`
          : "";
    return h(
      "button.check",
      {
        onclick: () => pickCheck(c),
        "aria-current": c === current ? "true" : undefined,
        title: isDrawn(c)
          ? `Show it in ${c.path || "the top level"}`
          : c.file
            ? "Show its line in the netlist"
            : undefined,
      },
      h("b", {}, c.title),
      h("span", {}, tied(c.more)),
      h("small", {}, place),
    );
  }
  // (else it is about the text: a line that was skipped, a file that is missing)
  const isDrawn = (c) => c.path !== undefined && Boolean(c.element || c.net);
  function pickCheck(c) {
    current = c;
    if (isDrawn(c)) tell.go(c.path, c.element ? { part: c.element } : { net: c.net }, c);
    else if (c.file) tell.text(c.line, c.file);
    render();
  }

  // ------------------------------------------------------------------- all

  // (a list that was moved stays where it is when only its content is new)
  function render() {
    if (!at.level) return void side.replaceChildren();
    if (tab === "changes" && !at.changes) tab = "properties";
    const body = side.querySelector(".body");
    const was = body && body.dataset.key === keyOf() ? body.scrollTop : 0;
    if (body) moved[body.dataset.tab] = body.scrollTop;
    const worst = !at.checks
      ? ""
      : at.checks.errors
        ? "error"
        : at.checks.warnings
          ? "warning"
          : "";
    const tabOf = (id, words, picture, extra) =>
      h(
        "button.tab",
        { role: "tab", title: words, "aria-selected": String(tab === id), onclick: () => show(id) },
        icon(picture),
        h("span.word", {}, words),
        extra,
      );
    const { selection, changes, deck, draft, since, now } = at;
    const content =
      tab === "checks"
        ? checks()
        : tab === "changes"
          ? changesOf(changes, {
              open,
              deck,
              draft,
              since,
              here: (now || at.level).definition,
              part: selection && selection.part,
              isBefore: now !== undefined,
            })
          : tab === "ahead"
            ? ahead.content(at.ahead)
            : !selection
              ? level()
              : Picked.isGroup(selection)
                ? group()
                : selection.part !== undefined
                  ? element(selection.part)
                  : net(selection.net);
    if (!Picked.isGroup(selection)) unfolded.clear();
    side.replaceChildren(
      h(
        "div.tabs",
        { role: "tablist" },
        tabOf("properties", "Properties", "note"),
        tabOf(
          "checks",
          "Checks",
          "checks",
          at.checks &&
            at.checks.errors + at.checks.warnings > 0 &&
            h(`span.count.${worst}`, {}, Words.short(at.checks.errors + at.checks.warnings)),
        ),
        changes && tabOf("changes", "Changes", "compare"),
        (tab === "ahead" ||
          (at.ahead && (at.ahead.missing || at.ahead.count + at.ahead.unsaved.length > 0))) &&
          tabOf(
            "ahead",
            "Virtuoso",
            "away",
            at.ahead && at.ahead.count > 0 && h("span.count", {}, Words.whole(at.ahead.count)),
          ),
        h(
          "button.plain",
          {
            title: "Close the panel",
            "aria-label": "Close the panel",
            onclick: () => tell.close(),
          },
          icon("close"),
        ),
      ),
      h("div.body", { data: { key: keyOf(), tab } }, content),
    );
    fitTabs();
    side.querySelector(".body").scrollTop = tab === "properties" ? was : moved[tab] || 0;
    // (the one that is in front now has to be seen)
    const mark = tab === "changes" && side.querySelector(".is-shown");
    const said = mark && JSON.stringify([tab, (now || at.level).path, mark.dataset.part]);
    if (mark && said !== seen) mark.scrollIntoView({ block: "nearest" });
    seen = said;
  }
  let seen;
  // In a narrow panel only the tab that is open has its name, and the others have a picture
  function fitTabs() {
    const tabs = side.querySelector(".tabs");
    if (!tabs) return;
    tabs.classList.remove("tight");
    if (tabs.scrollWidth > tabs.clientWidth) tabs.classList.add("tight");
  }
  new ResizeObserver(fitTabs).observe(side);
  const keyOf = () =>
    tab === "properties"
      ? JSON.stringify([at.level.path, Picked.isGroup(at.selection) ? "group" : at.selection])
      : tab;
  function show(id) {
    tab = id;
    render();
    tell.shown();
  }
  return {
    show,
    tab: () => tab,
    update(next) {
      at = next;
      render();
    },
    line: ahead.line,
    reset() {
      shown.clear();
      left.clear();
      open = new Map();
      current = undefined;
      isHere = false;
      moved = {};
      ahead.reset();
      if (tab === "ahead") tab = "properties";
    },
  };
}
