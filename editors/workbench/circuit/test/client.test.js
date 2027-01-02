// The programs behind the netlists of a window (client.js), with the real engine.
//
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { it, enginesFor } = require("./asker");

const BENCH = `* a bench
.include 'cells.inc'
X1 in out vdd 0 buf
R1 out 0 10k
V1 vdd 0 1
.end
`;
const CELLS = `.model nch nmos vth0=0.4
.model pch pmos vth0=-0.4
.subckt buf a y vdd vss
M1 n a vdd vdd pch w=2u l=40n
M2 n a vss vss nch w=1u l=40n
M3 y n vdd vdd pch w=2u l=40n
M4 y n vss vss nch w=1u l=40n
.ends
`;
const QUESTIONS = [["cells"], ["children", ""], ["children", "X1"], ["checks"], ["files"]];
const ask = (engine) => Promise.all(QUESTIONS.map((question) => engine.ask(...question)));

// A folder with these files, and the engines of a window for it. `write(name, text)`; `isRunning()`
// of an engine: its program has not been ended
function bench(t, files = { "tb.sp": BENCH, "cells.inc": CELLS }) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "client-"));
  t.after(() => fs.rmSync(folder, { recursive: true }));
  const at = (name) => path.join(folder, name);
  const write = (name, text) => fs.writeFileSync(at(name), text);
  for (const [name, text] of Object.entries(files)) write(name, text);
  return { at, write, engines: enginesFor(t) };
}
const isRunning = ({ program }) => !program.process.killed;

it("a program that nobody needs any more reads the next netlist, and says what a new one says", async (t) => {
  const { at, write, engines } = bench(t);
  const first = engines.read(at("tb.sp"));
  const was = await ask(first);
  const programs = new Set([first.program]);
  let open = first;
  const states = [
    ["tb.sp", BENCH.replace("10k", "20k")],
    ["cells.inc", CELLS.replace("w=2u", "w=3u")],
    ["tb.sp", BENCH.replace("X1 in out", "X2 in out")],
    ["tb.sp", BENCH],
    ["cells.inc", CELLS],
  ];
  for (const [name, text] of states) {
    write(name, text);
    const next = engines.read(at("tb.sp"));
    const [said, still] = [await ask(next), await open.ask("children", "")];
    assert.deepEqual(said, await ask(enginesFor(t).read(at("tb.sp"))), `${name}: ${text}`);
    assert.equal(still.error, undefined); // (the one that is open goes on meanwhile)
    open.dispose();
    open = next;
    programs.add(next.program);
  }
  assert.equal(programs.size, 2); // (they take turns)
  assert.deepEqual(await ask(open), was);
  assert.deepEqual(await first.ask("cells"), { error: "the engine stopped" });
});

it("nothing is known any more of what the program was asked before", async (t) => {
  const { at, write, engines } = bench(t);
  write("was.txt", BENCH.replace("10k", "20k"));
  const first = engines.read(at("tb.sp"));
  const { cells } = await first.ask("before", at("tb.sp"), at("was.txt"));
  assert.equal(cells.length, 1);
  await first.ask("propose", at("tb.sp"), at("was.txt"));
  first.dispose();
  const next = engines.read(at("tb.sp"));
  assert.equal(next.program, first.program);
  assert.deepEqual(
    [await next.ask("was", "cells"), await next.ask("would", "cells")],
    [{ error: "no other version is open" }, { error: "nothing is proposed" }],
  );
});

it("the program tells whether a read would find something else now", async (t) => {
  const { at, write, engines } = bench(t, {
    "tb.sp": BENCH.replace("X1", ".include 'later.inc'\nX1"),
    "cells.inc": CELLS,
    "other.sp": BENCH.replace("10k", "20k"),
  });
  const engine = engines.read(at("tb.sp"));
  const isChanged = async (other) => (await engine.ask("changed", other)).changed;
  const states = [
    ["cells.inc", CELLS, false], // (it was written, but it says the same)
    ["cells.inc", CELLS.replace("w=2u", "w=3u"), true],
    ["cells.inc", CELLS, false],
    ["later.inc", "", true], // (until now the netlist lacked it)
  ];
  assert.equal(await isChanged(), false);
  for (const [name, text, is] of states) {
    write(name, text);
    assert.equal(await isChanged(), is, `${name}: ${text}`);
  }
  fs.rmSync(at("later.inc"));
  assert.equal(await isChanged(), false);
  // and the one that it is compared with
  assert.equal(await isChanged(at("other.sp")), true); // (nobody has asked for that yet)
  await engine.ask("compare", at("other.sp"));
  assert.equal(await isChanged(at("other.sp")), false);
  write("other.sp", BENCH.replace("10k", "30k"));
  assert.deepEqual([await isChanged(at("other.sp")), await isChanged()], [true, false]);
  // one that cannot be read does not know
  const gone = engines.read(at("none.sp"));
  assert.match((await gone.ask("changed")).error, /none\.sp/);
});

it("an earlier text, then the netlist itself, and other files with what it lacks", async (t) => {
  const { at, write, engines } = bench(t);
  write("old.txt", CELLS.replace("w=2u", "w=7u"));
  write("bare.sp", BENCH.replace(".include 'cells.inc'\n", ""));
  const reads = [
    [at("tb.sp"), {}, 2e-6],
    [at("tb.sp"), { texts: [[at("cells.inc"), at("old.txt")]] }, 7e-6],
    [at("tb.sp"), {}, 2e-6],
    [at("bare.sp"), { more: [at("cells.inc")] }, 2e-6],
  ];
  const programs = new Set();
  for (const [file, how, width] of reads) {
    const engine = engines.read(file, how);
    programs.add(engine.program);
    const { cells } = await engine.ask("devices", "X1", 100, 0);
    assert.equal(cells[0].devices[0].params.w, width, JSON.stringify(how));
    engine.dispose();
  }
  assert.equal(programs.size, 1);
});

it("a netlist that is not there for a moment does not cost the program what it has read before", async (t) => {
  const { at, write, engines } = bench(t);
  const first = engines.read(at("tb.sp"));
  const was = await ask(first);
  first.dispose();
  fs.rmSync(at("tb.sp"));
  const gone = engines.read(at("tb.sp"));
  assert.match((await gone.ask("cells")).error, /tb\.sp/);
  assert.match((await gone.ask("children", "")).error, /tb\.sp/); // (not what it said before)
  gone.dispose();
  write("tb.sp", BENCH);
  const back = engines.read(at("tb.sp"));
  assert.deepEqual([gone.program, back.program], [first.program, first.program]);
  assert.deepEqual(await ask(back), was);
});

it("a program ends when it would only take memory, when it has not read all yet, and with the window", async (t) => {
  const { at, engines } = bench(t, {
    "tb.sp": BENCH,
    "cells.inc": CELLS,
    "one.sp": `* one\n${CELLS}`,
  });
  const alone = engines.read(at("one.sp"));
  await ask(alone);
  alone.dispose();
  assert.equal(isRunning(alone), false); // (all of the text is in the netlist itself)
  const gone = engines.read(at("none.sp"));
  assert.match((await gone.ask("cells")).error, /none\.sp/);
  gone.dispose();
  assert.equal(isRunning(gone), false);
  const begun = engines.read(at("tb.sp"));
  begun.dispose();
  assert.equal(isRunning(begun), false); // (nobody waits for what it would read)
  const [one, two, three] = [0, 1, 2].map(() => engines.read(at("tb.sp")));
  await Promise.all([one, two, three].map(ask));
  one.dispose();
  two.dispose();
  assert.deepEqual([one, two, three].map(isRunning), [false, true, true]); // (one that waits is enough)
  engines.dispose();
  assert.deepEqual([two, three].map(isRunning), [false, false]);
  const late = engines.read(at("tb.sp"));
  await ask(late);
  late.dispose();
  assert.equal(isRunning(late), false);
});

it("a program that is still at work on a question does not hold up the next netlist", async (t) => {
  const { at, engines } = bench(t);
  const first = engines.read(at("tb.sp"));
  await first.ask("cells");
  const late = first.ask("checks");
  first.dispose();
  const second = engines.read(at("tb.sp"));
  assert.notEqual(second.program, first.program);
  assert.deepEqual(await late, { error: "the engine stopped" });
  const third = engines.read(at("tb.sp"));
  assert.equal(third.program, first.program); // (now it has the time)
  assert.equal((await third.ask("cells")).error, undefined);
});

it("a program that waits and stops: nobody hears of it, and the next netlist gets a new one", async (t) => {
  const { at, engines } = bench(t);
  const lost = [];
  const first = engines.read(at("tb.sp"), { lost: (why) => lost.push(why) });
  await ask(first);
  first.dispose();
  first.program.process.kill();
  await new Promise((done) => first.program.process.on("close", done));
  const next = engines.read(at("tb.sp"));
  assert.notEqual(next.program, first.program);
  assert.equal((await next.ask("cells")).error, undefined);
  assert.deepEqual(lost, []);
});
