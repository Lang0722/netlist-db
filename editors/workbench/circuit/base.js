// A netlist as Virtuoso has written it, kept for as long as it is changed here: what is different
// between the two is not in the
// schematic yet. Virtuoso writes into the netlist when it has made it, so another time there means
// another netlist. When a change
// has come into the schematic, the kept text gets it too.
//
// Virtuoso can write the next netlist over one that was changed here, before the schematic has
// these changes. So the text with them is kept, too, and both are put aside then: what is missing
// in the new netlist can still go into it (carry.js). And whoever goes back to the one before, in
// the history, finds again what was changed in it.
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const zlib = require("zlib");
const { promisify } = require("util");
const { START, stampOf, startOf } = require("./files");

const [pack, unpack] = [promisify(zlib.gzip), promisify(zlib.gunzip)];
const { stat, readFile, writeFile, readdir, rename, rm, mkdir, copyFile } = fs.promises;
const LARGE = 64 * 2 ** 20;
const MANY = 40;
// bytes of a netlist: of a larger one only the time is kept; how many are kept, and how many
// earlier ones of each
const BEFORE = 4;
// the name of an earlier one ends so while a later netlist lacks what was changed in it
const LEFT = "-left.gz";
const MADE = /^\*+[ \t]*(?:Generated|Netlisted) on[ \t]*:[ \t]*(.*\d)\s*$/im;
const SAYS = /^[ \t]*(?:\*|\$|\/\/)+[ \t]*(?:design[ \t]+)?library[ \t]*name[ \t]*:/im;
const madeIn = (text) => (MADE.exec(text.slice(0, START)) || [])[1] || "";
const hashOf = (text) => crypto.createHash("sha1").update(text).digest("hex");
// The design that it is of: Virtuoso can write that of another one into the same file
const DESIGN =
  /^\*+[ \t]*(?:design[ \t]+(?:library|cell|view)|top[ \t]+cell)[ \t]+name[ \t]*:[ \t]*(\S+)/gim;
const designIn = (text) =>
  [...text.slice(0, START).matchAll(DESIGN)].map(([, name]) => name).join("/");
const isWhole = (text) => /\n[ \t]*\.end\s*$/i.test(text.slice(-200));
const isBefore = (a, b) => Date.parse(a.made) < Date.parse(b.made);

// ----------------------------------------------------------------------- a netlist as its
// statements

const BLOCK =
  /^[ \t]*\.(subckt|macro|ends|eom|end)(?![^\s=])[ \t\r=]*(?:\n[ \t]*\+[ \t]*)?([^\s=]*)[^\n]*\n/gim;
const low = (one = "") => one.toLowerCase();

// Where the statements of some cells are, from the start of a line to that of another one: { at:
// Map("cell element": [from, to]), ends: Map(cell: the line of its .ends), last, commands }.
// `cells`: a Set of names in lower case, "" is the top level, and `last` is where that goes on. The
// element `.subckt` is the beginning of a cell, and `commands` are the places of .param, .tran and
// the like of the top level. Only these are read: a netlist can have millions of lines. `text` ends
// with a new line
function statementsOf(text, cells) {
  const at = new Map();
  const ends = new Map();
  const commands = [];
  const open = [];
  const goesOn = /[ \t]*\+[^\n]*\n/y;
  let from = 0;
  let last;
  const read = (to) => {
    const cell = open[open.length - 1] || "";
    if (from === to || !cells.has(cell)) return;
    let own;
    let k = from;
    for (const line of text.slice(from, to - 1).split("\n")) {
      const start = k;
      const [first] = line.trimStart();
      k += line.length + 1;
      if (first === "+") {
        if (own) own[1] = k;
        continue;
      }
      // (a comment can stand within a statement)
      if (first === undefined || first === "*" || first === "$") continue;
      own = cell && first === "." ? undefined : [start, k];
      if (first === ".") {
        if (own) commands.push(own);
        continue;
      }
      const key = `${cell} ${
        line
          .trim()
          .toLowerCase()
          .split(/[\s=]+/, 1)[0]
      }`;
      if (!at.has(key)) at.set(key, own);
      if (!cell) last = own;
    }
  };
  for (const {
    0: { length },
    1: word,
    2: name,
    index,
  } of text.matchAll(BLOCK)) {
    read(index);
    from = index + length;
    if (/^[sm]/i.test(word)) {
      const key = `${low(name)} .subckt`;
      open.push(low(name));
      for (goesOn.lastIndex = from; goesOn.test(text);) from = goesOn.lastIndex;
      if (cells.has(low(name)) && !at.has(key)) at.set(key, [index, from]);
    } else ends.set(low(word) === "end" ? "" : (open.pop() ?? ""), index);
  }
  read(text.length);
  return { at, ends, last, commands };
}
const keyOf = (cell, element) => `${cell} ${element}`.toLowerCase();
const cellsOf = (list) => new Set(list.map(({ cell }) => low(cell)));
// The statements of some elements, [{ cell: its name, or "" for the top level, element, was: its
// name before, isGone, nets }], with their `lines`. One that is gone has none, also when another
// element has its name now. `nets`: [[the name of its net, the one that it gets]] in the order of
// the statement, for those that have another name in the text that it goes into
function pick(text, wanted) {
  const all = `${text}\n`;
  const { at } = statementsOf(all, cellsOf(wanted));
  return wanted.map(({ nets, isGone, ...one }) => {
    const [from, to] = (!isGone && at.get(keyOf(one.cell, one.element))) || [];
    return { ...one, lines: to ? withNets(all.slice(from, to - 1).split("\n"), nets) : [] };
  });
}
// (what stands between the nets, such as the VCVS of a source, stays, and so does what comes after
// them)
function withNets(lines, nets = []) {
  let k = -1; // (the name of the element is the first word)
  return lines.map((line) =>
    /^\s*[*$]/.test(line)
      ? line
      : line.replace(/[^\s+]\S*/g, (word) => {
          const place = k < 0 ? k : nets.findIndex(([net], n) => n >= k && low(net) === low(word));
          if (k < 0 || place >= 0) k = place + 1;
          return place < 0 ? word : nets[place][1];
        }),
  );
}
// A text with these statements in place of its own ones; undefined when it does not have the cell
function withStatements(text, picked) {
  const all = `${text}\n`;
  const { at, ends, last } = statementsOf(all, cellsOf(picked));
  const edits = [];
  const parts = [];
  for (const { cell, element, was, lines } of picked) {
    const there = at.get(keyOf(cell, was || element));
    const place = there
      ? there[0]
      : cell
        ? ends.get(low(cell))
        : last
          ? last[1]
          : (ends.get("") ?? all.length);
    if (!there && !lines.length) continue;
    if (place === undefined) return undefined;
    edits.push({ from: place, to: there ? there[1] : place, lines });
  }
  let end = 0;
  for (const { from, to, lines } of edits.sort((a, b) => a.from - b.from)) {
    parts.push(all.slice(end, Math.max(end, from)), ...lines.map((line) => `${line}\n`));
    end = Math.max(end, to);
  }
  return [...parts, all.slice(end)].join("").slice(0, -1);
}

// ----------------------------------------------------------------------- what is kept

class Base {
  // `rest`: how long a new netlist has to be the same before it is kept, in milliseconds: Virtuoso
  // can still be writing it
  constructor(folder, rest = 2000) {
    Object.assign(this, { folder, rest, known: new Map(), last: Promise.resolve() });
  }
  inTurn(act) {
    return (this.last = this.last.then(act, act));
  }
  place(file) {
    return path.join(this.folder, `${hashOf(file)}.gz`);
  }
  // Where the one is that Virtuoso had `made` before. `isLeft`: what was changed in it here is
  // missing in the netlist now
  placeBefore(file, made, isLeft) {
    return path.join(
      this.folder,
      `${hashOf(file)}-${hashOf(made).slice(0, 12)}${isLeft ? LEFT : ".gz"}`,
    );
  }

  // What is known of a file of the netlist: { made: when Virtuoso wrote it, seen: when it was seen
  // here first, isSure: it was as Virtuoso wrote it then, isSame: it is so now }. `isUnknown`: it
  // does not say when Virtuoso wrote it, so nobody knows what was changed since then. `stamp`:
  // which state of the file this is. Undefined: Virtuoso has not written it, or it is too large
  of(file) {
    return this.inTurn(() => this.look(file));
  }
  // Its text, as Virtuoso wrote it, and with these statements in it: a list of what `pick` has
  // given, the oldest first
  text(file, put = []) {
    return this.inTurn(async () =>
      put.reduce(
        (text, picked) => withStatements(text, picked) ?? text,
        (await this.load(file)).text,
      ),
    );
  }
  // The same without a look at the file, which can take a while when Virtuoso has just written it:
  // undefined when nothing is kept for a netlist with this text
  async wrote(file, now) {
    const kept = await this.load(file).catch(() => undefined);
    return kept && kept.made === madeIn(now) && !kept.isLarge ? kept.text : undefined;
  }
  // The right text from now on: that of another file, or the one that the netlist has now
  take(file, text, isSure) {
    return this.inTurn(async () => {
      const [now, { made = "", seen = Date.now(), time } = {}] = [
        await latin(file),
        await this.look(file),
      ];
      await this.store(file, { made, seen, isSure, time }, text ?? now);
    });
  }
  // This program has just written it, all of it at once, as Virtuoso gave it: so nobody has to look
  // whether it is as it was. `time`: when Virtuoso wrote it, in seconds, as the clock of its
  // machine says. `before`: another file, with an older netlist of the same design, in which
  // something was changed here: that is missing in this one
  written(file, time, before) {
    return this.inTurn(async () => {
      const isLarge = (await stat(file)).size > LARGE;
      const made = madeIn(await startOf(file));
      const kept = await this.load(file).catch(() => undefined);
      const old = before && (await this.load(before).catch(() => undefined));
      if (!made) return;
      if (kept && kept.made !== made) await this.turn(file, kept, made);
      await this.store(
        file,
        { made, seen: Date.now(), isSure: true, time, isLarge },
        isLarge ? "" : await latin(file),
      );
      if (old && old.own !== undefined) {
        await copyFile(this.place(before), this.placeBefore(file, old.made, true));
      }
    });
  }
  // When Virtuoso wrote it, in seconds; undefined: it does not say so. The text says it as the
  // machine where Virtuoso runs does, which can be in another time zone, and a copy has a newer
  // date than its text: so it is the older one of both, unless it was told to `written`
  async writtenAt(file) {
    const { told } = this.known.get(file) || {};
    const said = Date.parse(madeIn(await startOf(file).catch(() => "")));
    // (it is written anew just now)
    const { mtimeMs } = await stat(file).catch(() => ({ mtimeMs: Infinity }));
    return (told && told.time) || (Number.isNaN(said) ? undefined : Math.min(said, mtimeMs) / 1000);
  }
  // The statements of these elements in the file, while it is the one with this stamp. (They can be
  // different again in the next one)
  pick(file, wanted, stamp) {
    return this.inTurn(async () => {
      const text = await latin(file);
      return (await stampOf(file)) === stamp ? pick(text, wanted) : undefined;
    });
  }
  // The schematic has them now, and is saved. `made`: which netlist they are of. In a newer one
  // they are still to be looked for
  done(file, picked, made) {
    return this.inTurn(async () => {
      const { text: old, own, ...about } = await this.load(file);
      const text =
        made === undefined || made === about.made ? withStatements(old, picked) : undefined;
      if (text !== undefined && text !== old) await this.store(file, about, text, own);
      return text !== undefined;
    });
  }
  // The earlier netlists of this file in which something was changed here that the one now lacks,
  // the newest first: [{ made, was: as Virtuoso wrote it, own: as it was here last }]. Somebody who
  // has gone back to an older one does not want what came after it
  left(file) {
    return this.inTurn(async () => {
      const all = (await this.before(file)).filter((name) => name.endsWith(LEFT));
      const now = all.length && (await this.load(file).catch(() => undefined));
      if (!now) return [];
      const kept = (
        await Promise.all(
          all.map((name) => this.loadFrom(path.join(this.folder, name)).catch(() => undefined)),
        )
      ).filter(
        (one) =>
          one &&
          one.own !== undefined &&
          !isBefore(now, one) &&
          designIn(one.text) === designIn(now.text),
      );
      return kept
        .sort((a, b) => b.seen - a.seen)
        .map(({ made, text: was, own }) => ({ made, was, own }));
    });
  }
  // The netlist has it now, or nobody wants it any more
  settle(file, made) {
    return this.inTurn(() =>
      rename(this.placeBefore(file, made, true), this.placeBefore(file, made)).catch(() => {}),
    );
  }
  async before(file) {
    return (await readdir(this.folder).catch(() => [])).filter(
      (name) => name.startsWith(`${hashOf(file)}-`) && name.endsWith(".gz"),
    );
  }

  // (a file that is as it was at the last look is not read again. Another window can have kept
  // something new)
  async look(file) {
    const [is, at] = await Promise.all([stampOf(file), stampOf(this.place(file)).catch(() => "")]);
    const last = this.known.get(file);
    if (last && last.is === is && last.at === at) return last.told;
    const own = await this.told(file);
    const told = own && { ...own, stamp: is };
    this.known.set(file, { is, at: await stampOf(this.place(file)).catch(() => ""), told });
    return told;
  }
  async told(file) {
    const { size, mtimeMs } = await stat(file);
    const start = await startOf(file);
    const made = madeIn(start);
    if (!(made || SAYS.test(start))) return undefined;
    let kept = await this.load(file).catch(() => undefined);
    let now;
    if (kept && kept.made !== made) kept = await this.turn(file, kept, made);
    const { time } = kept || {};
    if (size > LARGE) return time && { time };
    now = await latin(file);
    if (!kept || kept.isLarge) {
      if (!made) return { isUnknown: true };
      // (the clocks of two computers are not the same. One that has its end, and was written a
      // while ago, is at rest: whoever changes it now has seen it)
      const isNew =
        Math.abs(Date.now() - mtimeMs) < 600000 &&
        !(isWhole(now) && Date.now() - mtimeMs > this.rest);
      for (let last, k = 0; isNew && k < 60 && last !== now; k++) {
        [last] = [now, await new Promise((done) => setTimeout(done, this.rest))];
        now = await latin(file);
      }
      kept = await this.store(
        file,
        {
          made,
          seen: Date.now(),
          isSure: Math.abs(mtimeMs - Date.parse(made)) < 120000 + size / 100,
          time,
        },
        now,
      );
    }
    const { text, own, ...about } = kept;
    const isSame = text === now;
    if (own !== (isSame ? undefined : now)) {
      await this.store(file, about, text, isSame ? undefined : now);
    }
    return { made, seen: kept.seen, isSure: kept.isSure, time, isSame };
  }
  // The file has another netlist: Virtuoso has written it, or somebody has gone back to an earlier
  // one and left what was changed in this one. What is kept of the one before is put aside, and
  // what was put aside of this one comes back
  async turn(file, last, made) {
    await rename(
      this.place(file),
      this.placeBefore(file, last.made, last.own !== undefined && !isBefore({ made }, last)),
    );
    for (const isLeft of [true, false]) {
      if (
        await rename(this.placeBefore(file, made, isLeft), this.place(file)).then(
          () => true,
          () => false,
        )
      ) {
        return this.load(file);
      }
    }
    return undefined;
  }
  load(file) {
    return this.loadFrom(this.place(file));
  }
  // (behind the text of Virtuoso, which has `length` letters, is the one with what was changed
  // here, if there is any)
  async loadFrom(at) {
    const all = (await readFile(at).then(unpack)).toString("latin1");
    const end = all.indexOf("\n");
    const { length, ...about } = JSON.parse(all.slice(0, end));
    const text = all.slice(end + 1);
    return length === undefined
      ? { ...about, text }
      : { ...about, text: text.slice(0, length), own: text.slice(length) };
  }
  async store(file, about, text, own) {
    const at = this.place(file);
    // (on a shared disk, two windows can have the same number)
    const next = `${at}.${crypto.randomBytes(6).toString("hex")}`;
    await mkdir(this.folder, { recursive: true });
    await writeFile(
      next,
      await pack(
        Buffer.from(
          `${JSON.stringify(own === undefined ? about : { ...about, length: text.length })}\n${text}${own ?? ""}`,
          "latin1",
        ),
        { level: 1 },
      ),
      { mode: 0o600 },
    );
    await rename(next, at);
    this.known.delete(file);
    await this.tidy();
    return { ...about, text, own };
  }
  // The netlists that were used last stay, and a few earlier ones of each
  async tidy() {
    const all = (
      await Promise.all(
        (await readdir(this.folder))
          .filter((name) => name.endsWith(".gz"))
          .map(async (name) => ({
            name,
            of: name.slice(0, 40),
            time: await stat(path.join(this.folder, name)).then(
              (is) => is.mtimeMs,
              () => 0,
            ),
          })),
      )
    ).sort((a, b) => b.time - a.time);
    const isNow = ({ name }) => !name.includes("-");
    const now = all.filter(isNow);
    const stay = new Set(now.slice(0, MANY).map(({ of }) => of));
    const last = now.length < MANY ? 0 : now[MANY - 1].time;
    const go = now.slice(MANY);
    const count = new Map();
    for (const one of all) {
      if (isNow(one)) continue;
      const kind = `${one.of}${one.name.endsWith(LEFT)}`;
      const n = (count.get(kind) || 0) + 1;
      count.set(kind, n);
      if (n > BEFORE || (one.time <= last && !stay.has(one.of))) go.push(one);
    }
    for (const { name } of go) await rm(path.join(this.folder, name), { force: true });
  }
}
const latin = (file) => readFile(file, "latin1");

module.exports = { Base, madeIn, pick, statementsOf, withStatements };
