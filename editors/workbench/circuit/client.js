// The engine: a process that has read one netlist. A question goes in as a line, its answer comes
// back as a line of JSON.
const { execFile, spawn } = require("child_process");

class Engine {
  // `lost(why)`: it stopped, and nobody asked it to. `more`: files that have what the netlist
  // lacks. `texts`: `[file, text]`, a file that is read as if it had the text of the other one
  constructor(tool, deck, lost, more = [], texts = []) {
    this.waiting = [];
    this.rest = []; // the parts of an answer that has no end yet
    this.said = "";
    this.process = spawn(tool, [...texts.flatMap((one) => ["--text", ...one]), deck, ...more], {
      stdio: ["pipe", "pipe", "pipe"],
    });
    this.process.stderr.on("data", (text) => (this.said = (this.said + text).slice(-400)));
    this.process.stdin.on("error", () => {});
    const over = (why) => {
      if (this.failed) return;
      this.failed = why;
      const asked = this.waiting.splice(0);
      for (const done of asked) done({ error: why });
      if (!this.isOver) lost(why);
    };
    this.process.on("error", (e) => over(e.message));
    this.process.on("close", () => over(this.said.trim() || "the engine stopped"));
    this.process.stdout.setEncoding("utf8");
    this.process.stdout.on("data", (text) => {
      const lines = text.split("\n");
      for (const end of lines.slice(0, -1)) {
        this.waiting.shift()(JSON.parse(this.rest.join("") + end));
        this.rest = [];
      }
      this.rest.push(lines[lines.length - 1]);
    });
  }
  // (what a model names can have a tab or a line break in it. That would be another field, or a
  // question of its own: one that writes a file, too)
  ask(...fields) {
    if (this.failed) return Promise.resolve({ error: this.failed });
    return new Promise((done) => {
      this.waiting.push(done);
      this.process.stdin.write(
        fields.map((field) => String(field ?? "").replace(/[\t\r\n]+/g, " ")).join("\t") + "\n",
      );
    });
  }
  dispose() {
    this.isOver = true;
    this.process.kill();
  }
}

// An engine for netlists that an agent names beside the open one. It is there from the first
// question on, and goes when nobody has asked for a while
const A_WHILE = 15 * 60 * 1000;
function othersOf(tool) {
  let engine;
  let timer;
  const dispose = () => {
    clearTimeout(timer);
    if (engine) engine.dispose();
    engine = undefined;
  };
  async function ask(...question) {
    clearTimeout(timer);
    if (!engine || engine.failed) engine = new Engine(tool, "--others", () => {});
    const answer = await engine.ask(...question);
    if (!engine) return answer;
    clearTimeout(timer);
    timer = setTimeout(dispose, A_WHILE);
    return answer;
  }
  return { ask, dispose };
}

// What an agent can ask about a netlist (the question `tool` in engine/main.cc), and what it is
// told about that: `{ about, tools }`
const toolsIn = (tool) =>
  new Promise((done, fail) =>
    execFile(tool, ["--tools"], { maxBuffer: 1 << 24 }, (e, text) =>
      e ? fail(e) : done(JSON.parse(text)),
    ),
  );

module.exports = { Engine, othersOf, toolsIn };
