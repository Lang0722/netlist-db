// The program virtuoso-bridge-lite. It runs in Virtuoso, and takes a line of SKILL from a program of the same user. Here is its protocol,
// and how those on this machine are found: by the files that they keep. Nothing is started here, and no file is written. One that listens
// on another machine is found by its address: far.js.
const crypto = require("crypto");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");

// `kind`: "off" nobody is there, "far" the one at the address that the user has given is not reached (far.js), "token" it does not know this
// user, "busy", "slow", "skill" an error in Virtuoso, "line"
class Fault extends Error {
  constructor(kind, text, more) { super(text); Object.assign(this, more, { kind }); }
}

// ------------------------------------------------------------- one bridge: its protocol, version 1

class Bridge {
  // `at`: where it listens, as net.connect takes it. `place`: the name of that, `ws7:65432`, which stays the same when the way to it is another
  // one. `key`: the secret that it shares with the programs of its user. `port`; `folder`: where its Virtuoso was started; `far`: the machine
  // of that, if it is another one
  constructor({ at, key, ...more }) { Object.assign(this, more, { at, sign: (...parts) => { const mac = crypto.createHmac("sha256", key); for (const part of parts) mac.update(`${Buffer.byteLength(part)}:`).update(part); return mac.digest("hex"); } }); }

  exchange(request, nonce, time) {
    return new Promise((done, fail) => {
      const parts = [], socket = net.connect({ ...this.at, allowHalfOpen: true }), end = () => { clearTimeout(timer); socket.destroy(); }, stop = (kind, text, more) => { end(); fail(new Fault(kind, text, more)); };
      const timer = setTimeout(() => stop("slow", "no answer"), time);
      socket.on("connect", () => socket.end(JSON.stringify(request)));
      socket.on("data", (part) => parts.push(part));
      socket.on("error", (e) => stop(e.code === "ECONNREFUSED" ? "off" : "line", e.message, { code: e.code }));
      socket.on("end", () => {
        const all = Buffer.concat(parts), mark = all.subarray(0, 1), body = all.subarray(65), said = all.toString("utf8", 1, 300);
        if (!all.length) return stop("line", "it closed the line");
        const isSigned = all.toString("latin1", 1, 65) === this.sign("vb1-response", nonce, mark, body);
        if (!isSigned && !/^BusyError/.test(said)) return stop("token", said); // (with too many at its door it says so before it looks at the key)
        end();
        done({ isRight: isSigned && mark[0] === 2, text: isSigned ? body.toString("utf8") : said });
      });
    });
  }
  // Who is there, and what it does now. No SKILL runs for that, so it also answers while Virtuoso waits at a dialog
  async hello(time = 1500) {
    const nonce = crypto.randomBytes(16).toString("hex"), { isRight, text } = await this.exchange({ proto: 1, op: "hello", nonce, mac: this.sign("vb1-hello", "1", nonce) }, nonce, time);
    if (!isRight) throw new Fault(/^BusyError/.test(text) ? "busy" : "line", text);
    return (this.daemon = JSON.parse(text));
  }
  // The name of this Virtuoso, whatever the way to it; and the name of that way
  get own() { return this.daemon.daemon_instance || this.place; }
  get way() { return this.at.path || this.place; }
  // The value of a line of SKILL, as Virtuoso prints it. While it works for another program, the bridge refuses the line: then it is sent
  // again. Once it is taken it is not: when that takes too long, it goes on in Virtuoso
  async run(skill, seconds) {
    const { instance_bound_requests: isBound, daemon_instance: daemon, lane } = this.daemon || (await this.hello()), end = Date.now() + seconds * 1000;
    const limit = lane ? seconds : 86400, timeout = limit.toFixed(6); // (version 1.0 interrupts Virtuoso at the end of its time, whatever runs there. So it gets a day)
    for (let pause = 100; ; pause = Math.min(pause * 2, 1000)) {
      const nonce = crypto.randomBytes(16).toString("hex"), own = isBound === 1 ? { op: "execute", daemon_instance: daemon, mac: this.sign("vb1-execute", "1", nonce, daemon, timeout, skill) } : { mac: this.sign("vb1-request", "1", nonce, timeout, skill) };
      const { isRight, text } = await this.exchange({ proto: 1, nonce, skill, timeout: limit, ...own }, nonce, seconds * 1000 + 2000);
      if (isRight) return text;
      if (!/^BusyError: (IPC lane is busy|daemon connection limit)/.test(text) || Date.now() + pause > end) throw new Fault(/^BusyError/.test(text) ? "busy" : /^TimeoutError|did not answer within/.test(text) ? "slow" : "skill", text);
      await new Promise((done) => setTimeout(done, pause));
    }
  }
}

// ------------------------------------------------------------------------ those of this user on this machine

const HERE = "127.0.0.1"; // (a bridge that keeps a tunnel to a Virtuoso on another machine has its end here, too)
const OWN = ".virtuoso-bridge"; // the folder in the home of the user where it has its keys
const RUN = /^[0-9a-f]{32}\.json$/; // (a file of one Virtuoso)

const filesIn = (folder, like) => { try { return fs.readdirSync(folder).filter((name) => like.test(name)).map((name) => path.join(folder, name)); } catch (_) { return []; } };
const read = (file) => { try { return fs.readFileSync(file, "utf8"); } catch (_) { return ""; } };
const json = (file) => { try { return JSON.parse(read(file)) || {}; } catch (_) { return {}; } };
const keyIn = (text) => ((/^\s*([0-9a-f]{32,})\s*$/i.exec(text) || [])[1] || "").toLowerCase(); // the key in a text that is nothing else, or ""
const userName = () => { try { return os.userInfo().username; } catch (_) { return process.env.USER || ""; } }; // (an account that the system does not find)
const isWithin = (one, other) => `${one}.`.toLowerCase().startsWith(`${other}.`.toLowerCase());
const isSame = (one, other) => isWithin(one, other) || isWithin(other, one); // (the same machine can be ws7 and ws7.lab)
// Is this the name or the address of this machine?
const isHere = (machine) => isSame(machine, "localhost") || isSame(machine, os.hostname()) || Object.values(os.networkInterfaces()).flat().some(({ address }) => address === machine);

// What a Bridge takes, for each one that the files of the bridge tell of, and for those with these `ports`. `on`: the machine where it was
// started the last time, if no tunnel leads to it
function known({ env = process.env, home = os.homedir(), user = userName(), ports = [] } = {}) {
  const found = new Map(), name = (text) => text.replace(/[^\w.@-]/g, "_");
  const add = ({ port, mode, work_dir: folder, daemon_host: host, remote_host: other, daemon_endpoint_hostname: on }, text) => {
    const key = keyIn(text);
    if (Number.isInteger(port) && key) found.set(port, { ...found.get(port), at: { host: HERE, port }, place: `${HERE}:${port}`, port, key, ...(folder && { folder }), ...(mode === "remote" ? { far: host || other } : { on }) });
  };
  const keyHere = () => read(path.join(home, OWN, "bridge_token")), keyThere = ({ remote_user: who = "", daemon_host: host, remote_host: other }) => json(path.join(home, OWN, "remote_daemons", `${name(`${who}@${host || other}`).slice(0, 128)}.json`)).token;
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
// Where the bridge was started the last time, as its files say, if that is another machine: { on, port }
const lastPlace = (where) => known(where).find(({ on }) => on && !isHere(on));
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
// The keys that lie here for a bridge on another machine: that of the user, if both machines have the same home, and those that the bridge
// has brought from there
function keysFor(machine, { home = os.homedir() } = {}) {
  const brought = filesIn(path.join(home, OWN, "remote_daemons"), /@[^@]+\.json$/).filter((file) => path.basename(file, ".json").toLowerCase().endsWith(`@${machine.toLowerCase()}`));
  return [...new Set([read(path.join(home, OWN, "bridge_token")), ...brought.map((file) => json(file).token)].map(keyIn).filter(Boolean))];
}

module.exports = { Bridge, Fault, HERE, keyIn, isSame, isHere, known, lastPlace, running, keysFor };
