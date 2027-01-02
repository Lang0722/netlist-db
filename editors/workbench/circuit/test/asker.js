// The engine by itself, for the tests of what it says: without VS Code, and without the page.
const test = require("node:test");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { enginesOf } = require("../client");

const tool = process.env.CIRCUIT_ENGINE;
const it = (name, run) => test(name, { skip: !tool }, run);

// Engines as a window has them. Their programs end with the test
function enginesFor(t, program = tool) {
  const engines = enginesOf(program);
  t.after(() => engines.dispose());
  return engines;
}

// Opens a netlist: a file, or the first one of `{ name: text }`. The answer asks it:
// `ask("children", "x1")`. `ask.file(name)`: the path of one of these files
async function asker(t, netlist) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "asker-"));
  const at = (name) => path.join(folder, name);
  const files = typeof netlist === "string" ? {} : netlist;
  for (const [name, text] of Object.entries(files)) fs.writeFileSync(at(name), text);
  const deck = typeof netlist === "string" ? netlist : at(Object.keys(files)[0]);
  const engine = enginesFor(t).read(deck, {
    lost(why) {
      throw new Error(why);
    },
  });
  t.after(() => fs.rmSync(folder, { recursive: true }));
  await engine.ask("cells");
  return Object.assign((...question) => engine.ask(...question), { file: at });
}

module.exports = { it, asker, enginesFor };
