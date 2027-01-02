// The engine by itself, for the tests of what it says: without VS Code, and without the page.
const test = require("node:test");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("../client");

const tool = process.env.CIRCUIT_ENGINE;
const it = (name, run) => test(name, { skip: !tool }, run);

// Opens a netlist: a file, or the first one of `{ name: text }`. The answer asks it:
// `ask("children", "x1")`. `ask.file(name)`: the path of one of these files
async function asker(t, netlist) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "asker-"));
  const at = (name) => path.join(folder, name);
  const files = typeof netlist === "string" ? {} : netlist;
  for (const [name, text] of Object.entries(files)) fs.writeFileSync(at(name), text);
  const engine = new Engine(
    tool,
    typeof netlist === "string" ? netlist : at(Object.keys(files)[0]),
    (why) => {
      throw new Error(why);
    },
  );
  t.after(() => {
    engine.dispose();
    fs.rmSync(folder, { recursive: true });
  });
  await engine.ask("cells");
  return Object.assign((...question) => engine.ask(...question), { file: at });
}

module.exports = { it, asker };
