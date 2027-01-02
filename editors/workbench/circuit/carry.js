// What was changed here in a netlist goes into the next one that Virtuoso has written of the same
// design, when the schematic did not have it yet. Three texts are compared for that, one statement
// after the other: the netlist as Virtuoso wrote it, `was`; as it was here last, `own`; and the new
// one, `next`. What only one side has changed comes from that side, and if both have changed a
// statement, each word of it does. What does not fit stays as Virtuoso has written it, and is told.
//
// The engine says what is different, and in the end it looks at the result as well: only what was
// changed here may be different from the new netlist.
const fs = require("fs");
const { pick, statementsOf, withStatements } = require("./base");
const { withTexts } = require("./files");
const Words = require("./media/words");
const { low, isMade, freeName } = require("./names");

const MANY = 400;
const FEW = 20; // elements that are looked at one by one; and cells whose checks are
const LEVELS = ["error", "warning", "note"];
const lastOf = (cell) => cell.split(">").pop();
// (a cell in another one is `outer>inner`, and the text has the last name)
const textOf = (lines) => lines.join("\n");
// (the kit works these out from the sizes)
const isLayout = (row) => row.is === "changed" && !row.of && !row.values && !row.pins;
const unique = (all) => (all.length === 1 ? all[0] : undefined);

// ----------------------------------------------------------------------- the words of a statement

// `c0 a b 2f m = 2` has five: [{ key: "m", value: "2", text: "m = 2", from, to }]. Those without a
// key are known by their place. What is in a comment is none
const WORD = /(?:([^\s=,()'"]+)\s*=\s*)?('[^']*'|"[^"]*"|[^\s=,()'"]+(?:\([^()]*\))?)/g;
const blank = (text) => text.replace(/[^\n]/g, " ");
function wordsOf(text) {
  const plain = text
    .replace(/^[ \t]*\*.*$/gm, blank)
    .replace(/(^|[ \t])\$.*$/gm, blank)
    .replace(/^([ \t]*)\+/gm, "$1 ");
  return [...plain.matchAll(WORD)].map(({ 0: { length }, 1: key, 2: value, index }) => ({
    key: key && low(key),
    value,
    text: text.slice(index, index + length),
    from: index,
    to: index + length,
  }));
}
// (4u is 4e-6, and 'a * b' is a*b)
const formula = (text) => low(text).replace(/['"\s]/g, "");
function isSame(a, b) {
  if (!a || !b) return a === b;
  const [x, y] = [a, b].map(({ value }) => Words.number(value));
  return x === undefined || y === undefined
    ? formula(a.value) === formula(b.value)
    : Math.abs(x - y) <= 1e-9 * Math.abs(x);
}
const areSame = (a, b) =>
  a.length === b.length && a.every((one, k) => one.key === b[k].key && isSame(one, b[k]));

// A statement of the new netlist with what was changed here in it. All three are lines. `isLeft`:
// something of that does not go into it, as Virtuoso has changed the same there. `keys`: which
// parameters these are, "" for a word without a name
function merged(old, own, next) {
  const text = textOf(next);
  const all = [textOf(old), textOf(own), text].map(wordsOf);
  const edits = [];
  if (areSame(all[0], all[2])) return { lines: own };
  const keys = [];
  const put = (a, b, c) => {
    if (isSame(a, b) || isSame(b, c)) return;
    if (!isSame(a, c)) keys.push((a || b).key || "");
    else if (c) edits.push([c.from, c.to, b ? b.text : ""]);
    else edits.push([all[2][all[2].length - 1].to, 0, ` ${b.text}`]);
  };
  const [a, b, c] = all.map((words) => words.filter(({ key }) => !key));
  const named = all.map(
    (words) => new Map(words.filter(({ key }) => key).map((one) => [one.key, one])),
  );
  if (a.length === b.length && b.length === c.length) a.forEach((one, k) => put(one, b[k], c[k]));
  else if (!areSame(a, b) && !areSame(b, c)) keys.push("");
  for (const key of new Set([...named[0].keys(), ...named[1].keys()])) {
    put(...named.map((one) => one.get(key)));
  }
  const made = edits
    .sort((x, y) => y[0] - x[0])
    .reduce(
      (now, [from, to, word]) => now.slice(0, from) + word + now.slice(Math.max(from, to)),
      text,
    );
  return { lines: made.split("\n"), isLeft: keys.length > 0, keys };
}

// ----------------------------------------------------------------------- the nets of a cell

// The names of the nets in the new netlist: `of(net)` for one of the netlist that was changed here,
// and `ofOld(net)` for one from before that. `isGone(net)`: Virtuoso has not written it any more.
// `mine`, `theirs`: how the engine tells what is different in this cell since Virtuoso wrote it,
// and from there to the new netlist. `namesThere()`: all nets of the cell there, in lower case. A
// new net with a name that somebody has given it is the one with that name there. But net12 is a
// name that Virtuoso makes: when it has given that to another net meanwhile, the one from here gets
// a new one
async function netsOf(mine, theirs, namesThere) {
  const all = ({ nets = [], ports: { renamed = [] } = {} }) => [...nets, ...renamed];
  const both = (rows) =>
    new Map(rows.filter(([, was, is]) => was && is).map(([, was, is]) => [low(was), is]));
  const after = both(all(theirs));
  const own = both(all(mine));
  const fresh = all(mine)
    .filter(([, was]) => !was)
    .map(([, , is]) => is);
  const gone = new Set(
    all(theirs)
      .filter(([, was, is]) => was && !is)
      .map(([, was]) => low(was)),
  );
  const made = fresh.filter((net) => isMade(net) && !after.has(low(net)));
  if (made.length) {
    const taken = await namesThere();
    for (const net of made) {
      if (taken.has(low(net))) {
        after.set(
          low(net),
          freeName(net, (name) => taken.has(name) || fresh.some((one) => low(one) === name)),
        );
      }
    }
  }
  const of = (net) => after.get(low(net)) ?? net;
  return {
    of,
    ofOld: (net) => of(own.get(low(net)) ?? net),
    isGone: (net) => gone.has(low(net)) && !fresh.some((one) => low(one) === low(net)),
  };
}

// ----------------------------------------------------------------------- what goes over

const CHANGED = "it was changed in Virtuoso, too";
// What was changed in an element, in short, and what it is now; `keys`: only these of its values,
// unless one of them has no name
const only = (row, keys) =>
  !keys || keys.includes("")
    ? row
    : {
        ...row,
        of: undefined,
        pins: undefined,
        values: (row.values || []).filter(([name]) => keys.includes(low(name))),
      };
const wordsFor = (row, keys) =>
  row.is === "changed"
    ? Words.steps(only(row, keys)).map(Words.stepWords).join(", ")
    : row.is === "gone"
      ? "is gone"
      : "is new";
const nowIn = (row, keys) =>
  Words.steps(only(row, keys))
    .map(([what, , now]) => `${what} ${now || "gone"}`)
    .join(", ");
// What follows such a line belongs to it, and is no statement
const IS_BLOCK = /^\s*\.(data|enddata|if|elseif|else|endif|alter|del|prot|unprot|endl)\b/i;
// Lines that begin with the same words are the same one, which was changed
const startOf = (line) => {
  const words = wordsOf(line).map(({ key, value }) => key || low(value));
  return words
    .slice(
      0,
      /^\.meas/.test(words[0])
        ? 3
        : /^\.(lib|option|global|ic|nodeset|model|func|macro)/.test(words[0])
          ? 2
          : 1,
    )
    .join(" ");
};
const sayOf = (line) =>
  wordsOf(line)
    .map(({ key, value }) => `${key || ""}=${formula(value)}`)
    .join(" ");
// Those of `a` that are not in `b`. (The same one can be there several times)
function without(a, b) {
  const count = new Map();
  for (const line of b) count.set(sayOf(line), (count.get(sayOf(line)) || 0) + 1);
  return a.filter((line) => {
    const n = count.get(sayOf(line)) || 0;
    count.set(sayOf(line), n - 1);
    return n <= 0;
  });
}

// `engine` has read `own` as the netlist, and knows how it was before; `now` has read `next`.
// `mine`, `theirs`: what is different from `was` to `own`, and from there to `next`. What goes over
// is in `items`: { cell, element, was: its name in the new netlist, lines, row } for an element, {
// command: the line there, lines }, or { isCell, cell, lines }. `cells`: those that get something,
// [[the name in the new netlist, and here]]
class Carry {
  constructor(parts) {
    Object.assign(this, parts, { items: [], left: [], cells: [] });
  }
  // `words`: what was changed here
  leave(cell, element, why, words = "") {
    this.left.push({ cell, element, why, words });
  }

  async find() {
    const { mine, theirs } = this;
    const isGone = (name) => theirs.gone.some((one) => low(one.cell) === low(name));
    for (const cell of mine.cells) {
      const there = theirs.cells.find((one) => low(one.was ?? one.cell) === low(cell.cell));
      const rows = cell.rows
        .filter((row) => !isLayout(row))
        .sort((a, b) => (a.line || 0) - (b.line || 0));
      if (!there && !isGone(cell.cell)) continue; // (the new netlist has all of it)
      if (!there) this.leave(cell.cell, "", "the new netlist does not have this cell");
      else if (
        [cell, there].some(({ count, rows: all }) => count > all.length) ||
        rows.length > MANY
      ) {
        this.leave(cell.cell, "", "it is too different");
      } else {
        const { length } = this.items;
        await this.findIn(cell, there, rows);
        if (this.items.length > length) this.cells.push([there.cell, cell.cell]);
      }
    }
    for (const { cell } of mine.new) {
      // (it comes with the one around it)
      if (/>/.test(cell) && mine.new.some((one) => cell.startsWith(`${one.cell}>`))) continue;
      const lines = />/.test(cell) ? [] : cellOf(this.own, cell);
      if (!isGone(cell)) {
        if (theirs.cells.some((one) => low(one.was ?? one.cell) === low(cell))) {
          this.leave(cell, "", "the new netlist has another cell with this name");
        }
      } // (or it is the same)
      else if (lines.length) this.items.push({ isCell: true, cell, lines });
      else this.leave(cell, "", "it is inside of another cell");
    }
    this.findCommands();
  }

  async findIn(cell, there, rows) {
    const { engine, now, was, own, next } = this;
    const [name, old, to] = [cell.cell, cell.was ?? cell.cell, there.cell].map(lastOf);
    const { of, ofOld, isGone } = await netsOf(
      cell,
      there,
      async () =>
        new Set(
          ((await now.ask("children", there.path)).elements || []).flatMap(({ pins }) =>
            pins.map(([, net]) => low(net)),
          ),
        ),
    );
    const other = new Map(
      there.rows.filter(({ is }) => is !== "new").map((row) => [low(row.was || row.element), row]),
    );
    const pinsOf = async (...question) =>
      ((await engine.ask(...question)).element || { pins: [] }).pins.map(([, net]) => net);
    const nows = await Promise.all(
      rows.map(({ is, element }) => (is === "gone" ? [] : pinsOf("element", cell.path, element))),
    );
    const befores = await Promise.all(
      rows.map(({ is, element, was: before }) =>
        is === "new" ? [] : pinsOf("was", "element", cell.wasPath, before || element),
      ),
    );
    const names = rows.map(({ is, element, was: before }) => {
      const one = other.get(low(element));
      return is === "gone" || is === "new"
        ? element
        : one && one.is !== "gone"
          ? one.element
          : before || element;
    });
    const linesIn = (text, all) => pick(text, all).map(({ lines }) => lines);
    const olds = linesIn(
      was,
      rows.map(({ element, was: before }, k) => ({
        cell: old,
        element: before || element,
        nets: befores[k].map((net) => [net, ofOld(net)]),
      })),
    );
    const owns = linesIn(
      own,
      rows.map(({ element }, k) => ({
        cell: name,
        element,
        nets: nows[k].map((net) => [net, of(net)]),
      })),
    );
    const nexts = linesIn(
      next,
      names.map((element) => ({ cell: to, element })),
    );
    rows.forEach((row, k) => {
      const { is, element } = row;
      const one = other.get(low(element));
      const leave = (why, keys) =>
        this.leave(
          name,
          element,
          why === CHANGED && one && one.is === "changed" ? `${why}, to ${nowIn(one, keys)}` : why,
          wordsFor(row, keys),
        );
      const add = (lines) => this.items.push({ cell: to, element, was: names[k], lines, row });
      if (is !== "gone" && !one) return undefined; // (the new netlist has it as it is here)
      if (is === "new") {
        if (one.is === "renamed") return undefined;
        const lost = nows[k].find(isGone);
        return one.is === "changed" || nexts[k].length
          ? leave("another one has its name in the new netlist")
          : lost
            ? leave(`its net ${lost} is gone in the new netlist`)
            : add(owns[k]);
      }
      if (!nexts[k].length) {
        return is === "gone" ? undefined : leave("it is gone in the new netlist");
      }
      if (is === "gone") {
        return areSame(...[olds[k], nexts[k]].map((lines) => wordsOf(textOf(lines))))
          ? add([])
          : leave(CHANGED);
      }
      const lost = (row.pins || []).map(([, , to]) => to).find((net) => net && isGone(net));
      // (it would be on a net where nothing else is)
      if (lost) return leave(`its net ${lost} is gone in the new netlist`);
      const { lines, isLeft, keys } = merged(olds[k], owns[k], nexts[k]);
      if (isLeft) leave(CHANGED, keys);
      return textOf(lines) === textOf(nexts[k]) ? undefined : add(lines);
    });
    // the cell itself: its pins and its parameters
    if (![cell, there].every(({ ports, defaults = [] }) => ports || defaults.length)) return;
    const headOf = (text, called, as) => {
      const [{ lines }] = pick(text, [{ cell: called, element: ".subckt" }]);
      const [, , ...ports] = wordsOf(textOf(lines)).filter(({ key }) => !key);
      return pick(text, [
        {
          cell: called,
          element: ".subckt",
          nets: [[called, to], ...ports.map(({ text: port }) => [port, as(port)])],
        },
      ])[0].lines;
    };
    const head = headOf(next, to, (port) => port);
    const { lines, isLeft } = merged(headOf(was, old, ofOld), headOf(own, name, of), head);
    if (isLeft) this.leave(name, "", "its pins or parameters were changed in Virtuoso, too");
    if (textOf(lines) !== textOf(head)) this.items.push({ cell: to, element: ".subckt", lines });
  }

  // .param, .tran and the like, which are lines of the top level
  findCommands() {
    const [was, own, next] = [this.was, this.own, this.next].map(commandsOf);
    const gone = without(was, own);
    const added = without(own, was);
    const isThere = (line) => next.some((one) => sayOf(one) === sayOf(line));
    for (const old of gone) {
      const isLike = (line) => startOf(line) === startOf(old);
      const k = added.findIndex(isLike);
      const [line] = k < 0 ? [] : added.splice(k, 1);
      const there = next.find((one) => sayOf(one) === sayOf(old)) ?? unique(next.filter(isLike));
      if (line === undefined ? !there : isThere(line)) continue;
      const isOld = there !== undefined && sayOf(there) === sayOf(old);
      const { lines, isLeft } =
        there === undefined || IS_BLOCK.test(old) || (line === undefined && !isOld)
          ? { isLeft: true }
          : line === undefined
            ? { lines: [] }
            : merged([old], [line], [there]);
      if (isLeft) this.leave("", startOf(old), CHANGED);
      if (lines && textOf(lines) !== there) this.items.push({ command: there, lines });
    }
    for (const line of added) {
      if (isThere(line)) continue;
      if (IS_BLOCK.test(line)) this.leave("", startOf(line), "it belongs to other lines");
      else this.items.push({ lines: [line] });
    }
  }

  // The new netlist with these in it
  textWith(text, items) {
    const all = `${
      withStatements(
        text,
        items.filter(({ element }) => element),
      ) ?? text
    }\n`;
    const { commands, ends, last } = statementsOf(all, new Set([""]));
    const isOf = new Map(
      items.filter(({ command }) => command).map((one) => [one.command, one.lines]),
    );
    const edits = [];
    for (const [from, to] of commands) {
      const line = all.slice(from, to - 1);
      const lines = isOf.get(line);
      if (lines && isOf.delete(line)) edits.push([from, to, lines]);
    }
    // (a command that is new comes behind the others, and a cell at the end: there it is in the way
    // of nothing)
    const end = ends.get("") ?? all.length;
    const behind = commands.length ? commands[commands.length - 1][1] : last ? last[1] : end;
    edits.push(
      [
        behind,
        behind,
        items
          .filter(({ element, command, isCell }) => !element && !command && !isCell)
          .flatMap(({ lines }) => lines),
      ],
      [end, end, items.filter(({ isCell }) => isCell).flatMap(({ lines }) => [...lines, ""])],
    );
    let at = 0;
    const parts = edits
      .sort((a, b) => a[0] - b[0])
      .flatMap(([from, to, lines]) => {
        const before = all.slice(at, from);
        at = Math.max(at, to);
        return [before, ...lines.map((line) => `${line}\n`)];
      });
    return [...parts, all.slice(at)].join("").slice(0, -1);
  }
  // Is only that different from the new netlist then? `told`: what the engine says of the way from
  // this text to the new netlist
  isOnly({ error, cells, new: added, gone, params, lines }, items) {
    if (error) return false;
    const own = new Map(
      items
        .filter(({ element }) => element)
        .map((one) => [
          low(`${one.cell} ${one.lines.length ? wordsOf(textOf(one.lines))[0].value : one.was}`),
          one,
        ]),
    );
    const names = (list = []) => list.map(([name]) => low(name));
    const isIn = (a, b) => names(a).every((one) => names(b).includes(one));
    const isCommand = ({ element, isCell }) => !element && !isCell;
    const fits = (cell, row) => {
      const one = own.get(low(`${cell} ${row.was || row.element}`));
      const { row: mine } = one || {};
      return (
        Boolean(one) &&
        (!mine ||
          mine.is !== "changed" ||
          Boolean(mine.was) ||
          (row.is === "changed" &&
            isIn(row.values, mine.values) &&
            isIn(row.pins, mine.pins) &&
            (!row.of || Boolean(mine.of))))
      );
    };
    return (
      !added.length &&
      gone.every(({ cell }) => items.some((one) => one.isCell && low(one.cell) === low(cell))) &&
      (!(params.length + lines.length) || items.some(isCommand)) &&
      cells.every(
        ({ cell, was = cell, rows, ports, defaults = [] }) =>
          rows.every((row) => isLayout(row) || fits(lastOf(was), row)) &&
          (!(ports || defaults.length) || own.has(low(`${lastOf(was)} .subckt`))),
      )
    );
  }
  // All of it at once, or, when that does not fit, as much as does
  async put(text, items, had = []) {
    if (!items.length) return { text, items: had };
    const all = [...had, ...items];
    const made = this.textWith(text, items);
    if (this.isOnly(await this.since(made), all)) return { text: made, items: all };
    if (items.length < 2) {
      const [{ cell = "", element, command, lines }] = items;
      this.leave(
        cell,
        element === ".subckt" ? "" : element || startOf(command || lines[0]),
        "it does not fit into the new netlist",
      );
      return { text, items: had };
    }
    const half = items.length >> 1;
    const first = await this.put(text, items.slice(0, half), had);
    return this.put(first.text, items.slice(half), first.items);
  }
}
const commandsOf = (text) => {
  const all = `${text}\n`;
  return statementsOf(all, new Set([""])).commands.map(([from, to]) => all.slice(from, to - 1));
};
// A cell, from its .subckt to its .ends
function cellOf(text, cell) {
  const all = `${text}\n`;
  const { at, ends } = statementsOf(all, new Set([low(cell)]));
  const [from] = at.get(`${low(cell)} .subckt`) || [];
  const end = ends.get(low(cell));
  return from === undefined || end === undefined
    ? []
    : all.slice(from, all.indexOf("\n", end)).split("\n");
}

// What the checks find in `made`, and in neither of the two netlists that it comes from, `next` and
// `own`: `[{ cell, title, more }]`. Each of them can be right for itself: here all devices were
// taken off a net, say, and the designer has put a new one on it, which is alone there then. In a
// large netlist the list of all notes ends somewhere. There only those of `cells` are looked at (as
// in Carry)
async function foundOnlyIn(made, next, own, cells) {
  const sides = [
    [made, 0],
    [next, 0],
    [own, 1],
  ];
  const lists = await Promise.all(sides.map(([engine]) => engine.ask("checks")));
  const cut = LEVELS.filter((level) =>
    lists.some((list) => list[`${level}s`] > list.rows.filter((row) => row.level === level).length),
  );
  const [mine, ...had] = await Promise.all(
    sides.map(async ([engine, side], k) => {
      const rows = lists[k].rows.filter(({ level }) => !cut.includes(level));
      const firsts = new Map([
        ["", ""],
        ...(cut.length ? await engine.ask("cells") : []).map(({ cell, first }) => [
          low(cell),
          first,
        ]),
      ]);
      const few = (cut.length ? cells.slice(0, FEW) : [])
        .map((names) => firsts.get(low(names[side])))
        .filter((path) => path !== undefined);
      return rows.concat(
        ...(await Promise.all(
          few.map(async (path) =>
            ((await engine.ask("checks", path)).rows || []).filter(
              (row) => row.path === path && cut.includes(row.level),
            ),
          ),
        )),
      );
    }),
  );
  const keyOf = ({ kind, cell = "", title }) =>
    low(`${kind} ${cell} ${title.replace(/ in line \d+/, "")}`);
  const known = new Set(had.flat().map(keyOf)); // (the lines are other ones there)
  return [
    ...new Map(mine.map((row) => [keyOf(row), row]).filter(([key]) => !known.has(key))).values(),
  ].map(({ cell = "", title, more }) => ({ cell, title, more }));
}

// `texts`: { was, own } of a file of the netlist. `open(texts)` is an engine that reads the netlist
// with other texts in place of its files, [[file, its text]]. The answer is { text: the new netlist
// with what was changed here, next: as it is without that, count: how many changes went into it,
// words: these, left: [{ cell, element, why, words }], those that are not in it, found: what the
// checks find in it then, and in neither of the two before }
async function carry(file, { was, own }, open) {
  const next = await fs.promises.readFile(file, "latin1");
  const latin = (text) => Buffer.from(text, "latin1");
  return withTexts(
    { was: latin(was), own: latin(own), next: latin(next) },
    async ([[, wasAt], [, ownAt], [, nextAt]]) => {
      const engine = open([[file, ownAt]]);
      const now = open([[file, nextAt]]);
      try {
        const [mine, theirs] = await Promise.all([
          engine.ask("before", file, wasAt),
          now.ask("since", file, ownAt),
        ]);
        const fault = mine.error || theirs.error;
        if (fault) throw new Error(fault);
        const one = new Carry({
          was,
          own,
          next,
          mine,
          theirs,
          engine,
          now,
          since: (text) =>
            withTexts({ text: latin(text) }, ([[, at]]) => now.ask("since", file, at)),
        });
        await one.find();
        const { text, items } = await one.put(next, one.items);
        const look = ([[, at]]) => {
          const made = open([[file, at]]);
          return foundOnlyIn(made, now, engine, one.cells).finally(() => made.dispose());
        };
        const found = items.length
          ? await withTexts({ text: latin(text) }, look).catch(() => [])
          : []; // (what is missing is told in any case)
        const is = (name) => items.some(({ isCell, cell }) => isCell && cell === name);
        const rows = new Set(items.map(({ row }) => row));
        const heads = new Set(
          items.filter(({ element }) => element === ".subckt").map(({ cell }) => low(cell)),
        );
        const cells = mine.cells.map(({ cell, ports, defaults, ...more }) => ({
          cell,
          ...more,
          rows: more.rows.filter((row) => rows.has(row)),
          count: 0,
          ...(heads.has(low(lastOf(cell))) && { ports, defaults }),
        }));
        const lines = items
          .filter(({ element, isCell }) => !element && !isCell)
          .map(({ command = "", lines: all }) => [command, all.join(" ")]);
        return {
          text,
          next,
          count: items.length,
          words: items.length
            ? Words.summary({ cells, new: mine.new.filter(({ cell }) => is(cell)), lines })
            : [],
          left: one.left,
          found,
        };
      } finally {
        for (const one of [engine, now]) one.dispose();
      }
    },
  );
}

module.exports = { carry, merged };
