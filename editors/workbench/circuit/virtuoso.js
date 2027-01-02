// The way to a schematic in Virtuoso, and back: the lines of SKILL for it, which go there through
// the bridge (bridge.js), and what comes back. The functions that they call are in virtuoso.il:
// they open a schematic for reading, select in it and zoom to it, or copy how it is drawn (`copy`).
// `enter` puts an entry into its menus and a button into its toolbar, for the way back. Three of
// them do more, and each of these is asked for by the user: `change` leaves a schematic changed and
// not saved, `keep` checks and saves it, `back` takes the change back.
const fs = require("fs");
const { Bridge, Fault, known, running } = require("./bridge");

// ------------------------------------------------------------------------------ SKILL

// A value as SKILL prints it: a list, a text, a number, `t`, `nil`, or another word: { word }
function valueOf(text) {
  const parts = text.match(/"(?:[^"\\]|\\[^])*"|[()]|[^\s()"]+/g) || [];
  const broken = () => new Fault("words", "its answer has no end", { isLost: true });
  // (parts.shift() would move all the others each time: that took a minute for a schematic with
  // 2000 devices)
  let at = 0;
  const next = () => {
    const part = parts[at++];
    if (part === undefined) throw broken();
    if (part === "(") {
      const all = [];
      while (parts[at] !== ")") all.push(next());
      at++;
      return all;
    }
    if (part[0] === '"') {
      return part.slice(1, -1).replace(/\\([^])/g, (_, c) => ({ n: "\n", t: "\t" })[c] || c);
    }
    return part === "nil"
      ? null
      : part === "t"
        ? true
        : isNaN(part)
          ? { word: part }
          : Number(part);
  };
  return next();
}
// The text in what SKILL keeps of an error: ("eval" 0 t nil ("*Error* eval: undefined function"
// geSelectFig))
function errorIn(kept) {
  const [, text, more] = /\*Error\*\s*((?:[^"\\]|\\.)*)"?\s*(.*?)\)*$/s.exec(kept) || [
    "",
    kept,
    "",
  ];
  return `${text} ${more}`.replace(/\\(.)/g, "$1").trim();
}
// A name of the netlist as a text of SKILL. It never becomes a part of the program
function quoted(name) {
  if (/[\0-\x1f\x7f]/.test(name)) throw new Fault("words", `${JSON.stringify(name)} is not a name`);
  return `"${name.replace(/[\\"]/g, "\\$&")}"`;
}
const listOf = (all, write) => (all.length ? `'(${all.map(write).join(" ")})` : "nil");
// Any value as it stands in a list of SKILL: a text, a number, { float: a number that has to have a
// point }, a list
function written(one) {
  if (one === undefined || one === null || one === false) return "nil";
  if (one === true) return "t";
  if (typeof one === "string") {
    return one
      .split(/([\n\t])/)
      .map((part, k) => (k % 2 ? { "\n": "\\n", "\t": "\\t" }[part] : quoted(part).slice(1, -1)))
      .join("")
      .replace(/^[^]*$/, '"$&"');
  }
  if (Array.isArray(one)) return one.length ? `(${one.map(written).join(" ")})` : "nil";
  const x = typeof one === "object" ? one.float : one;
  const text = String(x);
  if (!Number.isFinite(x)) throw new Fault("words", `${text} is not a number`);
  return typeof one === "object" && /^-?\d+$/.test(text) ? `${text}.0` : text;
}
const inLines = (all) =>
  all.length ? `'(${all.map((one) => `\n${written(one)}`).join("")})` : "nil";
// `from`: { lib, cell, view }; `parts`: [{ name, of: its cell or model }]
const jumpLine = ({ lib = "", cell, view = "schematic" }, parts = [], nets = []) =>
  `CwbJump(${[lib, cell, view].map(quoted).join(" ")} ${listOf(parts, ({ name, of }) => `(${quoted(name)} ${of ? quoted(of) : "nil"})`)} ${listOf(nets, quoted)})`;
const entryLine = (post, start) => `CwbEnter(${quoted(post)} ${quoted(start)})`;

// milliseconds: so long nothing was heard from a Virtuoso, and the line to it can be dead
const QUIET = 5000;

const nameIn = ({ lib, cell, view }) => [lib, cell, view].map(quoted).join(" ");
// The letters of an answer that comes in parts. The bridge gives up one that is not out of its
// hands after 5 s. Through a tunnel of ssh a large one is, whatever the line does. Without that it
// has to be through by then
const LETTERS = 200000;
const sizeFor = ({ isNear }) => (isNear ? 1000000 : LETTERS);
// What comes of it, or nothing if that takes longer
function within(time, promise) {
  let timer;
  return Promise.race([
    promise,
    new Promise((done) => {
      timer = setTimeout(done, time);
    }),
  ]).finally(() => clearTimeout(timer));
}

// ------------------------------------------------------------------------------ Virtuoso

class Virtuoso {
  // `post`: the file into which it writes what the user wants to see here (post.js). `start`: a
  // line for the shell with which it can start this program, or "". `where`: as for `known`
  constructor(file, { post, start = "", ...where } = {}) {
    Object.assign(this, {
      file,
      post,
      start,
      where,
      last: undefined,
      ports: [],
      searched: 0,
      homes: new Map(),
    }); // `last`: the place of the one that was used last; `homes`: the bridge of the one in which a schematic was read
    this.functions = fs.readFileSync(file, "utf8");
    this.version = /^CwbVersion = (\d+)$/m.exec(this.functions)[1];
    // the one on another machine, at the address that the user has given (far.js)
    this.given = undefined;
    // milliseconds: so long the user waits for that one while there is one on this machine
    this.patience = 3000;
  }

  // ---- who is there

  // Those on this machine that answer, what is wrong when there is none, and the Fault of each
  // place where nobody does
  async near(isWanted) {
    let faults;
    const ask = async () => {
      faults = new Map();
      return (
        await Promise.all(
          known({ ...this.where, ports: this.ports }).map((one) => {
            const bridge = new Bridge(one);
            return bridge.hello().then(
              () => bridge,
              (e) => void faults.set(one.place, Fault.of(e)),
            );
          }),
        )
      ).filter(Boolean);
    };
    let all = await ask();
    if (!all.length && ((isWanted && !this.given) || Date.now() > this.searched + 60000)) {
      // (this takes longer, so it is not done each time)
      this.searched = Date.now();
      this.ports = running();
      if (this.ports.length) all = await ask();
    }
    return [
      all,
      new Fault([...faults.values()].some(({ kind }) => kind === "token") ? "token" : "off", ""),
      faults,
    ];
  }
  // The one that was used last goes before the others. (Two ways can lead to the same one)
  inOrder(all) {
    return [...new Map(all.map((bridge) => [bridge.own, bridge])).values()].sort(
      (a, b) => (b.place === this.last) - (a.place === this.last),
    );
  }
  // All that answer. `isWanted`: the user waits for one. While there is one here, that is for a
  // moment only: `far` is then what comes of the one at the address, a Bridge or a Fault. `fault`:
  // what is wrong when there is none
  async all(isWanted) {
    const { given } = this;
    const [near, fault] = await this.near(isWanted);
    const far = given && given.find(isWanted && !near.length).catch(Fault.of);
    const one = await (isWanted && near.length && given
      ? within(Math.max(100, this.patience - given.waited), far)
      : far);
    const isThere = one instanceof Bridge;
    return Object.assign(this.inOrder([...(isThere ? [one] : []), ...near]), {
      far,
      fault: one && !isThere ? one : fault,
    });
  }
  // The functions go to it once, and after that a jump is one line
  async call(bridge, line, seconds = 20) {
    const answer = valueOf(
      await bridge.run(
        `if(boundp('CwbVersion) && CwbVersion == ${this.version} ${line} 'define)`,
        seconds,
      ),
    );
    const value =
      answer && answer.word === "define"
        ? valueOf(await bridge.run(`${this.functions}\n${line}`, seconds))
        : answer;
    return value && Object.fromEntries(value);
  }
  // Asks one after the other, until an answer `isIt`: { is: that answer, bridge }. Those that are
  // busy come later, and one that cannot be asked does not keep us from the others. The one at the
  // address is worth a longer wait when nobody here has it. Without such an answer: { others: what
  // they say, unreached: the Fault of that one }
  async search(line, isIt, seconds) {
    const all = await this.all(true);
    const others = [];
    let trouble;
    if (!all.length) throw all.fault;
    const ask = async (bridge) => {
      const is = await this.call(bridge, line, seconds).catch((e) => {
        // (it is this one, and what it has to do there goes on, or fails)
        if (!/^(off|token|busy|line)$/.test(Fault.of(e).kind)) throw e;
        trouble = trouble || e;
      });
      if (is && isIt(is)) {
        this.last = bridge.place;
        return { is, bridge };
      }
      if (is) others.push(is);
      return undefined;
    };
    for (const bridge of [
      ...all.filter((one) => !one.isStuck),
      ...all.filter((one) => one.isStuck),
    ]) {
      const found = await ask(bridge);
      if (found) return found;
    }
    const far = others.every(({ state }) => state === "absent") ? await all.far : undefined;
    const found =
      far instanceof Bridge && all.every(({ own }) => own !== far.own) && (await ask(far));
    if (found) return found;
    if (trouble) throw trouble;
    return { others, unreached: far instanceof Fault ? far : undefined };
  }
  // The first one that has a schematic, and what it says. Without a `bridge` none has it
  async first(line, seconds) {
    const { is, bridge, others, unreached } = await this.search(
      line,
      ({ state }) => state !== "absent",
      seconds,
    );
    return { is: is || { ...(others.find(({ libs }) => libs) || others[0]), unreached }, bridge };
  }
  // Shows a schematic. (That can be in another one than its home: so it says nothing of a change)
  async jump(from, parts, nets) {
    return (await this.first(jumpLine(from, parts, nets))).is;
  }

  // ---- the same one as before, `home`

  // To that one and no other. When the way there has broken, another one can lead to it now, and
  // `home` goes on with that. `isSafe`: what it is asked does no harm when it does it twice
  async to(home, line, seconds, isSafe) {
    let fault;
    const turn = async () => home.turnTo(await this.again(home));
    // (a dead line gives no sign: so a greeting finds it, which takes a moment, and not a change)
    if (Date.now() - home.heard > QUIET) await home.hello().catch((e) => Fault.of(e) && turn());
    try {
      return await this.call(home, line, seconds);
    } catch (e) {
      fault = Fault.of(e);
    }
    if (!/^(off|token|line)$/.test(fault.kind)) throw fault;
    const { isLost } = fault;
    await turn().catch((e) => {
      throw Object.assign(Fault.of(e), { isLost });
    });
    if (isLost && !isSafe) throw fault;
    return this.call(home, line, seconds);
  }
  // No other one is of any use, so the user waits for that one. Another Virtuoso can be in its
  // place: that one says that it has nothing of it
  async again(home) {
    const { given } = this;
    const isIt = ({ own, place }) => own === home.own || place === home.place;
    const isGiven = given && given.place === home.place;
    const [near, , faults = new Map()] = await this.near(true);
    const one = near.find(isIt);
    const here = faults.get(home.place);
    if (one) return one;
    const far = given && (await given.find(isGiven).catch(Fault.of));
    if (far instanceof Bridge && isIt(far)) return far;
    if (isGiven && far instanceof Fault) throw far;
    if (here && /^(slow|busy)$/.test(here.kind)) throw new Fault("busy", "");
    if (here && here.kind === "token") throw here;
    // (the bridge itself can keep a tunnel to another machine. When nobody is at this end of it,
    // that says nothing of Virtuoso)
    throw here && here.kind === "off" && home.far
      ? new Fault("far", "", { why: "tunnel", on: home.far, port: home.port })
      : new Fault("off", "");
  }

  // How a schematic is drawn, as CwbCopy tells it: { state, records, files … }. `known`: the
  // `files` of the copy that is here already; while they are as they were, the state is "same" and
  // nothing else is told. `sim`: the netlister that wrote the netlist. A large one comes in parts,
  // of which Virtuoso keeps only those of the last two copies: when they are gone, it is copied
  // anew
  async copy(from, known, sim) {
    for (let turn = 0; turn < 3; turn++) {
      const { is, bridge } = await this.first(
        `CwbCopy(${nameIn(from)} ${inLines(known || [])} '${sim} ${LETTERS})`,
        90,
      );
      const all = [is.records || []];
      let { next } = is;
      while (next) {
        const more = await this.to(
          bridge,
          `CwbMore(${is.number} ${next} ${sizeFor(bridge)})`,
          60,
          true,
        );
        if (!more) break;
        all.push(more.records || []);
        ({ next } = more);
      }
      if (!next) return { ...is, records: all.flat() };
    }
    throw new Fault("busy", "");
  }

  // ---- a schematic is changed: always in the Virtuoso in which it was read

  // The schematic as it is. `parts`: [[a word of the netlist, its cell or model]], whose forms are
  // asked for as well; `sim`: the netlister that wrote it. `isHome`: as the one has it in which it
  // was read before. A change is there alone until it is saved, and longer where it is open
  async read(from, parts, sim, isHome) {
    const line = `CwbRead(${nameIn(from)} ${inLines(parts)} ${listOf(parts, ([word]) => quoted(word))} t '${sim})`;
    if (isHome) return this.there(from, line, 90, true);
    const { is, bridge } = await this.first(line, 90);
    if (bridge) this.homes.set(nameIn(from), bridge);
    return is;
  }
  async there(from, line, seconds, isSafe) {
    const home = this.homes.get(nameIn(from));
    if (!home) throw new Fault("off", "");
    const is = await this.to(home, line, seconds, isSafe);
    this.last = home.place;
    return is;
  }
  // Symbols for new devices, `wanted`: [[lib, name, view]]
  symbols(from, wanted, sim) {
    return this.there(from, `CwbSymbols(${inLines(wanted)} '${sim})`, 90, true);
  }
  change(from, steps, shown) {
    return this.there(
      from,
      `CwbChange(${nameIn(from)} ${inLines(steps)} ${listOf(shown, quoted)})`,
      180,
    );
  }
  keep(from) {
    return this.there(from, `CwbKeep(${nameIn(from)})`, 90, true);
  }
  back(from) {
    return this.there(from, `CwbBack(${nameIn(from)})`, 60);
  }
  // Of each: is it open, has it changes that are not saved, is one from here among them, and when
  // was it saved
  async states(all) {
    // the name of a Virtuoso: its bridge, and the schematics that were read in it
    const homes = new Map();
    for (const name of all.map(nameIn)) {
      const home = this.homes.get(name);
      if (!home) throw new Fault("off", "");
      const { names } =
        homes.get(home.own) || homes.set(home.own, { home, names: [] }).get(home.own);
      names.push(name);
    }
    const found = new Map();
    for (const { home, names } of homes.values()) {
      const { states } = await this.to(
        home,
        `CwbStates('(${names.map((name) => `(${name})`).join(" ")}))`,
        undefined,
        true,
      );
      states.forEach(([isOpen, isEdited, isOurs, saved], k) =>
        found.set(names[k], { isOpen, isEdited, isOurs, saved }),
      );
    }
    return all.map((from) => found.get(nameIn(from)));
  }

  // ---- the way back

  // The schematic in front, and what is selected in it: { lib, cell, view, insts, nets, way }, the
  // names as a netlist has them. `way`: how the user went down to it, [[lib, cell, view, instance]]
  // from the top
  async here() {
    const { is, others } = await this.search("CwbHere()", ({ insts, nets }) => insts || nets);
    return is || others[0];
  }
  // The entry in the menu of a right click there, which asks for the same, and the button that
  // writes the netlist. A Virtuoso on another machine cannot write our file: it keeps what is asked
  // for until somebody has come for it (`wanted`), and gives its netlist in parts: { text, next:
  // where the next one begins, time: when the file was written }
  enter(bridge) {
    return this.call(bridge, bridge.far ? entryLine("", "") : entryLine(this.post, this.start));
  }
  async wanted(bridge) {
    const wish = await this.call(bridge, "CwbTake()");
    // (when it does not hear of this, it gives it once more)
    if (wish) this.call(bridge, `CwbTaken(${wish.count})`).catch(() => {});
    return wish;
  }
  part(bridge, file, from) {
    return this.to(bridge, `CwbPart(${quoted(file)} ${from} ${sizeFor(bridge)})`, 60, true);
  }
  // For somebody who has no bridge: to paste into the main window of Virtuoso
  line(from, parts, nets) {
    return `load(${quoted(this.file)}) ${entryLine(this.post, this.start)} ${jumpLine(from, parts, nets)}`;
  }
  // The entry and the button alone. This one can also stand in the file .cdsinit, which Virtuoso
  // runs when it starts: an error in it, as when this program is not there any more, would keep
  // Virtuoso from the rest of that file
  always() {
    return `when(isFile(${quoted(this.file)}) load(${quoted(this.file)}) ${entryLine(this.post, this.start)})`;
  }
}

module.exports = { Virtuoso, valueOf, written, errorIn };
