// What the parts of the agent say to each other: a line of JSON each, over pipes and sockets. And
// the folder of the sockets.
const crypto = require("crypto");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");

// Calls `take` with each line that comes
function eachLine(stream, take) {
  let rest = [];
  stream.setEncoding("utf8");
  stream.on("data", (text) => {
    const lines = text.split("\n");
    for (const end of lines.slice(0, -1)) {
      const line = rest.join("") + end;
      rest = [];
      if (line.trim()) take(line);
    }
    rest.push(lines[lines.length - 1]);
  });
}
function parse(line) {
  try {
    return JSON.parse(line) || {};
  } catch {
    return {};
  }
}
const send = (stream, what) =>
  stream.writable && stream.write(`${typeof what === "string" ? what : JSON.stringify(what)}\n`);

// A folder that nobody else can open, the same one for all windows of a user. (circuit-agent looks
// for it in the same places)
function privateFolder() {
  const uid = process.getuid();
  let why;
  for (const above of [process.env.XDG_RUNTIME_DIR, os.tmpdir(), "/tmp"]) {
    if (!above || above.length > 50) continue; // (the name of a socket has 107 bytes at most)
    const folder = path.join(above, `circuit-agent-${uid}`);
    try {
      fs.mkdirSync(folder, { recursive: true, mode: 0o700 });
      const is = fs.lstatSync(folder);
      if (!is.isDirectory() || is.uid !== uid || is.mode & 0o077) {
        throw new Error(`${folder} is not a folder of yours alone`);
      }
      fs.accessSync(folder, fs.constants.W_OK);
      return folder;
    } catch (e) {
      why = e;
    }
  }
  throw why;
}

// Other machines can have the same folder, on a network disk, and so can containers. But the number
// of a program says something only here: on this machine until it starts again, and in this
// container. So the name of a file has the place, too: `1a2b3c4d-1234.tools.sock`
const HERE = (() => {
  const read = (how, file) => {
    try {
      return String(how(file));
    } catch {
      return "";
    }
  };
  const place = [
    os.hostname(),
    read(fs.readFileSync, "/proc/sys/kernel/random/boot_id"),
    read(fs.readlinkSync, "/proc/self/ns/pid"),
  ];
  return crypto.createHash("sha256").update(place.join(" ")).digest("hex").slice(0, 8);
})();
const ownName = (pid = process.pid) => `${HERE}-${pid}`;

// Removes what programs that are gone have left there. Whether one on another machine is gone
// cannot be seen from here
function clean(folder) {
  for (const name of fs.readdirSync(folder)) {
    const [, place, pid] = /^([0-9a-f]{8})-(\d+)\./.exec(name) || [];
    if (place !== HERE || +pid === process.pid) continue;
    try {
      process.kill(+pid, 0);
    } catch (e) {
      if (e.code === "ESRCH") fs.rmSync(path.join(folder, name), { force: true });
    }
  }
}

// Answers questions at a socket: `answer({ ask, … })` gives the answer to `{ id, ask, … }`, or
// throws why it does not
async function answerAt(file, answer) {
  const links = new Set();
  const server = net.createServer((link) => {
    links.add(link);
    link.on("error", () => {});
    link.on("close", () => links.delete(link));
    eachLine(link, async (line) => {
      const { id, ...question } = parse(line);
      try {
        send(link, { id, answer: await answer(question) });
      } catch (e) {
        send(link, { id, error: e.message });
      }
    });
  });
  await listen(server, file);
  return {
    dispose() {
      server.close();
      for (const link of links) link.destroy();
      fs.rmSync(file, { force: true });
    },
  };
}
function listen(server, file) {
  fs.rmSync(file, { force: true });
  return new Promise((done, fail) => {
    server.once("error", fail);
    server.listen(file, () => {
      fs.chmodSync(file, 0o600);
      server.off("error", fail);
      server.on("error", () => {});
      done();
    });
  });
}

module.exports = { eachLine, parse, send, privateFolder, ownName, clean, answerAt, listen };
