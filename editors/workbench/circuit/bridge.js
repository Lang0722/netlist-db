// The program virtuoso-bridge-lite. It runs in Virtuoso, and takes a line of SKILL from a program
// of the same user. Here is its protocol, and how those on this machine are found: by the files
// that they keep. Nothing is started here, and no file is written. One that listens on another
// machine is found by its address: far.js.
const crypto = require("crypto");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");

// `kind`: "off" nobody is there, "far" the one on another machine is not reached (far.js), "token"
// it does not know this user, "busy", "slow", "skill" an error in Virtuoso, "line" the way there
// broke, "words" what cannot be said to it, or what it says is not understood. `isLost`: the
// question was sent, and nobody knows what has become of it
class Fault extends Error {
  constructor(kind, text, more) {
    super(text);
    Object.assign(this, more, { kind });
  }
  get isNobody() {
    return /^(off|token|far)$/.test(this.kind);
  }
  // For what is caught: all else is a fault of this program, which nobody may take for one of the
  // connection
  static of(e) {
    if (!(e instanceof Fault)) throw e;
    return e;
  }
}

// ------------------------------------------------------------- one bridge: its protocol, version 1

class Bridge {
  // `at`: where it listens, as net.connect takes it. `place`: the name of that, `ws7:65432`, which
  // stays the same when the way to it is another one. `key`: the secret that it shares with the
  // programs of its user. `port`; `folder`: where its Virtuoso was started; `far`: the machine of
  // that, if it is another one. `connect` gives a socket to it, if somebody has to know of each. In
  // milliseconds, `door`: so long it can take until that is open, and `patience`: until it answers
  // a greeting
  constructor({
    at,
    key,
    connect = () => net.connect({ ...at, allowHalfOpen: true }),
    patience = 1500,
    ...more
  }) {
    Object.assign(this, more, {
      at,
      connect,
      patience,
      heard: 0,
      sign: (...parts) => {
        const mac = crypto.createHmac("sha256", key);
        for (const part of parts) mac.update(`${Buffer.byteLength(part)}:`).update(part);
        return mac.digest("hex");
      },
    });
  }

  // `time`: for so many milliseconds it can be silent. A large answer on a slow line takes longer:
  // as long as it comes, it is waited for
  exchange(request, nonce, time) {
    return new Promise((done, fail) => {
      let isLost = false;
      const parts = [];
      const socket = this.connect();
      const end = () => {
        clearTimeout(timer);
        clearTimeout(door);
        socket.destroy();
      };
      const stop = (kind, text, more) => {
        end();
        fail(new Fault(kind, text, { isLost, ...more }));
      };
      const timer = setTimeout(
        () => stop("slow", "no answer", { seconds: Math.round(time / 1000) }),
        time,
      );
      const door = setTimeout(
        () => stop("line", "no connection", { code: "ETIMEDOUT" }),
        this.door || time,
      ); // (the system itself would wait for minutes)
      socket.on("connect", () => {
        clearTimeout(door);
        isLost = true;
        socket.end(JSON.stringify(request));
      });
      socket.on("data", (part) => {
        parts.push(part);
        timer.refresh();
      });
      socket.on("error", (e) =>
        stop(e.code === "ECONNREFUSED" ? "off" : "line", e.message, { code: e.code }),
      );
      socket.on("end", () => {
        const all = Buffer.concat(parts);
        const mark = all.subarray(0, 1);
        const body = all.subarray(65);
        const said = all.toString("utf8", 1, 300);
        if (!all.length) return stop("line", "it closed the line");
        const isSigned =
          all.toString("latin1", 1, 65) === this.sign("vb1-response", nonce, mark, body);
        if (
          !isSigned &&
          this.daemon &&
          /^[\x02\x15][0-9a-f]*$/.test(all.toString("latin1", 0, 65))
        ) {
          return stop("line", "half an answer");
        } // (it knew our key a moment ago)
        // (with too many at its door it says so before it looks at the key)
        if (!isSigned && !/^BusyError/.test(said)) return stop("token", said, { isLost: false });
        end();
        this.heard = Date.now();
        done({ isRight: isSigned && mark[0] === 2, text: isSigned ? body.toString("utf8") : said });
      });
    });
  }
  // Who is there, and what it does now. No SKILL runs for that, so it also answers while Virtuoso
  // waits at a dialog
  async hello() {
    const nonce = crypto.randomBytes(16).toString("hex");
    const { isRight, text } = await this.exchange(
      { proto: 1, op: "hello", nonce, mac: this.sign("vb1-hello", "1", nonce) },
      nonce,
      this.patience,
    );
    if (!isRight) throw new Fault(/^BusyError/.test(text) ? "busy" : "line", text);
    return (this.daemon = JSON.parse(text));
  }
  // The name of this Virtuoso, whatever the way to it; and the name of that way
  get own() {
    return this.daemon.daemon_instance || this.place;
  }
  get way() {
    return this.at.path || this.place;
  }
  // Does that way end on this machine? If its Virtuoso is on another one, a line of ssh leads
  // there: ours, one of the bridge or of the user
  get isNear() {
    return Boolean(this.at.path) || this.at.host === HERE;
  }
  // Another way leads to it now, that of `other`
  turnTo(other) {
    Object.assign(this, { folder: undefined, far: undefined, door: undefined }, other);
  }
  // While it waits at a dialog, or works for long, it takes nothing
  get isStuck() {
    const { lane, server_time_ms: time } = this.daemon;
    return (
      Boolean(lane) &&
      (!/^(idle|busy)$/.test(lane.state) || (lane.state === "busy" && time - lane.since_ms > 2500))
    );
  }
  // The value of a line of SKILL, as Virtuoso prints it. While it works for another program, the
  // bridge refuses the line: then it is sent again. Once it is taken it is not: when that takes too
  // long, it goes on in Virtuoso. `isAgain`: the bridge was started anew a moment ago
  async run(skill, seconds, isAgain) {
    const {
      instance_bound_requests: isBound,
      daemon_instance: daemon,
      lane,
    } = this.daemon || (await this.hello());
    const end = Date.now() + seconds * 1000;
    const limit = lane ? seconds : 86400;
    // (version 1.0 interrupts Virtuoso at the end of its time, whatever runs there. So it gets a
    // day)
    const timeout = limit.toFixed(6);
    for (let pause = 100; ; pause = Math.min(pause * 2, 1000)) {
      const nonce = crypto.randomBytes(16).toString("hex");
      const own =
        isBound === 1
          ? {
              op: "execute",
              daemon_instance: daemon,
              mac: this.sign("vb1-execute", "1", nonce, daemon, timeout, skill),
            }
          : { mac: this.sign("vb1-request", "1", nonce, timeout, skill) };
      const { isRight, text } = await this.exchange(
        { proto: 1, nonce, skill, timeout: limit, ...own },
        nonce,
        seconds * 1000 + 2000,
      ).catch((e) => {
        if (isAgain || !/^AuthError: daemon_instance mismatch/.test(e.message)) {
          throw e.kind === "slow" ? Object.assign(e, { seconds }) : e;
        }
        return {};
      });
      if (isRight) return text;
      if (text === undefined) {
        // (it has not run the line: that was for the one before it)
        await this.hello();
        return this.run(skill, seconds, true);
      }
      // (nothing was sent then. It can go on with why the line before this one has no answer yet)
      const isRefused = /^BusyError/.test(text);
      if (!isRefused && /^TimeoutError|did not answer within/.test(text)) {
        throw new Fault("slow", text, { seconds, isLost: true });
      }
      if (
        !/^BusyError: (IPC lane is busy|daemon connection limit)/.test(text) ||
        Date.now() + pause > end
      ) {
        throw new Fault(isRefused ? "busy" : "skill", text);
      }
      await new Promise((done) => setTimeout(done, pause));
    }
  }
}

// ------------------------------------------------------------------------ those of this user on
// this machine

// (a bridge that keeps a tunnel to a Virtuoso on another machine has its end here, too)
const HERE = "127.0.0.1";
const OWN = ".virtuoso-bridge"; // the folder in the home of the user where it has its keys
const RUN = /^[0-9a-f]{32}\.json$/; // (a file of one Virtuoso)

const filesIn = (folder, like) => {
  try {
    return fs
      .readdirSync(folder)
      .filter((name) => like.test(name))
      .map((name) => path.join(folder, name));
  } catch {
    return [];
  }
};
const read = (file) => {
  try {
    return fs.readFileSync(file, "utf8");
  } catch {
    return "";
  }
};
const json = (file) => {
  try {
    return JSON.parse(read(file)) || {};
  } catch {
    return {};
  }
};
// the key in a text that is nothing else, or ""
const keyIn = (text) => ((/^\s*([0-9a-f]{32,})\s*$/i.exec(text) || [])[1] || "").toLowerCase();
const userName = () => {
  try {
    return os.userInfo().username;
  } catch {
    return process.env.USER || "";
  }
}; // (an account that the system does not find)
const isWithin = (one, other) => `${one}.`.toLowerCase().startsWith(`${other}.`.toLowerCase());
// (the same machine can be ws7 and ws7.lab)
const isSame = (one, other) => isWithin(one, other) || isWithin(other, one);
// Is this the name or the address of this machine?
const isHere = (machine) =>
  isSame(machine, "localhost") ||
  isSame(machine, os.hostname()) ||
  Object.values(os.networkInterfaces())
    .flat()
    .some(({ address }) => address === machine);

// What a Bridge takes, for each one that the files of the bridge tell of, and for those with these
// `ports`. `on`: the machine where it was started the last time, if no tunnel leads to it, and
// `began`: when that was
function known({ env = process.env, home = os.homedir(), user = userName(), ports = [] } = {}) {
  const found = new Map();
  const name = (text) => text.replace(/[^\w.@-]/g, "_");
  const add = (
    {
      port,
      mode,
      work_dir: folder,
      daemon_host: host,
      remote_host: other,
      daemon_endpoint_hostname: on,
      started_at: began = 0,
    },
    text,
  ) => {
    const key = keyIn(text);
    if (Number.isInteger(port) && key) {
      found.set(port, {
        ...found.get(port),
        at: { host: HERE, port },
        place: `${HERE}:${port}`,
        port,
        key,
        ...(folder && { folder }),
        ...(mode === "remote" ? { far: host || other } : { on, began }),
      });
    }
  };
  const keyHere = () => read(path.join(home, OWN, "bridge_token"));
  const keyThere = ({ remote_user: who = "", daemon_host: host, remote_host: other }) =>
    json(
      path.join(
        home,
        OWN,
        "remote_daemons",
        `${name(`${who}@${host || other}`).slice(0, 128)}.json`,
      ),
    ).token;
  const states =
    env.VB_STATE_DIR ||
    (env.VB_HOME
      ? path.join(env.VB_HOME, "state")
      : path.join(env.XDG_STATE_HOME || path.join(home, ".local/state"), "virtuoso_bridge"));
  for (const state of filesIn(states, /^state.*\.json$/).map(json)) {
    add(state, state.mode === "remote" ? keyThere(state) : keyHere());
  }
  // (with VB_AUTO_SESSIONS each Virtuoso of this machine has a file of its own)
  const scratch = `virtuoso_bridge_${user.replace(/[^\w.-]/g, "_").slice(0, 64)}`;
  const runs = path.join(
    env.RB_SCRATCH_ROOT || env.VB_REMOTE_SCRATCH_ROOT || `/tmp/${scratch}`,
    "runs",
  );
  for (const state of filesIn(runs, RUN).map(json)) add(state, keyHere());
  // (when the bridge is started from another computer over ssh, as most do, its state is there, and
  // on this machine is only what Virtuoso has loaded: .../a name for that
  // computer/virtuoso_bridge/virtuoso_setup.il)
  for (const folder of filesIn(
    path.join(env.VB_REMOTE_SCRATCH_ROOT || "/tmp", scratch),
    /./,
  ).flatMap((one) => filesIn(one, /^virtuoso_bridge/))) {
    const [, port] =
      /^setShellEnvVar\("RB_PORT" "(\d+)"\)/m.exec(read(path.join(folder, "virtuoso_setup.il"))) ||
      [];
    const [, on] = /^host=(.+)$/m.exec(read(path.join(folder, "daemon_identity.txt"))) || [];
    if (port && !found.has(+port)) add({ port: +port, daemon_endpoint_hostname: on }, keyHere());
  }
  for (const port of ports) if (!found.has(port)) add({ port }, keyHere());
  return [...found.values()];
}
// Where the bridge was started the last time, as its files say, if that is another machine: { on,
// port }
const lastPlace = (where) =>
  known(where)
    .filter(({ on }) => on && !isHere(on))
    .sort((a, b) => b.began - a.began)[0];
// The ports of the bridges among the processes of this user, wherever their files are: the command
// ends with address and port. Port 0 is one that the system has chosen: a file of that Virtuoso has
// it, in the folder beside that of the program
function running() {
  return filesIn("/proc", /^\d+$/).flatMap((folder) => {
    try {
      const words =
        fs.statSync(folder).uid === process.getuid()
          ? fs.readFileSync(path.join(folder, "cmdline"), "utf8").split("\0")
          : [];
      const k = words.findIndex((word) => /ramic_bridge_daemon\w*\.py$/.test(word));
      return k < 1
        ? []
        : [
            words[k + 2],
            ...filesIn(path.join(words[k], "../../runs"), RUN).map((file) => json(file).port),
          ]
            .map(Number)
            .filter((port) => port > 0);
    } catch {
      return []; // (it has ended)
    }
  });
}
// The keys that lie here for a bridge on another machine: that of the user, if both machines have
// the same home, and those that the bridge has brought from there
function keysFor(machine, { home = os.homedir() } = {}) {
  const brought = filesIn(path.join(home, OWN, "remote_daemons"), /@[^@]+\.json$/).filter((file) =>
    path.basename(file, ".json").toLowerCase().endsWith(`@${machine.toLowerCase()}`),
  );
  return [
    ...new Set(
      [read(path.join(home, OWN, "bridge_token")), ...brought.map((file) => json(file).token)]
        .map(keyIn)
        .filter(Boolean),
    ),
  ];
}

module.exports = { Bridge, Fault, HERE, keyIn, isSame, isHere, known, lastPlace, running, keysFor };
