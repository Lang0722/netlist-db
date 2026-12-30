// The files that simulations have left beside a netlist (results.js).
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { resultsOf } = require("../results");

// A folder with these files: `{ name: [seconds since it was written, bytes] }`
function folderWith(t, files) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "results-")), at = (name) => path.join(folder, name);
  t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
  for (const [name, [ago, size = 1]] of Object.entries(files)) {
    fs.writeFileSync(at(name), "x".repeat(size));
    fs.utimesSync(at(name), new Date(), new Date(Date.now() - ago * 1000));
  }
  return at;
}
const one = (name, size, isOld) => ({ from: name, to: name, count: 1, size, isOld });

test("results have the name of the netlist, and are old when any file of it was changed after them", async (t) => {
  const at = folderWith(t, { "ldo.sp": [600], "load.inc": [100], "ldo.tr0": [50, 2500], "LDO.mt0": [60], "ldo.sp.ac0": [300], "ldo.lis": [50], "ldo.trace": [50], "ota.sp": [50], "ota.raw": [50], "ldo2.tr0": [50] });
  assert.deepEqual(await resultsOf(at("ldo.sp"), [at("ldo.sp"), at("load.inc")]), { own: [one("ldo.tr0", 2500, false), one("LDO.mt0", 1, false), one("ldo.sp.ac0", 1, true)], others: ["ldo2.tr0", "ota.raw"].map((name) => ({ from: name, to: name, count: 1 })), more: 0 });
  // (without the file that it includes the netlist is older. A clock that is off by a second does not count)
  assert.deepEqual((await resultsOf(at("ldo.sp"), [at("ldo.sp")])).own.map(({ isOld }) => isOld), [false, false, false]);
  fs.utimesSync(at("ldo.sp"), new Date(), new Date(Date.now() - 49000));
  assert.deepEqual((await resultsOf(at("ldo.sp"), [at("ldo.sp")])).own.map(({ isOld }) => isOld), [false, true, true]);
  assert.deepEqual(await resultsOf(path.join(at("gone"), "a.sp"), [at("ldo.sp")]), { own: [], others: [], more: 0 });
});

test("the runs of one simulation go together, and what is left out is counted", async (t) => {
  const runs = (name, n, ago) => Object.fromEntries(Array.from({ length: n }, (_, k) => [`${name}${k}`, [ago - k / 10, 10 + k]]));
  const at = folderWith(t, { "ldo.sp": [100], ...runs("ldo.tr", 30, 60), ...runs("ldo.mt", 30, 200), "ldo.mt3": [40, 500], ...runs("tb_a.tr", 12, 50), ...Object.fromEntries(Array.from({ length: 24 }, (_, k) => [`x${k}.raw`, [50]])) });
  const { own, others, more } = await resultsOf(at("ldo.sp"), [at("ldo.sp")]);
  assert.deepEqual(own, [one("ldo.mt3", 500, false), { from: "ldo.tr0", to: "ldo.tr29", count: 30, size: 39, isOld: false }, { from: "ldo.mt0", to: "ldo.mt29", count: 29, size: 39, isOld: true }]); // (one run was made again)
  assert.deepEqual([others.length, others[0], more], [20, { from: "tb_a.tr0", to: "tb_a.tr11", count: 12 }, 5]);
});
