// The stand-in for ssh (bridge.js, `sshOf`): the machine to which it leads is this one, with another home. As the real one it first
// opens the end of the tunnel, and then runs the command over there. It ends when that does.
const { spawn } = require("child_process");
const fs = require("fs");
const net = require("net");

const { home, log, says, forbids } = JSON.parse(fs.readFileSync(process.env.CWB_SSH, "utf8")), words = process.argv.slice(2);
fs.appendFileSync(log, `${JSON.stringify(words)}\n`);
if (says) {
  console.error(says);
  process.exit(255);
}
const [at, host, port] = words[words.indexOf("-L") + 1].split(":");
const tunnel = net.createServer({ allowHalfOpen: true }, (near) => {
  const far = net.connect({ host, port: +port, allowHalfOpen: true }), end = (why) => { console.error(`channel 2: open failed: ${why}`); near.destroy(); far.destroy(); };
  if (forbids) return end("administratively prohibited: open failed");
  far.on("error", (e) => end(`connect failed: ${e.code === "ECONNREFUSED" ? "Connection refused" : e.message}`));
  near.on("error", () => far.destroy());
  near.pipe(far).pipe(near);
});
tunnel.listen(at, () => spawn("/bin/sh", ["-c", words.at(-1)], { env: { ...process.env, HOME: home }, stdio: "inherit" }).on("exit", (code) => process.exit(code)));
