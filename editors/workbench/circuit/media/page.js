// The page around the drawing: buttons, the path, find, the panel, the hints, and the way through
// the levels.
//
// The plugin (extension.js) sends what is open: { type: "level" | "start" | "reading" | "select" |
// "do" | "answer" }. The
// page asks it for a level (`go`), and the engine for all else (`ask`). `api` is the way to it
// (page.html).
//
// What is open: deck, level, drawing, `only` if it shows not all of the level (only.js), checks,
// followed, `changes` if the netlist is compared with another version (with `since`, if that is an
// earlier state of its own: what has happened since then, as ../comparison.js tells it), and
// `result` if the operating point of a simulation is shown: what the engine says of its
// listing (src/view/results.h), with a `name`, an `id` that is a new one for each point, and
// `isOld`: the netlist is newer. While the other version is shown, `level` is its one, and `now`
// the one of the netlist (`left`: the part of each that was drawn then). `like`: where all is in
// the version that it is compared with (placesHere), if it is drawn like that one.
//
// `selection`: what is selected (picked.js). `group`: all elements that its symbols stand for, as
// equal ones are drawn as one. What the engine knows of it: `net` of a single net, `around` of
// several things.
//
// `draft`: what is drawn is a change that somebody proposes, and `changes` compares it with the
// netlist, which is its version
// before: `{ id, isNew: the file is a new one, isDone: it is accepted, reason }`. Or it is an
// earlier version of the netlist, `{ id, past }`, and `changes` compares it with the one before
// that.
//
// `history`: the versions of the netlist (../history.js), for the panel.
//
// `ahead`: what was changed in the netlist and is not in the schematics in Virtuoso yet, as
// ../sync.js tells it.
//
// `copied`: what the plugin says of the schematic in Virtuoso of this level (../copying.js), if it
// is to be drawn as it is there.
// is selected
const NOTHING = { selection: undefined, net: undefined, around: undefined, group: [] };
const at = { ...NOTHING };
// As the user likes it; the plugin keeps it. `isPanel`: the panel is open. `isTextClosed`: the user
// has closed the text, so it does not come by itself any more. `isBeside`: the text is beside the
// drawing, and not below it
let look = {
  side: 320,
  isPanel: false,
  isText: false,
  isBeside: false,
  isTextClosed: false,
  table: 260,
  isTable: false,
  beside: "current",
  isCopied: false,
};

document.head.append(h("style", {}, Symbols.css, Copied.css, Chips.css, Hues.css));
// The texts get the room that they need in the font of this machine
const pen = document.createElement("canvas").getContext("2d");
const widths = new Map();
Schematic.style.measure = (text, size) => {
  let sum = 0;
  for (const c of String(text)) {
    if (!widths.has(c)) {
      if (!widths.size) pen.font = `600 100px ${getComputedStyle(document.body).fontFamily}`;
      widths.set(c, pen.measureText(c).width / 100);
    }
    sum += widths.get(c);
  }
  return sum * size;
};
Drawings.start(() => {
  // (the threads have no fonts. For any other letter they take a usual width)
  const letters = [
    [32, 126],
    [160, 255],
    [913, 969],
  ].flatMap(([from, to]) =>
    Array.from({ length: to - from + 1 }, (_, k) => String.fromCharCode(from + k)),
  );
  return Object.fromEntries([...letters, ..."…–−×"].map((c) => [c, Schematic.style.measure(c, 1)]));
});

const questions = new Map();
let asked = 0;
const ask = (...question) =>
  new Promise((done) => {
    questions.set(++asked, done);
    api.postMessage({ type: "ask", id: asked, question });
  });
const openLevel = () => at.now || at.level;
// of the version that is shown
const askHere = (...question) => (at.now ? ask("was", ...question) : ask(...question));
const join = (above, name) => (above ? `${above}.${name}` : name);
const lower = (text) => text.toLowerCase();
// (a netlist that was changed can write xldo for XLDO)
const isSame = (path, other) => lower(path) === lower(other);

// ----------------------------------------------------------- nets by their full names

// The full name of a net of the open level, which is the same in each level where the net is:
// `xtop.xpll.vctl`
let fullNames = new Map();
let busesOf = new Map(); // of the nets here; the buses in the drawing that hold a net
// how this level writes a name: a netlist does not tell VDD from vdd
let ownNames = { parts: new Map(), nets: new Map() };
function readNames() {
  const { level } = at;
  const own = level.top ? level.path.slice(level.top.length + 1) : level.path;
  const above = new Map(
    level.ports.map(([pin, net]) => [lower(pin), net && net !== "?" ? net : ""]),
  );
  const globals = new Set((level.globals || []).map(lower));
  fullNames = new Map();
  const add = (net) => {
    if (!fullNames.has(net)) {
      fullNames.set(
        net,
        above.get(lower(net)) ||
          (globals.has(lower(net)) && !above.has(lower(net)) ? net : join(own, net)),
      );
    }
  };
  for (const [pin] of level.ports) add(pin);
  for (const e of level.elements) for (const [, net] of e.pins || []) add(net);
  for (const net of level.nets || []) add(net);
  const index = (names) =>
    new Map([
      ...names.map((name) => [lower(name), name]).reverse(),
      ...names.map((name) => [name, name]),
    ]);
  ownNames = {
    parts: index(level.elements.map((e) => e.name)),
    nets: index([...fullNames.keys()]),
  };
}
function readBuses() {
  busesOf = new Map();
  for (const [bus, nets] of (at.drawing && at.drawing.buses) || []) {
    for (const net of nets) busesOf.set(net, [...(busesOf.get(net) || []), bus]);
  }
}
// What the engine says of some elements and nets of the open level (its question `around`), once
const known = new Map();
function around(parts, nets = [], most = 8) {
  const question = ["around", at.level.path, most, ...parts, "", ...nets];
  const key = JSON.stringify(question);
  if (known.size > 30) known.clear();
  if (!known.has(key)) known.set(key, askHere(...question));
  return known.get(key);
}
// A level with very many elements comes without them. The page asks for what is picked in it, and
// for the part `only` that is drawn. The answer is this part as it is here: when the netlist was
// read again, some of it can be gone, or all
async function bring(what, only) {
  const { level } = at;
  const isAway = (all) => (name) => !all.has(name) && !all.has(lower(name));
  const parts = [...new Set([...Picked.partsOf(what), ...(only ? only.names : [])])].filter(
    isAway(ownNames.parts),
  );
  const nets = Picked.netsOf(what).flatMap(bitsOf).filter(isAway(ownNames.nets));
  if (level.count > level.elements.length && (parts.length || nets.length)) {
    const { elements = [], nets: found = [], volts } = await around(parts, nets);
    const there = new Set(level.elements.map((e) => e.name));
    level.elements.push(...elements.filter((e) => !there.has(e.name)));
    level.nets = [...new Set([...(level.nets || []), ...found.map(({ net }) => net)])];
    if (volts) level.volts = { ...level.volts, ...volts };
    if (at.level === level) readNames();
  }
  return Only.again(only, nameHere);
}
const bitsOf = (net) => (at.drawing && at.drawing.buses.get(net)) || [net];
const nameOf = (net) => fullNames.get(net) || net;
const keyOf = (net) => `${at.level.top || ""}\t${lower(nameOf(net))}`;

// The nets that are followed, as long as somebody wants to see them: `{ all, hues, own }`. `all`:
// each as it was chosen, `{ net, name: in full, keys: of all its nets, path: of that level }`. Of
// several each has its own colour, here as in every other level (hues.js): `hues` has its number by
// the key. `own`: the names that the open level has for those that are in it, by the key. `others`:
// those that stay
function follow(nets = [], others = []) {
  const all = [
    ...others,
    ...nets.map((net) => ({
      net,
      name: nameOf(net),
      keys: bitsOf(net).map(keyOf),
      path: openLevel().path,
    })),
  ];
  at.followed = all.length
    ? {
        all,
        hues: Hues.give(
          all.map(({ keys }) => keys),
          at.followed && at.followed.hues,
        ),
      }
    : undefined;
  showFollowed();
}
// Those that are these nets and nothing else; undefined: some of these are not followed, or only as
// a part of a bus
function followedAs(nets) {
  const keys = new Set(nets.flatMap(bitsOf).map(keyOf));
  const own = at.followed
    ? at.followed.all.filter((one) => one.keys.every((key) => keys.has(key)))
    : [];
  return keys.size && new Set(own.flatMap((one) => one.keys)).size === keys.size ? own : undefined;
}
// One more, or one less. The other ones stay, also those of another level
function followToo(net) {
  const { all = [] } = at.followed || {};
  const own = followedAs([net]);
  if (own) {
    follow(
      [],
      all.filter((one) => !own.includes(one)),
    );
  } else follow([net], all);
}
// What is lit in this level, as the drawing calls it: a bus that is followed as a whole is one
function litHere() {
  const { all = [], own } = at.followed || {};
  return all.flatMap(({ keys }) => {
    const nets = new Set(keys.map((key) => own.get(key)).filter(Boolean));
    const buses = [...new Set([...nets].flatMap((net) => busesOf.get(net) || []))].filter((bus) =>
      bitsOf(bus).every((net) => nets.has(net)),
    );
    const inside = new Set(buses.flatMap(bitsOf));
    return [...buses, ...[...nets].filter((net) => !inside.has(net))];
  });
}
// The numbers that a net of this level has, if several are followed. A bus has those of its nets
const huesOf = (net) =>
  at.followed && at.followed.all.length > 1
    ? [
        ...new Set(
          bitsOf(net)
            .map((one) => at.followed.hues.get(keyOf(one)))
            .filter(Boolean),
        ),
      ]
    : [];
let lights = []; // the classes of the colours that are in the drawing
function showFollowed() {
  const { all = [], hues } = at.followed || {};
  const own = new Map();
  const drawn = new Map(); // `drawn`: all that is drawn of them, with the numbers of its nets
  if (all.length) {
    for (const net of fullNames.keys()) {
      const key = keyOf(net);
      const hue = hues.get(key);
      if (hue === undefined) continue;
      own.set(key, net);
      for (const one of [net, ...(busesOf.get(net) || [])]) {
        drawn.set(one, [...new Set([...(drawn.get(one) || []), hue])]);
      }
    }
  }
  const classes = new Map(lights.map((cls) => [cls, []]));
  for (const [net, all] of drawn) {
    const cls = Hues.classOf(all);
    if (cls) classes.set(cls, [...(classes.get(cls) || []), net]);
  }
  canvas.light("hot", drawn.keys());
  for (const [cls, nets] of classes) canvas.light(cls, nets);
  lights = [...classes].filter(([, nets]) => nets.length).map(([cls]) => cls);
  canvas.define(Hues.bandsOf(lights));
  $("followed").hidden = !all.length;
  if (!all.length) return;
  at.followed.own = own;
  const isOne = all.length === 1;
  const { net, path } = all.at(-1);
  $("followed").className = isOne ? "" : "is-several";
  $("followed").replaceChildren(
    icon("net"),
    ...(isOne
      ? [h("span", { title: net }, "Following ", h("b", {}, net))]
      : ["Following", ...namesOfFollowed()]),
    ...(own.size
      ? []
      : [
          h("span.away", {}, `${isOne ? "it is" : "they are"} not in this level`),
          h("button.link", { onclick: () => toFollowed(path) }, `Show ${isOne ? "it" : "them"}`),
        ]),
    h(
      "button.plain",
      { title: "Stop following (Esc)", "aria-label": "Stop following", onclick: stopFollowing },
      icon("close"),
    ),
  );
}
// To the level where they were chosen
const toFollowed = (path) =>
  go(
    path,
    Picked.of(
      [],
      at.followed.all.filter((one) => isSame(one.path, path)).map(({ net }) => net),
    ),
  );
// Each of several with its colour. A click shows where it is, also when that is in another level
function namesOfFollowed() {
  const { all, hues, own } = at.followed;
  const MOST = 6;
  const names = all.slice(0, MOST).map(({ net, name, keys, path }) => {
    const what = Picked.of([], keys.map((key) => own.get(key)).filter(Boolean));
    return h(
      `button.net${what ? "" : ".is-away"}`,
      {
        title: `${name}\n${what ? "Click: show where it is" : "It is not in this level. Click: go to the one where it was chosen"}`,
        onclick: () => (what ? showNets(what) : toFollowed(path)),
        onmouseenter: () => what && glance(what),
        onmouseleave: () => glance(),
      },
      h("span.sign-of", {
        style: `background: ${Hues.signOf([hues.get(Hues.entry(keys))], "right")}`,
      }),
      h("b", {}, net),
    );
  });
  return all.length > MOST
    ? [
        ...names,
        h(
          "span",
          {
            title: all
              .slice(MOST)
              .map(({ name }) => name)
              .join("\n"),
          },
          `and ${Words.whole(all.length - MOST)} more`,
        ),
      ]
    : names;
}
// Shows where nets of this level are. Those that are not in the part that is drawn come into it
async function showNets(what) {
  const { level } = at;
  await drawToo(what);
  if (at.level !== level) return;
  const { nets } = drawnOf(what);
  const there = nets.filter((net) => canvas.has(net));
  if (there.length) canvas.reveal({ parts: [], nets: there }, true);
  else say(`${Words.names(nets, 4)}: too many elements are on it to draw them all in this part.`);
}
// Without the nets that are selected: they would stay lit
function stopFollowing() {
  follow();
  if (Picked.netsOf(at.selection).length) pick(Picked.of(Picked.partsOf(at.selection)));
  else panel.update(at);
}

// ------------------------------------------------------------------------ picking

const partOf = (name) => (at.drawing && at.drawing.drawnAs.get(name)) || name;
// The same with the names of the drawing: a symbol can stand for several elements, and a wire for a
// bus
const drawnOf = (what) => ({
  parts: Picked.partsOf(what).map(partOf),
  nets: Picked.netsOf(what).map(followable),
});
const elementOf = (name) => at.level.elements.find((e) => e.name === name);
// The name that an element has in this level; undefined: it is not here
const nameHere = (name) => ownNames.parts.get(name) ?? ownNames.parts.get(lower(name));
const netHere = (net) =>
  bitsOf(net).length > 1 ? net : (ownNames.nets.get(net) ?? ownNames.nets.get(lower(net)));
// What there is of `what` in this level, with the names that it has here; undefined: nothing
function here(what) {
  const isThere = (name) => name !== undefined;
  return Picked.of(
    Picked.partsOf(what).map(nameHere).filter(isThere),
    Picked.netsOf(what).map(netHere).filter(isThere),
  );
}
// What is selected, with all elements that its symbols stand for: another drawing can have another
// symbol for them. `inNetlist`: and with all nets of its buses, as only the drawing has these
const inNetlist = () => Picked.of(at.group, Picked.netsOf(at.selection).flatMap(bitsOf));
const chosen = () =>
  Picked.isGroup(at.selection) ? Picked.of(at.group, Picked.netsOf(at.selection)) : at.selection;

// Selects `what`, which is in this level, or nothing. The drawing stays where it is. `isOld`: it
// was selected before, and the level is drawn or opened again. That changes nothing of what is
// followed: a net that is not followed any more is not selected again either
function select(what, isOld) {
  const isKept = isOld && at.followed !== undefined;
  if (isKept) {
    what = Picked.of(
      Picked.partsOf(what),
      Picked.netsOf(what).filter((net) =>
        bitsOf(net).every((one) => at.followed.hues.has(keyOf(one))),
      ),
    );
  }
  const { level } = at;
  const nets = Picked.netsOf(what);
  const drawn = [...new Set(Picked.partsOf(what).map(partOf))];
  const symbols = new Set(drawn);
  if (Picked.isGroup(what)) what = Picked.of(drawn, nets);
  awaited = undefined;
  Object.assign(at, {
    selection: what,
    net: undefined,
    around: undefined,
    group: symbols.size
      ? level.elements.map((e) => e.name).filter((name) => symbols.has(partOf(name)))
      : [],
  });
  lightSelection();
  // (what is followed stays lit when a device is picked, as whoever goes into a block clicks on it,
  // and when it is picked itself)
  if (nets.length && !isKept && !followedAs(nets)) follow(nets);
  const isNew = () => at.level === level && at.selection === what;
  if (Picked.isGroup(what)) {
    around(at.group, nets.flatMap(bitsOf)).then((answer) => {
      if (!isNew()) return;
      at.around = answer;
      panel.update(at);
    });
  } else if (nets.length && bitsOf(nets[0]).length === 1) {
    askHere("net", level.path, nets[0], 60).then((answer) => {
      if (!isNew()) return;
      at.net = { ...answer, asked: nets[0] };
      panel.update(at);
    });
  }
}
function lightSelection() {
  const { selection, level } = at;
  const isOne = selection !== undefined && selection.part !== undefined;
  const mates = isOne
    ? (level.matches || []).flatMap(({ branches }) => {
        const all = branches.flatMap(({ names }) => names);
        return all.includes(selection.part) ? all : [];
      })
    : [];
  canvas.select(Picked.partsOf(selection).map(partOf), new Set(mates.map(partOf)));
}
const ofCheck = (what) => {
  const check = marks[what.check];
  return check && (check.element ? { part: check.element } : { net: check.net });
};
// The same, and shows where it is; `isClose`: large enough to read it. `inView`: that is shown,
// whatever is selected; `isOld`: as in `select`
function pick(what, isClose, inView, isOld) {
  if (what && what.check !== undefined && !(what = ofCheck(what))) return;
  select(what, isOld);
  if (inView) canvas.reveal(drawnOf(inView), true);
  else if (Picked.partsOf(at.selection).length || isClose) {
    canvas.reveal(drawnOf(at.selection), isClose);
  }
  update();
  hint();
}
// With `what` as well, or without it if all of it was selected. Of nets each that is lit counts:
// nobody sees whether it was selected here, or is followed since another level
function toggle(what) {
  if (what.check !== undefined && !(what = ofCheck(what))) return;
  const drawn = (some) => Picked.of(Picked.partsOf(some).map(partOf), Picked.netsOf(some));
  const was = drawn(at.selection);
  const one = drawn(what);
  const nets = Picked.netsOf(one);
  nets.forEach(followToo);
  const next = nets.length ? Picked.of(Picked.partsOf(was), litHere()) : Picked.toggled(was, one);
  select(next, true); // (`followToo` has done all with the nets)
  update();
  hint();
  tellText(Picked.has(next, one) ? one : Picked.of(Picked.partsOf(next).slice(-1)));
}
// The part that is drawn gets larger, if something of `what` is not in it. What is selected stays
async function drawToo(what) {
  const { level, only } = at;
  const parts = Picked.partsOf(what);
  const nets = Picked.netsOf(what);
  const { parts: symbols, nets: wires } = drawnOf(what);
  if (!(only || isTooLarge()) || (symbols.every(canvas.hasPart) && wires.every(canvas.has))) return;
  await bring(what);
  const own = only && { ...only, isOwn: true };
  // (all that is drawn already stays)
  const more = await Only.roomFor(level, own, parts, nets.flatMap(bitsOf), around);
  if (at.level === level && at.only === only && more !== own) await showOnly(more);
}
// Like `toggle`, for what may not be in the part that is drawn. What is taken out again needs no
// place there
async function toggleSoon(what) {
  const { level } = at;
  const nets = Picked.netsOf(what);
  const isIn = nets.length
    ? followedAs(nets) !== undefined
    : Picked.has(Picked.of(at.group), Picked.of(Picked.partsOf(what)));
  if (!isIn) await drawToo(what);
  if (at.level === level) toggle(what);
}
// Like `pick`, for what the page may not have yet (`bring`), what is not in the part that is drawn,
// or what is not here at all. `isAlone`: nothing else is drawn
let awaited; // (when something else is picked meanwhile, that counts)
async function pickSoon(what, isClose, isAlone) {
  const { level } = at;
  const isOver = () => at.level !== level || awaited !== what;
  awaited = what;
  await bring(what);
  if (isOver()) return;
  const one = here(what);
  const parts = Picked.partsOf(one);
  const nets = Picked.netsOf(one).flatMap(bitsOf);
  const only =
    (isAlone && (await Only.alone(at.only, parts, nets, around))) ||
    (at.only || isTooLarge() ? await Only.roomFor(level, at.only, parts, nets, around) : undefined);
  if (isOver()) return;
  if (only !== at.only) await showOnly(only, one, isClose);
  else if (one) pick(one, isClose);
  if (at.level === level) sayNot(what);
}
const canvas = Canvas({
  pick({ chip, ...what } = {}) {
    if (chip && chip.is === "gone" && !at.now) {
      return showBefore(changeHere(), Picked.of(chip.elements));
    }
    if (chip && chip.isInside) return goIn(what.part);
    if (!Object.keys(what).length) return COMMANDS.clear();
    // (the list marks it)
    const isListed = isShown("changes") && what.part !== undefined && rowsOf(what.part).length > 0;
    if (!isListed && !isShown("properties") && (look.isPanel || what.check !== undefined)) {
      openSide("properties");
    } // (or else a line says what it is)
    pick(what);
    tellText();
  },
  more({ chip, ...what }) {
    if (chip && chip.part === undefined) return;
    if (look.isPanel && !isShown("properties")) openSide("properties");
    toggle(what);
  },
  enter(what) {
    if (what.chip && what.part === undefined) return;
    if (what.part !== undefined) goIn(what.part);
    else if (what.isOpen) grow(bitsOf(what.net));
    else if (what.isPin) goUp(what.net);
  },
  menu: (what, x, y) => showMenu(what, x, y),
  hover: (what, e) => showTip(what, e),
  zoomed: (k) => {
    const n = $("zoom");
    if (n) n.textContent = `${Math.round(k * 100)} %`;
  },
  aimed: () => hint(),
  there: (what) => pickSoon(what, true).then(() => tellText()),
  selected: () => drawnOf(at.selection),
});
// The text of the netlist shows what is selected, and goes to the `newest` of it. (That of the
// other version is not open)
function inText(newest) {
  const symbols = new Set(Picked.partsOf(newest).map(partOf));
  const what = inNetlist();
  return {
    type: "text",
    what: Picked.of(
      [...at.group.filter((name) => symbols.has(partOf(name))), ...Picked.partsOf(what)],
      Picked.netsOf(what),
    ),
  };
}
const tellText = (newest) => {
  if (look.isText && !at.now && at.selection) api.postMessage(inText(newest));
};
function showInText() {
  setLook({ isText: true });
  api.postMessage(inText());
}
function glance(what) {
  const { parts, nets } = drawnOf(what);
  canvas.light("near", nets, parts);
}
// The netlist that `changes` compares with, in words
const nameBefore = () => (at.draft && !at.draft.past ? "the netlist as it is" : at.changes.name);
const toHistory = (step, more) => api.postMessage({ type: "history", do: step, ...more });
const panel = Panel({
  go: (path, what) => go(path, what, true),
  pick: (what) => pickSoon(what, true).then(() => tellText()),
  more: (what) => toggleSoon(what),
  glance: (what) => glance(what),
  reveal: (what) => canvas.reveal(drawnOf(what), true),
  copy: (text, words) => copy(text, words),
  nameOf,
  only: () => showChosen(),
  all: () => showOnly(),
  virtuoso: () => toVirtuoso(),
  inText: () => showInText(),
  copyPaths: () => copyChosen(),
  offered: () => offered(),
  text: (line, file) => {
    setLook({ isText: true });
    api.postMessage({ type: "text", line, file });
  },
  uses: (definition) => askHere("uses", definition, 60),
  close: () => setLook({ isPanel: false }),
  signOf: (net) => (huesOf(net).length ? Hues.signOf(huesOf(net), "bottom") : undefined),
  isFollowed: (net) => followedAs([net]) !== undefined,
  table: (more) => openTable(more),
  addFile: () => api.postMessage({ type: "addFile" }),
  leaveFile: (path) => api.postMessage({ type: "leaveFile", path }),
  into: (name) => goIn(name),
  changeHere: () => changeHere(),
  before: (change, what) => showBefore(change, what),
  compare: () => api.postMessage({ type: "compare" }),
  noCompare: () => api.postMessage({ type: "noCompare" }),
  undo: (change, row) => takeBack(change, row),
  version: (id) => toHistory("show", { id }),
  past: (element) => pastOf(element),
  menu: (items, node) => openMenu(items, ...below(node)),
  ahead: (step, more) => api.postMessage({ type: "ahead", do: step, ...more }),
  shown: () => {
    showBar();
    showAhead();
  },
});
const table = Table({
  ask,
  go: (path, what) => go(path, what, true),
  more: (what) => toggleSoon(what),
  say: (text) => say(text),
  copy: (text, words) => copy(text, words),
  save: (name, text) => api.postMessage({ type: "save", name, text }),
  close: () => {
    setLook({ isTable: false });
    $("sheet").focus();
  },
  resize: (height) => setLook({ table: height }),
});
// What is open and what is selected is new: all around the drawing shows it
function update() {
  panel.update(at);
  showChange();
  table.update(atNow());
  showBrief();
  tellPicked();
}
// The plugin knows what is selected: others can do something with it
let told;
function tellPicked() {
  if (!at.level) return;
  const { selection } = atNow();
  const what = {
    at: openLevel().path,
    parts: Picked.isGroup(selection) ? at.group : Picked.partsOf(selection),
    nets: Picked.netsOf(selection)
      .flatMap(bitsOf)
      .map((net) => ({ net, full: nameOf(net) })),
  };
  const now = JSON.stringify(what);
  if (now !== told) api.postMessage({ type: "picked", ...what });
  told = now;
}
// (the table is always of the netlist)
const atNow = () => (at.now ? { ...at, level: at.now, ...NOTHING } : at);

// ----------------------------------------------------------------- the levels

// what was shown, for Back and Forward: { path, was: the view, selection, only }
const trail = { list: [], k: -1 };
// the same of the netlists that were open before, by their files: { list, k }
const trails = new Map();
let coming; // what was asked for: { path, what, isClose, step, isBefore }
let marks = []; // the checks of the open level

function go(path, what, isClose, step) {
  if (at.level && isSame(path, openLevel().path)) {
    if (at.now) return showVersion(false, what, true);
    if (what) pickSoon(what, isClose).then(() => tellText());
    return;
  }
  coming = { path, what, isClose, step };
  api.postMessage({ type: "go", path });
}
async function goIn(name) {
  const { now } = at;
  const e = elementOf(name);
  if (!e || Schematic.kindOf(e) !== "block") return;
  if (now) {
    // (inside of it the netlist is shown as it is now)
    const own = namesIn(changeHere(), false)(name);
    const { element } = own ? await ask("element", now.path, own) : {};
    if (at.now !== now) return;
    if (!element) return say(`${name} is only in ${nameBefore()}, so there is nothing to go into.`);
    name = element.name;
  }
  if (e.cell) go(join(openLevel().path, name));
  else {
    say(
      `The netlist does not have the cell ${e.model || "of this block"}, so there is nothing to go into.`,
    );
  }
}
const isTop = () => !at.level || !openLevel().path || openLevel().path === openLevel().top;
function goUp(net) {
  // with a net: to the net that this pin of the cell is connected to
  if (isTop()) return;
  const own = openLevel().path;
  const path = own.slice(0, Math.max(0, own.lastIndexOf(".")));
  if (net === undefined) return go(path);
  ask("element", path, own.slice(path ? path.length + 1 : 0)).then(({ element }) => {
    const one = element && element.pins.find((p) => lower(p[0]) === lower(net));
    go(path, one && { net: one[1] });
  });
}
function step(by) {
  const to = trail.list[trail.k + by];
  if (!to) return;
  if (!isSame(to.path, openLevel().path)) return go(to.path, to.selection, false, by);
  if (at.now) return showVersion(false);
  keepPlace(); // (it is another part of the same level)
  trail.k += by;
  showing = drawOnly(to.only, to);
}
// What is shown now, for the way back to it
function keepPlace() {
  if (trail.k >= 0) {
    trail.list[trail.k] = {
      ...trail.list[trail.k],
      was: canvas.state(),
      selection: chosen(),
      only: onlyNow(),
    };
  }
}

// How one comes to a level from the one that was open, for the eye (Motion.glide)
function wayTo(level, draft, changes) {
  const own = openLevel();
  const first = (outer, inner) =>
    inner.path.startsWith(outer.path ? `${outer.path}.` : "")
      ? inner.path.slice(outer.path && outer.path.length + 1).split(".")[0]
      : undefined;
  if (!isSame(own.path, level.path)) {
    const into = first(own, level);
    const outOf = first(level, own);
    return into !== undefined ? { into } : outOf !== undefined ? { outOf } : {};
  }
  // (a proposal can give a device another name)
  const isDone = at.draft && at.draft.isDone;
  const [was, is] = [at.draft && !at.now, draft || isDone];
  const { cells } = (draft ? changes : at.changes) || { cells: [] };
  const cell =
    was === is ? undefined : cells.find((c) => c.definition === (is ? level : own).definition);
  return { nameIn: namesIn(cell, !is), isDone: isDone && !draft };
}
// The names of the elements in the other version of a cell, from those that they have now if
// `isBefore`. "": that version does not have it, also when another element has this name there
function namesIn(change, isBefore) {
  const rows = change ? change.rows : [];
  const names = new Map(
    isBefore
      ? rows.filter((r) => r.was || r.is === "new").map((r) => [r.element, r.was || ""])
      : rows
          .filter((r) => r.was || r.is === "gone")
          .map((r) => [r.was || r.element, r.was ? r.element : ""]),
  );
  return (name) => names.get(name) ?? name;
}

// `what`: what to select in it. `inView`: what has to be seen; it is selected only if nothing else
// is. `isAlone`: nothing else is drawn. `isFromText`: the cursor in the text has asked for it, so
// the text stays as it is. `changes` and `checks`, if they come with it, are those of what is drawn
// from now on
async function showLevel({
  level,
  deck,
  file,
  version,
  extra,
  result,
  state,
  from,
  what,
  inView,
  isAlone,
  isFromText,
  draft,
  changes,
  since,
  checks,
}) {
  api.setState(state); // for the next session
  const left = at.level && openLevel();
  const isOther = file !== at.file;
  const isAgain = !isOther && left && isSame(left.path, level.path);
  const want = coming && isSame(coming.path, level.path) ? coming : undefined;
  const way = left && !isOther ? wayTo(level, draft, changes) : {};
  // (a new proposal)
  const isAsked = draft && !draft.past && !draft.isNew && (!at.draft || at.draft.id !== draft.id);
  coming = undefined;
  if (!isAgain) {
    keepPlace();
    canvas.giveUp();
  }
  let isBack = want && want.step; // to where one was
  if (isOther) {
    if (at.file) trails.set(at.file, { ...trail });
    const own = trails.get(file);
    isBack = own && own.k >= 0 && isSame(own.list[own.k].path, level.path);
    Object.assign(trail, isBack ? own : { list: [], k: -1 });
    Object.assign(at, {
      followed: undefined,
      checks: undefined,
      selection: undefined,
      changes: undefined,
      since: undefined,
      ahead: undefined,
      only: undefined,
    });
    panel.reset();
  } else if (isBack) trail.k += want.step;
  let next;
  let earlier;
  if (isAgain) {
    // it was read again: all stays. What somebody proposes has to be seen, also when only a part is
    // drawn
    const change = draft && changes && changes.cells.find((c) => c.definition === level.definition);
    const more = change ? change.rows.filter((r) => r.is !== "gone").map((r) => r.element) : [];
    const picked = chosen();
    next = {
      what: what || Picked.again(picked, way.nameIn) || inView,
      was: (drawing) => canvas.stateFor(drawing, way.nameIn),
      only: Only.again(onlyNow(), way.nameIn, more),
    };
  } else {
    const inside = level.path ? level.path + "." : "";
    const isUp = left && !isOther && lower(left.path).startsWith(lower(inside));
    const before = trail.list
      .slice(0, trail.k + 1)
      .reverse()
      .find((one) => isSame(one.path, level.path));
    earlier = before;
    if (!isBack) trail.list.splice(++trail.k, Infinity, { path: level.path });
    next = isBack
      ? { what: what || before.selection || inView, was: before.was }
      : {
          what: what || inView || (want && want.what),
          isClose: what !== undefined || (want && want.isClose),
        };
    // (only a part of it was drawn before one went into a block)
    if ((isBack || isUp) && before) next.only = before.only;
    if (!next.what && !isFromText && isUp) {
      next.what = { part: left.path.slice(inside.length).split(".")[0] };
    } // the block that was left
  }
  const isOld =
    !what &&
    ((isAgain && next.what !== inView) || (isBack && earlier && next.what === earlier.selection));
  // it was read, or read again
  const isNew = at.version !== version || idOf(at.result) !== idOf(result);
  // All earlier versions like the first one of them, and that like the netlist. And where only
  // values are different, nothing moves: it is like the drawing that is there. (That can still be
  // on its way: then it is as that one will be. And without any difference it is that one)
  const isPast = draft && draft.past;
  const isSameDrawing = () =>
    Schematic.keyOf(left, Boolean(left.volts)) === Schematic.keyOf(level, Boolean(level.volts));
  const like = !isAgain
    ? undefined
    : isPast
      ? (at.draft && at.draft.past && likeNow()) || placesHere(way.nameIn)
      : !isSameCircuit(left, level)
        ? undefined
        : isSameDrawing()
          ? likeNow()
          : placesHere(way.nameIn) || likeNow();
  Object.assign(at, {
    level,
    deck,
    file,
    version,
    extra,
    result,
    from,
    draft,
    like,
    drawing: undefined,
    only: next.only,
    copied: undefined,
    content: undefined,
    now: undefined,
    ...NOTHING,
  });
  if (changes !== undefined) at.changes = changes || undefined;
  if (since !== undefined) at.since = since || undefined;
  if (checks) at.checks = checks;
  known.clear();
  readNames();
  document.body.classList.remove("is-empty");
  fitBar();
  $("view").classList.toggle("is-draft", draft !== undefined && !draft.past);
  $("start").replaceChildren();
  showCrumbs();
  showPoint();
  const only = await bring(next.what, next.only);
  if (at.level !== level) return;
  // (what the designer has drawn needs no part: all of it was on one sheet)
  const said = Only.isLarge(level) && !only && !isAlone && mayCopy() ? await askCopy() : undefined;
  const asked = here(next.what);
  const parts = Picked.partsOf(asked);
  const nets = Picked.netsOf(asked);
  const own = isAlone ? await Only.alone(only, parts, nets, around) : undefined;
  const room =
    own || (said && said.copy ? undefined : await Only.roomFor(level, only, parts, nets, around));
  if (at.level !== level) return;
  // (what is looked for in another level has nothing to do with the part that was drawn there)
  at.only = own || room === only || isAgain || Only.isLarge(level) ? room : undefined;
  if (!(await draw(next.was, way, said))) return;
  pick(here(next.what), next.isClose, here(inView), isOld); // (only the drawing knows the buses)
  showFollowed();
  showMarks();
  if (what) sayNot(what);
  if (!isAgain && look.isText && !isFromText) api.postMessage(inText());
  ask("content", level.path).then((content) => {
    if (at.level !== level || content.error) return;
    at.content = content;
    panel.update(at);
  });
  if (isNew) {
    Promise.all([checks || ask("checks"), ask("simulation")]).then(([found, simulation]) => {
      if (at.version !== version || idOf(at.result) !== idOf(result) || found.error) return;
      Object.assign(at, { checks: found, simulation });
      showMarks();
      showBar();
      panel.update(at);
    });
  }
  showBar();
  if (isAsked && at.changes && look.isPanel) openSide("changes");
  document.body.dataset.drawn = level.path || "top";
  if (want && want.isBefore) await showVersion(true, want.what, true);
  lookAhead(level);
}
// Where the user may go next is drawn meanwhile: the level above, and those of the cells in this
// one that take the longest
let aheadTimer;
function lookAhead(level) {
  clearTimeout(aheadTimer);
  if (at.drawing && at.drawing.isCopied) return; // (then those are copied too)
  const isOver = () => at.level !== level || at.now || document.hidden;
  aheadTimer = setTimeout(async () => {
    const cells = new Map(
      level.elements
        .filter((e) => e.cell && Schematic.kindOf(e) === "block" && e.parts > 5 && e.parts < 3000)
        .map((e) => [e.cell, e]),
    );
    const { path } = level;
    const inside = [...cells.values()]
      .sort((a, b) => b.parts - a.parts)
      .slice(0, 8)
      .map((e) => join(path, e.name));
    const above = isTop() ? [] : [path.slice(0, Math.max(0, path.lastIndexOf(".")))];
    for (const next of [...above, ...inside]) {
      if (isOver()) return;
      const one = await ask("children", next);
      if (!one.error && !Only.isLarge(one)) await Drawings.ahead(one);
    }
  }, 300);
}
// Draws the open level. `was`: the view, as `canvas.state()` said, or a function of the drawing.
// `way`: how one comes here from the last drawing. `said`: what `askCopy` has answered already.
// false: another level was opened meanwhile
async function draw(was, way, said) {
  const { level, only: asked } = at;
  const only = await bring(undefined, asked);
  const isOver = () => at.level !== level || at.only !== only;
  if (at.level !== level || at.only !== asked) return false;
  at.only = only;
  const { nets = [] } = only ? await around(only.names) : {};
  const shown = only ? Schematic.onlyOf(level, only.names, nets) : level;
  if (isOver()) return false;
  at.ends = new Map(nets.map((one) => [one.net, one])); // (where the nets of a part lead to)
  const start = performance.now();
  const late = setTimeout(() => say(`Drawing ${Words.whole(shown.count)} elements …`), 200);
  // (until the new drawing is there: what is seen does not belong to this level)
  $("sheet").classList.add("is-old");
  let fault; // (then the drawing of another level must not stay)
  const copied = mayCopy() ? said || (await askCopy()) : undefined;
  if (!isOver() && !only) at.copied = copied;
  const drawing =
    (!isOver() && !only && copyOf(level)) ||
    (await inOwnWay(shown, only).catch((e) => void (fault = e)));
  clearTimeout(late);
  if (isOver()) return false;
  $("sheet").classList.remove("is-old");
  document.body.dataset.took = (performance.now() - start).toFixed(1);
  at.drawing = drawing;
  showTip(); // (the mouse was on something else)
  canvas.show(drawing, typeof was === "function" ? was(drawing) : was, valuesHere(), way);
  readBuses();
  showPart();
  showCopied();
  showMessage(fault);
  canvas.look();
  return true;
}

// What the netlist is drawn like (or the earlier version), also while the one before it is in front
const likeNow = () => (at.now ? at.left.like : at.like);
// Where all is in a drawing, for that of another version (`at.like`): what is the same in both does
// not move then. `nameIn`: the names there
function placesIn(drawing, nameIn) {
  // (the designer's own drawing has other symbols)
  if (!drawing || drawing.isCopied) return undefined;
  const places = Schematic.placesOf(drawing);
  return {
    ...places,
    parts: places.parts.map(([name, one]) => [nameIn(name), one]).filter(([name]) => name),
  };
}
const placesHere = (nameIn) => placesIn(at.drawing, nameIn);
// The same elements are on the same nets in both, whatever their values are, and in whatever order
// the netlist has them
const wiringOf = ({ ports, elements }) =>
  JSON.stringify([
    ports,
    elements
      .map(({ name, kind, polarity, cell, pins }) =>
        JSON.stringify([name, kind, polarity, cell, pins]),
      )
      .sort(),
  ]);
const isSameCircuit = (one, other) =>
  one.elements.length === other.elements.length && wiringOf(one) === wiringOf(other);
// (when both versions were seen only as in Virtuoso until now, the one of the netlist is drawn
// first, as the other one is like that)
async function inOwnWay(shown, only) {
  const { now, left, level } = at;
  if (now && !at.like && !only && !Only.isLarge(now)) {
    const like = placesIn(await Drawings.of(now, false, left.like), left.nameIn);
    if (at.level === level) at.like = like;
  }
  return Drawings.of(shown, false, at.like);
}

// Says what of `what` is not in this level
function sayNot(what) {
  const parts = Picked.partsOf(what).filter((name) => !here({ part: name }));
  const nets = Picked.netsOf(what).filter((net) => !here({ net }));
  if (parts.length) {
    say(
      `${Words.names([...parts, ...nets], 4)} ${parts.length + nets.length > 1 ? "are" : "is"} not in this level. If that is new, save the netlist first.`,
    );
  } else if (nets.length) {
    say(
      nets.length > 1
        ? `${Words.names(nets, 4)} are not nets of this level.`
        : `${nets[0]} is not a net of this level.`,
    );
  }
}

// ------------------------------------------------------------- a part of a level

// Draws another part of the open level, or all of it (`only`, as in only.js), and selects `what`.
// It is a step of its own for Back
function showOnly(only, what, isClose) {
  const { path } = openLevel();
  const isOld = what === undefined;
  if (isOld) what = chosen();
  keepPlace();
  const whole = only
    ? undefined
    : trail.list
        .slice(0, trail.k)
        .reverse()
        .find((one) => isSame(one.path, path) && !one.only);
  const isGrown = only && at.only && at.only.names.every(Picked.among(only.names));
  if ((only && only.isOwn) || (at.only && at.only.isOwn)) {
    trail.list.splice(++trail.k, Infinity, { path });
  }
  return (showing = drawOnly(only, {
    selection: what,
    isOld,
    isClose,
    was: isGrown ? (drawing) => canvas.stateFor(drawing, (name) => name) : whole && whole.was,
  }));
}
async function drawOnly(only, { selection, was, isClose, isOld = true }) {
  at.only = only;
  if (!(await draw(was, { nameIn: (name) => name }))) return;
  pick(here(selection), isClose, undefined, isOld);
  showFollowed();
  showMarks();
  showBar();
}
// The part of the netlist as it is now. While the other version is shown: what was left, if it was
// not changed there
const onlyNow = () =>
  !at.now
    ? at.only
    : at.only === at.left.other
      ? at.left.own
      : Only.again(at.only, namesIn(changeHere(), false));
// What is selected, alone. Of nets alone all that is on them
async function showChosen() {
  const { level, only, selection, group } = at;
  const nets = Picked.netsOf(selection);
  const next = await Only.alone(only, group, nets.flatMap(bitsOf), around);
  if (at.selection !== selection || at.level !== level) return;
  if (!next) {
    say(
      nets.length
        ? `Too many elements are on ${Words.names(nets, 3)} to draw them alone.`
        : "First select what you want to see alone: one after the other with Ctrl+click, or with a box: Shift and drag.",
    );
  } else if (next !== only) await showOnly(next);
}
const toggleOnly = () => (at.only && !isTooLarge() ? showOnly() : showChosen());
// Draws more of the level: what else is on these nets, or on all that lead out of the part
async function grow(nets) {
  const { level, only, drawing } = at;
  const supplies = new Set(drawing ? drawing.supplies.flatMap(({ net }) => bitsOf(net)) : []);
  const more = await Only.grown(only, nets, (net) => supplies.has(net), around);
  if (at.level !== level || at.only !== only) return;
  if (typeof more === "string") say(more);
  else await showOnly(more);
}
const leaveOut = () =>
  at.only && at.group.length && showOnly(Only.without(at.only, at.group), null);
const isOpenEnd = (net) =>
  at.drawing !== undefined && at.drawing.ports.some((one) => one.net === net && one.isOpen);
function showPart() {
  const { only, level } = at;
  const isLarge = isTooLarge();
  $("only").hidden = !only;
  if (only) {
    $("only").replaceChildren(
      icon("part"),
      h(
        "span",
        {},
        h("b", {}, `Only ${Words.whole(only.names.length)}`),
        ` of ${Words.some(level.count, "element")}`,
      ),
      h(
        "button.link",
        {
          title:
            "Draw what is connected to these as well, but not all that is on a supply. A double-click on a dashed pin draws only what is on that one",
          onclick: () => grow(),
        },
        "Add neighbours",
      ),
      h(
        "button.answer.second",
        {
          title: isLarge
            ? "Take all of these out, to begin with something else"
            : "Draw the whole schematic again (O)",
          onclick: () => (isLarge ? showOnly(undefined, null) : showOnly()),
        },
        isLarge ? "Clear" : "Show all",
      ),
    );
  }
}

// ----------------------------------------------------- as the designer has drawn it

// The schematic in Virtuoso in place of the own drawing (copied.js). It is of the whole level, as
// it is there now. So a part of a level this program draws in its own way, and also two versions of
// which one has many elements that the other one does not have
const isRebuilt = () => !Copied.isFor(changeHere());
const mayCopy = () => look.isCopied && !at.only && !isRebuilt();
// The answer: `{ copy, isLooking, isStill }`, how it is drawn, whether Virtuoso is still being
// asked if that is so now, and whether it has just said that it is; `{ waits }`, it is being
// copied; or `{ why: [what it is, what to do] }`. `copy.versions`: what is different from the other
// version in it
const askCopy = (more) =>
  new Promise((done) => {
    const rows = Copied.rowsOf(changeHere());
    const isBefore = at.now !== undefined;
    questions.set(++asked, (said) =>
      done(
        said.copy
          ? { ...said, copy: { ...said.copy, versions: JSON.stringify([rows, isBefore]) } }
          : said,
      ),
    );
    api.postMessage({ type: "schematic", id: asked, path: at.level.path, isBefore, rows, ...more });
  });
// There is no drawing of the whole level: it is too large for the own way, and is not copied
const isTooLarge = () => Only.isLarge(at.level) && !(look.isCopied && at.copied && at.copied.copy);
// The drawing of the copy; undefined: there is none
function copyOf(level) {
  const { copy } = at.copied || {};
  const not = (...why) => void (at.copied = { why, copy: undefined });
  if (!copy) return undefined;
  if (copy.parts.length > Schematic.MOST) {
    return not(
      "This schematic is too large for one drawing",
      `It has ${Words.some(copy.parts.length, "symbol")}.`,
    );
  }
  if (level.elements.length && !copy.parts.some(({ is }) => is === "part")) {
    return not(
      `${copy.lib}/${copy.cell} in Virtuoso is another circuit`,
      "None of its devices is in this netlist.",
    );
  }
  try {
    return Copied.drawingOf(copy, level);
  } catch (e) {
    return not("This schematic is not drawn, by a fault of this program", e.message);
  }
}
// Draws the open level anew if there is something else to show now. All that is selected stays so.
// `more`: `isAsked`, `isOther`, as in ../copying.js
const STILL = "It is still the same in Virtuoso.";
let turns = 0;
async function redraw(more = {}) {
  const { level } = at;
  const turn = ++turns;
  const isOver = () => at.level !== level || turn !== turns;
  const whichOf = (one) => one && one.copy && `${one.copy.number} ${one.copy.versions}`;
  if (!level) return;
  if (more.isAsked && mayCopy() && !(at.drawing && at.drawing.isCopied)) {
    at.copied = { waits: true };
    showCopied();
  }
  const said = mayCopy() ? await askCopy(more) : undefined;
  if (said && said.copy) said.isLooking = said.isLooking && more.isAsked;
  const isStill = more.isAsked && said && said.isStill && at.drawing && at.drawing.isCopied;
  const draws = async () => {
    if (isOver()) return;
    if (at.drawing && whichOf(at.drawing) === whichOf(said)) {
      if (!at.only) at.copied = said;
      if (isStill) say(STILL);
      return showCopied();
    }
    const { selection } = at;
    const parts = Picked.isGroup(selection) ? at.group : Picked.partsOf(selection);
    const bits = Picked.netsOf(selection).map(bitsOf);
    if (Only.isLarge(level) && !at.only && !(said && said.copy)) {
      at.only = await Only.roomFor(level, undefined, parts, bits.flat(), around);
    }
    if (
      isOver() ||
      !(await draw(
        (next) => canvas.stateFor(next, (name) => name),
        { nameIn: (name) => name },
        said,
      ))
    ) {
      return;
    }
    const busOf = (nets) =>
      nets.length === 1
        ? nets
        : (([bus]) => (bus ? [bus[0]] : nets))(
            [...at.drawing.buses].filter(
              ([, all]) => all.length === nets.length && nets.every(Picked.among(all)),
            ),
          );
    pick(here(Picked.of(parts, at.drawing ? bits.flatMap(busOf) : bits.flat())));
    showFollowed();
    showMarks();
    showBar();
  };
  return (showing = showing.then(draws, draws));
}
// The one click: as it is in Virtuoso, or in the own way again
async function turnCopied() {
  setLook({ isCopied: !look.isCopied });
  if (look.isCopied && at.only) await showOnly();
  return redraw({ isAsked: look.isCopied });
}
// What is drawn, in the corner: which schematic it is and what is different in it, or why it is not
// there
function showCopied() {
  const { copied, draft, drawing, level } = at;
  const box = $("copied");
  const { copy, waits, why, isLooking } = copied || {};
  const isOn = drawing !== undefined && drawing.isCopied;
  const close = h(
    "button.plain",
    {
      title: "Draw it in this program's own way (C)",
      "aria-label": "Draw it in this program's own way",
      onclick: COMMANDS.copied,
    },
    icon("close"),
  );
  const words = (text, more = "") =>
    // (how to connect to Virtuoso is long, and was said already)
    h("span.words", { title: more }, text, more.length < 170 && h("small", {}, more));
  let line;
  if (!look.isCopied || !level || at.only) line = undefined;
  else if (isRebuilt()) {
    line = [
      icon("note"),
      words(
        `More than ${Copied.MANY} elements are new or gone`,
        "So this program draws both versions in its own way.",
      ),
    ];
  } else if (waits) line = [h("span.wheel"), words("Copying it from Virtuoso …")];
  else if (why && !(draft && !draft.isDone && !draft.past)) {
    line = [
      icon("warning", "warning"),
      words(...why),
      h("button.answer.second", { onclick: () => redraw({ isAsked: true }) }, "Try again"),
    ];
  } else if (isOn && copy) {
    const versions = [changeHere(), at.now !== undefined];
    const doubts = Copied.doubtsOf(copy, ...versions);
    const { isOther } = Copied.differencesOf(copy, ...versions);
    const open = (e) => openMenu(copyMenu(copy, doubts, isOther), ...below(e.currentTarget));
    line = [
      isLooking
        ? h("span.wheel", { title: "Looking whether it is still the same there" })
        : icon("away"),
      h(
        "button.words",
        { title: "What is known of it, and what one can do", onclick: open },
        "As in Virtuoso: ",
        h("b", {}, `${copy.lib}/${copy.cell}`),
        isOther && (at.now ? ", with these changes" : ", without these changes"),
      ),
      doubts.length > 0 &&
        h(
          "button.doubt",
          { title: "What this means", onclick: open },
          icon("warning"),
          doubts[0][0],
          doubts.length > 1 && ` and ${doubts.length - 1} more`,
        ),
    ].filter(Boolean);
  }
  box.hidden = !line;
  if (line) box.replaceChildren(...line, close);
}
// `isOther`: it is the other one of the versions that are compared
function copyMenu(copy, doubts, isOther) {
  const { lib, cell, view, saved, seen, isEdited, said } = copy;
  const MOST = 12;
  const rows = (all) => [
    ...all
      .slice(0, MOST)
      .map(([text, name]) => [text, () => pickSoon({ part: name }, true).then(() => tellText())]),
    all.length > MOST && `… and ${Words.whole(all.length - MOST)} more`,
  ];
  return [
    `Schematic ${cell} of the library ${lib}${view && view !== "schematic" ? `, view ${view}` : ""}${said && said !== lib ? `, which this netlist calls ${said}` : ""}. ${isEdited ? "It has changes that are not saved there yet" : `It was saved there on ${Words.when(saved * 1000)}`}, and was looked at on ${Words.when(seen)}.${isOther ? (at.now ? " It has the changes that are marked." : " It does not have the changes that are marked. What is new has its place only here.") : ""}`,
    ...doubts.flatMap(([title, all, note]) => [
      "-",
      ...(typeof all === "string" ? [`${title}. ${all}`] : [`${title}:`, ...rows(all), note]),
    ]),
    "-",
    isOther && !at.now && !at.draft && ["Update it in Virtuoso …", COMMANDS.update],
    ["Copy it again", () => redraw({ isAsked: true })],
    said !== undefined &&
      said !== lib && [
        "Take the one of another library …",
        () => redraw({ isAsked: true, isOther: true }),
      ],
    !at.now && [
      "Show it in Virtuoso",
      () => {
        pick();
        toVirtuoso();
      },
      "V",
    ],
    ["Draw it in this program's own way", COMMANDS.copied, "C"],
  ];
}

function showMarks() {
  marks =
    at.checks && !at.now
      ? at.checks.rows.filter((c) => c.definition === at.level.definition && c.level !== "note")
      : [];
  canvas.mark(
    marks.map((c) => ({
      level: c.level,
      part: c.element && partOf(c.element),
      net: c.net && followable(c.net),
      isBroken: c.kind === "no_cell" || c.kind === "pin_count",
    })),
  );
  showCompared();
}
const followable = (net) => (canvas.has(net) ? net : (busesOf.get(net) || [])[0] || net);

function showMessage(fault) {
  const { level, drawing, only } = at;
  const lines = [];
  if (fault) {
    lines.push(h("p", {}, `This level is not drawn, by a fault of this program: ${fault.message}`));
  } else if (!drawing && level.count) {
    lines.push(
      h(
        "p",
        {},
        `${only ? "These are" : "This level has"} ${Words.whole(only ? only.names.length : level.count)} elements: too many for one drawing.`,
      ),
      h(
        "p",
        {},
        "What you select is drawn alone: find a block, a device or a net by its name, click on its line in the netlist, or choose a block on the left.",
      ),
    );
  } else if (!drawing) lines.push(h("p", {}, "There is nothing to draw in this netlist."));
  else if (drawing.wrong.length) {
    lines.push(
      h(
        "p.warning",
        {},
        icon("warning"),
        ` This drawing does not show all connections of ${drawing.wrong.slice(0, 5).join(", ")}. Please read them in the netlist.`,
      ),
    );
  }
  $("message").hidden = !lines.length;
  $("message").className = drawing ? "is-small" : "";
  $("message").replaceChildren(...lines);
}

function showCrumbs() {
  const { level, deck, from } = at;
  const names = level.path ? level.path.split(".") : [];
  const path = (k) => names.slice(0, k).join(".");
  const isBlock = level.path && level.path !== level.top;
  const crumb = (text, k, title) =>
    h(
      "button",
      {
        onclick: () => go(path(k)),
        title,
        "aria-current": k === names.length ? "page" : undefined,
      },
      text,
    );
  $("crumbs").replaceChildren(
    (from &&
      h(
        "button.from",
        {
          onclick: () => api.postMessage({ type: "goBack" }),
          title: `Back to ${from}, which was open before`,
        },
        icon("back"),
        from,
      )) ||
      "",
    crumb(deck, 0, "The top level"),
    ...names.flatMap((name, k) => [
      h("span.arrow", {}, "›"),
      crumb(name.replace(/^\(|\)$/g, ""), k + 1, path(k + 1)),
    ]),
    isBlock &&
      h(
        "span.facts",
        {
          title: [
            `cell ${level.cell}`,
            Words.some(level.mosfets, "transistor"),
            level.copies !== 1 && Words.used(level.copies),
          ]
            .filter(Boolean)
            .join(", "),
        },
        level.cell,
      ),
  );
  fitBar();
}

// ----------------------------------------------------- compared with another version

// What is different from the other version; undefined: nothing is compared, or the netlist was read
// again since then
const changesNow = () => (at.changes && at.changes.version === at.version ? at.changes : undefined);
// The same in the open cell. (The numbers of the cells are new when the netlist was read again)
function changeHere() {
  const all = changesNow();
  return all && all.cells.find((one) => one.definition === openLevel().definition);
}
// What is different in all that a symbol stands for, with the names of the version that is shown
const nameOfRow = (row) => (at.now && row.was) || row.element;
function rowsOf(part) {
  const change = changeHere();
  return change
    ? change.rows.filter(
        (row) => row.is !== (at.now ? "new" : "gone") && partOf(nameOfRow(row)) === part,
      )
    : [];
}

function showCompared() {
  const { now, draft, drawing } = at;
  const changes = changesNow();
  document.body.dataset.version = now ? "before" : draft ? (draft.past ? "past" : "draft") : "now";
  canvas.compare(
    drawing
      ? Chips.of(drawing, changes && changeHere(), changes && changes.inside, now !== undefined)
      : { marks: [], chips: [], spots: [] },
  );
  showChange();
  showAhead();
}
// Who has changed the netlist, why, how much, and where: the line above the drawing (changed.js)
let places = [];
let placed; // all that is different, one after the other, and the comparison that has told it
let place; // where the person was led to last
function showChange() {
  const { deck, draft, now, level } = at;
  const changes = level && changesNow();
  const line =
    level &&
    Changed.of({
      deck,
      on: openLevel().definition,
      since: draft ? undefined : at.since,
      draft,
      changes,
    });
  if (changes !== placed) {
    [places, placed, place] = [changes ? Changed.placesOf(changes) : [], changes];
  }
  $("change").hidden = !line;
  if (!line) return;
  $("change").className = `is-${line.is}`;
  $("change").replaceChildren(
    ...Changed.nodesOf(
      line,
      { places, k: placeNow(), isBefore: now !== undefined },
      {
        say: (message) => api.postMessage(message),
        list: () => openSide("changes"),
        step: (by) => toChange(by),
        turn: (isBefore) => showVersion(isBefore),
      },
    ),
  );
}
// (what is different in the cell itself is at no part of it)
const placeNow = () =>
  place && !place.row && !at.selection && place.change.definition === openLevel().definition
    ? places.indexOf(place)
    : Changed.placeAt(
        places,
        openLevel().definition,
        at.selection && at.selection.part,
        at.now !== undefined,
      );
// To the next thing that is different, or to the one before, also in other levels. What is gone is
// shown in the version before
function toChange(by) {
  if (!places.length) return say("Nothing is compared, or nothing is different.");
  return toPlace(places[Changed.nextPlace(places, placeNow(), by, openLevel().definition)]);
}
function toPlace(to) {
  place = to;
  const { change, row } = place;
  const what = row && { part: row.element };
  if (row && row.is === "gone") return showBefore(change, what);
  if (!row && isSame(change.path, openLevel().path)) pick();
  go(change.path, what, true);
}
// the version before is on its way, `{ shown: the level that is there until then }`. (Whoever
// presses the key once more meanwhile does not want it)
let turning;
function turnVersion() {
  if (changeHere()) return showVersion(!(at.now || (turning && turning.shown === at.level)));
  say(
    changesNow()
      ? "Nothing is different in this cell. N: go to the next change"
      : "Nothing is compared.",
  );
}
const takeBack = (change, { element, is }) => toHistory("undo", { cell: change.cell, element, is });

// ------------------------------------------------------------- the history

// what has happened to an element, `cell element` => the answer, until there is another version
const pasts = new Map();
function pastOf(element) {
  const { cell = "" } = at.level;
  const key = `${cell} ${element}`;
  if (!pasts.has(key)) {
    pasts.set(
      key,
      ask("history", cell, element).then((answer) =>
        answer.found ? answer : { found: [], unknown: 0 },
      ),
    );
  }
  return pasts.get(key);
}

// What was changed in the netlist and is not in Virtuoso yet, in the same corner. It is not needed
// while the tab says it; and while something is proposed, the agent has not done yet, or the person
// compares the netlist with another one, only what waits there for an answer is shown
let quiet; // the netlist of which the designer does not want to know it
function showAhead() {
  const { ahead, file, since } = at;
  const isTab = isShown("ahead");
  const isBusy = at.draft || (since ? since.isWork || since.isAsked || since.fault : at.changes);
  const waits = ahead && (ahead.unsaved.length > 0 || ahead.atWork || (ahead.missing && !isBusy));
  const hide = () => {
    quiet = file;
    showAhead();
  };
  const line =
    ahead && !isTab && (waits || !(quiet === file || isBusy))
      ? panel.line(ahead, COMMANDS.update, hide)
      : undefined;
  $("ahead").hidden = !line;
  if (line) $("ahead").replaceChildren(...line);
  // once the designer has allowed it, the open tab looks by itself at a schematic of which it does
  // not know how it is
  if (
    isTab &&
    ahead &&
    ahead.isAllowed &&
    !ahead.atWork &&
    !ahead.fault &&
    ahead.sheets.some(({ isLooked }) => !isLooked)
  ) {
    api.postMessage({ type: "ahead", do: "look" });
  }
}

// The open level as the other version has it, or as it is now. The view stays, so that one can go
// to and fro and see what moves
async function showVersion(isBefore, what = chosen(), isPicked) {
  const change = changeHere();
  const now = openLevel();
  const shown = at.level;
  const own = { shown };
  turning = undefined;
  if ((!change && isBefore) || isBefore === (at.now !== undefined)) {
    return what && isPicked && pickSoon(what, true);
  } // (without `change` the comparison is over: then it goes back to the netlist)
  let level = now;
  if (isBefore) {
    turning = own;
    // (another instance can have had this path)
    const same = await ask("was", "children", now.path);
    level =
      !same.error && lower(same.cell || "") === lower(change.was || change.cell)
        ? same
        : await ask("was", "children", change.wasPath);
    if (turning !== own) return;
    turning = undefined;
    if (at.level !== shown || level.error) return;
  }
  // (one version can write MM1, and the other one mm1)
  const names = new Map(level.elements.map((e) => [lower(e.name), e.name]));
  const otherIn = namesIn(change, isBefore);
  const nameIn = (name) => names.get(lower(otherIn(name))) || otherIn(name);
  const target = Picked.again(what, nameIn);
  const next = isBefore ? Only.again(at.only, nameIn) : onlyNow();
  const like = isBefore ? placesHere(nameIn) : likeNow();
  Object.assign(at, {
    level,
    like,
    now: isBefore ? now : undefined,
    left: isBefore ? { own: at.only, other: next, like: at.like, nameIn } : undefined,
    only: next,
    drawing: undefined,
    content: undefined,
    ...NOTHING,
  });
  known.clear();
  readNames();
  showPoint();
  const only = await bring(target, next);
  if (at.level !== level) return;
  const asked = here(target);
  const room = isPicked
    ? await Only.roomFor(level, only, Picked.partsOf(asked), Picked.netsOf(asked), around)
    : only;
  if (at.level !== level) return;
  at.only = room;
  if (isBefore) at.left.other = room;
  if (!(await draw((next) => canvas.stateFor(next, nameIn), { nameIn }))) return;
  pick(here(target), isPicked);
  showFollowed();
  showMarks();
  askHere("content", level.path).then((content) => {
    if (at.level !== level || content.error) return;
    at.content = content;
    panel.update(at);
  });
  if (isBefore) say(`This is ${change.was || change.cell || "the top level"} in ${nameBefore()}`);
}
// The other version of a cell, with a part that is gone
function showBefore(change, what) {
  if (openLevel().definition === change.definition) return showVersion(true, what, true);
  coming = { path: change.path, what, isBefore: true };
  api.postMessage({ type: "go", path: change.path });
}

// ------------------------------------------------- the operating point of a simulation

const idOf = (result) => result && result.id;
const valuesHere = () =>
  at.drawing && at.level.volts ? Schematic.pointOf(at.level, at.drawing, look.beside) : undefined;

// What is not as it should be with the listing: [in a few words, in full]
function doubtsOf({
  isOld,
  isBusy,
  points,
  open,
  odd,
  checked,
  unplaced,
  silent,
  unsure,
  unsure_names: names,
}) {
  const { some } = Words;
  const all = [];
  const lost = [
    silent &&
      `${some(silent, "device")} of this netlist ${silent === 1 ? "is" : "are"} not in the listing`,
    unplaced &&
      `${some(unplaced, "device")} of the listing ${unplaced === 1 ? "is" : "are"} not in this netlist`,
  ].filter(Boolean);
  if (isBusy) {
    all.push([
      "It is being written",
      "The simulator is writing this file anew, so these are the values that it had before.",
    ]);
  }
  if (at.draft && !at.now) {
    all.push([
      "Without this change",
      "The values are from a simulation of the netlist as it is, so they do not have the change that is proposed.",
    ]);
  } else if (at.now && !at.draft) {
    all.push([
      "Not for the version before",
      `The values are those of the netlist as it is now: ${at.changes.name} has none.`,
    ]);
  } else if (at.level.volts === null) {
    all.push([
      "This level is not in it",
      "The simulation does not have this instance, so there are no values here.",
    ]);
  }
  if (odd > checked / 20) {
    all.push([
      "It does not fit this netlist",
      `${some(odd, "device")} of ${Words.whole(checked)} have other voltages in the listing than the nets that they are connected to. It can be the simulation of another version, or of another circuit.`,
    ]);
  } else if (odd) {
    all.push([
      `${some(odd, "device")} ${odd === 1 ? "does" : "do"} not fit`,
      `In the listing ${odd === 1 ? "it has" : "they have"} other voltages than the nets that ${odd === 1 ? "it is" : "they are"} connected to. The netlist can have been changed since then.`,
    ]);
  }
  if (lost.length) {
    all.push([
      some(silent + unplaced, "device") + (silent ? " without values" : " more in it"),
      `${lost.join(", and ")}. The netlist can have been changed since then.`,
    ]);
  }
  if (isOld) {
    all.push([
      "The netlist is newer",
      "The netlist was changed after this simulation, so the values can be those of other sizes. Simulate it again: the new values appear by themselves.",
    ]);
  }
  if (!points[open].devices) {
    all.push([
      "Only voltages",
      "This point has the voltages of the nets alone. For currents, regions and gm write the command .op into the netlist, and simulate it again.",
    ]);
  }
  if (unsure) {
    all.push([
      `${some(unsure, "net")} without a voltage`,
      `HSPICE prints only the first 8 letters of a name. These nets begin with the same ones as others of their cell, and nothing tells which voltage is theirs: ${names.slice(0, 12).join(", ")}${unsure > 12 ? " …" : ""}`,
    ]);
  }
  return all;
}
function showPoint() {
  const { result } = at;
  const bar = $("point");
  const had = document.activeElement && document.activeElement.id;
  bar.hidden = !result;
  if (!result) return;
  const names = Words.points(result.points);
  const doubts = doubtsOf(result);
  const choice = (id, title, rows, chosen, onchange) =>
    h(
      "select",
      {
        id,
        title,
        onchange,
        style: `width: ${Math.ceil(Schematic.style.measure((rows.find(([value]) => value === chosen) || rows[0])[1], 12)) + 24}px`,
      },
      rows.map(([value, text]) => h("option", { value, selected: value === chosen }, text)),
    );
  bar.replaceChildren(
    ...[
      icon("point"),
      h(
        "button.link",
        {
          id: "point-file",
          title: `${result.file}\nClick: choose another listing`,
          onclick: () => api.postMessage({ type: "listing" }),
        },
        result.name,
      ),
      names.length > 1
        ? choice(
            "point-number",
            "Which one of its operating points",
            names.map((name, k) => [k, name]),
            result.open,
            (e) => api.postMessage({ type: "point", number: +e.target.value }),
          )
        : h("span.only", {}, names[0]),
      choice(
        "point-beside",
        "What stands beside each transistor",
        Schematic.AT_TRANSISTORS,
        look.beside,
        (e) => {
          setLook({ beside: e.target.value });
          showValues();
        },
      ),
      doubts.length > 0 &&
        h(
          "button.doubt",
          {
            id: "point-doubt",
            title: "What this means",
            onclick: (e) =>
              openMenu(
                doubts.map(([, text]) => text),
                ...below(e.currentTarget),
              ),
          },
          icon("warning"),
          doubts[0][0],
          doubts.length > 1 && ` and ${doubts.length - 1} more`,
        ),
      result.power !== undefined &&
        h(
          "span.power",
          { title: "What all voltage sources deliver together" },
          `Power ${Words.amount(result.power, "W")}`,
        ),
      h(
        "button.plain",
        {
          title: "Hide the operating point",
          "aria-label": "Hide the operating point",
          onclick: () => api.postMessage({ type: "noListing" }),
        },
        icon("close"),
      ),
    ].filter(Boolean),
  );
  if (/^point-/.test(had) && $(had)) $(had).focus(); // (the arrow keys go from point to point)
}
// Other values in the same drawing
function showValues() {
  if (!at.drawing) return;
  canvas.show(at.drawing, canvas.state(), valuesHere(), { nameIn: (name) => name });
  lightSelection();
  showFollowed();
  showMarks();
  canvas.look();
}

// ------------------------------------------------------------------ the buttons

const COMMANDS = {
  open: () => openFiles($("do-more")),
  more: () => showMore($("do-more")),
  ask: () => offers[asking()] && api.postMessage({ type: "offer", number: asking() }),
  beside: () => {
    setLook({ isText: true, isBeside: !look.isBeside });
    api.postMessage({ ...inText(), isTurned: true });
  },
  back: () => step(-1),
  forward: () => step(1),
  up: () => goUp(),
  find: () => {
    $("find").focus();
    $("find").select();
  },
  zoomIn: () => canvas.zoom(1.3),
  zoomOut: () => canvas.zoom(1 / 1.3),
  zoomTwice: () => canvas.zoom(2),
  zoomHalf: () => canvas.zoom(1 / 2),
  zoomBox: () => canvas.aim(),
  fit: () => {
    canvas.fit();
    hint();
  },
  into: () => at.selection && at.selection.part !== undefined && goIn(at.selection.part),
  checks: () => (isShown("checks") ? setLook({ isPanel: false }) : openSide("checks")),
  properties: () => (isShown("properties") ? setLook({ isPanel: false }) : openSide("properties")),
  devices: () => (look.isTable ? setLook({ isTable: false }) : openTable()),
  point: () => api.postMessage({ type: at.result ? "noListing" : "showListing" }),
  text: () => {
    setLook(look.isText ? { isText: false, isTextClosed: true } : { isText: true });
    api.postMessage(look.isText ? inText() : { type: "noText" });
  },
  only: () => toggleOnly(),
  leaveOut: () => leaveOut(),
  clear: () => {
    if (!at.selection || Picked.netsOf(at.selection).length) follow();
    pick();
  }, // (first the selection, then the nets that are followed)
  virtuoso: () => toVirtuoso(),
  copied: () => turnCopied(),
  update: () => toUpdate(),
  nextChange: () => toChange(1),
  previousChange: () => toChange(-1),
  turnVersion: () => turnVersion(),
  picture: () => savePicture("png"),
  pictureSvg: () => savePicture("svg"),
  copyPicture: () => copyPicture(),
  help: () => showHelp(),
};
// The schematic in Virtuoso, with all that is selected here, or that of another level
function toVirtuoso(path) {
  api.postMessage({
    type: "virtuoso",
    ...(path !== undefined ? { at: path } : at.now ? {} : { what: inNetlist() }),
  });
}
// What goes into the schematics in Virtuoso. Whoever asks for that wants to look there, too: so the
// first time it asks if it may
function toUpdate() {
  const { ahead } = at;
  openSide("ahead");
  if (ahead && ahead.sheets.length && !ahead.atWork && (ahead.fault || !ahead.isAllowed)) {
    api.postMessage({ type: "ahead", do: "look" });
  } // (or else the tab does it, see showAhead)
}
const isShown = (tab) => look.isPanel && panel.tab() === tab;
// A click says what it is: in the panel, or while that is closed in a line below the drawing
// (showBrief)
function openSide(tab) {
  setLook({ isPanel: true });
  panel.show(tab);
  showBar();
}
// `more`: { isDeep, filter }, what the table shows (table.js)
function openTable(more) {
  table.show(atNow(), look.table, more);
  setLook({ isTable: true });
  table.focus();
}
function setLook(more) {
  look = { ...look, ...more };
  api.postMessage({ type: "look", look: more });
  showLook();
}
function showLook() {
  document.body.style.setProperty("--side", `${look.side}px`);
  document.body.classList.toggle("no-side", !look.isPanel);
  if (look.isTable && !table.isShown()) table.show(atNow(), look.table);
  if (!look.isTable) table.hide();
  showBar();
  showAhead();
  showBrief();
}

// The tip of a button begins with its name: in a narrow window the button has only the picture
const tipFor = (words, title, key) =>
  `${words ? `${words}\n` : ""}${title}${key ? ` (${key})` : ""}`;
function makeBar() {
  const button = (id, picture, words, title, key, more) =>
    h(
      "button.tool",
      {
        id: `do-${id}`,
        title: `${tipFor(words, title, key)}${more ? `\n${more}` : ""}`,
        "aria-label": title,
        onclick: () => COMMANDS[id](),
      },
      icon(picture),
      words && h("span.word", {}, words),
    );
  const gap = () => h("span.gap");
  const space = () => h("span.space");
  $("bar").replaceChildren(
    button("back", "back", "", "Back to the level before", "Alt+Left"),
    button("forward", "forward", "", "Forward again", "Alt+Right"),
    h("nav", { id: "crumbs", "aria-label": "Where you are" }),
    space(),
    h(
      "div.field",
      {},
      icon("find"),
      h("input", {
        id: "find",
        type: "search",
        placeholder: "Find a block, device or net",
        spellcheck: "false",
        autocomplete: "off",
        role: "combobox",
        "aria-controls": "found",
        "aria-expanded": "false",
        oninput: findSoon,
        onkeydown: findKey,
        onfocus: findSoon,
      }),
    ),
    space(),
    button("checks", "checks", "Checks", "What looks like a mistake in this netlist"),
    button(
      "virtuoso",
      "away",
      "Virtuoso",
      "Show the schematic in Virtuoso, with all that is selected here",
      "V",
    ),
    button("ask", "spark", "Ask", "Show or hide the agent: it sees what is open and selected here"),
    button("properties", "panel", "", "Show or hide the panel on the right", "Q"),
    button("more", "more", "", "Open a netlist, its history, a picture of the drawing, and help"),
  );
  // What is shown, and how large: these lie on the drawing, at its lower edge
  $("views").replaceChildren(
    button("text", "text", "Netlist", "Show or hide the text of the netlist"),
    button("beside", "beside", "", ""),
    button("devices", "table", "Devices", "All devices with their sizes, in a table"),
    gap(),
    button("point", "point", "Op point", "Show or hide the voltages and currents of a simulation"),
    button(
      "copied",
      "copied",
      "As in Virtuoso",
      "Copy the schematic from Virtuoso: draw it here as the designer has drawn it there, with its places, wires, symbols and texts",
      "C",
    ),
    gap(),
    button("zoomOut", "minus", "", "Smaller", "−", "Half as large ([)"),
    h(
      "button.tool",
      {
        id: "zoom",
        title: "Show it at its natural size",
        onclick: () => canvas.zoom(1 / canvas.state().view.k),
      },
      "100 %",
    ),
    button("zoomIn", "plus", "", "Larger", "+", "Twice as large (])\nZoom into a box (Z)"),
    button("fit", "fit", "", "Fit the drawing into the window", "F"),
  );
}
function showBar() {
  if (!$("do-back")) return;
  const set = (id, is) => ($(`do-${id}`).disabled = !is);
  const press = (id, is) => $(`do-${id}`).setAttribute("aria-pressed", String(is));
  set("back", trail.k > 0);
  set("forward", trail.k + 1 < trail.list.length);
  for (const id of ["zoomIn", "zoomOut", "fit"]) set(id, at.drawing);
  press("text", look.isText);
  const unsaved = (at.unsaved || []).join(", ");
  const way = look.isBeside
    ? "Put the netlist below the drawing"
    : "Put the netlist beside the drawing";
  $("do-text").classList.toggle("is-unsaved", unsaved !== "");
  $("do-text").title =
    `${tipFor("Netlist", "Show or hide the text of the netlist")}${unsaved ? `\nNot saved yet: ${unsaved}` : ""}`;
  $("do-beside").hidden = !look.isText;
  $("do-beside").title = way;
  $("do-beside").setAttribute("aria-label", way);
  $("do-beside").replaceChildren(icon(look.isBeside ? "below" : "beside"));
  $("do-text").setAttribute(
    "aria-label",
    `Show or hide the text of the netlist${unsaved ? `. Not saved yet: ${unsaved}` : ""}`,
  );
  $("do-ask").hidden = asking() < 0;
  const asks = at.waiting
    ? "The agent waits for your answer"
    : "Show or hide the agent: it sees what is open and selected here";
  $("do-ask").classList.toggle("is-waiting", at.waiting > 0);
  $("do-ask").title = tipFor("Ask", asks);
  $("do-ask").setAttribute("aria-label", asks);
  const { is, where } = at.light || {};
  const words = {
    on: `Connected: Virtuoso ${where}`,
    stuck: "Virtuoso does not answer: is a dialog open in it?",
    off: `Virtuoso ${where ? `${where} ` : ""}is not connected`,
  }[is];
  $("do-virtuoso").dataset.light = is || "";
  $("do-virtuoso").title =
    `${tipFor("Virtuoso", "Show the schematic in Virtuoso, with all that is selected here", "V")}${words ? `\n${words}` : ""}`;
  press("copied", look.isCopied);
  press("devices", look.isTable);
  press("point", at.result !== undefined);
  press("properties", isShown("properties"));
  press("checks", isShown("checks"));
  const { checks } = at;
  const n = checks ? checks.errors + checks.warnings : 0;
  const old = $("do-checks").querySelector(".count");
  if (old) old.remove();
  if (checks) {
    $("do-checks").append(
      h(
        `span.count.${checks.errors ? "error" : checks.warnings ? "warning" : "ok"}`,
        {},
        n ? Words.short(n) : "✓",
      ),
    );
  }
  fitBar();
}
// In a narrow window the buttons are without their names (bar.js)
let fitted; // what the bar was made to fit: its width, and what stands in it
function fitBar() {
  const bar = $("bar");
  const now = [
    window.innerWidth,
    $("do-checks").textContent,
    $("do-virtuoso").dataset.light,
    $("do-ask").hidden,
    at.waiting > 0,
    $("crumbs").textContent,
  ].join(" ");
  // (then there is no bar yet)
  if (now === fitted || document.body.classList.contains("is-empty")) return;
  Bar.fit(
    ({ classes, names }) => {
      bar.className = classes;
      for (const one of bar.querySelectorAll(".word")) {
        one.parentNode.classList.toggle(
          "is-named",
          !(one.hidden = !names.includes(one.parentNode.id.slice(3))),
        );
      }
    },
    () => bar.scrollWidth > bar.clientWidth,
  );
  fitted = now;
}
let widthTimer;
const tellWidth = () => api.postMessage({ type: "width", width: window.innerWidth });
window.addEventListener("resize", () => {
  fitBar();
  clearTimeout(widthTimer);
  widthTimer = setTimeout(tellWidth, 100);
});

// -------------------------------------------------------------------------- find

let findTimer;
let found = [];
let choice = 0;
let findText = "";
const findSoon = () => {
  clearTimeout(findTimer);
  findTimer = setTimeout(findNow, 90);
};
async function findNow() {
  const text = $("find").value.trim();
  findText = text;
  if (!at.level) return closeFound();
  if (!text) {
    return showFound(
      [],
      "A block, a device or a net · a part of the name is enough · * and ? stand for any letters · a path from another tool is fine too: X1.X2.M3, /I1/I2/M3, v(x1.out)",
    );
  }
  const answer = await ask("find", text.replace(/\t/g, " "), 50, openLevel().path);
  if (text !== $("find").value.trim() || document.activeElement !== $("find")) return;
  const rows = answer.rows || [];
  showFound(
    rows,
    !rows.length
      ? `Nothing has the name ${text}.`
      : answer.total > rows.length
        ? `The first ${rows.length} of ${Words.whole(answer.total)}. Type more of the name, or a path like X1.X2.M3.`
        : "Enter: go there",
    text,
  );
}
function showFound(rows, hint, text = "") {
  found = rows;
  choice = 0;
  const box = $("find").parentNode.getBoundingClientRect();
  const words = (r) =>
    r.kind === "cell"
      ? `cell, ${Words.used(r.copies)}`
      : r.kind === "net"
        ? "net"
        : r.of || Words.kind(r.kind);
  const place = (r) =>
    r.kind === "cell"
      ? ""
      : [
          `in ${r.path || "the top level"}`,
          r.cell &&
            r.path !== r.cell &&
            h(
              "small",
              {},
              ` ${r.cell}${r.copies > 1 ? ` ×${Words.short(r.copies)}` : r.copies ? "" : ", not used"}`,
            ),
        ];
  $("found").replaceChildren(
    ...found.map((r, k) =>
      h(
        "button.row",
        {
          role: "option",
          "aria-selected": String(k === choice),
          title: join(r.kind === "cell" ? "" : r.path, r.name),
          onmousedown: (e) => e.preventDefault(),
          onclick: () => take(k),
          onmouseenter: () => choose(k),
        },
        icon(
          r.kind === "net" ? "net" : r.kind === "cell" || r.kind === "block" ? "cell" : "device",
        ),
        h("span.what", {}, marked(r.name, text)),
        h("span.kind", {}, words(r)),
        h("span.where", {}, h("bdi", {}, place(r))),
      ),
    ),
    h("p.hint", {}, hint),
  );
  $("found").style.width = `${Math.max(box.width, Math.min(620, window.innerWidth - 20))}px`;
  putAt($("found"), box.left, box.bottom + 4);
  $("find").setAttribute("aria-expanded", "true");
}
// The part of a name that was looked for, in bold
function marked(name, text) {
  const last = lower(text.replace(/\)$/, "").split(/[./(]/).pop());
  const k = last && !/[*?]/.test(last) ? lower(name).indexOf(last) : -1;
  return k < 0
    ? [name]
    : [name.slice(0, k), h("b", {}, name.slice(k, k + last.length)), name.slice(k + last.length)];
}
function choose(k) {
  const rows = $("found").querySelectorAll(".row");
  if (!rows.length) return;
  choice = (k + rows.length) % rows.length;
  rows.forEach((r, n) => r.setAttribute("aria-selected", String(n === choice)));
  rows[choice].scrollIntoView({ block: "nearest" });
}
function take(k) {
  const r = found[k];
  if (!r) return;
  closeFound();
  $("sheet").focus();
  go(
    r.path,
    r.kind === "cell" ? undefined : r.kind === "net" ? { net: r.name } : { part: r.name },
    true,
  );
  if (r.kind !== "cell" && look.isPanel) panel.show("properties");
}
function closeFound() {
  $("found").hidden = true;
  $("find").setAttribute("aria-expanded", "false");
}
async function findKey(e) {
  if (e.key === "ArrowDown") choose(choice + 1);
  else if (e.key === "ArrowUp") choose(choice - 1);
  else if (e.key === "Enter") {
    clearTimeout(findTimer);
    if ($("find").value.trim() !== findText || $("found").hidden) await findNow();
    take(choice);
  } else if (e.key === "Escape") {
    clearTimeout(findTimer);
    $("find").value = "";
    closeFound();
    $("sheet").focus();
  } else return;
  e.preventDefault();
  e.stopPropagation();
}

// ------------------------------------------------------------ hints, tips and menus

// Something that has happened, for a few seconds. `isLasting`: until something else is said
let noteTimer;
function say(text, isLasting) {
  clearTimeout(noteTimer);
  $("note").textContent = text;
  $("note").hidden = !text;
  if (text && !isLasting) {
    noteTimer = setTimeout(() => ($("note").hidden = true), 4000 + 60 * text.length);
  }
}
// What the person has to know of the selection, and cannot see
function hint() {
  const { selection } = at;
  if (canvas.isAiming()) {
    return say(
      "Zoom into a box: draw it with the left button, or click on two of its corners · Esc: give up",
      true,
    );
  }
  const e = selection && elementOf(selection.part);
  const isCopy = e && at.drawing && at.drawing.isCopied;
  if (isCopy && !canvas.hasPart(partOf(e.name))) {
    return say(
      `${e.name} is not in the schematic in Virtuoso, only in this netlist · C: the drawing of this program, which has it`,
    );
  }
  if (isCopy && isOnlyHere(e.name)) {
    return say(
      `${e.name} is not in the schematic in Virtuoso yet, so its place is not from there · right click: more`,
    );
  }
  if (!selection && canvas.isPart()) {
    return say("This is a part of a large drawing · F: show all of it");
  }
  // (what the plugin is doing stays there until it is done)
  if ($("note").textContent !== atWork) say("");
}
// What is selected, in one line on the lower edge of the drawing: the panel says it in full. It
// takes no click but for its button, as what it covers can be what the person wants to click next
function showBrief() {
  const lines = look.isPanel ? undefined : briefOf();
  const button = (words, title, onclick) => h("button.link", { title, onclick }, words);
  $("brief").hidden = !lines;
  if (!lines) return;
  const [name, what, ...values] = lines;
  $("brief").replaceChildren(
    h("b", {}, name),
    h("span", {}, what),
    ...values.map(([words, text, cls]) =>
      h(`span${cls ? `.${cls}` : ""}`, {}, h("i", {}, words), text),
    ),
    button("All properties", "Show all of it in the panel on the right (Q)", () =>
      openSide("properties"),
    ),
  );
}
// `[name, what it is, ...[words, value, class]]`; undefined: nothing is selected
function briefOf() {
  const { selection, level } = at;
  if (!level || !selection || !at.drawing) return undefined;
  if (Picked.isGroup(selection)) return [chosenWords(), "selected"];
  if (selection.net !== undefined) {
    const volts = at.level.volts && at.level.volts[selection.net];
    const pins = level.elements.reduce(
      (sum, e) => sum + (e.pins || []).filter(([, net]) => net === selection.net).length,
      0,
    );
    return [
      selection.net,
      `net, ${Words.some(pins, "connection")} here`,
      ...(volts === undefined ? [] : [["Voltage", Words.volts(volts), "volt"]]),
    ];
  }
  const e = elementOf(selection.part);
  if (!e) return undefined;
  const kind = Schematic.kindOf(e);
  if (kind === "block") {
    return [
      e.name,
      e.cell ? `cell ${e.cell}` : `its cell ${e.model || ""} is missing`,
      ...(e.cell ? [["Transistors", Words.whole(e.mosfets || 0)]] : []),
      ...pointWords(kind, e).map((one) => [...one, "volt"]),
    ];
  }
  const point = e.op
    ? new Map(
        Words.point(kind, e, Schematic.bulkOf(e.op, kind === "pmos")).main.map(([words, text]) => [
          words,
          text,
        ]),
      )
    : new Map();
  const wanted = [
    "Region",
    "Id",
    "Ic",
    "Current",
    "Vgs",
    "Vbe",
    "Voltage",
    "Vds",
    "Vce",
    "gm",
    "gm / Id",
  ];
  return [
    e.name,
    [Words.brief(kind, e), e.model].filter(Boolean).join(" · ") || Words.start(Words.kind(kind)),
    ...wanted.filter((words) => point.has(words)).map((words) => [words, point.get(words), "volt"]),
  ];
}
// "5 elements and 2 nets"
const chosenWords = () => {
  const nets = Picked.netsOf(at.selection).length;
  const parts = at.group.length;
  return [parts && Words.some(parts, "element"), nets && Words.some(nets, "net")]
    .filter(Boolean)
    .join(" and ");
};

let tipTimer;
let tipAt; // `tipAt`: what the pointer is on
function showTip(what, e) {
  clearTimeout(tipTimer);
  $("tip").hidden = true;
  tipAt = what;
  if (!what || !at.level) return;
  const [x, y] = [e.clientX, e.clientY];
  tipTimer = setTimeout(async () => {
    const lines = tipOf(what);
    if (!lines) return;
    $("tip").replaceChildren(...lines);
    putAt($("tip"), x + 14, y + 18);
    const inside = what.part !== undefined && (await insideOf(what.part));
    if (!inside || tipAt !== what || $("tip").hidden) return;
    $("tip").append(inside);
    putAt($("tip"), x + 14, y + 18);
  }, 350);
}
// A small drawing of what is inside a block; undefined: it is a device, or nobody could read it
async function insideOf(name) {
  const e = at.level.elements.find((one) => partOf(one.name) === name);
  if (!e || !e.cell || Schematic.kindOf(e) !== "block" || e.parts > 80) return undefined;
  const level = await askHere("children", join(at.level.path, e.name));
  const drawing =
    !level.error && (await Drawings.of({ ...level, volts: undefined }).catch(() => undefined));
  if (!drawing) return undefined;
  const box = Symbols.boxOf(drawing, Schematic.style.measure);
  const k = Math.min(1, 400 / box.width, 240 / box.height);
  const { world } = Symbols.draw(drawing);
  if (k < 0.3) return undefined;
  world.removeAttribute("id");
  return make(
    "svg",
    {
      class: "inside",
      width: Math.ceil(box.width * k),
      height: Math.ceil(box.height * k),
      viewBox: `${box.x} ${box.y} ${box.width} ${box.height}`,
    },
    world,
  );
}
// What the schematic in Virtuoso has of an element that is copied from there, if that is not what
// the netlist has
const isOnlyHere = (name) =>
  at.drawing !== undefined && at.drawing.parts.some((p) => p.isAdded && p.name === name);
function thereOf(p) {
  if (!at.drawing.isCopied) return [];
  if (p.isAdded) {
    return [
      h(
        "p.other",
        {},
        "The schematic in Virtuoso does not have it, so its place is not from there",
      ),
    ];
  }
  const { wrong, values } = at.drawing.copy.differences;
  const all = [
    ...values.filter(({ name }) => name === p.name).map(({ field, here }) => `${field} ${here}`),
    ...wrong.filter(({ name }) => name === p.name).map(({ pin, here }) => `pin ${pin} on ${here}`),
  ];
  return [
    p.count > 1 &&
      h(
        "p",
        {},
        `${p.label} in the schematic, ${p.name} and ${Words.whole(p.count - 1)} more in the netlist`,
      ),
    all.length > 0 && h("p.other", {}, `In the schematic: ${all.join(", ")}`),
  ].filter(Boolean);
}
// What is different in an element, a line for each thing
const wasOf = (row) =>
  row.is === "changed"
    ? Words.changes(row).map(([words, was, now]) =>
        h(
          "p.value.was-now",
          {},
          h("span", {}, words),
          was ? h("s", {}, was) : "nothing",
          " → ",
          h("b", {}, now || "nothing"),
        ),
      )
    : [
        h(
          "p.was-now",
          {},
          row.is === "new"
            ? `It is new: ${Words.about(row)}`
            : row.is === "gone"
              ? `It is gone: ${Words.about(row)}`
              : `It was ${row.was}`,
        ),
      ];
function tipOfChip({ elements, isInside, part }) {
  const change = changeHere();
  const rows = change ? change.rows.filter(({ element }) => elements.includes(element)) : [];
  const MOST = 8;
  if (isInside) {
    const { e } = at.drawing.parts.find((p) => p.name === part);
    return [
      h("b", {}, part),
      h(
        "p",
        {},
        `${Words.some(at.changes.inside[e.cell], "change")} in the cell ${e.cell}, with all levels below`,
      ),
      h("p.hint", {}, "Click: go in"),
    ];
  }
  return [
    ...rows
      .slice(0, MOST)
      .flatMap((row) => [h("p", {}, h("b", {}, nameOfRow(row))), ...wasOf(row)]),
    rows.length > MOST && h("p.hint", {}, `… and ${Words.whole(rows.length - MOST)} more`),
    rows.some((row) => row.is === "gone") && !at.now && h("p.hint", {}, "Click: show where it was"),
  ].filter(Boolean);
}
function tipOf(what) {
  if (what.chip) return tipOfChip(what.chip);
  if (what.check !== undefined) {
    const c = marks[what.check];
    return c && [h("b", {}, c.title), h("p", {}, c.more)];
  }
  if (what.net !== undefined) {
    const bits = bitsOf(what.net);
    const n = bits.length;
    const pins = at.drawing.parts.reduce(
      (sum, p) => sum + p.e.pins.filter(([, net]) => net === what.net).length,
      0,
    );
    const volts =
      (at.level.volts && bits.map((bit) => at.level.volts[bit]).filter((x) => x !== undefined)) ||
      [];
    const voltage =
      n === 1
        ? volts.map((x) => Words.volts(x))
        : volts.length > 0 &&
          (volts.every((x) => Math.abs(x - volts[0]) < 1e-6)
            ? `each ${Words.volts(volts[0])}`
            : `${Words.volts(Math.min(...volts))} … ${Words.volts(Math.max(...volts))}`);
    const { others = 0, names = [] } = (what.isOpen && at.ends.get(bits[0])) || {};
    const away =
      others > names.length ? [...names, ...Array(others - names.length).fill("")] : names;
    const click = !at.followed
      ? "Click: follow it"
      : followedAs([what.net])
        ? "Click: show where it goes · Ctrl+click: stop following it"
        : "Click: follow only this one · Ctrl+click: follow it too";
    const twice = what.isOpen
      ? "double-click: draw what it leads to"
      : what.isPin && !isTop() && "double-click: go up to the net above";
    return [
      h("b", {}, what.net),
      voltage && h("span.volt", {}, "  ", voltage),
      h("p", {}, n > 1 ? `bus of ${n} nets` : `net, ${Words.some(pins, "connection")} here`),
      others > 0 && h("p", {}, `leads to ${Words.names(away, Math.min(5, names.length + 1))}`),
      h(
        "p.hint",
        {},
        twice ? `${click} · ${twice}` : at.followed ? click : `${click} through all levels`,
      ),
    ].filter(Boolean);
  }
  const p = at.drawing.parts.find((one) => one.name === what.part);
  if (!p) return undefined;
  const e = p.e;
  const raw = at.level.elements.find((one) => one.name === p.name) || e;
  const kind = Schematic.kindOf(raw);
  const { main } = Words.values(kind, raw);
  const values = raw.op ? pointWords(kind, raw) : [];
  const point = values.map(([words, text]) => h("p.value.volt", {}, h("span", {}, words), text));
  const rows = rowsOf(p.name);
  const changed =
    rows.length > 0 &&
    rows.length < 4 &&
    h(
      "div.changed",
      {},
      h(
        "p.hint",
        {},
        at.now ? "What is different after that:" : `What is different from ${nameBefore()}:`,
      ),
      rows.map(wasOf),
    );
  if (kind === "block") {
    return [
      h("b", {}, e.name),
      h(
        "p",
        {},
        e.cell
          ? `cell ${e.cell}, ${Words.some(e.mosfets || 0, "transistor")}`
          : `the netlist does not have its cell ${e.model || ""}`,
      ),
      changed,
      ...thereOf(p),
      ...point,
      e.cell && at.level.elements.length > 0 && h("p.hint", {}, "Double-click: go in"),
    ].filter(Boolean);
  }
  const more = at.drawing.isCopied
    ? 0
    : at.level.elements.filter((one) => partOf(one.name) === p.name).length - 1;
  return [
    h("b", {}, p.name),
    h(
      "p",
      {},
      Words.start(Words.kind(kind)),
      raw.model || raw.cell ? ` · ${raw.model || raw.cell}` : "",
    ),
    ...main.slice(0, 9).map(([words, text]) => h("p.value", {}, h("span", {}, words), text)),
    main.length > 9 && h("p.hint", {}, "… Click: all of its values"),
    ...point,
    h("p.pins", {}, raw.pins.map(([pin, net]) => `${Words.pin(kind, pin)} ${net}`).join(" · ")),
    changed,
    ...thereOf(p),
    more > 0 && h("p", {}, `drawn together with ${Words.some(more, "equal device")}`),
  ].filter(Boolean);
}

// An element at the operating point, in a few lines: `[words, text]`
function pointWords(kind, e) {
  if (kind === "block") {
    return supplies(e).map(([net, x]) => [
      "Supply",
      `${Number.isNaN(x) ? "not known" : Words.amperes(x)} from ${net}`,
    ]);
  }
  const rows = new Map(
    Words.point(kind, e, Schematic.bulkOf(e.op, kind === "pmos")).main.map(([words, text]) => [
      words,
      text,
    ]),
  );
  const line = (words, ...names) => [
    words,
    names
      .filter((name) => rows.has(name))
      .map((name) => (/^V[gdtbc]/.test(name) ? `${name} ${rows.get(name)}` : rows.get(name)))
      .join(", "),
  ];
  return [
    line("Current", "Id", "Ic", "Current", "Region"),
    line("Bulk", "Bulk current"),
    line("Voltage", "Voltage"),
    line("Gate", "Vgs", "Vth"),
    line("Drain", "Vds", "Vdsat"),
    line("Margin", "Margin"),
    line("Base", "Vbe"),
    line("Collector", "Vce"),
    line("gm", "gm"),
    line("gm / Id", "gm / Id"),
    line("Power", "Power"),
    line("Delivers", "Delivers"),
  ].filter(([, text]) => text);
}
// What a block takes from each supply, `[net, current]`: nothing if it is not drawn
const supplies = (e) =>
  at.drawing && e.op ? Schematic.supplyOf(e, Schematic.suppliesOf(at.drawing)) : [];

function openMenu(items, x, y) {
  $("menu").replaceChildren(
    ...items.filter(Boolean).map((item) =>
      item === "-"
        ? h("hr")
        : typeof item === "string"
          ? h("p.hint", {}, item)
          : h(
              "button",
              {
                role: "menuitem",
                disabled: !item[1],
                onclick: () => {
                  closeMenu();
                  item[1]();
                },
              },
              h("span", {}, item[0]),
              item[2] && h("kbd", {}, item[2]),
            ),
    ),
  );
  putAt($("menu"), x, y);
  const first = $("menu").querySelector("button:not(:disabled)");
  if (first) first.focus();
}
let offers = []; // what other plugins do with the selection: `[title, key, isButton]`
// (this one is the button "Ask", and no entry of a menu)
const asking = () => offers.findIndex(([, , isButton]) => isButton);
const offered = () =>
  at.now
    ? []
    : offers
        .map(
          ([title, key, isButton], number) =>
            !isButton && [title, () => api.postMessage({ type: "offer", number }), key],
        )
        .filter(Boolean);
const closeMenu = () => ($("menu").hidden = true);
$("menu").addEventListener("mouseover", ({ target }) => {
  const over = target.closest("button:enabled");
  if (over) over.focus();
}); // (one entry is marked, by the mouse or by the arrow keys)
function showMenu(what, x, y) {
  if (!at.level) return;
  $("tip").hidden = true;
  const { chip, ...target } = what || {};
  const lost = chip && chip.is === "gone" && !at.now && chip;
  if (lost) {
    return openMenu(
      [
        ["Show where it was", () => showBefore(changeHere(), Picked.of(lost.elements))],
        lost.elements.length < 2 &&
          at.since &&
          !at.draft && [
            "Take it back",
            () => takeBack(changeHere(), { element: lost.elements[0], is: "gone" }),
          ],
      ],
      x,
      y,
    );
  }
  if (chip) what = target;
  if (what && !isChosen(what)) pick(what);
  const { selection, only } = at;
  const isAll = !only && !isTooLarge();
  const all = only && !isTooLarge() && ["Show the whole schematic", () => showOnly(), "O"];
  const alone = ["Show only what is selected", selection && (() => showChosen()), isAll && "O"];
  const sheet = [
    ["Fit the drawing into the window", COMMANDS.fit, "F"],
    ["Zoom into a box", at.drawing && COMMANDS.zoomBox, "Z"],
    ["Go up one level", !isTop() && COMMANDS.up, "B"],
    all || (isAll && alone),
    "-",
    [
      "Show this schematic in Virtuoso",
      () => {
        pick();
        toVirtuoso();
      },
      "V",
    ],
    ["Show here what is selected in Virtuoso", () => api.postMessage({ type: "fromVirtuoso" })],
    [
      look.isCopied
        ? "Draw it in this program's own way"
        : "Copy it from Virtuoso, as it is drawn there",
      COMMANDS.copied,
      "C",
    ],
    ["Update the schematic in Virtuoso …", COMMANDS.update],
    "-",
    ["History of this netlist", COMMANDS.history],
    "-",
    ["Copy the picture", at.drawing && COMMANDS.copyPicture],
    ["Save the picture …", at.drawing && COMMANDS.picture],
  ];
  const more = offered();
  if (!what || !selection) return openMenu([...sheet, more.length > 0 && "-", ...more], x, y);
  const text = !at.now && ["Show in the netlist", showInText];
  const virtuoso = !at.now && ["Show in Virtuoso", COMMANDS.virtuoso, "V"];
  const out = only && at.group.length > 0 && ["Leave out of this drawing", leaveOut, "Del"];
  if (Picked.isGroup(selection)) {
    return openMenu(
      [
        alone,
        ["Properties", () => openSide("properties"), "Q"],
        text,
        virtuoso,
        ...more,
        "-",
        [
          at.group.length ? "Copy their paths" : "Copy their full names",
          () => copyChosen(),
          "Ctrl+C",
        ],
        "-",
        out,
        all,
        ["Clear the selection", COMMANDS.clear, "Esc"],
      ],
      x,
      y,
    );
  }
  if (selection.net !== undefined) {
    const full = nameOf(selection.net);
    const isBus = bitsOf(selection.net).length > 1;
    const pin = !isTop() && at.level.ports.find(([name]) => name === selection.net);
    const isOne = at.followed.all.length === 1;
    return openMenu(
      [
        ["Show where it goes", () => openSide("properties")],
        isOpenEnd(selection.net) && ["Draw what it leads to", () => grow(bitsOf(selection.net))],
        !only && alone,
        text,
        virtuoso,
        pin && ["Go up to the net above", () => goUp(selection.net)],
        ...more,
        "-",
        ["Copy its name", () => copy(selection.net)],
        !isBus && ["Copy its full name", () => copy(full), "Ctrl+C"],
        !isBus && [
          `Copy as v(${full.length > 28 ? "…" + full.slice(-26) : full})`,
          () => copy(`v(${full})`),
        ],
        "-",
        all,
        !isOne &&
          followedAs([selection.net]) && [
            "Stop following this one",
            () => toggle({ net: selection.net }),
          ],
        [isOne ? "Stop following it" : "Stop following all", COMMANDS.clear, "Esc"],
      ],
      x,
      y,
    );
  }
  const e = elementOf(selection.part);
  const isBlock = e && Schematic.kindOf(e) === "block";
  const path = join(at.level.path, selection.part);
  const rows =
    at.since && !at.draft ? rowsOf(selection.part).filter((row) => !Words.isSmall(row)) : [];
  openMenu(
    [
      isBlock && ["Go in", e.cell && COMMANDS.into, "E"],
      ["Properties", () => openSide("properties"), "Q"],
      rows.length === 1 && ["Take its change back", () => takeBack(changeHere(), rows[0])],
      text,
      !at.now && isOnlyHere(selection.part)
        ? ["Update the schematic in Virtuoso …", COMMANDS.update]
        : virtuoso,
      !at.now && isBlock && e.cell && ["Open its schematic in Virtuoso", () => toVirtuoso(path)],
      ...more,
      "-",
      ["Copy its path", () => copy(path), "Ctrl+C"],
      ["Copy its name", () => copy(selection.part)],
      e && e.cell && isBlock && ["Copy the name of its cell", () => copy(e.cell)],
      "-",
      out,
      ...sheet.slice(0, 4),
    ],
    x,
    y,
  );
}
// Is it one of those that are selected? Then a right click is on all of them
const isChosen = (what) =>
  what.check === undefined &&
  Picked.has(
    Picked.of(Picked.partsOf(at.selection).map(partOf), Picked.netsOf(at.selection)),
    what,
  );
const below = (button) => {
  const r = button.getBoundingClientRect();
  return [r.left, r.bottom + 4];
};
function openFiles(button) {
  const browse = () => api.postMessage({ type: "open" });
  const { recent = [], here = [], folder } = files;
  const list = (title, all) =>
    all.length
      ? [
          "-",
          title,
          ...all
            .slice(0, 9)
            .map((f) => [
              [f.name, h("small", {}, f.place)],
              () => api.postMessage({ type: "open", path: f.path }),
            ]),
        ]
      : [];
  const other = recent.filter((f) => f.path !== at.file);
  if (!at.level && !other.length && !here.length) return browse();
  openMenu(
    [
      ["Open a netlist …", browse],
      at.level && ["Compare with another file …", () => api.postMessage({ type: "compare" })],
      at.level && ["History of this netlist", () => toHistory("open")],
      at.level && [
        "Show the operating point of a simulation …",
        () => api.postMessage({ type: "listing" }),
      ],
      ...list("Opened before", other),
      ...list(
        `In the folder ${folder}`,
        here.filter((f) => f.path !== at.file),
      ),
    ],
    ...below(button),
  );
}
// What is not needed every minute
const showMore = (button) =>
  openMenu(
    [
      ["Open a netlist …", () => openFiles(button)],
      ["History of this netlist", () => toHistory("open")],
      ["Compare with another file …", at.level && (() => api.postMessage({ type: "compare" }))],
      ["Picture of the drawing …", at.drawing && (() => showPictures(button))],
      "-",
      ["Go up one level", !isTop() && COMMANDS.up, "B"],
      "-",
      ["Help: what the symbols and the keys mean", COMMANDS.help, "?"],
    ],
    ...below(button),
  );
const showPictures = (button) =>
  openMenu(
    [
      ["Copy the picture", COMMANDS.copyPicture],
      ["Save as PNG …", COMMANDS.picture],
      ["Save as SVG, for documents …", COMMANDS.pictureSvg],
      "-",
      [
        "All schematics in one file, to print or send …",
        () => api.postMessage({ type: "document" }),
      ],
    ],
    ...below(button),
  );

function copy(text, words) {
  api.postMessage({ type: "copy", text });
  say(words || `Copied: ${text}`);
}
// The paths of what is selected, one in a line
function chosenText() {
  const { selection, level, group } = at;
  const nets = Picked.netsOf(selection).map(nameOf);
  const parts = Picked.isGroup(selection) ? group : Picked.partsOf(selection);
  return [...parts.map((name) => join(level.path, name)), ...nets].join("\n");
}
const copiedWords = () =>
  `Copied: ${Picked.isGroup(at.selection) ? `${chosenWords()}, one in each line` : chosenText()}`;
const copyChosen = () => copy(chosenText(), copiedWords());

// --------------------------------------------------------------------- a picture

// The drawing as a file: dark on white, as a document needs it, with the nets that are followed
function pictureOf() {
  const { level, deck, only, draft, now } = at;
  const past = draft && draft.past;
  const isOwn = at.since || past;
  const ofWhich =
    now && (past || !draft)
      ? isOwn
        ? `${deck}, ${at.changes.name}`
        : at.changes.name
      : past
        ? `${deck}, ${Changed.versionOf(past)}`
        : deck;
  const { copy: world, room: b } = canvas.whole();
  const title = [
    level.path && level.path !== level.top
      ? `${level.cell} · ${level.path}`
      : level.cell || "top level",
    only && `only ${Words.whole(only.names.length)} of ${Words.some(level.count, "element")}`,
    ofWhich,
    at.drawing.isCopied && `as ${at.drawing.copy.lib}/${at.drawing.copy.cell} in Virtuoso`,
    changeHere() &&
      !at.now &&
      (at.draft && !at.draft.past
        ? "with a change that is proposed"
        : `compared with ${at.changes.name}`),
    level.volts &&
      `operating point of ${at.result.name}, ${Words.points(at.result.points)[at.result.open]}`,
  ]
    .filter(Boolean)
    .join(" · ");
  for (const n of world.querySelectorAll("#marks, .hit")) n.remove();
  for (const n of world.querySelectorAll(".selected, .near")) {
    n.classList.remove("selected", "near");
  }
  for (const n of world.querySelectorAll("[data-chip]")) n.removeAttribute("data-chip");
  world.setAttribute("transform", `translate(${20 - b.x},${44 - b.y})`);
  world.removeAttribute("style");
  const width = Math.ceil(Math.max(b.width + 40, Schematic.style.measure(title, 13) + 40));
  const height = Math.ceil(b.height + 64);
  const font = getComputedStyle(document.body).fontFamily;
  const svg = make(
    "svg",
    { xmlns: "http://www.w3.org/2000/svg", width, height, viewBox: `0 0 ${width} ${height}` },
    make(
      "style",
      {},
      `svg { ${Symbols.print}${lights.length ? ` ${Hues.print}` : ""} font-family: ${font}; } ${Symbols.css}${at.drawing.isCopied ? Copied.css : ""}${changeHere() ? Chips.css : ""}${lights.length ? Hues.css : ""}`,
    ),
    make("rect", { width, height, fill: "#ffffff" }),
    make("text", { x: 20, y: 24, style: "font-size: 13px; font-weight: 600" }, title),
    world,
  );
  return {
    text: new XMLSerializer().serializeToString(svg),
    width,
    height,
    name: `${(level.cell || deck).replace(/[^\w.-]+/g, "_")}`,
  };
}
async function pixels() {
  const { text, width, height, name } = pictureOf();
  const scale = Math.min(2, 12000 / width, 12000 / height, Math.sqrt(8e7 / (width * height)));
  const image = new Image();
  const sheet = document.createElement("canvas");
  await new Promise((done, fail) => {
    Object.assign(image, {
      onload: done,
      onerror: () => fail(new Error("the picture was not made")),
    }).src = "data:image/svg+xml;charset=utf-8," + encodeURIComponent(text);
  });
  [sheet.width, sheet.height] = [Math.round(width * scale), Math.round(height * scale)];
  sheet.getContext("2d").drawImage(image, 0, 0, sheet.width, sheet.height);
  return { sheet, name };
}
// Waits while a level is being drawn. false: there is no drawing of it
async function isDrawn() {
  for (let last; last !== showing;) await (last = showing).catch(() => {});
  if (!at.drawing) say("This level has no drawing.");
  return at.drawing !== undefined;
}
async function savePicture(type) {
  if (!(await isDrawn())) return;
  if (type === "svg") {
    const { text, name } = pictureOf();
    return api.postMessage({ type: "save", name: `${name}.svg`, text });
  }
  const { sheet, name } = await pixels();
  api.postMessage({ type: "save", name: `${name}.png`, data: pngOf(sheet) });
}
// in base 64. toBlob() waits until the window has nothing else to do: often 7 seconds
const pngOf = (sheet) => sheet.toDataURL("image/png").split(",")[1];
async function copyPicture() {
  if (!(await isDrawn())) return;
  const { sheet } = await pixels();
  for (let k = 0; k < 40 && !document.hasFocus(); k++) {
    await new Promise((done) => setTimeout(done, 50));
  } // (it comes back from the menu a moment later, and without it the clipboard is closed)
  try {
    const bytes = Uint8Array.from(atob(pngOf(sheet)), (c) => c.charCodeAt(0));
    await navigator.clipboard.write([
      new ClipboardItem({ "image/png": new Blob([bytes], { type: "image/png" }) }),
    ]);
    say("The picture is copied: paste it into a document or a mail.");
  } catch (e) {
    say(`The picture was not copied (${e.message}). Save it as a file instead.`);
  }
}

// ----------------------------------------------------------------- start and help

// for the menu of the button "Open", too: { recent, here, folder, isConnected: Virtuoso may be told
// something }
let files = {};
function showStart(message) {
  files = message;
  if (at.draft && !message.isOpening) {
    // what was drawn was proposed, and is not wanted
    Object.assign(at, {
      level: undefined,
      drawing: undefined,
      only: undefined,
      draft: undefined,
      file: undefined,
      checks: undefined,
      followed: undefined,
      changes: undefined,
      since: undefined,
      ...NOTHING,
    });
    Object.assign(trail, { list: [], k: -1 });
    canvas.show();
    $("view").classList.remove("is-draft");
    $("change").hidden = $("followed").hidden = $("only").hidden = $("copied").hidden = true;
    $("crumbs").replaceChildren();
    showBar();
  }
  if (at.level || message.isOpening) return;
  const { recent, here, folder, fault, isConnected } = message;
  const list = (title, all) =>
    all.length > 0 &&
    h(
      "section",
      {},
      h("h3", {}, title),
      all.map((f) =>
        h(
          "button.file",
          { onclick: () => api.postMessage({ type: "open", path: f.path }), title: f.path },
          icon("file"),
          h("span", {}, h("b", {}, f.name), h("small", {}, f.place)),
        ),
      ),
    );
  document.body.classList.add("is-empty");
  $("start").replaceChildren(
    h(
      "div",
      {},
      h("h1", {}, "See a netlist as a schematic"),
      h(
        "p",
        {},
        "Open an HSPICE, SPICE or CDL netlist. From Virtuoso: the button “HSPICE Netlist” in the toolbar of a schematic writes one and opens it here",
        !isConnected && ", once Virtuoso is connected",
        ". File → Export → CDL in its main window, and the simulator hspiceD in ADE, write one too.",
      ),
      fault && h("p.fault", {}, icon("error"), fault),
      h(
        "p.choices",
        {},
        h(
          "button.big",
          { id: "start-open", onclick: () => api.postMessage({ type: "open" }) },
          icon("open"),
          "Open a netlist …",
        ),
        h(
          "button.big.second",
          { id: "start-example", onclick: () => api.postMessage({ type: "example" }) },
          icon("play"),
          "Try the example",
        ),
        !isConnected &&
          h(
            "button.big.second",
            { id: "start-connect", onclick: () => api.postMessage({ type: "connect" }) },
            icon("away"),
            "Connect to Virtuoso",
          ),
      ),
      list(`Netlists in the folder ${folder}`, here),
      list("Opened before", recent),
      h(
        "p.hint",
        {},
        "Then: click a device or a wire to see what it is, double-click a block to go in, and look at Checks for what may be a mistake.",
      ),
    ),
  );
}
function showReading({ name }) {
  if (at.level) return say(`Reading ${name} …`);
  document.body.classList.add("is-empty");
  $("start").replaceChildren(
    h("div.reading", {}, h("span.wheel"), h("p", {}, `Reading ${name} …`)),
  );
}

function showHelp() {
  if (!$("help").hidden) return closeHelp();
  const symbols = [
    ["nmos", "NMOS transistor: the arrow is at the source, the body opposite to the gate"],
    ["pmos", "PMOS transistor: a circle at the gate"],
    ["tied", "Its body is on the net of the source"],
    ["resistor", "Resistor"],
    ["capacitor", "Capacitor"],
    ["diode", "Diode"],
    ["inductor", "Inductor"],
    ["vsource", "Voltage source"],
    ["isource", "Current source"],
    ["e", "Controlled source: E, F, G, H"],
    ["block", "A block: a cell with a circuit inside"],
    ["supply", "Power supply"],
    ["ground", "Ground"],
    ["pin", "A pin of this cell; it points where the signal goes"],
    ["open", "Only a part is drawn: this net leads to more"],
    ["bus", "A thick wire: a bus, several nets"],
  ];
  const keys = (rows) =>
    h(
      "dl",
      {},
      rows.map(([key, words]) => [
        h(
          "dt",
          {},
          key.split(" / ").map((k, n) => [n ? " or " : "", h("kbd", {}, k)]),
        ),
        h("dd", {}, words),
      ]),
    );
  // (a button, which can be without its name in a narrow window)
  const named = (name, picture) => h("b", {}, icon(picture), `${name} `);
  $("help").replaceChildren(
    h(
      "div.sheet",
      {},
      h(
        "button.plain.close",
        { "aria-label": "Close", title: "Close (Esc)", onclick: closeHelp },
        icon("close"),
      ),
      h("h2", {}, "How to read and use this drawing"),
      h(
        "div.columns",
        {},
        h(
          "section",
          {},
          h("h3", {}, "Symbols"),
          h(
            "div.symbols",
            {},
            symbols.map(([kind, words]) => [
              h("span", {}, Symbols.sample(kind)),
              h("span", {}, words),
            ]),
          ),
          h(
            "p.hint",
            {},
            "A netlist has no places, so the program chooses them: each connection is the one in the netlist, but the drawing is not that of Virtuoso. The key C draws it as it is there, with the same symbols, wires and texts. Nets with the same name are connected, also without a wire. Equal devices in parallel are one symbol with ×4.",
          ),
        ),
        h(
          "section",
          {},
          h("h3", {}, "Mouse"),
          keys([
            ["Click", "Show what it is; a net stays lit in all levels"],
            ["Ctrl+click", "Select one more, or one less: devices, blocks and nets"],
            ["Shift+drag", "Select all in a box"],
            [
              "Double-click",
              "A block: go in. A pin of the cell: go up. A dashed pin: draw what it leads to",
            ],
            ["Right click", "All that can be done with it"],
            ["Drag", "Move the drawing"],
            ["Wheel", "Zoom"],
            ["Shift+wheel", "Move it to the side, as two fingers on a touchpad do"],
            ["Right drag", "Zoom into a box"],
          ]),
          h("h3", {}, "Keys"),
          keys([
            ["E", "Go into the selected block"],
            ["B / Ctrl+E", "Go up one level"],
            ["O", "Draw only what is selected, and all again"],
            ["V", "Show what is selected in Virtuoso"],
            ["C", "Draw it as it is in Virtuoso, and in this program's own way again"],
            ["Alt+Left / Alt+Right", "Back, forward"],
            ["Ctrl+F", "Find by name or path"],
            ["Ctrl+C", "Copy the paths of what is selected"],
            ["Arrow keys", "Move the drawing"],
            ["F", "Fit the drawing into the window"],
            ["Z", "Zoom into a box: draw it with the left button, or click on two corners"],
            ["] / [", "Twice as large, half as large"],
            ["+ / −", "Zoom"],
            ["Q", "All properties of what is selected, in the panel on the right"],
            ["N / P", "Go to the next change, or to the one before it"],
            ["X", "Turn between before and now"],
            ["Esc", "Clear the selection, then the nets that are lit"],
          ]),
          h("h3", {}, "In the text"),
          keys([
            ["F9", "Show the schematic: of the cell, or of the block of an X line"],
            ["Shift+F9", "Show the net under the cursor"],
          ]),
        ),
        h(
          "section",
          {},
          h("h3", {}, "Good to know"),
          h(
            "p",
            {},
            h("b", {}, "A part of a large schematic: "),
            "select its devices, and press O. They are drawn alone, and a dashed pin leads to the rest: a double-click on it draws that too. The panel on the right says what is between them, and what leads out.",
          ),
          h(
            "p",
            {},
            h("b", {}, "Several nets: "),
            "Ctrl+click follows one more, or one less, in every level. Each has a colour of its own, in the drawing, in the label above it and in the panel on the right, and keeps it.",
          ),
          h(
            "p",
            {},
            named("Find", "find"),
            "takes paths as other tools write them: X1.X2.M3, /I1/I2/M3 or v(x1.out).",
          ),
          h(
            "p",
            {},
            named("Checks", "checks"),
            "lists what may be a mistake. A red or yellow mark in the drawing is one of them.",
          ),
          h(
            "p",
            {},
            named("Devices", "table"),
            "lists the sizes, of a level with only blocks those of all levels below. The field above the table takes conditions: ",
            h("code", {}, "pch l<40n m>=2 net=vout"),
          ),
          h(
            "p",
            {},
            named("Op point", "point"),
            "shows the operating point that HSPICE has written for .op into its listing (.lis): voltages, currents, and which transistors are in saturation. A listing beside the netlist is found on its own.",
          ),
          h(
            "p",
            {},
            named("Netlist", "text"),
            "shows the text of the netlist below the drawing, and the button beside it puts it at the side. Click on a line of any cell: the drawing shows that cell, and the device of the line. Change a value and save the file: the drawing has it.",
          ),
          h(
            "p",
            {},
            named("As in Virtuoso", "copied"),
            "copies the schematic of each level that you open from there: every symbol, wire and text at its place. The connections and the values are still those of the netlist. The corner of the drawing says what is not the same in the two. A copy is kept, so it is there without Virtuoso as well, and is looked at again each time you come back from there.",
          ),
          h(
            "p",
            {},
            named("Virtuoso", "away"),
            "opens the schematic that the designer drew, with all that is selected here. The other way is a right click on what is selected in Virtuoso, symbols, pins and wires: “Show in Circuit Workbench”. The button “HSPICE Netlist” in the toolbar there writes the netlist of the schematic and opens it here. What you change in the netlist goes into the schematic with “Update Virtuoso …”: you see first what it is, and nothing is saved there before you say so. When Virtuoso writes the netlist anew before that, “Bring it over” puts your changes into the new one. All this needs virtuoso-bridge-lite, version 1.1 or later; without it, “Connect to Virtuoso” in the menu Circuit has a line for Virtuoso that is enough for the way from there.",
          ),
          h(
            "p",
            {},
            h("b", {}, "What was changed "),
            "is shown in one go when the agent is done, and also when Virtuoso or another program has changed the netlist: each symbol says its old and its new value, green is new, and red is gone. A sign at the edge of the drawing says how much of it is outside of the window, and a click on it goes there. The bar above the drawing says who it was and why. “Take it back” undoes all of it, and a right click on a symbol undoes only what was changed there.",
          ),
          h(
            "p",
            {},
            named("History", "history"),
            "(on the left, in place of the hierarchy) has each version of the netlist, whoever has made it. A click shows the circuit as it was then, and below the list stands what was changed. Give a name to a version that matters, look at what has changed since then, or go back to it: nothing is lost by that. Git keeps them, and nothing is written beside your netlists. “Compare with Another Version” in the menu Circuit takes any other file.",
          ),
          h(
            "p",
            {},
            named("Picture", "picture"),
            "(there, too) makes a picture for a report, or one file with all schematics to print or to send.",
          ),
        ),
      ),
    ),
  );
  $("help").hidden = false;
  $("help").querySelector("button").focus();
}
function closeHelp() {
  $("help").hidden = true;
  $("sheet").focus();
}

// ----------------------------------------------------------------- keys and messages

// The arrow keys move the drawing wherever the keyboard is, but for the menu, the help, the table,
// and the panel if it has more than it shows
const SCROLLED = ["#table", "#side .body"];
// in which of these the mouse was pressed last: when nothing has the keyboard, the browser scrolls
// that. (A click can make all anew that is in the panel)
let pressed;
function isForDrawing({ key, target }) {
  const isNobody = target === document.body;
  const [table, body] = SCROLLED.map((where) =>
    isNobody
      ? pressed === where && document.querySelector(where)
      : target.closest && target.closest(where),
  );
  const isAcross = key === "ArrowLeft" || key === "ArrowRight";
  return (
    $("menu").hidden &&
    $("help").hidden &&
    !(table && !isNobody) &&
    !(body && !isAcross && body.scrollHeight > body.clientHeight)
  );
}
window.addEventListener("keydown", (e) => {
  const isField = e.target.closest && e.target.closest("input, select");
  const isBracket = e.key === "[" || e.key === "]";
  if (e.metaKey) canvas.release(); // (macOS does not tell that a key is up again while Cmd is down)
  if (e.key === "Escape") {
    if (!$("menu").hidden) return closeMenu();
    if (!$("help").hidden) return closeHelp();
    return void (canvas.giveUp() || COMMANDS.clear());
  }
  if (!$("menu").hidden && (e.key === "ArrowDown" || e.key === "ArrowUp")) {
    const all = [...$("menu").querySelectorAll("button:not(:disabled)")];
    const k = all.indexOf(document.activeElement);
    all[(k + (e.key === "ArrowDown" ? 1 : -1) + all.length) % all.length].focus();
    return e.preventDefault();
  }
  if (isField || !at.level || ((e.ctrlKey || e.metaKey || e.altKey) && !(isBracket && e.altKey))) {
    return;
  } // (many keyboards have the brackets only with AltGr or Option)
  if (e.key.startsWith("Arrow")) {
    if (!isForDrawing(e)) return;
    if (!e.repeat) canvas.push(e.key);
    return e.preventDefault();
  }
  if (e.key === "ContextMenu" || (e.shiftKey && e.key === "F10")) {
    const node = document.querySelector("#sheet .selected") || $("sheet");
    const r = node.getBoundingClientRect();
    showMenu(at.selection, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
    return e.preventDefault();
  }
  const command = {
    e: "into",
    b: "up",
    backspace: "up",
    f: "fit",
    q: "properties",
    "+": "zoomIn",
    "=": "zoomIn",
    "-": "zoomOut",
    "]": "zoomTwice",
    "[": "zoomHalf",
    z: e.shiftKey ? "zoomHalf" : "zoomBox",
    "?": "help",
    v: "virtuoso",
    c: "copied",
    o: "only",
    n: "nextChange",
    p: "previousChange",
    x: "turnVersion",
    delete: "leaveOut",
  }[lower(e.key)];
  if (command) {
    COMMANDS[command]();
    e.preventDefault();
  }
});
window.addEventListener("keyup", (e) => {
  if (e.key.startsWith("Arrow")) canvas.release(e.key);
});
// Ctrl+C copies the paths of what is selected in the drawing, if no text is selected. VS Code takes
// the key for itself and sends the command `copy`; that does nothing without a text, unless
// `beforecopy` says that there is something to copy.
const isCopied = () =>
  // (the target of the event can be the field that had the keyboard before)
  at.selection !== undefined && !String(getSelection()) && document.activeElement !== $("find");
window.addEventListener("beforecopy", (e) => {
  if (isCopied()) e.preventDefault();
});
window.addEventListener("copy", (e) => {
  if (!isCopied()) return;
  e.clipboardData.setData("text/plain", chosenText());
  e.preventDefault();
  say(copiedWords());
});
window.addEventListener("mousedown", (e) => {
  pressed = SCROLLED.find((where) => e.target.closest(where));
  if (!e.target.closest("#menu, #do-more")) closeMenu();
  if (!e.target.closest("#found, .field")) closeFound();
  if (e.target === $("help")) closeHelp();
});
window.addEventListener("blur", () => {
  closeMenu();
  $("tip").hidden = true;
  canvas.release();
  canvas.giveUp();
});
// The plugin wants to know whether the keyboard is here. When VS Code takes it and gives it back at
// once, it goes to the page, and not to what had it in the page (the find box)
let hadKeys;
let lostKeys = 0;
const tellKeys = () => api.postMessage({ type: "keys", has: document.hasFocus() });
window.addEventListener("focusin", (e) => (hadKeys = e.target));
window.addEventListener("blur", () => {
  lostKeys = performance.now();
  tellKeys();
});
window.addEventListener("focus", () => {
  if (
    performance.now() - lostKeys < 500 &&
    document.activeElement === document.body &&
    hadKeys &&
    hadKeys.isConnected
  ) {
    hadKeys.focus();
  }
  tellKeys();
});
// The panel gets wider or narrower
$("grip").addEventListener("mousedown", (e) => {
  const [x, side] = [e.clientX, look.side];
  const move = (m) => {
    look.side = Math.round(Math.min(window.innerWidth * 0.6, Math.max(220, side + x - m.clientX)));
    showLook();
  };
  window.addEventListener("mousemove", move);
  window.addEventListener(
    "mouseup",
    () => {
      window.removeEventListener("mousemove", move);
      setLook({ side: look.side });
    },
    { once: true },
  );
  e.preventDefault();
});

// What a command shows and hides
const IS_SHOWN = {
  copied: () => look.isCopied,
  checks: () => isShown("checks"),
  properties: () => isShown("properties"),
  devices: () => look.isTable,
  text: () => look.isText,
};
let workTimer;
let atWork;
let showing = Promise.resolve(); // it ends when the last level is drawn
const TAKE = {
  level: (m) => (showing = showLevel(m)),
  start: showStart,
  reading: showReading,
  look: (m) => {
    look = { ...look, ...m.look };
    showLook();
  },
  answer: (m) => {
    const done = questions.get(m.id);
    questions.delete(m.id);
    if (done) done(m.answer);
  },
  result({ result }) {
    at.result = result;
    showPoint();
  },
  async changes({ changes, since, isNew }) {
    // the netlist was compared with another version, or that is over
    Object.assign(at, { changes, since });
    if (at.now) go(at.now.path);
    if (at.level) {
      showMarks();
      canvas.look();
      if (look.isCopied) redraw();
    }
    if (isNew && changes && look.isPanel && !(since && since.isAsked)) {
      openSide("changes");
    } // (that one is in the list on the left)
    else panel.update(at);
    if (isNew && changes && (!since || since.isAsked)) say(`Compared with ${changes.name}`);
  },
  history(m) {
    // the versions of the netlist, and what is known of them
    at.history = m;
    pasts.clear();
    if (at.level) panel.update(at);
  },
  place({ cell, element, is }) {
    // a click in the history on the left: on something that is different, or on its cell
    const isIt = ({ change, row }) =>
      change.cell === cell &&
      (element === undefined ? !row : row && row.element === element && row.is === is);
    const to = places.find(isIt);
    const { change } = places.find((one) => one.change.cell === cell) || {};
    if (to) toPlace(to);
    else if (change) go(change.path, element === undefined ? undefined : { part: element }, true);
  },
  from({ from }) {
    at.from = from;
    showCrumbs();
  },
  draft({ draft }) {
    // it was accepted, or an earlier version has another name
    if (!at.draft || at.draft.id !== draft.id) return;
    at.draft = draft.past ? { ...at.draft, ...draft } : draft;
    showCompared();
    panel.update(at);
  },
  glance({ at: path, what }) {
    // the mouse is on its name in another page
    if (path === undefined) return canvas.light("near", []);
    const own = at.level && openLevel().path;
    const inside = own ? `${own}.` : "";
    const isHere = at.level && isSame(path, own);
    const one = isHere
      ? what && here(what)
      : at.level &&
        lower(path).startsWith(lower(inside)) &&
        here({ part: path.slice(inside.length).split(".")[0] });
    glance(one || undefined);
  },
  select(m) {
    // the cursor in the text is on it
    if (at.now) return showVersion(false, m.what, true);
    if (m.what && at.level) pickSoon(m.what, !Picked.partsOf(m.what).length, m.isAlone);
  },
  do({ command, isOpened }) {
    // `isOpened`: the command has opened the page, which shows some of it already
    if (
      (at.level || command === "help") &&
      !(isOpened && IS_SHOWN[command] && IS_SHOWN[command]())
    ) {
      COMMANDS[command]();
    }
  },
  say(m) {
    const now = () => say(m.text);
    showing.then(now, now);
  }, // (a level that is being drawn would write over it)
  offers(m) {
    offers = m.offers;
    showBar();
  },
  working({ title }) {
    // the plugin is at work, or has done: what is over in a moment is not said
    clearTimeout(workTimer);
    if (title) workTimer = setTimeout(() => say((atWork = `${title} …`), true), 400);
    else if ($("note").textContent === atWork) say("");
  },
  unsaved({ names }) {
    // the files of the netlist with edits that are not saved
    at.unsaved = names;
    showBar();
  },
  waiting: ({ count }) => {
    at.waiting = count;
    showBar();
  }, // so many questions of the agent wait for an answer
  light: (m) => {
    at.light = m.light;
    showBar();
  },
  ahead({ ahead }) {
    const { atWork } = at.ahead || {};
    const isOver = atWork && atWork !== "look" && ahead && !ahead.atWork;
    at.ahead = ahead;
    if (
      isOver &&
      !isShown("ahead") &&
      (ahead.fault || ahead.sheets.some(({ said }) => said && /^(error|warning)$/.test(said[0])))
    ) {
      openSide("ahead");
    } // (asked for in the corner, which has no room to say what is wrong)
    showAhead();
    panel.update(at);
  },
  copied({ at: path, isStill }) {
    // Virtuoso has told how the schematic is drawn, or that it is still as it was, or why it does
    // not
    if (!at.level || !isSame(path, at.level.path)) return;
    if (!isStill) return redraw();
    if (at.copied && at.copied.isLooking) say(STILL);
    if (at.copied) at.copied.isLooking = false;
    showCopied();
  },
};
window.addEventListener("message", ({ data }) => TAKE[data.type] && TAKE[data.type](data));
makeBar();
showLook();
tellKeys();
tellWidth();
api.postMessage({ type: "ready" });
