// The bridge on another machine, at the address that the user has given: `ws7:65432`, or `me@ws7:65432`. Two ways lead to it.
//
// The bridge listens on its own machine alone, unless the user lets it take connections from others as well. If it does, we go there
// directly. If not, `ssh` brings us: it has to work without a question, as for the bridge itself. It runs as long as this address is used.
//
// Either way the bridge takes only somebody who has its key. That is a file in the home of the user: it is here, when both machines have
// the same home; or ssh reads it there; or the user has given it to us.
const { spawn } = require("child_process");
const crypto = require("crypto");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Bridge, Fault, HERE, isHere, keyIn, keysFor } = require("./bridge");

const ANSWER = 4000, LOGIN = 25000, REST = 60000; // milliseconds: for an answer, for ssh, and until a machine that was not there is asked again

// `{ user, host, port }`, or why it is no address: { wrong }
function addressIn(text) {
  const [, user, host, port] = /^(?:([\w.][\w.-]*)@)?(\w[\w.-]*):(\d+)$/.exec(text.trim()) || [];
  if (!host) return { wrong: "It is the name or the IP address of a machine, a colon, and the port, as in 10.1.2.3:65432" };
  return +port > 0 && +port < 65536 ? { user, host, port: +port } : { wrong: "A port is a number from 1 to 65535" };
}

// ------------------------------------------------------------------------------ ssh

// The other end of a tunnel is a socket in a folder of ours alone. (Its name can have 107 bytes)
function newFolder() {
  const isGood = (folder) => { try { return folder.length < 80 && !fs.accessSync(folder, fs.constants.W_OK); } catch (_) { return false; } };
  return fs.mkdtempSync(path.join([process.env.XDG_RUNTIME_DIR || "", os.tmpdir()].find(isGood) || "/tmp", "cwb-"));
}

// To a port that is open on the other machine alone. It also brings the key that is there
class Tunnel {
  constructor({ user, host, port }) {
    const { LD_LIBRARY_PATH: _, LD_PRELOAD: __, ...env } = process.env; // (with the libraries of Cadence, ssh does not start)
    this.folder = newFolder();
    this.at = { path: path.join(this.folder, "bridge") };
    // (with `ControlPath` in the settings of the user it goes over a line to that machine that is open already. Where a login needs a
    // password, one login is enough then)
    const options = ["BatchMode=yes", "ConnectTimeout=10", "ServerAliveInterval=15", "ControlMaster=no", "LogLevel=INFO"].flatMap((one) => ["-o", one]);
    // (each kind of shell understands this line. When we end, `cat` has nothing to read any more, and so ssh ends as well)
    const mark = crypto.randomBytes(8).toString("hex"), there = `exec /bin/sh -c 'echo ${mark}; cat ~/.virtuoso-bridge/bridge_token; echo ${mark}; exec cat >/dev/null'`;
    this.child = spawn("ssh", ["-T", "-x", "-a", ...options, "-L", `${this.at.path}:${HERE}:${port}`, ...(user ? ["-l", user] : []), host, there], { env });
    Object.assign(this, { is: "coming", key: "", said: "" }); // `is`: "coming", "there" or "over"; `said`: what ssh says of errors
    let out = "";
    // Until it is there. Or why it is not, and `isUnreached`: ssh has not even come to that machine
    this.ready = new Promise((done, fail) => {
      const end = (why, isUnreached) => { clearTimeout(timer); this.close(); fail(Object.assign(new Error(why), { isUnreached })); }, timer = setTimeout(() => end("no answer", true), LOGIN);
      this.child.stdout.on("data", (part) => {
        const [, key, isAll] = (out += part).split(mark);
        if (isAll === undefined || this.is !== "coming") return;
        clearTimeout(timer);
        Object.assign(this, { is: "there", key: keyIn(key) });
        done();
      });
      this.child.stderr.on("data", (part) => { this.said = (this.said + part).slice(-4000); });
      this.child.stdin.on("error", () => {}); // (it has ended)
      this.child.on("error", (e) => end(e.code === "ENOENT" ? "there is no ssh on this machine" : e.message));
      this.child.on("close", () => {
        const last = this.said.split("\n").map((line) => line.trim()).filter(Boolean).pop() || "it has ended";
        end(last, /could not resolve|timed out|no route|unreachable|port \d+: connection refused/i.test(last));
      });
    });
    this.ready.catch(() => {}); // (that is for those who wait for it)
  }
  close() {
    this.is = "over";
    this.child.stdin.end();
    this.child.kill();
    fs.rmSync(this.folder, { recursive: true, force: true });
  }
}

// ------------------------------------------------------------------------------ the bridge

// What came of asking somebody: no connection ("closed"), no answer ("silent"), no machine of this name ("name"), it does not know our key
// ("key"), it is no bridge ("other"), or it hangs up without a word ("mute"), as ssh does when nobody is at the other end
function whyOf({ kind, code = "", message }) {
  if (kind === "token") return message.startsWith("AuthError") ? "key" : "other";
  if (kind === "slow" || /UNREACH|TIMEDOUT/.test(code)) return "silent";
  return { off: "closed", busy: "busy" }[kind] || (/^(ENOTFOUND|EAI_)/.test(code) ? "name" : "mute");
}

class Far {
  // `keyOf`: asks for the key that the user has given for a machine. `where`: as for `keysFor`
  constructor(text, { keyOf = async () => "", ...where } = {}) {
    Object.assign(this, { text, keyOf, where, key: undefined, tunnel: undefined, patience: ANSWER, isClosed: false, ...addressIn(text) });
    // `trouble`: why ssh did not get there. `rest`: until then it is left alone, and `last` is the answer. `wasOpen`: it was reached directly
    Object.assign(this, { trouble: undefined, rest: 0, last: undefined, wasOpen: false });
    this.isHere = !this.wrong && isHere(this.host); // (perhaps the user has a tunnel of their own)
    this.direct = { host: this.isHere ? HERE : this.host, port: this.port, family: 4 }; // (the bridge knows no other addresses)
  }

  get place() { return `${this.host}:${this.port}`; }
  // The bridge, which has answered; or a Fault, with `why` it is not reached. `isWanted`: the user waits for it
  async find(isWanted) {
    const { bridge, why, said = "" } = await this.look(isWanted);
    if (bridge) return bridge;
    throw why === "busy" ? new Fault("busy", "") : new Fault("far", said, { why: { mute: "none", ...(this.isHere && { closed: "none" }) }[why] || why, on: this.host || this.text, port: this.port, user: this.user });
  }
  async look(isWanted) {
    if (this.wrong) return { why: "address", said: this.wrong };
    if (this.tunnel && this.tunnel.is === "there") {
      const answer = await this.askThrough(this.tunnel);
      if (answer.bridge || !isWanted || !/^(silent|key)$/.test(answer.why)) return answer;
      this.leave(); // (the line can be dead, and the key a new one)
    }
    if (!isWanted && Date.now() < this.rest) return this.last;
    this.rest = 0;
    const direct = await this.ask(this.direct);
    if (direct.bridge || this.isHere || /^(busy|other)$/.test(direct.why)) return direct;
    const answer = await this.overSsh(direct, isWanted);
    // (only the bridge opens that port to others: so it is not there any more)
    return (this.last = answer.why === "closed" && direct.why === "closed" && this.wasOpen ? { why: "none" } : answer);
  }
  async overSsh(direct, isWanted) {
    const { tunnel, said, isUnreached } = await this.open(isWanted);
    if (!tunnel) {
      if (isUnreached || direct.why === "silent") this.rest = Date.now() + REST; // (it takes long to hear nothing)
      return direct.why === "key" || (isUnreached && direct.why !== "closed") ? direct : { why: "closed", said };
    }
    if (direct.why !== "key") return this.askThrough(tunnel);
    const again = await this.ask(this.direct); // (now with the key that is there: perhaps no more was missing)
    if (!again.bridge) return this.askThrough(tunnel);
    this.leave();
    return again;
  }

  // Asks who is there: { bridge }, or { why } it is not
  async ask(at) {
    const given = await this.keyOf(this.host).catch(() => ""), keys = new Set([this.key, this.tunnel && this.tunnel.key, given, ...keysFor(this.host, this.where)].filter(Boolean));
    let why;
    for (const key of keys.size ? keys : [crypto.randomBytes(32).toString("hex")]) { // (without a key we still learn whether it is a bridge)
      const bridge = new Bridge({ at, key, place: this.place, port: this.port, far: this.host }), fault = await bridge.hello(this.patience).then(() => undefined, (e) => e);
      why = fault && whyOf(fault);
      if (!why) Object.assign(this, { key, wasOpen: this.wasOpen || at === this.direct });
      if (why !== "key") return why ? { why } : { bridge };
    }
    return { why };
  }
  async askThrough(tunnel) {
    const answer = await this.ask(tunnel.at);
    if (answer.why !== "mute") return answer;
    await new Promise((done) => setTimeout(done, 100)); // (ssh says a moment later what was wrong)
    const [said] = /^.*(prohibited|local forwarding).*$/m.exec(tunnel.said) || [];
    if (!said) return answer;
    if (this.tunnel === tunnel) this.leave(); // (that machine takes none: only the direct way is left)
    this.trouble = { said };
    return { why: "closed", said };
  }

  // The tunnel: { tunnel }, or what ssh `said`. It stays as long as this address is used, also while there is no bridge: so one login is
  // enough. When ssh was turned away it needs the user, and nobody tries it again unasked
  async open(isWanted) {
    if (!this.tunnel || this.tunnel.is === "over") {
      if (this.isClosed || (!isWanted && this.trouble && !this.trouble.isUnreached)) return this.trouble || {};
      this.tunnel = new Tunnel(this);
    }
    const { tunnel } = this;
    this.trouble = await tunnel.ready.then(() => undefined, ({ message: said, isUnreached }) => ({ said, isUnreached }));
    return this.trouble || { tunnel };
  }
  leave() {
    if (this.tunnel) this.tunnel.close();
    this.tunnel = undefined;
  }
  // The address is not used any more
  close() {
    this.isClosed = true;
    this.leave();
  }
}

module.exports = { Far, addressIn };
