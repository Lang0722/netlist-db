// The way to a schematic in Virtuoso, and back: the lines of SKILL for it, which go there through the bridge (bridge.js), and what comes
// back. The functions that they call are in virtuoso.il: they open a schematic for reading, select in it and zoom to it. `enter` puts an
// entry into its menus and a button into its toolbar, for the way back. Three of them do more, and each of these is asked for by the user:
// `change` leaves a schematic changed and not saved, `keep` checks and saves it, `back` takes the change back.
const fs = require("fs");
const { Bridge, Fault, known, running } = require("./bridge");

// ------------------------------------------------------------------------------ SKILL

// A value as SKILL prints it: a list, a text, a number, `t`, `nil`, or another word: { word }
function valueOf(text) {
  const parts = text.match(/"(?:[^"\\]|\\[^])*"|[()]|[^\s()"]+/g) || [], broken = () => new Fault("line", "half an answer");
  let at = 0; // (parts.shift() would move all the others each time: that took a minute for a schematic with 2000 devices)
  const next = () => {
    const part = parts[at++];
    if (part === undefined) throw broken();
    if (part === "(") {
      const all = [];
      while (parts[at] !== ")") all.push(next());
      at++;
      return all;
    }
    if (part[0] === '"') return part.slice(1, -1).replace(/\\([^])/g, (_, c) => ({ n: "\n", t: "\t" })[c] || c);
    return part === "nil" ? null : part === "t" ? true : isNaN(part) ? { word: part } : Number(part);
  };
  return next();
}
// The text in what SKILL keeps of an error: ("eval" 0 t nil ("*Error* eval: undefined function" geSelectFig))
function errorIn(kept) {
  const [, text, more] = /\*Error\*\s*((?:[^"\\]|\\.)*)"?\s*(.*?)\)*$/s.exec(kept) || ["", kept, ""];
  return `${text} ${more}`.replace(/\\(.)/g, "$1").trim();
}
// A name of the netlist as a text of SKILL. It never becomes a part of the program
function quoted(name) {
  if (/[\0-\x1f\x7f]/.test(name)) throw new Fault("line", `${JSON.stringify(name)} is not a name`);
  return `"${name.replace(/[\\"]/g, "\\$&")}"`;
}
const listOf = (all, write) => (all.length ? `'(${all.map(write).join(" ")})` : "nil");
// Any value as it stands in a list of SKILL: a text, a number, { float: a number that has to have a point }, a list
function written(one) {
  if (one === undefined || one === null || one === false) return "nil";
  if (one === true) return "t";
  if (typeof one === "string") return one.split(/([\n\t])/).map((part, k) => (k % 2 ? { "\n": "\\n", "\t": "\\t" }[part] : quoted(part).slice(1, -1))).join("").replace(/^[^]*$/, '"$&"');
  if (Array.isArray(one)) return one.length ? `(${one.map(written).join(" ")})` : "nil";
  const x = typeof one === "object" ? one.float : one, text = String(x);
  if (!Number.isFinite(x)) throw new Fault("line", `${text} is not a number`);
  return typeof one === "object" && /^-?\d+$/.test(text) ? `${text}.0` : text;
}
const inLines = (all) => (all.length ? `'(${all.map((one) => `\n${written(one)}`).join("")})` : "nil");
// `from`: { lib, cell, view }; `parts`: [{ name, of: its cell or model }]
const jumpLine = ({ lib = "", cell, view = "schematic" }, parts = [], nets = []) => `CwbJump(${[lib, cell, view].map(quoted).join(" ")} ${listOf(parts, ({ name, of }) => `(${quoted(name)} ${of ? quoted(of) : "nil"})`)} ${listOf(nets, quoted)})`;
const entryLine = (post, start) => `CwbEnter(${quoted(post)} ${quoted(start)})`;

const nameIn = ({ lib, cell, view }) => [lib, cell, view].map(quoted).join(" ");
// What comes of it, or nothing if that takes longer
function within(time, promise) {
  let timer;
  return Promise.race([promise, new Promise((done) => { timer = setTimeout(done, time); })]).finally(() => clearTimeout(timer));
}

// ------------------------------------------------------------------------------ Virtuoso

class Virtuoso {
  // `post`: the file into which it writes what the user wants to see here (post.js). `start`: a line for the shell with which it can
  // start this program, or "". `where`: as for `known`
  constructor(file, { post, start = "", ...where } = {}) {
    Object.assign(this, { file, post, start, where, last: undefined, ports: [], searched: 0, homes: new Map() }); // `last`: the place of the one that was used last; `homes`: the bridge of the one in which a schematic was read
    this.functions = fs.readFileSync(file, "utf8");
    this.version = /^CwbVersion = (\d+)$/m.exec(this.functions)[1];
    this.given = undefined; // the one on another machine, at the address that the user has given (far.js)
    this.patience = 3000; // milliseconds: so long the user waits for that one while there is one on this machine
  }
  // Those on this machine that answer, and what is wrong when there is none
  async near(isWanted) {
    const faults = [], ask = async () => (await Promise.all(known({ ...this.where, ports: this.ports }).map((one) => { const bridge = new Bridge(one); return bridge.hello().then(() => bridge, ({ kind }) => void faults.push(kind)); }))).filter(Boolean);
    let all = await ask();
    if (!all.length && (isWanted || Date.now() > this.searched + 60000)) { // (this takes longer, so it is not done each time)
      this.searched = Date.now();
      this.ports = running();
      if (this.ports.length) all = await ask();
    }
    return [all, new Fault(faults.includes("token") ? "token" : "off", "")];
  }
  // All that answer: first the one that was used last, then the one at the address. `isWanted`: the user waits for one. `fault`: what is
  // wrong when there is none
  async all(isWanted) {
    const [near, fault] = await this.near(isWanted), far = this.given && this.given.find(isWanted && !near.length).catch((e) => e), given = await (isWanted && near.length ? within(this.patience, far) : far), isThere = given instanceof Bridge;
    const all = new Map([...(isThere ? [given] : []), ...near].map((bridge) => [bridge.own, bridge])); // (two ways can lead to the same one)
    return Object.assign([...all.values()].sort((a, b) => (b.place === this.last) - (a.place === this.last)), { fault: given && !isThere ? given : fault });
  }
  async some() {
    const all = await this.all(true);
    if (!all.length) throw all.fault;
    return all;
  }
  // The functions go to it once, and after that a jump is one line
  async call(bridge, line, seconds = 20) {
    const answer = valueOf(await bridge.run(`if(boundp('CwbVersion) && CwbVersion == ${this.version} ${line} 'define)`, seconds));
    const value = answer && answer.word === "define" ? valueOf(await bridge.run(`${this.functions}\n${line}`, seconds)) : answer;
    return value && Object.fromEntries(value);
  }
  // With several of them open, it is the Virtuoso that has the library
  async first(from, line, seconds) {
    let answer;
    for (const bridge of await this.some()) {
      const one = await this.call(bridge, line, seconds);
      if (one.state !== "absent") {
        this.homes.set(nameIn({ view: "schematic", ...from }), bridge);
        this.last = bridge.place;
        return one;
      }
      if (!answer || (one.libs && !answer.libs)) answer = one;
    }
    return answer;
  }
  // Shows a schematic
  jump(from, parts, nets) { return this.first(from, jumpLine(from, parts, nets)); }

  // ---- a schematic is changed: always in the Virtuoso in which it was read

  // The schematic as it is. `parts`: [[a word of the netlist, its cell or model]], whose forms are asked for as well; `sim`: the netlister that wrote it
  read(from, parts, sim) { return this.first(from, `CwbRead(${nameIn(from)} ${inLines(parts)} ${listOf(parts, ([word]) => quoted(word))} t '${sim})`, 90); }
  // No other one is of any use, so the user waits for that one. Another way can lead to it now, or another Virtuoso is in its place: that
  // one says that nothing is changed in it
  async there(from, line, seconds) {
    const { given } = this, home = this.homes.get(nameIn(from)) || {}, isHome = ({ own, place }) => own === home.own || place === home.place, isGiven = given && given.place === home.place;
    let bridge = (await this.near(true))[0].find(isHome);
    if (!bridge && given) bridge = await given.find(isGiven).catch((e) => { if (isGiven) throw e; });
    if (!bridge || !isHome(bridge)) throw new Fault("off", "");
    return this.call(bridge, line, seconds);
  }
  // Symbols for new devices, `wanted`: [[lib, name, view]]
  symbols(from, wanted, sim) { return this.there(from, `CwbSymbols(${inLines(wanted)} '${sim})`, 90); }
  change(from, steps, shown) { return this.there(from, `CwbChange(${nameIn(from)} ${inLines(steps)} ${listOf(shown, quoted)})`, 180); }
  keep(from) { return this.there(from, `CwbKeep(${nameIn(from)})`, 90); }
  back(from) { return this.there(from, `CwbBack(${nameIn(from)})`, 60); }
  // Is it open, has it changes that are not saved, is one from here among them, and when was it saved
  async state(from) {
    const [[isOpen, isEdited, isOurs, saved]] = (await this.there(from, `CwbStates('((${nameIn(from)})))`)).states;
    return { isOpen, isEdited, isOurs, saved };
  }
  // The schematic in front, and what is selected in it: { lib, cell, view, insts, nets, way }, the names as a netlist has them.
  // `way`: how the user went down to it, [[lib, cell, view, instance]] from the top
  async here() {
    let answer;
    for (const bridge of await this.some()) {
      const one = await this.call(bridge, "CwbHere()");
      if (one && (one.insts || one.nets)) return one;
      answer = answer || one;
    }
    return answer;
  }
  // The entry in the menu of a right click there, which asks for the same, and the button that writes the netlist. A Virtuoso on another
  // machine cannot write our file: it keeps what is asked for until somebody has come for it (`wanted`), and gives its netlist in parts:
  // { text, next: where the next one begins, time: when the file was written }
  enter(bridge) { return this.call(bridge, bridge.far ? entryLine("", "") : entryLine(this.post, this.start)); }
  async wanted(bridge) {
    const wish = await this.call(bridge, "CwbTake()");
    if (wish) this.call(bridge, `CwbTaken(${wish.count})`).catch(() => {}); // (when it does not hear of this, it gives it once more)
    return wish;
  }
  part(bridge, file, from) { return this.call(bridge, `CwbPart(${quoted(file)} ${from})`, 60); }
  // For somebody who has no bridge: to paste into the main window of Virtuoso
  line(from, parts, nets) { return `load(${quoted(this.file)}) ${entryLine(this.post, this.start)} ${jumpLine(from, parts, nets)}`; }
  // The entry and the button alone. This one can also stand in the file .cdsinit, which Virtuoso runs when it starts: an error in it, as
  // when this program is not there any more, would keep Virtuoso from the rest of that file
  always() { return `when(isFile(${quoted(this.file)}) load(${quoted(this.file)}) ${entryLine(this.post, this.start)})`; }
}

// ---------------------------------------------------------------------------- names

const plain = (name) => name.toLowerCase(), cut = (how) => (name) => how(name).slice(1);
// A name without any special character: netlisters have their own ways to write I1<0>
const loose = (name) => name.toLowerCase().split(/[^a-z0-9]+/).filter(Boolean).join("_");
// Finds one of `all()` by a name. Each of the `ways` is `[what the name looks like in it, what the name of such a thing looks like]`, and
// the first one that leads to something counts
function finderOf(all, nameOf, ways) {
  const tables = new Map();
  return (name) => {
    for (const way of ways) {
      const [how, own] = way;
      if (!tables.has(way)) tables.set(way, new Map([...all()].reverse().map((one) => [own(nameOf(one)), one]))); // (of two with one name it is the first)
      const found = tables.get(way).get(how(name));
      if (found !== undefined) return found;
    }
  };
}
// What a netlister has made of the names in a schematic, in its level `{ elements, ports }`
function namesIn({ elements, ports = [] }) {
  const nets = () => new Set([...ports, ...elements.flatMap((e) => e.pins || [])].map(([, net]) => net)), ground = (name) => (/^(gnd|ground)!?$/i.test(name) ? "0" : undefined);
  return {
    // The element for a device: M0 became m0 or mm0, or xm0 when it is a cell of the PDK
    elementOf: finderOf(() => elements, (e) => e.name, [[plain, plain], [plain, cut(plain)], [loose, loose], [loose, cut(loose)]]),
    // A net, as it is written there; undefined: it is not in the level
    netOf: finderOf(nets, (net) => net, [[plain, plain], [loose, loose], [ground, plain]]),
  };
}

module.exports = { Virtuoso, valueOf, quoted, written, jumpLine, namesIn, errorIn };
