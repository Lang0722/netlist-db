// Files that another program writes anew, and a new text for a file, or for several (../files.js, `watcher`, `replace` and `replaceAll`):
//   node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { isLocked, replace, replaceAll, watcher } = require("../files");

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

test("a file gets a new text in one step, and stays what it was", async (t) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "circuit-files-")), at = (name) => path.join(folder, name), textOf = (name) => fs.readFileSync(at(name), "utf8"), idOf = (name) => fs.statSync(at(name)).ino;
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(at("own.sp"), "* was\n", { mode: 0o640 });
  fs.writeFileSync(at("two.sp"), "* was\n");
  fs.linkSync(at("two.sp"), at("other.sp"));
  fs.symlinkSync("own.sp", at("link.sp"));
  const two = idOf("two.sp"), own = fs.openSync(at("own.sp"), "r");
  await replace(at("link.sp"), Buffer.from("* now\n"));
  assert.deepEqual([textOf("own.sp"), fs.lstatSync(at("link.sp")).isSymbolicLink(), fs.statSync(at("own.sp")).mode & 0o777], ["* now\n", true, 0o640]);
  assert.equal(fs.readFileSync(own, "utf8"), "* was\n"); // (who reads it at that moment has all of the old one)
  fs.closeSync(own);
  await replace(at("two.sp"), "* now\n"); // (it has another name: both of them go on as the same file)
  assert.deepEqual([textOf("other.sp"), idOf("two.sp"), idOf("other.sp")], ["* now\n", two, two]);
  await replace(at("parts/new/amp.inc"), "* new\n");
  assert.equal(textOf("parts/new/amp.inc"), "* new\n");
  assert.deepEqual(fs.readdirSync(folder).sort(), ["link.sp", "other.sp", "own.sp", "parts", "two.sp"]);
  assert.deepEqual(fs.readdirSync(at("parts/new")), ["amp.inc"]);
  await assert.rejects(replace(at("parts"), "* no\n")); // (a folder)
  assert.deepEqual([fs.readdirSync(at("parts")), fs.readdirSync(folder).length], [["new"], 5]);
  fs.chmodSync(at("own.sp"), 0o440);
  assert.deepEqual([await isLocked(at("own.sp")), await isLocked(at("two.sp")), await isLocked(at("none.sp"))], [true, false, false]);
});

test("several files get their new texts, or none of them", async (t) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "circuit-files-")), at = (name) => path.join(folder, name), textOf = (name) => fs.readFileSync(at(name), "utf8"), texts = { [at("tb.sp")]: "* now\n", [at("parts/amp.inc")]: "* new\n" };
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(at("tb.sp"), "* was\n");
  fs.mkdirSync(at("bias.inc/old"), { recursive: true });
  await assert.rejects(replaceAll({ ...texts, [at("bias.inc")]: "* no\n" }), { code: "EISDIR" }); // (a folder has the name of the last one)
  assert.deepEqual([textOf("tb.sp"), fs.readdirSync(at("parts")), fs.readdirSync(folder).sort()], ["* was\n", [], ["bias.inc", "parts", "tb.sp"]]);
  await replaceAll(texts);
  assert.deepEqual([textOf("tb.sp"), textOf("parts/amp.inc")], ["* now\n", "* new\n"]);
});
