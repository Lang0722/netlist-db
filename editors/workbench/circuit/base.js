// A netlist as Virtuoso has written it, kept for as long as it is changed here: what is different between the two is not in the
// schematic yet. Virtuoso writes into the netlist when it has made it, so another time there means another netlist. When a change
// has come into the schematic, the kept text gets it too.
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const zlib = require("zlib");
const { promisify } = require("util");

const [pack, unpack] = [promisify(zlib.gzip), promisify(zlib.gunzip)], { stat, readFile, writeFile, readdir, rename, rm, mkdir } = fs.promises;
const LARGE = 64 * 2 ** 20, MANY = 40; // bytes of a netlist; how many are kept
const START = 65536, MADE = /^\*+[ \t]*(?:Generated|Netlisted) on[ \t]*:[ \t]*(.*\d)\s*$/im, SAYS = /^[ \t]*(?:\*|\$|\/\/)+[ \t]*(?:design[ \t]+)?library[ \t]*name[ \t]*:/im;
const madeIn = (text) => (MADE.exec(text.slice(0, START)) || [])[1] || "", hashOf = (text) => crypto.createHash("sha1").update(text).digest("hex");

// ----------------------------------------------------------------------- a netlist as its statements

// { lines, at: Map("cell element": [first line, line behind it]), ends: Map(cell: the line of its .ends) }. The top level is "", and
// `last` is where it goes on
function statementsOf(text) {
  const lines = text.split("\n"), at = new Map(), ends = new Map(), open = [];
  let own, last;
  lines.forEach((line, k) => {
    const [first] = line.trimStart();
    if (first === "+") return void (own && (own[1] = k + 1));
    if (first === undefined || first === "*" || first === "$") return; // (a comment can stand within a statement)
    own = undefined;
    const [word, name = ""] = line.trim().toLowerCase().split(/[\s=]+/);
    if (word === ".subckt" || word === ".macro") open.push(name);
    else if (word === ".ends" || word === ".eom") ends.set(open.pop() ?? "", k);
    else if (first === ".") { if (word === ".end") ends.set("", k); }
    else {
      const cell = open[open.length - 1] || "", key = `${cell} ${word}`;
      own = [k, k + 1];
      if (!at.has(key)) at.set(key, own);
      if (!cell) last = own;
    }
  });
  return { lines, at, ends, last };
}
const keyOf = (cell, element) => `${cell} ${element}`.toLowerCase();
// The statements of some elements, [{ cell: its name, or "" for the top level, element, was: its name before }], with their `lines`. An
// element that is not in the text has none
function pick(text, wanted) {
  const { lines, at } = statementsOf(text);
  return wanted.map((one) => ({ ...one, lines: lines.slice(...(at.get(keyOf(one.cell, one.element)) || [0, 0])) }));
}
// A text with these statements in place of its own ones; undefined when it does not have the cell
function withStatements(text, picked) {
  const { lines: all, at, ends, last } = statementsOf(text), gone = new Set(), put = new Map(), add = (k, lines) => put.set(k, [...(put.get(k) || []), ...lines]);
  for (const { cell, element, was, lines } of picked) {
    const there = at.get(keyOf(cell, was || element));
    if (there) { for (let k = there[0]; k < there[1]; k++) gone.add(k); add(there[0], lines); }
    else if (lines.length) add(cell ? ends.get(cell.toLowerCase()) : last ? last[1] : ends.get("") ?? all.length, lines);
  }
  return put.has(undefined) ? undefined : [...all.flatMap((line, k) => [...(put.get(k) || []), ...(gone.has(k) ? [] : [line])]), ...(put.get(all.length) || [])].join("\n");
}

// ----------------------------------------------------------------------- what is kept

class Base {
  // `rest`: how long a new netlist has to be the same before it is kept, in milliseconds: Virtuoso can still be writing it
  constructor(folder, rest = 2000) { Object.assign(this, { folder, rest, known: new Map(), last: Promise.resolve() }); }
  inTurn(act) { return (this.last = this.last.then(act, act)); }
  place(file) { return path.join(this.folder, `${hashOf(file)}.gz`); }

  // What is known of a file of the netlist: { made: when Virtuoso wrote it, seen: when it was seen here first, isSure: it was as
  // Virtuoso wrote it then, isSame: it is so now }. `isUnknown`: it does not say when Virtuoso wrote it, so nobody knows what was
  // changed since then. `stamp`: which state of the file this is. Undefined: Virtuoso has not written it
  of(file) { return this.inTurn(() => this.look(file)); }
  // Its text, as Virtuoso wrote it, and with these statements in it: a list of what `pick` has given, the oldest first
  text(file, put = []) { return this.inTurn(async () => put.reduce((text, picked) => withStatements(text, picked) ?? text, (await this.load(file)).text)); }
  // The same without a look at the file, which can take a while when Virtuoso has just written it: undefined when nothing is kept
  // for a netlist with this text
  async wrote(file, now) {
    const kept = await this.load(file).catch(() => undefined);
    return kept && kept.made === madeIn(now) ? kept.text : undefined;
  }
  // The right text from now on: that of another file, or the one that the netlist has now
  take(file, text, isSure) {
    return this.inTurn(async () => {
      const [now, { made = "", seen = Date.now() } = {}] = [await latin(file), await this.look(file)];
      await this.store(file, { made, seen, isSure }, text ?? now);
    });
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
    if (size > LARGE || !(made || SAYS.test(start))) return undefined;
    let [now, kept] = [await latin(file), await this.load(file).catch(() => undefined)];
    if (!kept || kept.made !== made) {
      if (!made) return { isUnknown: true };
      const isNew = Math.abs(Date.now() - mtimeMs) < 600000; // (the clocks of two computers are not the same)
      for (let last, k = 0; isNew && k < 60 && last !== now; k++) { [last] = [now, await new Promise((done) => setTimeout(done, this.rest))]; now = await latin(file); }
      kept = await this.store(file, { made, seen: Date.now(), isSure: Math.abs(mtimeMs - Date.parse(made)) < 120000 + size / 100 }, now);
    }
    return { made, seen: kept.seen, isSure: kept.isSure, isSame: kept.text === now };
  }
  async load(file) {
    const all = (await readFile(this.place(file)).then(unpack)).toString("latin1"), end = all.indexOf("\n");
    return { ...JSON.parse(all.slice(0, end)), text: all.slice(end + 1) };
  }
  async store(file, about, text) {
    const own = this.place(file), next = `${own}.${process.pid}`;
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
const latin = (file) => readFile(file, "latin1"), stampOf = (file) => stat(file).then(({ mtimeMs, size }) => `${mtimeMs} ${size}`);
async function startOf(file) {
  const one = await fs.promises.open(file), start = Buffer.alloc(START);
  const { bytesRead } = await one.read(start, 0, START, 0).finally(() => one.close());
  return start.toString("latin1", 0, bytesRead);
}

module.exports = { Base, stampOf, pick, withStatements };
