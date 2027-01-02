// Stand-ins for the tests of the way to Virtuoso: the program of virtuoso-bridge-lite, which speaks
// its protocol, version 1; and an ssh that leads to another machine. That one is THERE: the system
// takes this address for itself as well, and ../bridge.js for a stranger.
const crypto = require("crypto");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");

const HERE = "127.0.0.1";
const THERE = "127.0.0.2";
const newKey = () => crypto.randomBytes(32).toString("hex");
const signOf =
  (key) =>
  (...parts) => {
    const mac = crypto.createHmac("sha256", key);
    for (const part of parts) mac.update(`${Buffer.byteLength(part)}:`).update(part);
    return mac.digest("hex");
  };

// The home of a user, with the key of the bridge in it
function homeOf(t, key) {
  const home = fs.mkdtempSync(path.join(os.tmpdir(), "home-"));
  const write = (name, what) => {
    const file = path.join(home, name);
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, typeof what === "string" ? what : JSON.stringify(what));
  };
  t.after(() => fs.rmSync(home, { recursive: true, force: true }));
  if (key) write(".virtuoso-bridge/bridge_token", `${key}\n`);
  return { home, write };
}

// `ask(line)`: what Virtuoso answers; an error of it is one of SKILL. `host`: who can come: HERE,
// only the machine itself. `busy`: so many times it says first that too many are at its door. In
// what comes back, `wait`: milliseconds until it answers; `late`: Virtuoso does such a line, and
// its answer comes too late: the bridge has given it up; `lane`: what Virtuoso does now, "modal"
// when a dialog is open in it
async function bridgeOf(
  t,
  { key = newKey(), ask = () => "t", host = HERE, port = 0, busy = 0 } = {},
) {
  const sign = signOf(key);
  const instance = crypto.randomBytes(16).toString("hex");
  const own = { key, instance, hellos: 0, lines: [], wait: 0, late: undefined, lane: "idle" };
  const server = net.createServer({ allowHalfOpen: true }, (socket) => {
    const parts = [];
    socket.on("data", (part) => parts.push(part));
    socket.on("error", () => {});
    socket.on("end", async () => {
      if (own.wait) await new Promise((done) => setTimeout(done, own.wait));
      if (!parts.length) return void socket.destroy(); // (the line broke)
      const m = JSON.parse(Buffer.concat(parts));
      const plain = (text) => socket.end(`\x15${text}`);
      const answer = (isRight, text) => {
        const mark = Buffer.from([isRight ? 2 : 21]);
        const body = Buffer.from(text);
        socket.end(
          Buffer.concat([mark, Buffer.from(sign("vb1-response", m.nonce, mark, body)), body]),
        );
      };
      if (busy-- > 0) return plain("BusyError: daemon connection limit reached");
      if (m.daemon_instance && m.daemon_instance !== instance) {
        return plain("AuthError: daemon_instance mismatch; request was not executed");
      }
      if (
        m.mac !==
        (m.op === "hello"
          ? sign("vb1-hello", "1", m.nonce)
          : sign("vb1-execute", "1", m.nonce, instance, m.timeout.toFixed(6), m.skill))
      ) {
        return plain(
          "AuthError: bridge token mismatch - the daemon on this port belongs to a different user (or the token was rotated)",
        );
      }
      if (m.op === "hello") {
        return (
          ++own.hellos &&
          answer(
            true,
            JSON.stringify({
              daemon_instance: instance,
              instance_bound_requests: 1,
              lane: { state: own.lane, since_ms: Date.now() },
              server_time_ms: Date.now(),
            }),
          )
        );
      }
      own.lines.push(m.skill);
      try {
        const text = ask(m.skill);
        const isLate = own.late && own.late.test(m.skill);
        answer(!isLate, isLate ? "SKILL did not answer within the request timeout" : text);
      } catch (e) {
        answer(false, e.message);
      }
    });
  });
  await new Promise((done, fail) => server.on("error", fail).listen(port, host, done));
  own.port = server.address().port;
  own.close = () => new Promise((done) => server.close(done));
  t.after(() => server.close());
  return own;
}

// The first `ssh` that a program finds from now on. `home`: the one of the user over there. `says`:
// it does not get there, and says why; `forbids`: that machine takes no tunnels; `greets`: what it
// tells everybody who comes; `lacks`: it makes no end of a tunnel here, and says this; `line`: the
// settings of the user have this place for a line that all share. The answer: the words of each
// login (`starts`), and of what was `told` to such a line; and `change` of what was given
function sshOf(t, { home = os.tmpdir(), ...like } = {}) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "ssh-"));
  const [log, told, asks, how] = ["log", "told", "asks", "how"].map((name) =>
    path.join(folder, name),
  );
  const { PATH, CWB_SSH } = process.env;
  const change = (more) =>
    fs.writeFileSync(how, JSON.stringify({ home, log, told, asks, ...like, ...more }));
  const linesOf = (file) =>
    fs.existsSync(file)
      ? fs
          .readFileSync(file, "utf8")
          .trim()
          .split("\n")
          .map((line) => JSON.parse(line))
      : [];
  fs.writeFileSync(
    path.join(folder, "ssh"),
    `#!/bin/sh\nexec "${process.execPath}" "${path.join(__dirname, "ssh.js")}" "$@"\n`,
    { mode: 0o755 },
  );
  change();
  Object.assign(process.env, { PATH: `${folder}:${PATH}`, CWB_SSH: how });
  t.after(() => {
    process.env.PATH = PATH;
    if (CWB_SSH === undefined) delete process.env.CWB_SSH;
    fs.rmSync(folder, { recursive: true, force: true });
  });
  return {
    change,
    starts: () => linesOf(log),
    told: () => linesOf(told),
    asks: () => linesOf(asks),
  };
}

module.exports = { HERE, THERE, newKey, homeOf, bridgeOf, sshOf };
