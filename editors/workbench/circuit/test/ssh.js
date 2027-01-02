// The stand-in for ssh (bridge.js, `sshOf`): the machine to which it leads is this one, with
// another home. As the real one it first opens the end of the tunnel, and then runs the command
// over there. It ends when that does. With `-O` it only tells a line that is open already
// something: that is written down apart (`told`), as it is no login. With `-G` it says what the
// settings are. When it `hangs`, as with a home over there that does not answer, nothing comes, and
// it does not end. `asks`: whom each login can ask for a password, and for a key. `isLocked`: the
// key has a password, and only the agent of the desktop asks for it.
const { spawn } = require("child_process");
const fs = require("fs");
const net = require("net");
const path = require("path");

const { home, log, told, asks, isLocked, says, forbids, greets, lacks, hangs, line } = JSON.parse(
  fs.readFileSync(process.env.CWB_SSH, "utf8"),
);
const words = process.argv.slice(2);
const isTold = words.includes("-O");
if (words[0] === "-G") {
  console.log(["user me", ...(line ? [`controlpath ${line}`] : []), "port 22"].join("\n"));
  process.exit(0);
}
fs.appendFileSync(isTold ? told : log, `${JSON.stringify(words)}\n`);
if (isTold) process.exit(0);
const { SSH_ASKPASS, SSH_AUTH_SOCK = "" } = process.env;
fs.appendFileSync(asks, `${JSON.stringify([SSH_ASKPASS, path.basename(SSH_AUTH_SOCK)])}\n`);
if (isLocked && path.basename(SSH_AUTH_SOCK) !== "ssh") {
  console.error("me@there: Permission denied (publickey).");
  process.exit(255);
}
if (process.env.LD_LIBRARY_PATH || process.env.LD_PRELOAD) {
  console.error(
    "ssh: relocation error: symbol EVP_KDF_ctrl version OPENSSL_1_1_1b not defined in file libcrypto.so.1.1",
  ); // (as with those of Cadence)
  process.exit(127);
}
if (greets) console.error(greets);
if (says) {
  console.error(says);
  process.exit(255);
}
const [at, host, port] = words[words.indexOf("-L") + 1].split(":");
const tunnel = net.createServer({ allowHalfOpen: true }, (near) => {
  const far = net.connect({ host, port: +port, allowHalfOpen: true });
  const end = (why) => {
    console.error(`channel 2: open failed: ${why}`);
    near.destroy();
    far.destroy();
  };
  if (forbids) return end("administratively prohibited: open failed");
  far.on("error", (e) =>
    end(`connect failed: ${e.code === "ECONNREFUSED" ? "Connection refused" : e.message}`),
  );
  near.on("error", () => far.destroy());
  near.pipe(far).pipe(near);
});
const run = () =>
  spawn("/bin/sh", ["-c", words.at(-1)], {
    env: { ...process.env, HOME: home },
    stdio: "inherit",
  }).on("exit", (code) => process.exit(code));
if (hangs) setInterval(() => {}, 1000);
else if (lacks === undefined) tunnel.listen(at, run);
else {
  if (lacks) console.error(lacks);
  run();
}
