// The interface of the circuit plugin without VS Code, with the real engine behind it.
// CIRCUIT_ENGINE is that program; without it the tests that need one are left out.
const path = require("path");
const { enginesOf, othersOf, toolsIn } = require("../../circuit/client");
const { toolsOf } = require("../../circuit/picture");

const tool = process.env.CIRCUIT_ENGINE;
const tools = () => toolsIn(tool);

async function circuitOf(deck, listing) {
  const NOTHING = { parts: [], nets: [] };
  const [engines, others] = [enginesOf(tool), othersOf(tool)];
  const dispose = () => [engines, others].forEach((one) => one.dispose());
  const shown = [];
  let engine;
  let level;
  let result;
  let selected = NOTHING;
  let changes;
  let files;
  let version = 0;
  // `{ part }`, `{ net }` or `{ parts, nets }`, as the page tells it
  function select({
    part,
    net,
    parts = part === undefined ? [] : [part],
    nets = net === undefined ? [] : [net],
  } = {}) {
    selected = {
      parts,
      nets: nets.map((name) => ({ net: name, full: level.path ? `${level.path}.${name}` : name })),
    };
  }
  async function open(file) {
    if (engine) engine.dispose();
    [deck, engine, selected, result, changes] = [file, engines.read(file), NOTHING];
    level = await engine.ask("children", "");
    files = await engine.ask("files");
    version++;
    if (level.error) throw new Error(level.error);
    level.file ||= file;
  }
  await open(deck).catch((e) => {
    dispose();
    throw e;
  });
  if (listing) {
    result = await engine.ask("results", listing);
    level = await engine.ask("children", "");
  }
  return {
    state: () => ({ deck, files, version, level, result, selected, changes }),
    ask: (...question) => engine.ask(...question),
    askOther: others.ask,
    tools,
    library: toolsOf,
    open,
    // (it keeps none: a test can give it one)
    history: { list: async () => [], ofElement: async () => ({ found: [], unknown: 0 }) },
    compare: async (file) =>
      void (changes = {
        ...(await engine.ask("compare", file)),
        name: path.basename(file),
        version,
      }),
    async show(at, what, { isAlone } = {}) {
      level = await engine.ask("children", at);
      shown.push([at, what, ...(isAlone ? ["alone"] : [])]);
      select(what);
    },
    select,
    shown,
    dispose,
  };
}

module.exports = { circuitOf, tool, tools };
