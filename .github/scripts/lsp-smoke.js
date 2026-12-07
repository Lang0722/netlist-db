// A short session with a built `netlist-lsp`, as an editor holds it: the
// server starts on this platform, reads a deck with an included file, and
// names the files as the editor does. The workflow `vsix` runs it before
// it packages the server.
//
//   node lsp-smoke.js <path of netlist-lsp>
const { spawn } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { pathToFileURL, fileURLToPath } = require("url");

const server = process.argv[2];
if (!server) {
  console.error("usage: node lsp-smoke.js <path of netlist-lsp>");
  process.exit(2);
}

const dir = fs.mkdtempSync(path.join(os.tmpdir(), "netlist smoke "));
const top = path.join(dir, "top.sp");
const cells = path.join(dir, "cells.inc");
const topText = "* top\n.include 'cells.inc'\nx1 in out inv\nr9 a\n.end\n";
fs.writeFileSync(top, topText);
fs.writeFileSync(cells, ".subckt inv a y\nr1 a y 1k\n.ends\n");
const topUri = pathToFileURL(top).href;

const child = spawn(server, [], { stdio: ["pipe", "pipe", "inherit"] });
let buffer = Buffer.alloc(0);
const waiting = new Map();
const published = new Map();

function send(message) {
  const body = Buffer.from(JSON.stringify({ jsonrpc: "2.0", ...message }));
  child.stdin.write(`Content-Length: ${body.length}\r\n\r\n`);
  child.stdin.write(body);
}

let nextId = 0;
function request(method, params) {
  const id = ++nextId;
  send({ id, method, params });
  return new Promise((resolve) => waiting.set(id, resolve));
}

child.stdout.on("data", (chunk) => {
  buffer = Buffer.concat([buffer, chunk]);
  for (;;) {
    const head = buffer.indexOf("\r\n\r\n");
    if (head < 0) return;
    const length = Number(/Content-Length: (\d+)/i.exec(buffer.subarray(0, head).toString())[1]);
    if (buffer.length < head + 4 + length) return;
    const message = JSON.parse(buffer.subarray(head + 4, head + 4 + length).toString());
    buffer = buffer.subarray(head + 4 + length);
    if (message.method === "textDocument/publishDiagnostics") {
      published.set(message.params.uri, message.params.diagnostics);
    } else if (waiting.has(message.id)) {
      waiting.get(message.id)(message.result);
      waiting.delete(message.id);
    }
  }
});

// The file of a path, as the system names it once (links and letter case)
const real = (file) => fs.realpathSync.native(file).toLowerCase();

const failures = [];
function check(name, ok, detail) {
  console.log(`${ok ? "PASS" : "FAIL"}  ${name}  — ${detail}`);
  if (!ok) failures.push(name);
}

const timer = setTimeout(() => {
  console.error("FAIL  the server did not answer in 60 s");
  child.kill();
  process.exit(1);
}, 60000);

(async () => {
  const init = await request("initialize", { processId: process.pid, rootUri: pathToFileURL(dir).href, capabilities: {} });
  check("the server starts and answers", Boolean(init && init.capabilities && init.capabilities.definitionProvider), `definitionProvider: ${init && init.capabilities && init.capabilities.definitionProvider}`);
  send({ method: "initialized", params: {} });
  send({ method: "textDocument/didOpen", params: { textDocument: { uri: topUri, languageId: "spice", version: 1, text: topText } } });

  // `inv` of `x1 in out inv`: its `.subckt` is in the included file
  const position = { line: 2, character: 11 };
  const definition = await request("textDocument/definition", { textDocument: { uri: topUri }, position });
  const found = Array.isArray(definition) ? definition[0] : definition;
  let where = "none";
  let same = false;
  if (found) {
    where = `${found.uri} line ${found.range.start.line}`;
    try {
      same = real(fileURLToPath(found.uri)) === real(cells) && found.range.start.line === 0;
    } catch (error) {
      where += ` (${error.message})`;
    }
  }
  check("a name leads to its definition in an included file", same, where);

  const symbols = await request("textDocument/documentSymbol", { textDocument: { uri: topUri } });
  const names = (symbols || []).map((s) => s.name).join(" ");
  check("the outline lists the elements", /\bx1\b/.test(names), names || "none");

  const diagnostics = published.get(topUri);
  const lines = (diagnostics || []).map((d) => d.range.start.line).join(",");
  check("the parser's error is published under the name that the editor gave", Boolean(diagnostics) && lines === "3", `${[...published.keys()].join(" ")} lines ${lines || "none"}`);

  await request("shutdown", null);
  send({ method: "exit" });
  child.on("exit", (code) => {
    clearTimeout(timer);
    check("the server ends with the session", code === 0, `exit code ${code}`);
    fs.rmSync(dir, { recursive: true, force: true });
    console.log(failures.length ? `${failures.length} failed` : "all passed");
    process.exit(failures.length ? 1 : 0);
  });
})();
