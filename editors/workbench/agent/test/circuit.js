// The interface of the circuit plugin without VS Code, with the real engine behind it. CIRCUIT_ENGINE is that program; without
// it the tests that need one are left out.
const { Engine } = require("../../circuit/client");
const { toolsOf } = require("../../circuit/picture");

const tool = process.env.CIRCUIT_ENGINE;

async function circuitOf(deck, listing) {
  let engine, level, result, selected, changes, files, version = 0, shown = [];
  async function open(file) {
    if (engine) engine.dispose();
    [deck, engine, result, selected, changes] = [file, new Engine(tool, file, () => {})];
    level = await engine.ask("children", "");
    files = await engine.ask("files");
    version++;
    if (level.error) throw new Error(level.error);
    level.file ||= file;
  }
  await open(deck);
  if (listing) {
    result = await engine.ask("results", listing);
    level = await engine.ask("children", "");
  }
  return {
    state: () => ({ deck, files, version, level, result, selected, changes }),
    ask: (...question) => engine.ask(...question),
    library: toolsOf, open,
    compare: async (file) => void (changes = { ...(await engine.ask("compare", file)), file, version }),
    async show(at, what) {
      level = await engine.ask("children", at);
      shown.push([at, what]);
      selected = what;
    },
    select: (what) => (selected = what), shown,
    dispose: () => engine.dispose(),
  };
}

module.exports = { circuitOf, tool };
