// The results of simulations that lie beside a netlist. A simulator calls them as the file that it has simulated: `ldo.tr0` and
// `ldo.mt0` for `ldo.sp`. The agent reads them with the parser that comes with it (harness/parser.go).
const fs = require("fs");
const path = require("path");

const RESULT = /\.((tr|sw|ac|mt|ms|ma)\d+|raw)$/i; // waveforms, and what `.measure` gives
const MOST = 20; // of them are told
const SOON = 3000; // ms: a clock of another machine can be a little off

// `files`: those of the netlist. The answer is `{ own, others }`: own are of this netlist, the newest first, `{ name, size, isOld }`,
// and others are the names of those of other files. isOld: the netlist was changed after this simulation
async function resultsBeside(deck, files) {
  const folder = path.dirname(deck), names = [path.basename(deck), path.parse(deck).name].map((name) => name.toLowerCase());
  const found = (await fs.promises.readdir(folder).catch(() => [])).filter((name) => RESULT.test(name)), isOwn = (name) => names.includes(path.parse(name).name.toLowerCase());
  const about = async (name) => fs.promises.stat(path.join(folder, name)).then(({ size, mtimeMs }) => ({ name, size, time: mtimeMs }), () => undefined);
  const own = (await Promise.all(found.filter(isOwn).map(about))).filter(Boolean).sort((a, b) => b.time - a.time).slice(0, MOST);
  const changed = own.length ? Math.max(...(await Promise.all(files.slice(0, 200).map((file) => fs.promises.stat(file).then((s) => s.mtimeMs, () => 0))))) : 0;
  return { own: own.map(({ name, size, time }) => ({ name, size, isOld: changed > time + SOON })), others: found.filter((name) => !isOwn(name)).sort().slice(0, MOST) };
}

module.exports = { resultsBeside };
