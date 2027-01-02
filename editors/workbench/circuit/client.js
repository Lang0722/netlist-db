// The engine: a program that reads netlists, and answers questions about the one that it has read
// last. A question goes in as a line, its answer comes back as a line of JSON.
const { execFile, spawn } = require("child_process");

const STOPPED = "the engine stopped";

// One that runs. It answers one question after the other
class Program {
  constructor(tool, ...args) {
    this.waiting = [];
    this.rest = []; // the parts of an answer that has no end yet
    this.said = "";
    this.lost = () => {}; // `lost(why)`: it stopped, and nobody asked it to
    this.process = spawn(tool, args, { stdio: ["pipe", "pipe", "pipe"] });
    this.process.stderr.on("data", (text) => (this.said = (this.said + text).slice(-400)));
    this.process.stdin.on("error", () => {});
    const over = (why) => {
      if (this.failed) return;
      this.failed = why;
      const asked = this.waiting.splice(0);
      for (const done of asked) done({ error: why });
      if (!this.isOver) this.lost(why);
    };
    this.process.on("error", (e) => over(e.message));
    this.process.on("close", () => over(this.said.trim() || STOPPED));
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
  end() {
    this.isOver = true;
    this.process.kill();
  }
}

// A netlist as a program has read it: when it is read again, that is another one of these
class Engine {
  constructor(program, leave, deck, { more, texts, lost }) {
    Object.assign(this, { program, leave, more });
    program.lost = lost;
    program.ask("read", deck, ...more, "", ...texts.flat()).then(({ error, own, included }) => {
      if (!error) program.hasLibraries = included > own; // (else it still has those of before)
    });
  }
  async ask(...question) {
    const answer = !this.isOver && (await this.program.ask(...question));
    return this.isOver ? { error: STOPPED } : answer;
  }
  // Nobody needs it any more
  dispose() {
    if (this.isOver) return;
    this.isOver = true;
    this.leave(this.program);
  }
}

// The engines of a window. A program that nobody needs any more stays, and reads the next netlist:
// what it has read before and nobody has written since is there already then. That is for the models
// of a process, which take a hundred times as long as the circuit. (When most of the text is in the
// netlist itself, which is what somebody changes, it would only take memory.) One that waits is
// enough: while a netlist is read again, the program that has read it before answers what the
// person asks
function enginesOf(tool) {
  const all = new Set(); // that run
  let spare;
  let isOver = false;
  function begin() {
    const program = new Program(tool);
    all.add(program);
    return program;
  }
  function end(program) {
    all.delete(program);
    program.end();
  }
  function leave(program) {
    if (isOver || program.failed || !program.hasLibraries) return end(program);
    if (spare) end(spare);
    spare = program;
    spare.lost = () => {};
  }
  return {
    // `more`: files that have what the netlist lacks. `texts`: `[file, text]`, a file that is read
    // as if it had the text of the other one. `lost(why)`: the program stopped, and nobody asked it
    // to
    read(deck, { more = [], texts = [], lost = () => {} } = {}) {
      // (one that is still at work on what it was asked would hold this up)
      const isFree = spare && !spare.failed && !spare.waiting.length;
      const program = isFree ? spare : begin();
      if (isFree) spare = undefined;
      return new Engine(program, leave, deck, { more, texts, lost });
    },
    // The window is closed
    dispose() {
      isOver = true;
      all.forEach(end);
    },
  };
}

// A program for netlists that an agent names beside the open one. It is there from the first
// question on, and goes when nobody has asked for a while
const A_WHILE = 15 * 60 * 1000;
function othersOf(tool) {
  let program;
  let timer;
  const dispose = () => {
    clearTimeout(timer);
    if (program) program.end();
    program = undefined;
  };
  async function ask(...question) {
    clearTimeout(timer);
    if (!program || program.failed) program = new Program(tool, "--others");
    const answer = await program.ask(...question);
    if (!program) return answer;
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

module.exports = { Engine, enginesOf, othersOf, toolsIn };
