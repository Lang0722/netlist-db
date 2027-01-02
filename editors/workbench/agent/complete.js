// Completion at the cursor: what the model is told about the place, and the program that asks it
// (circuit-agent complete).
const { spawn } = require("child_process");
const { eachLine, parse, send } = require("./lines");

const BEFORE = 9000;
const AFTER = 3000;
const CELLS = 60;
const NETS = 150; // letters of the text, and what is listed at most
const lower = (text) => text.toLowerCase();

// A statement of the text from line `k`, with the lines that go on with it and without comments:
// `[text, next line]`
function statementAt(lines, k) {
  let text = lines[k].replace(/(^|\s)\$.*$/, "");
  for (k++; k < lines.length; k++) {
    if (/^\s*\+/.test(lines[k])) {
      text += ` ${lines[k].replace(/^\s*\+/, "").replace(/(^|\s)\$.*$/, "")}`;
    } else if (!/^\s*(\*.*)?$/.test(lines[k])) break;
  }
  return [text, k];
}
// Its words. `name=value` is one of them, also in w = '2*l + 1u'
const wordsOf = (statement) =>
  statement.replace(/\s*=\s*/g, "=").match(/(?:'[^']*'|"[^"]*"|\S)+/g) || [];
// The cells that a text defines: `{ cell, ports: [[name]], defaults, from, to }` with their lines
// from 0
function cellsOf(text) {
  const lines = text.split(/\r?\n/);
  const all = [];
  const open = [];
  for (let k = 0; k < lines.length; k++) {
    if (/^\s*\.(ends|eom)\b/i.test(lines[k]) && open.length) open.pop().to = k;
    if (!/^\s*\.(subckt|macro)\b/i.test(lines[k])) continue;
    const words = wordsOf(statementAt(lines, k)[0]).slice(1);
    const rest = words.slice(1);
    const first = rest.findIndex((word) => word.includes("="));
    const given = rest.filter((word) => word.includes("="));
    if (!words.length) continue;
    const one = {
      cell: words[0],
      ports: (first < 0 ? rest : rest.slice(0, first)).map((name) => [name]),
      defaults: Object.fromEntries(given.map((word) => /^([^=]*)=(.*)$/.exec(word).slice(1))),
      from: k,
      to: lines.length,
    };
    all.push(one);
    open.push(one);
  }
  return all;
}

// `text` and the place in it (an index); `known`: what the engine says about the netlist that the
// text is a part of, or nothing: `{ ports, models, params }`
function spotOf(text, at, known = {}) {
  const line = text.slice(0, at).split("\n").length - 1;
  const own = cellsOf(text);
  const here = own.filter((one) => one.from < line && line <= one.to).pop();
  const lines = text.split(/\r?\n/);
  const startOf = (n) =>
    lines.slice(0, n).reduce((sum, one) => sum + one.length + 1, 0) +
    (text.includes("\r\n") ? n : 0);
  const cellStart = here ? startOf(here.from) : 0;
  const from =
    at - cellStart <= 2 * BEFORE && at - cellStart > BEFORE ? cellStart : Math.max(0, at - BEFORE);
  const before = text.slice(
    from && text[from - 1] !== "\n" ? text.indexOf("\n", from) + 1 || at : from,
    at,
  );
  const after = text.slice(at, at + AFTER);

  const all = new Map([...(known.ports || []), ...own].map((one) => [lower(one.cell), one]));
  const near = lower(before + after);
  const begun = lower(/[^\s=]*$/.exec(before)[0]);
  if (here) all.delete(lower(here.cell)); // (a cell does not use itself)
  const words = new Set(near.split(/[\s=]+/));
  const rank = (one) =>
    begun && lower(one.cell).startsWith(begun) ? 0 : words.has(lower(one.cell)) ? 1 : 2;
  const cells = [...all.values()]
    .map((one, k) => [rank(one), k, one])
    .sort((a, b) => a[0] - b[0] || a[1] - b[1])
    .map(([, , one]) => one);
  const listed = cells.slice(0, CELLS);
  const headOf = ({ cell, ports, defaults = {} }) => {
    const ways = Object.entries({ in: "in", out: "out", supply: "supply" })
      .map(([way, word]) => [word, ports.filter(([, is]) => is === way).map(([name]) => name)])
      .filter(([, names]) => names.length);
    return `${[".subckt", cell, ...ports.map(([name]) => name), ...Object.entries(defaults).map(([name, x]) => `${name}=${/^[^'"]*\s/.test(x) ? `'${x}'` : x}`)].join(" ")}${ways.length ? ` $ ${ways.map(([word, names]) => `${word}: ${names.join(" ")}`).join("; ")}` : ""}`;
  };
  let nets = [];
  if (
    here &&
    (startOf(here.from) < at - before.length ||
      startOf(Math.min(here.to, lines.length)) > at + AFTER)
  ) {
    // a part of the cell is not in `before` and `after`
    const found = new Set();
    const cardinal = { m: 4, r: 2, c: 2, l: 2, d: 2, v: 2, i: 2, q: 3, j: 3 };
    for (let k = here.from + 1; k < here.to && found.size < NETS;) {
      const [card, next] = statementAt(lines, k);
      const all = wordsOf(card);
      const kind = lower(all[0] || "")[0];
      const names = all.slice(1).filter((word) => !word.includes("="));
      for (const net of kind === "x" ? names.slice(0, -1) : names.slice(0, cardinal[kind] || 0)) {
        found.add(net);
      }
      k = next;
    }
    nets = [...found].slice(0, NETS);
  }
  const facts = [
    here
      ? `The cursor is in this cell:\n${headOf(here)}`
      : "The cursor is in no cell: the text there is at the top level.",
    listed.length > 0 &&
      `Cells of the netlist${listed.length < cells.length ? `, ${listed.length} of ${cells.length}` : ""}, with their ports in order:\n${listed.map(headOf).join("\n")}`,
    known.models &&
      known.models.length > 0 &&
      `Models in use: ${known.models
        .slice(0, 60)
        .map(({ model, kind }) => `${model} (${kind})`)
        .join(", ")}`,
    known.params &&
      known.params.length > 0 &&
      `Parameters: ${known.params
        .slice(0, 60)
        .map(({ name, text }) => `${name}=${text}`)
        .join(" ")}`,
    nets.length > 0 && `Nets of this cell: ${nets.join(" ")}`,
  ]
    .filter(Boolean)
    .join("\n\n");
  return {
    before,
    after,
    facts,
    cells: Object.fromEntries([...all.values()].map((one) => [lower(one.cell), one.ports.length])),
  };
}

// The program that answers, started at the first question
class Completer {
  // `start()`: `[program, arguments, options]`
  constructor(start) {
    this.start = start;
    this.waiting = new Map();
    this.last = 0;
  }
  // Gives `{ text }` or `{ error }`. `whenStopped(stop)` is called with what stops it
  ask(spot, whenStopped) {
    if (!this.process) this.begin();
    const id = ++this.last;
    return new Promise((done) => {
      this.waiting.set(id, done);
      send(this.process.stdin, { id, ...spot });
      whenStopped(
        () =>
          this.waiting.delete(id) &&
          (send(this.process ? this.process.stdin : {}, { id, cancel: true }), done({ text: "" })),
      );
    });
  }
  begin() {
    const own = (this.process = spawn(...this.start()));
    let said = "";
    const over = (why) => {
      if (this.process !== own) return;
      this.process = undefined;
      for (const done of this.waiting.values()) done({ error: why });
      this.waiting.clear();
    };
    own.stdin.on("error", () => {});
    own.stderr.on("data", (text) => (said = (said + text).slice(-400)));
    own.on("error", (e) => over(e.message));
    own.on("close", () => over(said.trim() || "the program has ended"));
    eachLine(own.stdout, (line) => {
      const { id, ...answer } = parse(line);
      const done = this.waiting.get(id);
      this.waiting.delete(id);
      if (done) done(answer);
    });
  }
  // The next question starts it anew: with other settings
  dispose() {
    const { process } = this;
    if (process) process.stdin.end();
    for (const done of this.waiting.values()) done({ text: "" });
    this.waiting.clear();
    this.process = undefined;
  }
}

module.exports = { spotOf, cellsOf, Completer };
