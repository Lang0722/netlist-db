// A netlist as Virtuoso has written it, kept for as long as it is changed here: what is different between the two is not in the
// schematic yet. Virtuoso writes into the netlist when it has made it, so another time there means another netlist. When a change
// has come into the schematic, the kept text gets it too.
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const zlib = require("zlib");
const { promisify } = require("util");
const { START, stampOf, startOf } = require("./files");

const [pack, unpack] = [promisify(zlib.gzip), promisify(zlib.gunzip)], { stat, readFile, writeFile, readdir, rename, rm, mkdir } = fs.promises;
const LARGE = 64 * 2 ** 20, MANY = 40; // bytes of a netlist: of a larger one only the time is kept; how many are kept
const MADE = /^\*+[ \t]*(?:Generated|Netlisted) on[ \t]*:[ \t]*(.*\d)\s*$/im, SAYS = /^[ \t]*(?:\*|\$|\/\/)+[ \t]*(?:design[ \t]+)?library[ \t]*name[ \t]*:/im;
const madeIn = (text) => (MADE.exec(text.slice(0, START)) || [])[1] || "", hashOf = (text) => crypto.createHash("sha1").update(text).digest("hex");

// ----------------------------------------------------------------------- a netlist as its statements

const BLOCK = /^[ \t]*\.(subckt|macro|ends|eom|end)(?![^\s=])[ \t\r=]*(?:\n[ \t]*\+[ \t]*)?([^\s=]*)[^\n]*\n/gim, low = (one = "") => one.toLowerCase();

// Where the statements of some cells are, from the start of a line to that of another one: { at: Map("cell element": [from, to]),
// ends: Map(cell: the line of its .ends), last }. `cells`: a Set of names in lower case, "" is the top level, and `last` is where
// that goes on. Only these are read: a netlist can have millions of lines. `text` ends with a new line
function statementsOf(text, cells) {
  const at = new Map(), ends = new Map(), open = [];
  let from = 0, last;
  const read = (to) => {
    const cell = open[open.length - 1] || "";
    if (from === to || !cells.has(cell)) return;
    let own, k = from;
    for (const line of text.slice(from, to - 1).split("\n")) {
      const start = k, [first] = line.trimStart();
      k += line.length + 1;
      if (first === "+") { if (own) own[1] = k; continue; }
      if (first === undefined || first === "*" || first === "$") continue; // (a comment can stand within a statement)
      own = undefined;
      if (first === ".") continue;
      const key = `${cell} ${line.trim().toLowerCase().split(/[\s=]+/, 1)[0]}`;
      own = [start, k];
      if (!at.has(key)) at.set(key, own);
      if (!cell) last = own;
    }
  };
  for (const { 0: { length }, 1: word, 2: name, index } of text.matchAll(BLOCK)) {
    read(index);
    if (/^[sm]/i.test(word)) open.push(low(name));
    else ends.set(low(word) === "end" ? "" : open.pop() ?? "", index);
    from = index + length;
  }
  read(text.length);
  return { at, ends, last };
}
const keyOf = (cell, element) => `${cell} ${element}`.toLowerCase(), cellsOf = (list) => new Set(list.map(({ cell }) => low(cell)));
// The statements of some elements, [{ cell: its name, or "" for the top level, element, was: its name before, isGone, nets }], with their
// `lines`. One that is gone has none, also when another element has its name now. `nets`: [[the name of its net, the one that it
// gets]] in the order of the statement, for those that have another name in the text that it goes into
function pick(text, wanted) {
  const all = `${text}\n`, { at } = statementsOf(all, cellsOf(wanted));
  return wanted.map(({ nets, isGone, ...one }) => { const [from, to] = (!isGone && at.get(keyOf(one.cell, one.element))) || []; return { ...one, lines: to ? withNets(all.slice(from, to - 1).split("\n"), nets) : [] }; });
}
// (what stands between the nets, such as the VCVS of a source, stays, and so does what comes after them)
function withNets(lines, nets = []) {
  let k = -1; // (the name of the element is the first word)
  return lines.map((line) => (/^\s*[*$]/.test(line) ? line : line.replace(/[^\s+]\S*/g, (word) => {
    const place = k < 0 ? k : nets.findIndex(([net], n) => n >= k && low(net) === low(word));
    if (k < 0 || place >= 0) k = place + 1;
    return place < 0 ? word : nets[place][1];
  })));
}
// A text with these statements in place of its own ones; undefined when it does not have the cell
function withStatements(text, picked) {
  const all = `${text}\n`, { at, ends, last } = statementsOf(all, cellsOf(picked)), edits = [], parts = [];
  for (const { cell, element, was, lines } of picked) {
    const there = at.get(keyOf(cell, was || element)), place = there ? there[0] : cell ? ends.get(low(cell)) : last ? last[1] : ends.get("") ?? all.length;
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
  // `rest`: how long a new netlist has to be the same before it is kept, in milliseconds: Virtuoso can still be writing it
  constructor(folder, rest = 2000) { Object.assign(this, { folder, rest, known: new Map(), last: Promise.resolve() }); }
  inTurn(act) { return (this.last = this.last.then(act, act)); }
  place(file) { return path.join(this.folder, `${hashOf(file)}.gz`); }

  // What is known of a file of the netlist: { made: when Virtuoso wrote it, seen: when it was seen here first, isSure: it was as
  // Virtuoso wrote it then, isSame: it is so now }. `isUnknown`: it does not say when Virtuoso wrote it, so nobody knows what was
  // changed since then. `stamp`: which state of the file this is. Undefined: Virtuoso has not written it, or it is too large
  of(file) { return this.inTurn(() => this.look(file)); }
  // Its text, as Virtuoso wrote it, and with these statements in it: a list of what `pick` has given, the oldest first
  text(file, put = []) { return this.inTurn(async () => put.reduce((text, picked) => withStatements(text, picked) ?? text, (await this.load(file)).text)); }
  // The same without a look at the file, which can take a while when Virtuoso has just written it: undefined when nothing is kept
  // for a netlist with this text
  async wrote(file, now) {
    const kept = await this.load(file).catch(() => undefined);
    return kept && kept.made === madeIn(now) && !kept.isLarge ? kept.text : undefined;
  }
  // The right text from now on: that of another file, or the one that the netlist has now
  take(file, text, isSure) {
    return this.inTurn(async () => {
      const [now, { made = "", seen = Date.now(), time } = {}] = [await latin(file), await this.look(file)];
      await this.store(file, { made, seen, isSure, time }, text ?? now);
    });
  }
  // This program has just written it, all of it at once, as Virtuoso gave it: so nobody has to look whether it is as it was. `time`: when
  // Virtuoso wrote it, in seconds, as the clock of its machine says
  written(file, time) {
    return this.inTurn(async () => {
      const isLarge = (await stat(file)).size > LARGE, made = madeIn(await startOf(file));
      if (made) await this.store(file, { made, seen: Date.now(), isSure: true, time, isLarge }, isLarge ? "" : await latin(file));
    });
  }
  // When Virtuoso wrote it, in seconds; undefined: it does not say so. The text says it as the machine where Virtuoso runs does, which can
  // be in another time zone, and a copy has a newer date than its text: so it is the older one of both, unless it was told to `written`
  async writtenAt(file) {
    const { told } = this.known.get(file) || {}, said = Date.parse(madeIn(await startOf(file).catch(() => ""))), { mtimeMs } = await stat(file).catch(() => ({ mtimeMs: Infinity })); // (it is written anew just now)
    return (told && told.time) || (Number.isNaN(said) ? undefined : Math.min(said, mtimeMs) / 1000);
  }
  // The statements of these elements in the file, while it is the one with this stamp. (They can be different again in the next one)
  pick(file, wanted, stamp) {
    return this.inTurn(async () => {
      const text = await latin(file);
      return (await stampOf(file)) === stamp ? pick(text, wanted) : undefined;
    });
  }
  // The schematic has them now, and is saved
  done(file, picked) {
    return this.inTurn(async () => {
      const { text: old, ...about } = await this.load(file), text = withStatements(old, picked);
      if (text !== undefined && text !== old) await this.store(file, about, text);
      return text !== undefined;
    });
  }

  // (a file that is as it was at the last look is not read again. Another window can have kept something new)
  async look(file) {
    const [is, at] = await Promise.all([stampOf(file), stampOf(this.place(file)).catch(() => "")]), last = this.known.get(file);
    if (last && last.is === is && last.at === at) return last.told;
    const own = await this.told(file), told = own && { ...own, stamp: is };
    this.known.set(file, { is, at: await stampOf(this.place(file)).catch(() => ""), told });
    return told;
  }
  async told(file) {
    const { size, mtimeMs } = await stat(file), start = await startOf(file), made = madeIn(start);
    if (!(made || SAYS.test(start))) return undefined;
    let kept = await this.load(file).catch(() => undefined), now;
    if (kept && kept.made !== made) kept = undefined;
    const { time } = kept || {};
    if (size > LARGE) return time && { time };
    now = await latin(file);
    if (!kept || kept.isLarge) {
      if (!made) return { isUnknown: true };
      const isNew = Math.abs(Date.now() - mtimeMs) < 600000; // (the clocks of two computers are not the same)
      for (let last, k = 0; isNew && k < 60 && last !== now; k++) { [last] = [now, await new Promise((done) => setTimeout(done, this.rest))]; now = await latin(file); }
      kept = await this.store(file, { made, seen: Date.now(), isSure: Math.abs(mtimeMs - Date.parse(made)) < 120000 + size / 100, time }, now);
    }
    return { made, seen: kept.seen, isSure: kept.isSure, time, isSame: kept.text === now };
  }
  async load(file) {
    const all = (await readFile(this.place(file)).then(unpack)).toString("latin1"), end = all.indexOf("\n");
    return { ...JSON.parse(all.slice(0, end)), text: all.slice(end + 1) };
  }
  async store(file, about, text) {
    const own = this.place(file), next = `${own}.${crypto.randomBytes(6).toString("hex")}`; // (on a shared disk, two windows can have the same number)
    await mkdir(this.folder, { recursive: true });
    await writeFile(next, await pack(Buffer.from(`${JSON.stringify(about)}\n${text}`, "latin1"), { level: 1 }), { mode: 0o600 });
    await rename(next, own);
    this.known.delete(file);
    // the ones that were used last stay
    const all = await Promise.all((await readdir(this.folder)).filter((name) => name.endsWith(".gz")).map(async (name) => { const at = path.join(this.folder, name); return [at, await stat(at).then((is) => is.mtimeMs, () => 0)]; }));
    for (const [at] of all.sort((a, b) => b[1] - a[1]).slice(MANY)) await rm(at, { force: true });
    return { ...about, text };
  }
}
const latin = (file) => readFile(file, "latin1");

module.exports = { Base, madeIn, pick, withStatements };
