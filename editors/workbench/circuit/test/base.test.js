const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Base, pick, statementsOf, withStatements } = require("../base");
const { stampOf } = require("../files");
const { Origins, originsIn, originsSince } = require("../origin");

const WAS = `** Generated for: hspiceD
** Generated on: Mar  3 10:12:45 2025
** Design library name: comp_lib
** Design cell name: top
** Design view name: schematic
.PARAM vdd=0.9
.TEMP 27

** Library name: comp_lib
** Cell name: buf
** View name: schematic
.subckt buf in out vdd vss
m0 out in vss vss nch l=30e-9
+ w=1e-6
* a comment in it
+ m=1
m1 out in vdd vdd pch l=30e-9 w=2e-6 m=1
.ends buf

** Library name: comp_lib
** Cell name: top
** View name: schematic
xi0 a b vdd! 0 buf
c0 b 0 1e-15
v0 vdd! 0 DC=vdd
.END
`;
const change = (text, ...all) =>
  all.reduce((one, [from, to]) => {
    assert.ok(one.includes(from), from);
    return one.replace(from, to);
  }, text);

const into = (old, now, wanted) => withStatements(old, pick(now, wanted));
const done = async (base, file, ...wanted) =>
  base.done(file, await base.pick(file, wanted, await stampOf(file)));

test("statements of the new text take the place of the old ones", () => {
  const now = change(
    WAS,
    ["+ w=1e-6\n", "+ w=3e-6\n"],
    [
      "m1 out in vdd vdd pch l=30e-9 w=2e-6 m=1\n",
      "m1 out in vdd vdd pch l=30e-9 w=2e-6 m=1\nc5 out vss 5e-15\n",
    ],
    ["c0 b 0 1e-15\n", ""],
    ["v0 vdd!", "r7 b 0 1000\nv0 vdd!"],
    [".TEMP 27", ".TEMP 85"],
  );
  const all = [
    ["buf", "m0"],
    ["buf", "c5"],
    ["", "c0"],
    ["", "r7"],
  ].map(([cell, element]) => ({ cell, element }));
  const text = into(WAS, now, all);
  assert.equal(
    text,
    change(
      WAS,
      ["+ w=1e-6\n", "+ w=3e-6\n"],
      [".ends buf", "c5 out vss 5e-15\n.ends buf"],
      ["c0 b 0 1e-15\n", ""],
      ["v0 vdd! 0 DC=vdd\n", "v0 vdd! 0 DC=vdd\nr7 b 0 1000\n"],
    ),
  ); // (.TEMP is no element)
  assert.equal(into(WAS, now, all.slice(0, 1)), change(WAS, ["+ w=1e-6\n", "+ w=3e-6\n"]));
});

test("an element with another name, and one in capitals", () => {
  const now = change(WAS, ["c0 b 0 1e-15", "cload b 0 2e-15"]);
  assert.equal(into(WAS, now, [{ cell: "", element: "CLOAD", was: "C0" }]), now);
});

test("an element that is gone, and another one has its name now", () => {
  const now = change(WAS, ["m1 out in vdd vdd pch l=30e-9 w=2e-6 m=1\n", ""], ["m0 out", "m1 out"]);
  assert.equal(
    into(WAS, now, [
      { cell: "buf", element: "m1", was: "m0" },
      { cell: "buf", element: "m1", isGone: true },
    ]),
    now,
  );
});

test("the nets keep the names of the text that a statement goes into", () => {
  const lines = (text, ...nets) =>
    pick(text, [{ cell: "", element: text.split(" ")[0], nets }])[0].lines.join("\n");
  assert.equal(
    lines(
      "mm7 tail clk Net1 0 nch l=30e-9 w=tail",
      ["tail", "net1"],
      ["clk", "clk"],
      ["net1", "net7"],
      ["0", "0"],
    ),
    "mm7 net1 clk net7 0 nch l=30e-9 w=tail",
  ); // (w is a parameter)
  assert.equal(
    lines("e1 a 0\n* a is b\n+ VCVS a b 2 max=1", ["a", "b"], ["0", "0"], ["a", "b"], ["b", "a"]),
    "e1 b 0\n* a is b\n+ VCVS b a 2 max=1",
  );
  assert.equal(lines("c0 a b 1e-15"), "c0 a b 1e-15");
});

test("a cell whose name is in the next line", () => {
  const [was, now] = [WAS, change(WAS, ["+ w=1e-6\n", "+ w=3e-6\n"])].map((text) =>
    text.replace(".subckt buf in", ".subckt\n+ buf in"),
  );
  assert.equal(into(was, now, [{ cell: "buf", element: "m0" }]), now);
});

test("the beginning of a cell is a statement, too, and the commands of the top level are found", () => {
  const was = change(
    WAS,
    [".subckt buf in out vdd vss\n", ".subckt buf in out\n+ vdd vss\n+ wn=1u\n"],
    [".PARAM vdd=0.9", ".PARAM vdd=0.9\n+ wn=2u"],
  );
  const { at, commands } = statementsOf(was, new Set(["", "buf"]));
  const now = change(was, ["+ wn=1u\n", "+ wn=3u\n"], ["+ w=1e-6\n", "+ w=3e-6\n"]);
  assert.equal(was.slice(...at.get("buf .subckt")), ".subckt buf in out\n+ vdd vss\n+ wn=1u\n");
  assert.equal(
    into(was, now, [{ cell: "buf", element: ".subckt" }]),
    change(was, ["+ wn=1u\n", "+ wn=3u\n"]),
  );
  assert.deepEqual(
    commands.map((place) => was.slice(...place)),
    [".PARAM vdd=0.9\n+ wn=2u\n", ".TEMP 27\n"],
  );
});

test("a cell that the old text does not have", () => {
  assert.equal(
    into(WAS, WAS.replace(/\bbuf\b/g, "other"), [{ cell: "other", element: "m9" }]),
    WAS,
  ); // (nothing of it is new)
  assert.equal(
    into(WAS, `${WAS}.subckt other a b\nr1 a b 1\n.ends\n`, [{ cell: "other", element: "r1" }]),
    undefined,
  );
});

async function start(t, text = WAS, rest = 5) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "base-"));
  const file = path.join(folder, "netlist");
  const kept = path.join(folder, "kept");
  t.after(() => fs.rmSync(folder, { recursive: true }));
  let time = Date.parse("Mar  3 10:12:50 2025");
  const write = (next, at = (time += 60000)) => {
    fs.writeFileSync(file, next);
    fs.utimesSync(file, new Date(at), new Date(at));
  };
  write(text, time);
  const base = new Base(kept, rest);
  const brief = ({ made, isSure, isSame, isUnknown } = {}) =>
    isUnknown ? "unknown" : made === undefined ? undefined : [made.slice(7, 15), isSure, isSame];
  return { folder, file, kept, write, base, is: async (one = base) => brief(await one.of(file)) };
}

test("what Virtuoso wrote is kept while the netlist is changed", async (t) => {
  const { file, kept, write, base, is } = await start(t);
  assert.deepEqual(await is(), ["10:12:45", true, true]);
  const now = change(WAS, ["+ w=1e-6\n", "+ w=3e-6\n"], ["c0 b 0 1e-15", "c0 b 0 2e-15"]);
  write(now);
  assert.deepEqual(await is(), ["10:12:45", true, false]);
  assert.deepEqual(await is(new Base(kept)), ["10:12:45", true, false]); // (the next session)
  assert.equal(await base.text(file), WAS);
  // one of the two changes has come into the schematic
  assert.equal(await done(base, file, { cell: "buf", element: "m0" }), true);
  assert.equal(await base.text(file), change(WAS, ["+ w=1e-6\n", "+ w=3e-6\n"]));
  await done(base, file, { cell: "", element: "c0" });
  assert.deepEqual(await is(), ["10:12:45", true, true]);
  // the one that was changed back
  write(WAS);
  assert.deepEqual(await is(), ["10:12:45", true, false]);
  await base.take(file, undefined, true);
  assert.deepEqual(await is(), ["10:12:45", true, true]);
  assert.equal(fs.statSync(path.join(kept, fs.readdirSync(kept)[0])).mode & 0o777, 0o600);
});

test("windows that keep the same netlist at the same time", async (t) => {
  const { file, kept } = await start(t);
  // (as on two machines, the number of the process can be the same)
  const windows = Array.from({ length: 8 }, () => new Base(kept, 0));
  await Promise.all(windows.map((one) => one.take(file, WAS, true)));
  for (const one of windows) assert.equal(await one.text(file), WAS);
  assert.equal(fs.readdirSync(kept).length, 1);
});

test("the netlist is changed once more before a change is noted", async (t) => {
  const { file, write, base, is } = await start(t);
  const load = (value) => change(WAS, ["c0 b 0 1e-15", `c0 b 0 ${value}`]);
  const c0 = [{ cell: "", element: "c0" }];
  await is();
  write(load("2e-15"));
  const { stamp } = await base.of(file);
  const first = await base.pick(file, c0, stamp);
  write(load("3e-15"));
  // (nobody knows if the schematic has this one)
  assert.equal(await base.pick(file, c0, stamp), undefined);
  // what stands in a schematic that is not saved: one after the other
  assert.equal(await base.text(file, [first]), load("2e-15"));
  assert.equal(
    await base.text(file, [first, await base.pick(file, c0, await stampOf(file))]),
    load("3e-15"),
  );
  assert.equal(await base.text(file), WAS);
  await base.done(file, first);
  assert.equal(await base.text(file), load("2e-15"));
});

test("a new netlist of Virtuoso takes the place of the old one", async (t) => {
  const { file, write, base, is } = await start(t);
  const next = change(WAS, ["10:12:45", "10:20:00"], ["w=2e-6", "w=4e-6"]);
  await is();
  write(next, Date.parse("Mar  3 10:20:01 2025"));
  assert.deepEqual(await is(), ["10:20:00", true, true]);
  assert.equal(await base.text(file), next);
});

// What was changed here when Virtuoso wrote the next netlist over it: [[the time of Virtuoso, as it
// wrote it, as it was here last]]
const LATER = (text, time = "10:20:00") => change(text, ["10:12:45", time]);
const leftOf = async (base, file) =>
  (await base.left(file)).map(({ made, was, own }) => [made.slice(7, 15), was, own]);
test("what was changed in a netlist stays known when Virtuoso writes the next one over it", async (t) => {
  const { file, kept, write, base, is } = await start(t);
  const own = change(WAS, ["c0 b 0 1e-15", "c0 b 0 2e-15"]);
  const next = LATER(change(WAS, ["w=2e-6", "w=4e-6"]));
  await is();
  assert.deepEqual(await base.left(file), []);
  write(own);
  await is();
  write(next, Date.parse("Mar  3 10:20:01 2025"));
  assert.deepEqual(
    [await is(), (await base.text(file)) === next],
    [["10:20:00", true, true], true],
  );
  assert.deepEqual(await leftOf(base, file), [["10:12:45", WAS, own]]);
  // (the next session)
  assert.deepEqual(await leftOf(new Base(kept), file), [["10:12:45", WAS, own]]);
  // one that nobody has changed is not missed, and the next ones change nothing of that
  write(LATER(WAS, "10:30:00"), Date.parse("Mar  3 10:30:01 2025"));
  await is();
  assert.deepEqual(await leftOf(base, file), [["10:12:45", WAS, own]]);
  await base.settle(file, "Mar  3 10:12:45 2025");
  assert.deepEqual(await base.left(file), []);
});

test("what was changed in one design is not missed in another one, which Virtuoso writes into the same file", async (t) => {
  const { file, write, base, is } = await start(t);
  const named = (text, name) => text.replace("\n", `\n* Design cell name: ${name}\n`);
  const own = change(named(WAS, "amp"), ["c0 b 0 1e-15", "c0 b 0 2e-15"]);
  write(named(WAS, "amp"));
  await is();
  write(own);
  await is();
  write(LATER(named(WAS, "ldo")), Date.parse("Mar  3 10:20:01 2025"));
  await is();
  assert.deepEqual(await base.left(file), []);
  write(LATER(named(WAS, "amp"), "10:30:00"), Date.parse("Mar  3 10:30:01 2025"));
  await is();
  assert.deepEqual(await leftOf(base, file), [["10:12:45", named(WAS, "amp"), own]]);
});

test("whoever goes back to an earlier netlist finds what was changed in it", async (t) => {
  const { file, write, base, is } = await start(t);
  const own = change(WAS, ["c0 b 0 1e-15", "c0 b 0 2e-15"]);
  const next = LATER(WAS);
  const more = change(next, ["w=2e-6", "w=4e-6"]);
  await is();
  write(own);
  await is();
  write(next, Date.parse("Mar  3 10:20:01 2025"));
  await is();
  write(more);
  assert.deepEqual(await is(), ["10:20:00", true, false]);
  write(own);
  assert.deepEqual(
    [await is(), (await base.text(file)) === WAS],
    [["10:12:45", true, false], true],
  );
  assert.deepEqual(await base.left(file), []); // (they have left what came after it)
  write(more);
  assert.deepEqual(
    [await is(), (await base.text(file)) === next],
    [["10:20:00", true, false], true],
  );
  assert.deepEqual(await leftOf(base, file), [["10:12:45", WAS, own]]);
  // from there Virtuoso writes the next one: only what was there last is missing, and what was
  // before it
  write(own);
  await is();
  write(LATER(WAS, "10:40:00"), Date.parse("Mar  3 10:40:01 2025"));
  await is();
  assert.deepEqual(await leftOf(base, file), [["10:12:45", WAS, own]]);
});

test("the next netlist of a design in a file of its own", async (t) => {
  const { folder, file, write, base, is } = await start(t);
  const own = change(WAS, ["c0 b 0 1e-15", "c0 b 0 2e-15"]);
  const next = path.join(folder, "netlist-1");
  await is();
  fs.writeFileSync(next, LATER(WAS));
  await base.written(next, 5, file);
  assert.deepEqual(await base.left(next), []); // (nothing was changed in the one before)
  write(own);
  await is();
  fs.writeFileSync(next, LATER(WAS, "10:30:00"));
  await base.written(next, 6, file);
  assert.deepEqual(
    [await leftOf(base, next), await base.left(file)],
    [[["10:12:45", WAS, own]], []],
  );
  assert.deepEqual(await is(), ["10:12:45", true, false]);
});

test("a netlist that this program has written as Virtuoso gave it", async (t) => {
  const { file, write, base, is } = await start(t, WAS, 60000);
  const now = Math.floor(Date.now() / 1000);
  // (it says another time than the clock here: Virtuoso runs in another time zone)
  const after = change(WAS, ["c0 b 0 1e-15", "c0 b 0 2e-15"]);
  write(WAS, now * 1000);
  base.written(file, now - 5);
  // (nobody waits until it is at rest)
  assert.deepEqual([await is(), await base.writtenAt(file)], [["10:12:45", true, true], now - 5]);
  write(after, (now + 1) * 1000);
  assert.deepEqual([await is(), await base.writtenAt(file)], [["10:12:45", true, false], now - 5]);
  await done(base, file, { cell: "", element: "c0" });
  assert.deepEqual([await is(), await base.writtenAt(file)], [["10:12:45", true, true], now - 5]);
  // the next one is from here: the older one of both times counts, that in the text and that of the
  // file
  const next = change(WAS, ["Mar  3 10:12:45 2025", "Mar  4 10:12:45 2025"]);
  const at = Date.parse("Mar  4 10:12:45 2025");
  write(next, at + 86400000);
  assert.equal(await base.writtenAt(file), now - 5); // (nobody has looked at it yet)
  await is();
  assert.equal(await base.writtenAt(file), at / 1000);
  write(next, at - 3600000);
  assert.equal(await base.writtenAt(file), at / 1000 - 3600);
  write("r1 a b 1\n");
  await is();
  assert.equal(await base.writtenAt(file), undefined);
});

test("a netlist that is too large to be kept: when Virtuoso wrote it is known", async (t) => {
  const { file, kept, write, base, is } = await start(t);
  const now = Math.floor(Date.now() / 1000);
  const written = () => base.writtenAt(file);
  const large = (text) => {
    write(text, now * 1000);
    fs.truncateSync(file, 64 * 2 ** 20 + 1);
    fs.utimesSync(file, now, now);
  };
  large(WAS);
  await base.written(file, now - 5);
  const { made, isUnknown, time } = await base.of(file);
  assert.deepEqual(
    [made, isUnknown, time, await written(), await base.wrote(file, WAS)],
    [undefined, undefined, now - 5, now - 5, undefined],
  );
  assert.ok(fs.statSync(path.join(kept, fs.readdirSync(kept)[0])).size < 1000);
  // it was made smaller: from now on it is compared with what it is
  write(WAS, now * 1000);
  assert.deepEqual(
    [await is(), (await base.text(file)) === WAS, await written()],
    [["10:12:45", false, true], true, now - 5],
  );
  // another one, which is not from the button
  large(change(WAS, ["10:12:45", "10:20:00"]));
  assert.deepEqual(
    [await base.of(file), await written()],
    [undefined, Date.parse("Mar  3 10:20:00 2025") / 1000],
  );
});

test("a netlist that was changed before it was seen", async (t) => {
  const { file, write, base, is } = await start(t);
  write(WAS, Date.parse("Mar  5 09:00:00 2025"));
  assert.deepEqual(await is(), ["10:12:45", false, true]);
  // the designer has the one that Virtuoso wrote
  await base.take(file, change(WAS, ["w=2e-6", "w=9e-6"]), true);
  assert.deepEqual(await is(), ["10:12:45", true, false]);
});

test("half a netlist is not kept", async (t) => {
  const { file, write, base } = await start(t, WAS.slice(0, 500), 60);
  write(WAS.slice(0, 500), Date.now());
  const asked = base.of(file);
  await new Promise((done) => setTimeout(done, 20));
  write(WAS.slice(0, 700), Date.now());
  await new Promise((done) => setTimeout(done, 60));
  write(WAS, Date.now());
  assert.equal((await asked).isSame, true);
  assert.equal(await base.text(file), WAS);
});

test("another window has kept something new", async (t) => {
  const { file, kept, write, is } = await start(t);
  const other = new Base(kept);
  await is();
  write(change(WAS, ["c0 b 0 1e-15", "c0 b 0 2e-15"]));
  assert.deepEqual(
    [await is(), await is(other)],
    [
      ["10:12:45", true, false],
      ["10:12:45", true, false],
    ],
  );
  // (the time of a file has only milliseconds on some disks)
  await new Promise((done) => setTimeout(done, 15));
  await done(other, file, { cell: "", element: "c0" });
  assert.deepEqual(await is(), ["10:12:45", true, true]);
});

test("a whole netlist that is at rest is kept at once: who changes it then has seen it", async (t) => {
  const { file, write, base } = await start(t, WAS, 300);
  const now = change(WAS, ["c0 b 0 1e-15", "c0 b 0 2e-15"]);
  write(WAS, Date.now() - 1000);
  const first = await base.of(file);
  write(now, Date.now());
  assert.deepEqual(
    [first.isSame, (await base.of(file)).isSame, await base.text(file)],
    [true, false, WAS],
  );
});

test("netlists that do not say when they were written, or by whom", async (t) => {
  const { file, write, base, is } = await start(t, WAS.replace(/^\*\* Generated.*\n/gm, ""));
  assert.equal(await is(), "unknown");
  await base.take(file, WAS, true);
  assert.deepEqual(await is(), ["", true, false]);
  write("* made by hand\nr1 a b 1k\n");
  assert.equal(await is(), undefined);
});

test("only the last netlists are kept", async (t) => {
  const { folder, kept, base } = await start(t);
  for (let k = 0; k < 43; k++) {
    const file = path.join(folder, `n${k}`);
    fs.writeFileSync(file, WAS);
    fs.utimesSync(file, new Date("2025-03-03"), new Date("2025-03-03"));
    await base.of(file);
  }
  assert.equal(fs.readdirSync(kept).length, 40);
});
test("only a few earlier ones of a netlist are kept, and they go with it", async (t) => {
  const { folder, file, kept, write, base } = await start(t);
  const own = change(WAS, ["c0 b 0 1e-15", "c0 b 0 2e-15"]);
  const time = (k) => `10:${20 + k}:00`;
  for (let k = 0; k < 7; k++) {
    for (const text of [WAS, own]) {
      write(LATER(text, time(k)), Date.parse(`Mar  3 ${time(k)} 2025`) + (text === own ? 5000 : 0));
      await base.of(file);
    }
  }
  assert.deepEqual(
    (await leftOf(base, file)).map(([at]) => at),
    [5, 4, 3, 2].map(time),
  );
  for (const name of fs.readdirSync(kept)) {
    fs.utimesSync(path.join(kept, name), new Date("2025-03-03"), new Date("2025-03-03"));
  }
  for (let k = 0; k < 40; k++) {
    const other = path.join(folder, `n${k}`);
    fs.writeFileSync(other, WAS);
    fs.utimesSync(other, new Date("2025-03-03"), new Date("2025-03-03"));
    await base.of(other);
  }
  assert.deepEqual([fs.readdirSync(kept).length, await base.left(file)], [40, []]);
});

// ------------------------------------------------------------- from which schematic a cell is
// (../origin.js)

const told = ({ cells, top }) => [
  ...cells.map(({ name, line, cell }) => `${name} ${line} ${cell}`),
  top && top.cell,
];
const KEEPER = ".subckt keeper a y\nr0 a y 1e3\n.ends keeper\n";
const FIRST = ".subckt buf in out vdd vss";
test("a new cell between the comments of another one and its .subckt is not that one", () => {
  assert.deepEqual(told(originsIn(WAS)), ["buf 12 buf", "top"]);
  const now = WAS.replace(FIRST, KEEPER + FIRST);
  assert.deepEqual(told(originsIn(now)), ["keeper 12 buf", "top"]); // (what its comments say)
  assert.deepEqual(told(originsSince(now, WAS)), ["buf 15 buf", "top"]);
  // another name of the cell: the comments are still its own; and a cell of another netlist brings
  // its comments with it
  assert.deepEqual(told(originsSince(WAS.replace(FIRST, ".SUBCKT Buf2 in out vdd vss"), WAS)), [
    "Buf2 12 buf",
    "top",
  ]);
  assert.deepEqual(
    told(
      originsSince(
        WAS.replace(
          "** Library name: comp_lib\n** Cell name: buf",
          `** Library name: other\n** Cell name: keeper_v2\n** View name: schematic\n${KEEPER}** Library name: comp_lib\n** Cell name: buf`,
        ),
        WAS,
      ),
    ),
    ["keeper 12 keeper_v2", "buf 18 buf", "top"],
  );
});
test("a CDL export, and lines that end as Windows writes them", () => {
  const cdl = `* Library Name: comp_lib\n* Cell Name:    comp\n* View Name:    schematic\n${"*".repeat(72)}\n\n.SUBCKT comp a y vdd vss\n*.PININFO a:I y:O\nMM0 y a vss vss nch W=1u L=30n\n.ENDS\n`;
  const long = WAS.replace(".subckt buf in", ".subckt\n+ buf in");
  for (const [text, all] of [
    [cdl, ["comp 6 comp", undefined]],
    [WAS, ["buf 12 buf", "top"]],
    [long, ["buf 12 buf", "top"]],
  ]) {
    for (const end of ["\n", "\r\n"]) {
      assert.deepEqual(told(originsIn(text.replace(/\n/g, end))), all, JSON.stringify(end));
    }
  }
});
test("the netlist of Virtuoso says it, as soon as it is known", async (t) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "origin-"));
  const file = path.join(folder, "netlist");
  const base = new Base(path.join(folder, "kept"), 0);
  const origins = new Origins(base);
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(file, WAS);
  assert.deepEqual(told(await origins.of(file)), ["buf 12 buf", "top"]); // (nothing is kept yet)
  await base.of(file);
  fs.writeFileSync(file, WAS.replace(FIRST, KEEPER + FIRST));
  assert.deepEqual(
    [told(await origins.of(file)), (await origins.at(file, 15)).cell, await origins.at(file, 12)],
    [["buf 15 buf", "top"], "buf", undefined],
  );
  // Virtuoso writes another one: what was kept is not asked
  fs.writeFileSync(
    file,
    WAS.replace("Mar  3", "Mar  4").replace("** Cell name: buf", "** Cell name: buf_b"),
  );
  assert.deepEqual(told(await origins.of(file)), ["buf 12 buf_b", "top"]);
});
