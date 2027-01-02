// A short session with a built `netlist-mcp`, as an agent holds it: the
// server starts on this platform, tells its tools, opens a netlist with an
// included file, follows a signal through two cells, and answers about
// another netlist that it is given by its file.
//
//   node mcp-smoke.js <path of netlist-mcp>
const { spawn } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const readline = require("readline");

const server = process.argv[2];
if (!server) {
  console.error("usage: node mcp-smoke.js <path of netlist-mcp>");
  process.exit(2);
}

const dir = fs.mkdtempSync(path.join(os.tmpdir(), "netlist smoke "));
fs.writeFileSync(path.join(dir, "top.sp"), `* two inverters
.include 'cells.inc'
x1 in mid vdd inv
x2 mid out vdd inv
vdd vdd 0 1.8
vin in 0 pulse(0 1.8 1n 0.1n 0.1n 4n 10n)
.tran 0.1n 20n
.end
`);
fs.writeFileSync(path.join(dir, "cells.inc"), `.subckt inv a y vdd
mp y a vdd vdd pch w=2u l=0.18u
mn y a 0 0 nch w=1u l=0.18u
.ends
.model nch nmos level=1
.model pch pmos level=1
`);
fs.writeFileSync(path.join(dir, "other.sp"), "* a divider\nr1 in mid 3k\nr2 mid 0 1k\n.end\n");

const child = spawn(path.resolve(server), [], { cwd: dir, stdio: ["pipe", "pipe", "inherit"] });
const waiting = new Map();
readline.createInterface({ input: child.stdout }).on("line", (line) => {
  const message = JSON.parse(line);
  if (waiting.has(message.id)) waiting.get(message.id)(message);
  waiting.delete(message.id);
});

function send(message) {
  child.stdin.write(`${JSON.stringify({ jsonrpc: "2.0", ...message })}\n`);
}

let nextId = 0;
function request(method, params) {
  const id = ++nextId;
  send({ id, method, params });
  return new Promise((resolve) => waiting.set(id, resolve));
}

// The text of a tool's answer
async function call(name, args) {
  const { result } = await request("tools/call", { name, arguments: args });
  return (result && !result.isError && result.content[0].text) || "";
}

const failures = [];
function check(name, ok, detail) {
  console.log(`${ok ? "PASS" : "FAIL"}  ${name}  — ${detail}`);
  if (!ok) failures.push(name);
}

const firstLine = (text) => text.split("\n")[0] || "nothing";

const timer = setTimeout(() => {
  console.error("FAIL  the server did not answer in 60 s");
  child.kill();
  process.exit(1);
}, 60000);

(async () => {
  const { result: init } = await request("initialize", {
    protocolVersion: "2025-06-18",
    capabilities: {},
    clientInfo: { name: "smoke test", version: "1" },
  });
  const version = init && init.protocolVersion;
  check("the server starts and answers", version === "2025-06-18", `protocol ${version}`);
  send({ method: "notifications/initialized" });

  const { result: list } = await request("tools/list", {});
  const names = list.tools.map((tool) => tool.name);
  check("it tells its tools", names.includes("circuit_open") && names.includes("circuit_trace"), names.join(" "));

  const opened = await call("circuit_open", { file: "top.sp" });
  check("it opens a netlist with its included file", /\b4 transistors, 1 cell\b/.test(opened), firstLine(opened));

  const traced = await call("circuit_trace", { net: "out" });
  check("it follows a signal through the cells to its source", /\bx2\b/.test(traced) && /\bx1\b/.test(traced) && /\bvin\b/.test(traced), firstLine(traced));

  const net = await call("circuit_net", { net: "mid", netlist: "other.sp" });
  check("it answers about another netlist", /\br1\b/.test(net) && /\br2\b/.test(net) && !/\bx1\b/.test(net), firstLine(net));

  child.on("exit", (code) => {
    clearTimeout(timer);
    check("the server ends with the session", code === 0, `exit code ${code}`);
    fs.rmSync(dir, { recursive: true, force: true });
    console.log(failures.length ? `${failures.length} failed` : "all passed");
    process.exit(failures.length ? 1 : 0);
  });
  child.stdin.end();
})();
