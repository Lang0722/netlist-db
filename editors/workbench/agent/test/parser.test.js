// The program that starts the parser of simulation results: make/srp-mcp, in a package or from
// test.sh, and SRP_MCP names it. It speaks MCP on its input and output, a message a line. What it
// can read is tested where the parser comes from.
const { test } = require("node:test");
const assert = require("node:assert/strict");
const { spawn } = require("child_process");
const readline = require("readline");
const fs = require("fs");
const os = require("os");
const path = require("path");

const RAW = `Title: * step\nPlotname: Transient Analysis\nFlags: real\nNo. Variables: 2\nNo. Points: 3\nVariables:\n\t0\ttime\ttime\n\t1\tv(out)\tvoltage\nValues:\n 0\t0\n\t0\n 1\t1e-9\n\t1\n 2\t2e-9\n\t1\n`;

const skip = !process.env.SRP_MCP && "SRP_MCP is not set";

// It runs, with step.raw in a folder of its own. prepare(at) puts more there, and gives variables
// for the program
async function start(t, prepare = () => ({})) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "parser-"));
  const at = (name) => path.join(folder, name);
  t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
  fs.writeFileSync(at("step.raw"), RAW);

  const child = spawn(process.env.SRP_MCP, {
    env: { ...process.env, ...prepare(at) },
    stdio: ["pipe", "pipe", "pipe"],
  });
  const waiting = new Map();
  t.after(() => child.kill());
  let said = "";
  let count = 0;
  child.stderr.on("data", (text) => {
    said += text;
  });
  readline.createInterface({ input: child.stdout }).on("line", (line) => {
    const m = JSON.parse(line);
    if (waiting.has(m.id)) waiting.get(m.id)(m.result || m.error);
  });
  const send = (m) => child.stdin.write(JSON.stringify({ jsonrpc: "2.0", ...m }) + "\n");
  const ask = (method, params) =>
    Promise.race([
      new Promise((resolve) => {
        waiting.set(++count, resolve);
        send({ id: count, method, params });
      }),
      new Promise((_, reject) =>
        child.once("exit", (code) => reject(new Error(`it ended with ${code}: ${said}`))),
      ),
    ]);
  const extract = async (input) => {
    const { isError, content } = await ask("tools/call", {
      name: "extract",
      arguments: { path: at("step.raw"), ...input },
    });
    return [!!isError, content[0].text];
  };

  await ask("initialize", {
    protocolVersion: "2025-06-18",
    capabilities: {},
    clientInfo: { name: "test", version: "1" },
  });
  send({ method: "notifications/initialized" });
  return { at, extract };
}

test(
  "the parser: libraries and a style that the person has for other programs do not count",
  { skip },
  async (t) => {
    const { at, extract } = await start(t, (at) => {
      // the shell of a design tool: its libraries are too old for numpy. (These are none at all:
      // who takes one cannot start)
      fs.mkdirSync(at("tool"));
      for (const name of ["libgcc_s.so.1", "libstdc++.so.6"]) {
        fs.writeFileSync(at(`tool/${name}`), "");
      }
      fs.writeFileSync(at("own.mplstyle"), "text.usetex: True\nfigure.facecolor: black\n");
      // WaveView, which gets that shell as it is: it needs those libraries
      fs.writeFileSync(at("wv"), `#!/bin/sh\necho "$LD_LIBRARY_PATH" > '${at("seen")}'\nexit 1\n`, {
        mode: 0o755,
      });
      return {
        LD_LIBRARY_PATH: at("tool"),
        MATPLOTLIBRC: at("own.mplstyle"),
        SRP_WAVEVIEW: at("wv"),
      };
    });
    const [isError, text] = await extract({ output: "png", dest: at("step.png") });
    assert.deepEqual(
      [
        isError,
        fs.existsSync(at("step.png")) && fs.readFileSync(at("step.png")).subarray(1, 4).toString(),
      ],
      [false, "PNG"],
      text,
    );
    assert.equal((await extract({ engine: "waveview" }))[0], true); // (this one reads nothing)
    assert.equal(fs.readFileSync(at("seen"), "utf8").trim(), at("tool"));
  },
);

test(
  "the parser: a mean is the average over time, as harness/prompts/results.md tells the agent",
  { skip },
  async (t) => {
    const { extract } = await start(t);
    const [isError, text] = await extract({ output: "summary" });
    assert.equal(isError, false, text);
    // (0, 1 and 1 V: the mean of the points is 0.67)
    assert.equal(JSON.parse(text).stats.v_out[0].mean, 0.75);
  },
);
