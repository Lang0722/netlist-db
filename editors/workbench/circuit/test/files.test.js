// Files that another program writes anew (../files.js, `watcher`):
//   node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { watcher } = require("../files");

const REST = 250, pause = (time) => new Promise((done) => setTimeout(done, time));

// Some files that are watched. `tell(name)` is what Node says when it has looked at one, `acts` has the text of a.sp at each act
function files(t) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "circuit-files-")), at = (name) => path.join(folder, name);
  const seen = new Map(), acts = [], { watchFile, unwatchFile } = fs;
  Object.assign(fs, { watchFile: (file, _, act) => seen.set(file, act), unwatchFile: (file) => seen.delete(file) });
  for (const name of ["a.sp", "b.sp", "c.sp"]) fs.writeFileSync(at(name), "* 0\n");
  const watch = watcher(REST, () => acts.push(fs.readFileSync(at("a.sp"), "utf8")));
  t.after(() => { watch([]); Object.assign(fs, { watchFile, unwatchFile }); fs.rmSync(folder, { recursive: true }); });
  return {
    acts, watched: () => [...seen.keys()].map((file) => path.basename(file)), watch: (...names) => watch(names.map(at)),
    write: (name, text) => fs.appendFileSync(at(name), text), tell: (name) => seen.get(at(name))(fs.existsSync(at(name)) ? fs.statSync(at(name)) : { mtimeMs: 0 }),
    remove: (name) => fs.rmSync(at(name)),
  };
}

test("a netlist that is written for a while is read once, and when it is complete", async (t) => {
  const { acts, watch, write, tell } = files(t);
  watch("a.sp", "b.sp");
  for (let k = 1; k <= 8; k++) {
    write("a.sp", `* ${k}\n`);
    if (k % 3 === 1) tell("a.sp");
    await pause(REST / 2);
  }
  assert.deepEqual(acts, []);
  await pause(3 * REST);
  assert.deepEqual(acts, ["* 0\n* 1\n* 2\n* 3\n* 4\n* 5\n* 6\n* 7\n* 8\n"]);
  tell("b.sp");
  await pause(2 * REST);
  assert.equal(acts.length, 2);
});

test("a file that is gone is waited for", async (t) => {
  const { acts, watch, write, tell, remove } = files(t);
  watch("a.sp");
  remove("a.sp");
  tell("a.sp");
  await pause(2 * REST);
  assert.deepEqual(acts, []);
  write("a.sp", "* another\n");
  tell("a.sp");
  await pause(2 * REST);
  assert.deepEqual(acts, ["* another\n"]);
});

test("the files that are watched change: a change that is waited for is not lost, unless all of them are others", async (t) => {
  const { acts, watch, watched, tell } = files(t);
  watch("a.sp", "b.sp");
  tell("b.sp");
  watch("b.sp", "c.sp");
  assert.deepEqual(watched(), ["b.sp", "c.sp"]);
  await pause(3 * REST);
  assert.equal(acts.length, 1);
  tell("b.sp");
  watch("a.sp");
  assert.deepEqual(watched(), ["a.sp"]);
  await pause(3 * REST);
  assert.equal(acts.length, 1);
});
