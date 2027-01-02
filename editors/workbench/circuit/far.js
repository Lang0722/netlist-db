// The bridge on another machine, at the address that the user has given: `ws7:65432`, or
// `me@ws7:65432`. Two ways lead to it.
//
// The bridge listens on its own machine alone, unless the user lets it take connections from others
// as well. If it does, we go there directly. If not, `ssh` brings us: it has to work without a
// question, as for the bridge itself. It runs as long as this address is used.
//
// Either way the bridge takes only somebody who has its key. That is a file in the home of the
// user: it is here, when both machines have the same home; or ssh reads it there; or the user has
// given it to us.
const { spawn } = require("child_process");
const crypto = require("crypto");
const dns = require("dns");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");
const { Bridge, Fault, HERE, isHere, keyIn, keysFor } = require("./bridge");

const ANSWER = 4000;
// milliseconds: for an answer, and until a connection is open (a firewall says nothing)
const DOOR = 1500;
const LOGIN = 25000; // for ssh to get there
const REST = 60000;
const QUIET = 30000;
// until somebody asks again unasked: a machine that was not there, and one without a bridge; so
// many logins in the time of the first
const LOGINS = 3;

// `{ user, host, port }`, or why it is no address: { wrong }
function addressIn(text) {
  const [, user, host, port] = /^(?:([\w.][\w.-]*)@)?(\w[\w.-]*):(\d+)$/.exec(text.trim()) || [];
  if (!host) {
    return {
      wrong:
        "It is the name or the IP address of a machine, a colon, and the port, as in 10.1.2.3:65432",
    };
  }
  return +port > 0 && +port < 65536
    ? { user, host, port: +port }
    : { wrong: "A port is a number from 1 to 65535" };
}
// Is it this machine? By its name; and by its address, since `ws7.fab` is another one when we are
// `ws7`
async function isOurs(host) {
  if (!isHere(host)) return false;
  const all = await dns.promises.lookup(host, { all: true }).catch(() => []);
  return !all.length || all.some(({ address }) => isHere(address) || /^127\.|^::1$/.test(address));
}

// ------------------------------------------------------------------------------ ssh

// what it says when the network is not there
const AWAY = /could not resolve|timed out|no route|unreachable/i;

// The other end of a tunnel is a socket in a folder of ours alone. (Its name can have 107 bytes)
function newFolder() {
  const isGood = (folder) => {
    try {
      return folder.length < 80 && !fs.accessSync(folder, fs.constants.W_OK);
    } catch {
      return false;
    }
  };
  return fs.mkdtempSync(
    path.join([process.env.XDG_RUNTIME_DIR || "", os.tmpdir()].find(isGood) || "/tmp", "cwb-"),
  );
}

// The agent for ssh that asks nobody. That of GNOME, `.../keyring/ssh`, asks in a window of its own
// for the password of a key that is locked, whatever ssh is told. Behind it is one that has only
// the keys that are open already. (It is not there before the first of them, and not at all before
// GNOME 3.28: then ssh goes without an agent. A key without a password needs none)
const openKeys = (agent) => agent.replace(/(\/(?:keyring|gcr)[^/]*\/)ssh$/, "$1.ssh");

// How our ssh ends. A shell sees to it, as this program can be gone before that. ssh ends by itself
// when it has nothing to read any more. It is ended only when it hangs for five seconds: an old
// one, as that of CentOS 7, goes over a line of the user and can take that line with it when it is
// ended from outside.
//
// That line keeps our end for as long as it is open, unless it is told to give it up: when our ssh
// has ended, which can still ask for it until then. Of the settings of the user this needs the
// place of the line. With all of them, the tunnels that they name would end as well
const FINISH = `ours=$1; shift; n=0
while [ $n -lt 50 ] && kill -0 $ours 2>/dev/null; do sleep 0.1; n=$((n + 1)); done
[ $n -lt 50 ] || case $(ps -ww -o args= -p $ours) in *"$2"*) kill $ours; sleep 0.1;; esac
line=$(ssh -G "$@" | sed -n "s/^controlpath //p"); [ -z "$line" ] || exec ssh -F /dev/null -S "$line" -O cancel "$@"`;

// To a port that is open on the other machine alone. It also brings the key that is there
class Tunnel {
  // `isWanted`: the user waits for it. Unasked, nothing may ask for a password: the program looks
  // for the bridge at each start
  constructor({ user, host, port }, isWanted) {
    const { LD_LIBRARY_PATH: _, LD_PRELOAD: __, SSH_AUTH_SOCK: agent = "", ...rest } = process.env;
    // (with the libraries of Cadence, ssh does not start)
    const keys = isWanted ? agent : openKeys(agent);
    // (`BatchMode` is for our ssh alone. The one that it starts for a machine on the way would ask
    // in a window)
    const env = { ...rest, ...(keys && { SSH_AUTH_SOCK: keys }), SSH_ASKPASS: "/bin/false" };
    this.folder = newFolder();
    this.at = { path: path.join(this.folder, "bridge") };
    // (with `ControlPath` in the settings of the user it goes over a line to that machine that is
    // open already. Where a login needs a password, one login is enough then. The last two: those
    // settings can be against tunnels, or have some that are taken by a line of the user)
    const options = [
      "BatchMode=yes",
      "ConnectTimeout=10",
      "ServerAliveInterval=15",
      "ControlMaster=no",
      "LogLevel=INFO",
      "ClearAllForwardings=no",
      "ExitOnForwardFailure=no",
    ].flatMap((one) => ["-o", one]);
    // (each kind of shell understands this line. When we end, `cat` has nothing to read any more,
    // and so ssh ends as well)
    const mark = crypto.randomBytes(8).toString("hex");
    const there = `exec /bin/sh -c 'echo ${mark}; cat ~/.virtuoso-bridge/bridge_token; echo ${mark}; exec cat >/dev/null'`;
    const where = ["-L", `${this.at.path}:${HERE}:${port}`, ...(user ? ["-l", user] : []), host];
    this.child = spawn("ssh", ["-T", "-x", "-a", ...options, ...where, there], { env });
    this.finish = () =>
      spawn("/bin/sh", ["-c", FINISH, "sh", String(this.child.pid), ...where], {
        env,
        stdio: "ignore",
        detached: true,
      })
        .on("error", () => {})
        .unref();
    // `is`: "coming", "there" or "over"; `said`: what ssh says of errors, and `greeted`: until it
    // was there, with how that machine greets everybody; `open`: so many questions are on their
    // way; `isShort`: with all keys it can get further
    Object.assign(this, {
      is: "coming",
      key: "",
      said: "",
      greeted: "",
      open: 0,
      isLeft: false,
      isShort: keys !== agent,
    });
    let out = "";
    // Until it is there. Or why it is not, and `isUnreached`: ssh has not even come to that machine
    this.ready = new Promise((done, fail) => {
      const end = (why, isUnreached) => {
        clearTimeout(timer);
        fail(Object.assign(new Error(why), { isUnreached }));
        this.close();
      };
      const timer = setTimeout(() => end("no answer", true), LOGIN);
      this.giveUp = () => fail(new Error("it has ended"));
      this.child.stdout.on("data", (part) => {
        const [, key, isAll] = (out += part).split(mark);
        if (isAll === undefined || this.is !== "coming") return;
        clearTimeout(timer);
        Object.assign(this, { is: "there", key: keyIn(key), greeted: this.said, said: "" });
        done();
      });
      this.child.stderr.on("data", (part) => {
        this.said = (this.said + part).slice(-4000);
      });
      this.child.stdin.on("error", () => {}); // (it has ended)
      this.child.on("error", (e) =>
        end(e.code === "ENOENT" ? "there is no ssh on this machine" : e.message),
      );
      this.child.on("close", () => {
        const last =
          this.said
            .split("\n")
            .map((line) => line.trim())
            .filter(Boolean)
            .pop() || "it has ended";
        end(last, AWAY.test(last) || /port \d+: connection refused/i.test(last));
      });
    });
    this.ready.catch(() => {}); // (that is for those who wait for it)
    // For a Bridge: a socket to the other end
    this.connect = () => {
      this.open++;
      return net.connect({ ...this.at, allowHalfOpen: true }).on("close", () => {
        this.open--;
        if (this.isLeft && !this.open) this.close();
      });
    };
  }
  // Nobody needs it for something new. What is on its way there comes to its end: it can be a
  // change that Virtuoso makes just now
  leave() {
    this.isLeft = true;
    if (!this.open) this.close();
  }
  // (nobody waits until ssh has ended)
  close() {
    fs.rmSync(this.folder, { recursive: true, force: true });
    if (this.is === "over") return;
    this.is = "over";
    this.giveUp();
    this.child.stdin.end();
    if (this.child.pid) this.finish();
  }
}

// ------------------------------------------------------------------------------ the bridge

// What came of asking somebody: no connection ("closed"), no answer ("silent"), no machine of this
// name ("name"), it does not know our key ("key"), it is no bridge ("other"), our end of the tunnel
// is not there ("gone"), or it hangs up without a word ("mute"), as ssh does when nobody is at the
// other end
function whyOf({ kind, code = "", message }) {
  if (kind === "token") return message.startsWith("AuthError") ? "key" : "other";
  if (kind === "slow" || /UNREACH|TIMEDOUT/.test(code)) return "silent";
  return (
    { off: "closed", busy: "busy" }[kind] ||
    (/^(ENOTFOUND|EAI_)/.test(code) ? "name" : code === "ENOENT" ? "gone" : "mute")
  );
}

class Far {
  // `keysOf`: asks for the keys that the user has given for a machine and its port. `where`: as for
  // `keysFor`
  constructor(text, { keysOf = async () => [], ...where } = {}) {
    Object.assign(this, {
      text,
      keysOf,
      where,
      key: undefined,
      tunnel: undefined,
      patience: ANSWER,
      isClosed: false,
      ...addressIn(text),
    });
    // `looking`: the look that is under way. `rest`: until then nobody asks unasked, and `last` is
    // the answer. `trouble`: why ssh did not get there, and `until` when nobody tries it again
    // unasked; `logins`: when it was started. `wasOpen`: it was reached directly
    Object.assign(this, {
      looking: undefined,
      rest: 0,
      last: undefined,
      trouble: undefined,
      logins: [],
      wasOpen: false,
    });
  }

  get place() {
    return `${this.host}:${this.port}`;
  }
  // The bridge, which has answered; or a Fault, with `why` it is not reached. `isWanted`: the user
  // waits for it
  async find(isWanted) {
    const { bridge, why, said = "" } = await this.answer(isWanted);
    if (bridge) return bridge;
    throw why === "busy"
      ? new Fault("busy", "")
      : new Fault("far", said, {
          why: { mute: "none", ...(this.isHere && { closed: "none" }) }[why] || why,
          on: this.host || this.text,
          port: this.port,
          user: this.user,
        });
  }
  // One look at a time: who asks meanwhile gets the same answer. If nobody waits for that one, it
  // can leave something out (`isShort`): for somebody who does, there is another look then
  async answer(isWanted) {
    while (this.looking) {
      const { answer, isWanted: isAll } = this.looking;
      const is = await answer;
      if (is.bridge || isAll || !isWanted || !is.isShort) return is;
    }
    const looking = (this.looking = {
      since: Date.now(),
      isWanted,
      answer: this.look(isWanted).finally(() => {
        if (this.looking === looking) this.looking = undefined;
      }),
    });
    return looking.answer;
  }
  // So long somebody waits already for the look that is under way
  get waited() {
    return this.looking ? Date.now() - this.looking.since : 0;
  }
  // The user is back, and can have started the bridge meanwhile
  wake() {
    if (this.last && this.last.why === "mute") this.rest = 0;
  }

  async look(isWanted) {
    if (this.wrong) return { why: "address", said: this.wrong };
    if (!isWanted && Date.now() < this.rest) return { ...this.last, isShort: true };
    this.rest = 0;
    const { tunnel } = this;
    if (tunnel && tunnel.is === "there") {
      const answer = await this.askThrough(tunnel);
      if (answer.bridge) return answer;
      if (tunnel.is === "there") {
        if (!/^(silent|key)$/.test(answer.why)) return answer;
        if (!isWanted) return { ...answer, isShort: true };
        this.leave(); // (the line can be dead, and the key a new one)
      } else if (this.tunnel !== tunnel) return answer; // (that machine takes none)
    }
    // (perhaps the user has a tunnel of their own)
    if (this.isHere === undefined) this.isHere = await isOurs(this.host);
    this.direct = {
      at: { host: this.isHere ? HERE : this.host, port: this.port, family: 4 },
      door: DOOR,
    }; // (the bridge knows no other addresses)
    const direct = await this.ask(this.direct);
    if (direct.bridge || this.isHere || /^(busy|other)$/.test(direct.why)) return direct;
    const answer = await this.overSsh(direct, isWanted);
    // (only the bridge opens that port to others: so it is not there any more, unless the whole
    // network is away)
    return (this.last =
      this.wasOpen && direct.why === "closed" && answer.why === "closed" && !AWAY.test(answer.said)
        ? { why: "none", isShort: answer.isShort }
        : answer);
  }
  async overSsh(direct, isWanted) {
    const { tunnel, said, isUnreached, isShort } = await this.open(isWanted);
    if (!tunnel) {
      // (it takes long to hear nothing, and that no name server is there)
      if (/^(silent|name)$/.test(direct.why)) this.rest = Date.now() + REST;
      return direct.why === "key" || (isUnreached && direct.why !== "closed")
        ? { ...direct, isShort }
        : { why: "closed", said, isShort };
    }
    // (now with the key that is there: perhaps no more was missing)
    const again = direct.why === "key" && (await this.ask(this.direct));
    if (again && again.bridge) {
      this.leave();
      return again;
    }
    const answer = await this.askThrough(tunnel);
    return answer.why === "gone"
      ? this.turnedAway(
          (/^.*(unix_listener|could not request local forwarding).*$/im.exec(
            tunnel.greeted + tunnel.said,
          ) || ["it made no tunnel"])[0],
        )
      : answer; // (it is a new one)
  }
  // No tunnel can be had: only the direct way is left, until the user has changed something
  turnedAway(said) {
    this.trouble = { said, until: Infinity };
    return { why: "closed", said };
  }

  // Asks who is there: { bridge }, or { why } it is not. `way`: { at, connect, door }, as Bridge
  // takes them
  async ask(way) {
    const given = await this.keysOf(this).catch(() => []);
    const keys = new Set(
      [
        this.key,
        this.tunnel && this.tunnel.key,
        ...given,
        ...keysFor(this.host, this.where),
      ].filter(Boolean),
    );
    let why;
    for (const key of keys.size ? keys : [crypto.randomBytes(32).toString("hex")]) {
      // (without a key we still learn whether it is a bridge)
      const bridge = new Bridge({
        at: way.at,
        connect: way.connect,
        door: way.door,
        patience: this.patience,
        key,
        place: this.place,
        port: this.port,
        far: this.host,
      });
      const fault = await bridge.hello().then(() => undefined, Fault.of);
      why = fault && whyOf(fault);
      if (!why) Object.assign(this, { key, wasOpen: this.wasOpen || way === this.direct });
      if (why !== "key") return why ? { why } : { bridge };
    }
    return { why };
  }
  async askThrough(tunnel) {
    const answer = await this.ask(tunnel);
    // (somebody cleans up where its end is; or ssh has ended just now)
    if (/^(gone|closed)$/.test(answer.why)) tunnel.close();
    if (answer.why !== "mute") return answer;
    await new Promise((done) => setTimeout(done, 100)); // (ssh says a moment later what was wrong)
    if (tunnel.is === "over") return answer;
    const [said] = /^.*prohibited.*$/m.exec(tunnel.said) || [];
    if (!said) {
      this.rest = Date.now() + QUIET; // (over there each of these questions is an error in the log)
      return (this.last = answer);
    }
    if (this.tunnel === tunnel) this.leave(); // (that machine takes none)
    return this.turnedAway(said);
  }

  // The tunnel: { tunnel }, or what ssh `said`. It stays as long as this address is used, also
  // while there is no bridge: so one login is enough. When ssh was turned away it needs the user,
  // and nobody tries it again unasked. And nobody goes on unasked with a line that ends each time
  // as soon as it is there
  async open(isWanted) {
    if (!this.tunnel || this.tunnel.is === "over") {
      this.logins = this.logins.filter((at) => at > Date.now() - REST);
      if (this.isClosed || (!isWanted && this.trouble && Date.now() < this.trouble.until)) {
        return { ...this.trouble, isShort: true };
      }
      if (!isWanted && this.logins.length >= LOGINS) return { said: "it has ended", isShort: true };
      this.logins.push(Date.now());
      this.tunnel = new Tunnel(this, isWanted);
    }
    const { tunnel } = this;
    this.trouble = await tunnel.ready.then(
      () => undefined,
      ({ message: said, isUnreached }) => ({
        said,
        isUnreached,
        until: isUnreached ? Date.now() + REST : Infinity,
      }),
    );
    return this.trouble ? { ...this.trouble, isShort: tunnel.isShort } : { tunnel };
  }
  leave() {
    if (this.tunnel) this.tunnel.leave();
    this.tunnel = undefined;
  }
  // The address is not used any more
  close() {
    this.isClosed = true;
    if (this.tunnel) this.tunnel.close();
    this.tunnel = undefined;
  }
}

module.exports = { Far, addressIn };
