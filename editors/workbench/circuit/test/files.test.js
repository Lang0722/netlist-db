// Files that another program writes anew, a new text for a file, or for several, and which texts
// are netlists (../files.js, `watcher`, `nearFirst`, `replace`, `replaceAll` and `isNewNetlist`):
//   node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { isLocked, isNewNetlist, nearFirst, replace, replaceAll, watcher } = require("../files");

const REST = 250;
const pause = (time) => new Promise((done) => setTimeout(done, time));

// Some files that are watched. `tell(name)` is what Node says when it has looked at one, `acts` has
// the text of a.sp at each act
function files(t) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "circuit-files-"));
  const at = (name) => path.join(folder, name);
  const seen = new Map();
  const acts = [];
  const { watchFile, unwatchFile } = fs;
  Object.assign(fs, {
    watchFile: (file, _, act) => seen.set(file, act),
    unwatchFile: (file) => seen.delete(file),
  });
  for (const name of ["a.sp", "b.sp", "c.sp"]) fs.writeFileSync(at(name), "* 0\n");
  const watch = watcher(REST, () => acts.push(fs.readFileSync(at("a.sp"), "utf8")));
  t.after(() => {
    watch([]);
    Object.assign(fs, { watchFile, unwatchFile });
    fs.rmSync(folder, { recursive: true });
  });
  return {
    acts,
    watched: () => [...seen.keys()].map((file) => path.basename(file)),
    watch: (...names) => watch(names.map(at)),
    write: (name, text) => fs.appendFileSync(at(name), text),
    tell: (name) =>
      seen.get(at(name))(fs.existsSync(at(name)) ? fs.statSync(at(name)) : { mtimeMs: 0 }),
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

test("of very many files those near the netlist are looked at", () => {
  const far = Array.from({ length: 250 }, (_, k) => `/cad/models/m${k}.inc`);
  const near = [
    "/home/me/blocks/amp.sp",
    "/home/me/sim/a/parts.inc",
    "/home/me/sim/tb.sp",
    "/home/me/sim/b.inc",
  ];
  assert.deepEqual(nearFirst("/home/me/sim/tb.sp", [...far, ...near]), [
    "/home/me/sim/tb.sp",
    "/home/me/sim/b.inc",
    "/home/me/sim/a/parts.inc",
    "/home/me/blocks/amp.sp",
    ...far,
  ]);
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
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "circuit-files-"));
  const at = (name) => path.join(folder, name);
  const textOf = (name) => fs.readFileSync(at(name), "utf8");
  const idOf = (name) => fs.statSync(at(name)).ino;
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(at("own.sp"), "* was\n", { mode: 0o640 });
  fs.writeFileSync(at("two.sp"), "* was\n");
  fs.linkSync(at("two.sp"), at("other.sp"));
  fs.symlinkSync("own.sp", at("link.sp"));
  const two = idOf("two.sp");
  const own = fs.openSync(at("own.sp"), "r");
  await replace(at("link.sp"), Buffer.from("* now\n"));
  assert.deepEqual(
    [
      textOf("own.sp"),
      fs.lstatSync(at("link.sp")).isSymbolicLink(),
      fs.statSync(at("own.sp")).mode & 0o777,
    ],
    ["* now\n", true, 0o640],
  );
  // (who reads it at that moment has all of the old one)
  assert.equal(fs.readFileSync(own, "utf8"), "* was\n");
  fs.closeSync(own);
  // (it has another name: both of them go on as the same file)
  await replace(at("two.sp"), "* now\n");
  assert.deepEqual([textOf("other.sp"), idOf("two.sp"), idOf("other.sp")], ["* now\n", two, two]);
  await replace(at("parts/new/amp.inc"), "* new\n");
  assert.equal(textOf("parts/new/amp.inc"), "* new\n");
  assert.deepEqual(fs.readdirSync(folder).sort(), [
    "link.sp",
    "other.sp",
    "own.sp",
    "parts",
    "two.sp",
  ]);
  assert.deepEqual(fs.readdirSync(at("parts/new")), ["amp.inc"]);
  await assert.rejects(replace(at("parts"), "* no\n")); // (a folder)
  assert.deepEqual([fs.readdirSync(at("parts")), fs.readdirSync(folder).length], [["new"], 5]);
  fs.chmodSync(at("own.sp"), 0o440);
  assert.deepEqual(
    [await isLocked(at("own.sp")), await isLocked(at("two.sp")), await isLocked(at("none.sp"))],
    [true, false, false],
  );
});

test("several files get their new texts, or none of them", async (t) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "circuit-files-"));
  const at = (name) => path.join(folder, name);
  const textOf = (name) => fs.readFileSync(at(name), "utf8");
  const texts = { [at("tb.sp")]: "* now\n", [at("parts/amp.inc")]: "* new\n" };
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(at("tb.sp"), "* was\n");
  fs.mkdirSync(at("bias.inc/old"), { recursive: true });
  // (a folder has the name of the last one)
  await assert.rejects(replaceAll({ ...texts, [at("bias.inc")]: "* no\n" }), { code: "EISDIR" });
  assert.deepEqual(
    [textOf("tb.sp"), fs.readdirSync(at("parts")), fs.readdirSync(folder).sort()],
    ["* was\n", [], ["bias.inc", "parts", "tb.sp"]],
  );
  await replaceAll(texts);
  assert.deepEqual([textOf("tb.sp"), textOf("parts/amp.inc")], ["* now\n", "* new\n"]);
});

test("a new text is a netlist if it is called one, or begins like one: a script and a report can have one in them", () => {
  const AMP = ".subckt amp in out vss\nm1 out in vss vss nch w=1u l=0.1u\n.ends\n";
  const is = {
    "amp.sp": "An amplifier\nr1 a b 1k\n",
    netlist: AMP,
    "amp.inc": `\n* amp\n${AMP}`,
    "amp.txt": AMP,
  };
  const isNot = {
    "sizes.py": `import os\nNETLIST = """\n${AMP}"""\n`,
    "run.sh": `#!/bin/sh\ncat > amp.sp <<END\n${AMP}END\n`,
    "report.md": `# The amplifier\n\n\`\`\`spice\n${AMP}\`\`\`\n`,
    "notes.txt": "* meet at noon\n",
    "input.scs": "simulator lang=spectre\nr1 (a b) resistor r=1k\n",
    "amp.sp": "\x1f\x8b\x08",
  };
  assert.deepEqual(
    [is, isNot].map((all) =>
      Object.entries(all)
        .filter(([name, text]) => isNewNetlist(`/w/${name}`, text))
        .map(([name]) => name),
    ),
    [Object.keys(is), []],
  );
});
