// The way to a schematic in Virtuoso, and back. The program virtuoso-bridge-lite runs in Virtuoso and takes a line of SKILL
// from a program of the same user. This file finds it by the files that it keeps, and speaks to it: nothing is started here,
// and no file is written. The functions that the line calls are in virtuoso.il: they open a schematic for reading, select in
// it and zoom to it. `enter` puts an entry into its menus and a button into its toolbar, for the way back. Three of them do more, and
// each of these is asked for by the user: `change` leaves a schematic changed and not saved, `keep` checks and saves it, `back` takes
// the change back.
const crypto = require("crypto");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");

// `kind`: "off" nobody is there, "elsewhere" it was on another machine the last time, "token" it does not know this user, "busy", "slow",
// "skill" an error in Virtuoso, "line"
class Fault extends Error {
  constructor(kind, text) { super(text); this.kind = kind; }
}

// ------------------------------------------------------------- one bridge: its protocol, version 1

const HERE = "127.0.0.1"; // (for a Virtuoso on another machine, the bridge keeps a tunnel that begins here)
class Bridge {
  constructor({ port, key, ...more }) { Object.assign(this, more, { port, sign: (...parts) => { const mac = crypto.createHmac("sha256", key); for (const part of parts) mac.update(`${Buffer.byteLength(part)}:`).update(part); return mac.digest("hex"); } }); }

  exchange(request, nonce, time) {
    return new Promise((done, fail) => {
      const parts = [], socket = net.connect({ host: HERE, port: this.port, allowHalfOpen: true }), stop = (kind, text) => { clearTimeout(timer); socket.destroy(); fail(new Fault(kind, text)); };
      const timer = setTimeout(() => stop("slow", "no answer"), time);
      socket.on("connect", () => socket.end(JSON.stringify(request)));
      socket.on("data", (part) => parts.push(part));
      socket.on("error", (e) => stop(e.code === "ECONNREFUSED" ? "off" : "line", e.message));
      socket.on("end", () => {
        const all = Buffer.concat(parts), mark = all.subarray(0, 1), body = all.subarray(65);
        if (!all.length) return stop("line", "it closed the line");
        if (all.toString("latin1", 1, 65) !== this.sign("vb1-response", nonce, mark, body)) return stop("token", all.toString("utf8", 1, 300));
        clearTimeout(timer);
        socket.destroy();
        done({ isRight: mark[0] === 2, text: body.toString("utf8") });
      });
    });
  }
  // Who is there, and what it does now. No SKILL runs for that, so it also answers while Virtuoso waits at a dialog
  async hello() {
    const nonce = crypto.randomBytes(16).toString("hex"), { isRight, text } = await this.exchange({ proto: 1, op: "hello", nonce, mac: this.sign("vb1-hello", "1", nonce) }, nonce, 1500);
    if (!isRight) throw new Fault("line", text);
    return (this.daemon = JSON.parse(text));
  }
  // The value of a line of SKILL. While Virtuoso works for another program, the bridge refuses the line: then it is sent again.
  // Once it is taken it is not: when that takes too long, it goes on in Virtuoso
  async run(skill, seconds) {
    const { instance_bound_requests: isBound, daemon_instance: daemon, lane } = this.daemon || (await this.hello()), end = Date.now() + seconds * 1000;
    const limit = lane ? seconds : 86400, timeout = limit.toFixed(6); // (version 1.0 interrupts Virtuoso at the end of its time, whatever runs there. So it gets a day)
    for (let pause = 100; ; pause = Math.min(pause * 2, 1000)) {
      const nonce = crypto.randomBytes(16).toString("hex"), own = isBound === 1 ? { op: "execute", daemon_instance: daemon, mac: this.sign("vb1-execute", "1", nonce, daemon, timeout, skill) } : { mac: this.sign("vb1-request", "1", nonce, timeout, skill) };
      const { isRight, text } = await this.exchange({ proto: 1, nonce, skill, timeout: limit, ...own }, nonce, seconds * 1000 + 2000);
      if (isRight) return valueOf(text);
      if (!/^BusyError: (IPC lane is busy|daemon connection limit)/.test(text) || Date.now() + pause > end) throw new Fault(/^BusyError/.test(text) ? "busy" : /^TimeoutError|did not answer within/.test(text) ? "slow" : "skill", text);
      await new Promise((done) => setTimeout(done, pause));
    }
  }
}

// ------------------------------------------------------------------------ all bridges of this user

const filesIn = (folder, like) => { try { return fs.readdirSync(folder).filter((name) => like.test(name)).map((name) => path.join(folder, name)); } catch (_) { return []; } };
const read = (file) => { try { return fs.readFileSync(file, "utf8"); } catch (_) { return ""; } };
const json = (file) => { try { return JSON.parse(read(file)) || {}; } catch (_) { return {}; } };
const RUN = /^[0-9a-f]{32}\.json$/; // (a file of one Virtuoso)
const userName = () => { try { return os.userInfo().username; } catch (_) { return process.env.USER || ""; } }; // (an account that the system does not find)

// [{ port, key, folder: where that Virtuoso was started, far: its machine, if a tunnel leads there, on: its machine, if none
// does }], by the files of the bridge, and with these `ports`
function known({ env = process.env, home = os.homedir(), user = userName(), ports = [] } = {}) {
  const own = path.join(home, ".virtuoso-bridge"), found = new Map(), name = (text) => text.replace(/[^\w.@-]/g, "_");
  const add = (state, key) => {
    if (!Number.isInteger(state.port) || !/^[0-9a-f]{64}$/i.test(key = String(key || "").trim())) return;
    found.set(state.port, { ...found.get(state.port), port: state.port, key: key.toLowerCase(), ...(state.work_dir && { folder: state.work_dir }), ...(state.mode === "remote" ? { far: state.daemon_host || state.remote_host } : { on: state.daemon_endpoint_hostname }) });
  };
  const keyHere = () => read(path.join(own, "bridge_token")), keyThere = ({ remote_user: who = "", daemon_host: host, remote_host: other }) => json(path.join(own, "remote_daemons", `${name(`${who}@${host || other}`).slice(0, 128)}.json`)).token;
  const states = env.VB_STATE_DIR || (env.VB_HOME ? path.join(env.VB_HOME, "state") : path.join(env.XDG_STATE_HOME || path.join(home, ".local/state"), "virtuoso_bridge"));
  for (const state of filesIn(states, /^state.*\.json$/).map(json)) add(state, state.mode === "remote" ? keyThere(state) : keyHere());
  // (with VB_AUTO_SESSIONS each Virtuoso of this machine has a file of its own)
  const scratch = `virtuoso_bridge_${user.replace(/[^\w.-]/g, "_").slice(0, 64)}`, runs = path.join(env.RB_SCRATCH_ROOT || env.VB_REMOTE_SCRATCH_ROOT || `/tmp/${scratch}`, "runs");
  for (const state of filesIn(runs, RUN).map(json)) add(state, keyHere());
  // (when the bridge is started from another computer over ssh, as most do, its state is there, and on this machine is only
  // what Virtuoso has loaded: .../a name for that computer/virtuoso_bridge/virtuoso_setup.il)
  for (const folder of filesIn(path.join(env.VB_REMOTE_SCRATCH_ROOT || "/tmp", scratch), /./).flatMap((one) => filesIn(one, /^virtuoso_bridge/))) {
    const [, port] = /^setShellEnvVar\("RB_PORT" "(\d+)"\)/m.exec(read(path.join(folder, "virtuoso_setup.il"))) || [], [, on] = /^host=(.+)$/m.exec(read(path.join(folder, "daemon_identity.txt"))) || [];
    if (port && !found.has(+port)) add({ port: +port, daemon_endpoint_hostname: on }, keyHere());
  }
  for (const port of ports) if (!found.has(port)) add({ port }, keyHere());
  return [...found.values()];
}
// The ports of the bridges among the processes of this user, wherever their files are: the command ends with address and port.
// Port 0 is one that the system has chosen: a file of that Virtuoso has it, in the folder beside that of the program
function running() {
  return filesIn("/proc", /^\d+$/).flatMap((folder) => {
    try {
      const words = fs.statSync(folder).uid === process.getuid() ? fs.readFileSync(path.join(folder, "cmdline"), "utf8").split("\0") : [], k = words.findIndex((word) => /ramic_bridge_daemon\w*\.py$/.test(word));
      return k < 1 ? [] : [words[k + 2], ...filesIn(path.join(words[k], "../../runs"), RUN).map((file) => json(file).port)].map(Number).filter((port) => port > 0);
    } catch (_) {
      return []; // (it has ended)
    }
  });
}
const nameOf = (machine) => machine.toLowerCase().split(".")[0];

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

// ------------------------------------------------------------------------------ Virtuoso

class Virtuoso {
  // `post`: the file into which it writes what the user wants to see here (post.js). `start`: a line for the shell with which it can
  // start this program, or "". `where`: as for `known`
  constructor(file, { post, start = "", ...where } = {}) {
    Object.assign(this, { file, post, start, where, last: undefined, ports: [], searched: 0, homes: new Map() }); // `last`: the port of the one that was used last; `homes`: of the one in which a schematic was read
    this.functions = fs.readFileSync(file, "utf8");
    this.version = /^CwbVersion = (\d+)$/m.exec(this.functions)[1];
  }
  // All that answer, first the one that was used last. When none does: `fault`. `isWanted`: the user waits for one
  async all(isWanted) {
    const faults = [], ask = async () => (await Promise.all(known({ ...this.where, ports: this.ports }).map((one) => { const bridge = new Bridge(one); return bridge.hello().then(() => bridge, ({ kind }) => void faults.push({ kind, on: one.on })); }))).filter(Boolean);
    let all = await ask();
    if (!all.length && (isWanted || Date.now() > this.searched + 60000)) { // (this takes longer, so it is not done each time)
      this.searched = Date.now();
      this.ports = running();
      if (this.ports.length) all = await ask();
    }
    const other = faults.find(({ kind, on }) => kind === "off" && on && nameOf(on) !== nameOf(os.hostname()));
    return Object.assign(all.sort((a, b) => (b.port === this.last) - (a.port === this.last)), { fault: faults.some(({ kind }) => kind === "token") ? new Fault("token", "") : other ? new Fault("elsewhere", other.on) : new Fault("off", "") });
  }
  async some() {
    const all = await this.all(true);
    if (!all.length) throw all.fault;
    return all;
  }
  // The functions go to it once, and after that a jump is one line
  async call(bridge, line, seconds = 20) {
    const answer = await bridge.run(`if(boundp('CwbVersion) && CwbVersion == ${this.version} ${line} 'define)`, seconds);
    const value = answer && answer.word === "define" ? await bridge.run(`${this.functions}\n${line}`, seconds) : answer;
    return value && Object.fromEntries(value);
  }
  // With several of them open, it is the Virtuoso that has the library
  async first(from, line, seconds) {
    let answer;
    for (const bridge of await this.some()) {
      const one = await this.call(bridge, line, seconds);
      if (one.state !== "absent") {
        this.homes.set(nameIn({ view: "schematic", ...from }), (this.last = bridge.port));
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
  async there(from, line, seconds) {
    const port = this.homes.get(nameIn(from)), bridge = (await this.some()).find((one) => one.port === port);
    if (!bridge) throw new Fault("off", "");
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
  // machine cannot write our file: it keeps what is asked for until somebody comes for it (`wanted`), and gives its netlist in parts:
  // { text, next: where the next one begins, time: when the file was written }
  enter(bridge) { return this.call(bridge, bridge.far ? entryLine("", "") : entryLine(this.post, this.start)); }
  wanted(bridge) { return this.call(bridge, "CwbTake()"); }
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

module.exports = { Virtuoso, Bridge, Fault, known, running, valueOf, quoted, written, jumpLine, namesIn, errorIn };
