const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { spotOf, cellsOf, Completer } = require("../complete");
const { circuitOf, tool } = require("./circuit");

const EXAMPLE = path.join(__dirname, "../../circuit/example/ldo.sp");
const text = fs.readFileSync(EXAMPLE, "utf8");

test("the cells of a text", () => {
  const all = cellsOf(
    ".subckt a x y\n* note\n+ z w = 1u l=2 $ c\nm1 x y z 0 nch\n.ends\n.SUBCKT B\nx1 1 2 3 a\n.ENDS B\n.subckt open p",
  );
  assert.deepEqual(
    all.map(({ cell, ports, defaults, from, to }) => [
      cell,
      ports.flat().join(" "),
      defaults,
      from,
      to,
    ]),
    [
      ["a", "x y z", { w: "1u", l: "2" }, 0, 4],
      ["B", "", {}, 5, 7],
      ["open", "p", {}, 8, 9],
    ],
  );
});

test("a cell whose name is in the next line, and formulas with blanks", () => {
  const text =
    ".subckt\n+ inv a y\nM1 y a 0 0 nch\n.ends\n.subckt buf a y w = '2*l + 1u' l=1u r=\"a==b ? 1 : 2\"\nX1 a mid inv w='w * 2'\nX2 mid y \n.ends";
  const all = cellsOf(text);
  assert.deepEqual(
    all.map(({ cell, ports, defaults, from, to }) => [
      cell,
      ports.flat().join(" "),
      defaults,
      from,
      to,
    ]),
    [
      ["inv", "a y", {}, 0, 3],
      ["buf", "a y", { w: "'2*l + 1u'", l: "1u", r: '"a==b ? 1 : 2"' }, 4, 7],
    ],
  );
  assert.match(
    spotOf(text, text.indexOf("M1 y")).facts,
    /^The cursor is in this cell:\n\.subckt inv a y\n/,
  );
  assert.match(
    spotOf(text, text.indexOf("X2 mid y") + 9).facts,
    /^The cursor is in this cell:\n\.subckt buf a y w='2\*l \+ 1u' l=1u r="a==b \? 1 : 2"\n/,
  );
  // the nets of a long cell are not the words of its formulas
  assert.match(
    spotOf("X1 a b ", 7, {
      ports: [
        {
          cell: "buf",
          ports: [
            ["a", "in"],
            ["y", "out"],
          ],
          defaults: { w: "2*l + 1u", l: "1u" },
        },
      ],
    }).facts,
    /in order:\n\.subckt buf a y w='2\*l \+ 1u' l=1u \$ in: a; out: y$/,
  ); // (the engine tells a formula without its quotes)
  const long = [
    ".subckt big in out",
    ...Array.from({ length: 900 }, (_, k) => `X${k} n${k} out inv w='w * 2 + ${k}'`),
    "X1000 ",
    ".ends",
  ].join("\n");
  assert.match(
    spotOf(long, long.indexOf("X1000 ") + 6).facts,
    /Nets of this cell: n0 out n1 n2 n3 /,
  );
});

test("what is told about a place", () => {
  const at = text.indexOf("MPD out pdb");
  const { before, after, facts, cells } = spotOf(text, at);
  assert.equal(before + after, text.slice(0, at + 3000));
  assert.match(
    facts,
    /^The cursor is in this cell:\n\.subckt error_amp inp inn out vbn pd vdd vss\n\nCells of the netlist, with their ports in order:\n/,
  );
  assert.match(facts, /\n\.subckt inv a y vdd vss wn=1u wp=2u\n/);
  assert.equal(cells.inv, 4);
  assert.equal(cells.error_amp, undefined);
  assert.match(spotOf(text, text.length).facts, /^The cursor is in no cell/);
  // the cell whose name is begun comes first
  assert.match(
    spotOf(`${text}\nX9 a b c d nan`, text.length + 15).facts,
    /in order:\n\.subckt nand2 /,
  );
});

test("a long cell, and a long file with Windows line ends", () => {
  const filler = Array.from(
    { length: 900 },
    (_, k) => `mm${k} n${k} g${k % 7} vss vss nch w=1u l=30n`,
  );
  const long = [
    "* title",
    ".subckt big in out vss",
    ...filler,
    "xi1 n1 ",
    ...filler,
    ".ends big",
  ].join("\r\n");
  const at = long.indexOf("xi1 n1 ") + 7;
  const { before, after, facts } = spotOf(long, at);
  assert.ok(
    before.length < 9001 &&
      before.length > 8900 &&
      /^mm\d/.test(before) &&
      before.endsWith("xi1 n1 "),
    JSON.stringify(before.slice(0, 40)),
  );
  assert.equal(after.length, 3000);
  assert.match(facts, /\.subckt big in out vss\n\nNets of this cell: n0 g0 vss n1 g1 /);
});

test("with what the engine knows", { skip: !tool && "CIRCUIT_ENGINE is not set" }, async (t) => {
  const circuit = await circuitOf(EXAMPLE);
  t.after(() => circuit.dispose());
  const [ports, { rows: models }, { params }] = await Promise.all([
    circuit.ask("ports"),
    circuit.ask("content", ""),
    circuit.ask("simulation"),
  ]);
  const { facts, cells } = spotOf("* a new file\nX1 a b ", 21, {
    ports,
    models: models.filter((one) => one.model),
    params,
  });
  assert.match(facts, /\.subckt inv a y vdd vss wn=1u wp=2u \$ in: a; out: y; supply: vdd vss/);
  assert.match(facts, /Models in use: nch \(nmos\), pch \(pmos\)/);
  assert.match(facts, /Parameters: vsup=1\.8 vref=0\.6/);
  assert.deepEqual([cells.inv, cells.ldo], [4, 5]);
});

test("the program that answers", async () => {
  const code = `let n = 0; require("readline").createInterface({ input: process.stdin }).on("line", (line) => { const q = JSON.parse(line); if (q.cancel) return process.stderr.write("stop"); if (q.before === "die") { console.error("no luck"); process.exit(1); } if (q.before !== "never") console.log(JSON.stringify({ id: q.id, text: q.before + ++n })); });`;
  const one = new Completer(() => [
    process.execPath,
    ["-e", code],
    { stdio: ["pipe", "pipe", "pipe"] },
  ]);
  const none = () => {};
  assert.deepEqual(
    await Promise.all([one.ask({ before: "a" }, none), one.ask({ before: "b" }, none)]),
    [{ text: "a1" }, { text: "b2" }],
  );
  let stop;
  const never = one.ask({ before: "never" }, (how) => (stop = how));
  stop();
  assert.deepEqual(await never, { text: "" });
  assert.deepEqual(await one.ask({ before: "die" }, none), { error: "stopno luck" });
  assert.deepEqual(await one.ask({ before: "a" }, none), { text: "a1" }); // it is started again
  one.dispose();
  const lost = new Completer(() => ["/nowhere/agent", [], { stdio: ["pipe", "pipe", "pipe"] }]);
  assert.match((await lost.ask({ before: "a" }, none)).error, /ENOENT/);
});
