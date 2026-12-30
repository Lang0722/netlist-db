// What simulations have left beside a netlist. A simulator calls its files as the one that it has simulated: `ldo.lis`, `ldo.tr0` and
// `ldo.mt0` for `ldo.sp`. This program shows the listing (simulation.js), and the agent reads the others.
const fs = require("fs");
const path = require("path");

const RESULT = /\.((tr|sw|ac|mt|ms|ma)\d+|raw)$/i; // waveforms, and what `.measure` gives
const MOST = 20; // results of other netlists are told
const SOON = 3000; // ms: the clock of another machine can be a little off

// How such files are called, before their endings
const stemsOf = (deck) => [...new Set([deck.replace(/\.[^./\\]*$/, ""), deck])];
// What was written before this time (ms) is of the netlist as it was before its last change. `files`: all that it is in
async function outdated(files) {
  const times = await Promise.all(files.slice(0, 200).map((file) => fs.promises.stat(file).then(({ mtimeMs }) => mtimeMs, () => 0)));
  return Math.max(0, ...times) - SOON;
}

// `ldo.tr0`, `ldo.tr1` … are the runs of one simulation (`.alter`, a sweep). They go together, in the order of their numbers
function runsOf(all) {
  const groups = new Map(), number = ({ name }) => Number(/\d*$/.exec(name)[0]);
  for (const one of all) {
    const key = `${one.isOld} ${one.name.replace(/\d+$/, "").toLowerCase()}`;
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push(one);
  }
  return [...groups.values()].map((runs) => runs.sort((a, b) => number(a) - number(b))).map((runs) => ({ from: runs[0].name, to: runs[runs.length - 1].name, count: runs.length, size: Math.max(...runs.map(({ size }) => size)), isOld: runs[0].isOld }));
}
// The results in the folder of a netlist, without its listing. `own`: of it, the newest first, `{ from, to, count, size, isOld }`: so many
// files, the first and the last one, the size of the largest, and whether the netlist was changed since. `others`: those of other netlists,
// without size and age, and `more` of them that are not told
async function resultsOf(deck, files) {
  const folder = path.dirname(deck), stems = stemsOf(path.basename(deck).toLowerCase()), isOwn = (name) => stems.includes(path.parse(name).name.toLowerCase());
  const names = (await fs.promises.readdir(folder).catch(() => [])).filter((name) => RESULT.test(name)), before = names.some(isOwn) ? await outdated(files) : 0;
  const about = (name) => fs.promises.stat(path.join(folder, name)).then(({ size, mtimeMs: time }) => ({ name, size, time, isOld: time < before }), () => undefined);
  const own = (await Promise.all(names.filter(isOwn).map(about))).filter(Boolean).sort((a, b) => b.time - a.time), others = runsOf(names.filter((name) => !isOwn(name)).sort().map((name) => ({ name })));
  return { own: runsOf(own), others: others.slice(0, MOST).map(({ from, to, count }) => ({ from, to, count })), more: Math.max(0, others.length - MOST) };
}

module.exports = { stemsOf, outdated, resultsOf };
