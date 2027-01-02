const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { carry, merged } = require("../carry");
const { Engine } = require("../client");
const { it } = require("./asker");

const WAS = `** Generated for: hspiceD
** Generated on: Mar  3 10:12:45 2025
** Design library name: comp_lib
** Design cell name: top
** Design view name: schematic
.GLOBAL vdd! gnd!
.PARAM vdd=0.9 wn=1u

.TRAN 10e-12 20e-9 START=0.0
.OPTION POST=2

** Library name: comp_lib
** Cell name: amp
** View name: schematic
.subckt amp inn inp out
mm7 net1 clk gnd! gnd! nch l=30e-9 w=4e-6 m=2
mm1 net3 inp net1 gnd! nch l=60e-9 w=6e-6 m=2
mm0 out inn net1 gnd! nch l=60e-9 w=6e-6 m=2
mm5 net3 net3 vdd! vdd! pch l=30e-9 w=2e-6 m=1
mm4 out net3 vdd! vdd! pch l=30e-9 w=2e-6 m=1
vclk clk gnd! DC=1
.ends amp
** End of subcircuit definition.

** Library name: comp_lib
** Cell name: top
** View name: schematic
xi0 a b c amp
c0 c gnd! 5e-15
v0 vdd! gnd! DC=vdd
v1 a gnd! PULSE 0 900e-3 1e-9 20e-12 20e-12 480e-12 1e-9
v2 b gnd! DC=450e-3
.END
`;
const MODELS =
  ".MODEL nch NMOS LEVEL=54\n.MODEL pch PMOS LEVEL=54\n.MODEL nch_lvt NMOS LEVEL=54\n.MODEL pch_lvt PMOS LEVEL=54\n";
const change = (text, ...all) =>
  all.reduce((one, [from, to]) => {
    assert.ok(one.includes(from), from);
    return one.replace(from, to);
  }, text);
const LATER = ["10:12:45", "11:30:00"]; // Virtuoso has written it again

// `own`: what was changed here in WAS; `there`: what the designer has changed in the schematic
// meanwhile, [[a text, what takes its place]]. The answer also has `is(...all)`: whether the text
// is the new netlist with just that
async function carried(t, own, there = [], was = WAS, program = () => process.env.CIRCUIT_ENGINE) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "carry-"));
  const file = path.join(folder, "netlist");
  const next = change(was, LATER, ...there);
  const open = (texts) => new Engine(program(), file, () => {}, [], texts);
  fs.writeFileSync(file, next);
  t.after(() => fs.rmSync(folder, { recursive: true }));
  const { text, count, words, left, found } = await carry(
    file,
    { was, own: change(was, ...own) },
    open,
  );
  assert.equal(fs.readFileSync(file, "utf8"), next);
  return {
    text,
    count,
    words,
    left: left.map(
      ({ cell, element, why, words: what }) =>
        `${[cell, element, what].filter(Boolean).join(" ")}: ${why}`,
    ),
    found: found.map(({ cell, title, more }) => `${cell}: ${title}. ${more}`),
    next,
    is: (...all) => assert.equal(text, change(next, ...all)),
  };
}

it("one value that was changed here goes into the new netlist, with what the designer has done meanwhile", async (t) => {
  const own = ["gnd! nch l=30e-9 w=4e-6 m=2", "gnd! nch l=30e-9 w=8e-6 m=2"];
  const { is, count, words, left } = await carried(
    t,
    [own],
    [
      ["mm4 out net3 vdd! vdd! pch l=30e-9 w=2e-6", "mm4 out net3 vdd! vdd! pch l=30e-9 w=3e-6"],
      ["v2 b gnd! DC=450e-3\n", "v2 b gnd! DC=450e-3\nc9 b gnd! 1e-15\n"],
    ],
  );
  is(own);
  assert.deepEqual([count, words, left], [1, ["amp: mm7 W 4 → 8 µm"], []]);
});

it("changes of every kind", async (t) => {
  const own = [
    ["l=30e-9 w=4e-6 m=2\n", "l=30e-9 w=8e-6 ad=1e-12\n+ m=4 $ wider\n"],
    ["mm1 net3 inp net1 gnd! nch ", "mm1 net3 inp net1 gnd! nch_lvt "],
    ["mm5 net3 net3 vdd!", "mm5 net3 out vdd!"],
    ["mm4 out net3", "mp4 out net3"],
    ["vclk clk gnd! DC=1\n", "vclk clk gnd! DC=1\ncx out net3 2e-15\n"],
    ["c0 c gnd! 5e-15\n", ""],
    ["20e-12 20e-12 480e-12", "30e-12 20e-12 480e-12"],
    ["v2 b gnd! DC=450e-3\n", "v2 b gnd! DC=450e-3\nxi9 c q2 buf\n"],
    ["vdd=0.9 wn=1u", "vdd=1.0 wn=1u"],
    ["20e-9 START", "40e-9 START"],
    [".OPTION POST=2\n", ""],
    [".GLOBAL", ".TEMP 85\n.GLOBAL"],
  ];
  const BUF =
    ".subckt buf a y\nmm1 y a vdd! vdd! pch l=30e-9 w=900e-9\nmm0 y a gnd! gnd! nch l=30e-9 w=450e-9\n.ends buf\n";
  const was = change(WAS, [".GLOBAL", `${MODELS}.GLOBAL`]);
  const { is, count, left } = await carried(
    t,
    [
      ...own,
      [
        "** Library name: comp_lib\n** Cell name: amp",
        `${BUF}** Library name: comp_lib\n** Cell name: amp`,
      ],
    ],
    [
      [
        "mm0 out inn net1 gnd! nch l=60e-9 w=6e-6 m=2",
        "mm0 out inn net1 gnd! nch l=60e-9 w=6e-6 m=3",
      ],
    ],
    was,
  );
  is(
    ...own.slice(0, -1),
    [".TRAN 10e-12 40e-9 START=0.0\n", ".TRAN 10e-12 40e-9 START=0.0\n.TEMP 85\n"],
    [".END\n", `${BUF}\n.END\n`],
  );
  assert.deepEqual([count, left], [13, []]);
});

it("the nets have other names in the new netlist", async (t) => {
  const renamed = [
    ["mm7 net1", "mm7 net12"],
    ["inp net1", "inp net12"],
    ["inn net1", "inn net12"],
    ["mm1 net3", "mm1 net7"],
    ["mm5 net3 net3", "mm5 net7 net7"],
    ["mm4 out net3", "mm4 out net7"],
  ];
  const { is, left } = await carried(
    t,
    [
      ["mm7 net1 clk gnd! gnd! nch l=30e-9 w=4e-6", "mm7 net1 clk gnd! gnd! nch l=30e-9 w=8e-6"],
      ["mm4 out net3", "mm4 out net1"],
      [
        "vclk clk gnd! DC=1\n",
        "vclk clk gnd! DC=1\ncx out net3 2e-15\nry net3 fresh 100\nrz fresh gnd! 100\n",
      ],
    ],
    renamed,
  );
  is(
    ["l=30e-9 w=4e-6", "l=30e-9 w=8e-6"],
    ["mm4 out net7", "mm4 out net12"],
    [
      "vclk clk gnd! DC=1\n",
      "vclk clk gnd! DC=1\ncx out net7 2e-15\nry net7 fresh 100\nrz fresh gnd! 100\n",
    ],
  );
  assert.deepEqual(left, []);
});
it("a net that is new here, and the new netlist has one with its name", async (t) => {
  const own = (net) => `ry net3 ${net} 100\nrz ${net} gnd! 100\n`;
  const there = (net) => `r1 out ${net} 50\nc1 ${net} gnd! 1e-15\n`;
  const end = "vclk clk gnd! DC=1\n";
  // it is the same one when somebody has called it so, and another one when that is a name that
  // Virtuoso makes
  for (const [net, to] of [
    ["tap", "tap"],
    ["net20", "net20_2"],
  ]) {
    const { is, left } = await carried(t, [[end, end + own(net)]], [[end, end + there(net)]]);
    is([there(net), there(net) + own(to)]);
    assert.deepEqual(left, []);
  }
});
it("nets that were renamed here only keep the names of Virtuoso", async (t) => {
  const { is, count, left } = await carried(t, [
    ["mm7 net1", "mm7 tail"],
    ["inp net1", "inp tail"],
    ["inn net1", "inn tail"],
    ["mm7 tail clk gnd! gnd! nch l=30e-9 w=4e-6", "mm7 tail clk gnd! gnd! nch l=30e-9 w=8e-6"],
  ]);
  is(["l=30e-9 w=4e-6", "l=30e-9 w=8e-6"]);
  assert.deepEqual([count, left], [1, []]);
});

it("both have changed the same device", async (t) => {
  // another value of it, the same one in the same way, and the same one in another way
  const { is, count, left } = await carried(
    t,
    [
      ["nch l=30e-9 w=4e-6 m=2", "nch l=30e-9 w=8e-6 m=2"],
      [
        "mm1 net3 inp net1 gnd! nch l=60e-9 w=6e-6 m=2",
        "mm1 net3 inp net1 gnd! nch l=60e-9 w=9u m=2",
      ],
      [
        "mm0 out inn net1 gnd! nch l=60e-9 w=6e-6 m=2",
        "mm0 out inn net1 gnd! nch l=60e-9 w=9e-6 m=4",
      ],
      ["vdd=0.9 wn=1u", "vdd=1.0 wn=1u"],
    ],
    [
      ["nch l=30e-9 w=4e-6 m=2", "nch l=40e-9 w=4e-6 m=3"],
      [
        "mm1 net3 inp net1 gnd! nch l=60e-9 w=6e-6 m=2",
        "mm1 net3 inp net1 gnd! nch l=60e-9 w=9e-6 m=2",
      ],
      [
        "mm0 out inn net1 gnd! nch l=60e-9 w=6e-6 m=2",
        "mm0 out inn net1 gnd! nch l=60e-9 w=7e-6 m=2",
      ],
      ["vdd=0.9 wn=1u", "vdd=0.9 wn=2u wp=3u"],
    ],
  );
  is(
    ["nch l=40e-9 w=4e-6 m=3", "nch l=40e-9 w=8e-6 m=3"],
    ["l=60e-9 w=7e-6 m=2", "l=60e-9 w=7e-6 m=4"],
    ["vdd=0.9 wn=2u wp=3u", "vdd=1.0 wn=2u wp=3u"],
  );
  assert.deepEqual(
    [count, left],
    [3, ["amp mm0 W 6 → 9 µm: it was changed in Virtuoso, too, to W 7 µm"]],
  );
});

it("what the designer has done by hand meanwhile is not missing", async (t) => {
  const own = [
    ["l=30e-9 w=4e-6 m=2", "l=30e-9 w=8e-6 m=2"],
    ["c0 c gnd! 5e-15", "c0 c gnd! 7e-15"],
    ["v2 b gnd! DC=450e-3\n", ""],
    ["vdd=0.9", "vdd=1.0"],
  ];
  const { is, count, left } = await carried(t, own, [
    ...own,
    ["l=30e-9 w=8e-6 m=2", "w=8u l=30n m=2"],
  ]);
  is();
  assert.deepEqual([count, left], [0, []]);
});

it("what has no place in the new netlist is told", async (t) => {
  const own = [
    ["l=30e-9 w=4e-6 m=2", "l=30e-9 w=8e-6 m=2"],
    ["mm5 net3 net3 vdd! vdd! pch l=30e-9 w=2e-6", "mm5 net3 net3 vdd! vdd! pch l=30e-9 w=5e-6"],
    ["mm4 out net3 vdd! vdd! pch l=30e-9 w=2e-6 m=1\n", ""],
    ["vclk clk gnd! DC=1\n", "vclk clk gnd! DC=1\ncx out clk 2e-15\n"],
    ["v2 b gnd! DC=450e-3\n", "v2 b gnd! DC=450e-3\nc9 b gnd! 1e-15\n"],
  ];
  const { is, count, left } = await carried(t, own, [
    ["mm5 net3 net3 vdd! vdd! pch l=30e-9 w=2e-6 m=1\n", "r5 net3 vdd! 1000\n"],
    ["mm4 out net3 vdd! vdd! pch l=30e-9 w=2e-6", "mm4 out net3 vdd! vdd! pch l=30e-9 w=3e-6"],
    ["c0 c gnd! 5e-15\n", "c0 c gnd! 5e-15\nc9 a gnd! 3e-15\n"],
  ]);
  is(own[0], own[3]);
  assert.deepEqual(
    [count, left],
    [
      2,
      [
        "c9 is new: another one has its name in the new netlist",
        "amp mm4 is gone: it was changed in Virtuoso, too",
        "amp mm5 W 2 → 5 µm: it is gone in the new netlist",
      ],
    ],
  );
  // a cell that is not there any more, and one with a net that is gone
  const { is: isNext, left: others } = await carried(
    t,
    [
      ["l=30e-9 w=4e-6 m=2", "l=30e-9 w=8e-6 m=2"],
      ["v2 b gnd! DC=450e-3\n", "v2 b gnd! DC=450e-3\nc9 c gnd! 1e-15\n"],
    ],
    [
      [WAS.slice(WAS.indexOf(".subckt"), WAS.indexOf("** End")), ""],
      ["xi0 a b c amp\nc0 c gnd! 5e-15\n", "r0 a b 1000\n"],
    ],
  );
  isNext();
  assert.deepEqual(others, [
    "c9 is new: its net c is gone in the new netlist",
    "amp: the new netlist does not have this cell",
  ]);
  // a pin that was put on a net which is gone: it would be open there
  const {
    is: isThere,
    count: none,
    left: open,
  } = await carried(
    t,
    [["mm0 out inn net1", "mm0 out clk net1"]],
    [
      ["mm7 net1 clk gnd!", "mm7 net1 inp gnd!"],
      ["vclk clk gnd! DC=1\n", ""],
    ],
  );
  isThere();
  assert.deepEqual(
    [none, open],
    [0, ["amp mm0 Gate inn → clk: its net clk is gone in the new netlist"]],
  );
});

it("the pins and parameters of a cell", async (t) => {
  const own = [
    [".subckt amp inn inp out", ".subckt amp inn inp out en wt=4u"],
    ["mm7 net1 clk gnd!", "mm7 net1 en gnd!"],
    ["l=30e-9 w=4e-6", "l=30e-9 w=wt"],
    ["xi0 a b c amp", "xi0 a b c a amp wt=6u"],
  ];
  const { is, left } = await carried(t, own, [
    ["l=60e-9 w=6e-6 m=2\nmm0", "l=60e-9 w=7e-6 m=2\nmm0"],
  ]);
  is(...own);
  assert.deepEqual(left, []);
});

it("names that went from one device to another", async (t) => {
  const own = [["mm5 net3 net3 vdd! vdd! pch l=30e-9 w=2e-6 m=1\nmm4 out", "mm5 out"]];
  // (M5 is gone, and what was M4 is M5 now)
  const { is, count, left } = await carried(t, own, [["l=30e-9 w=4e-6 m=2", "l=30e-9 w=5e-6 m=2"]]);
  is(...own);
  assert.deepEqual([count, left], [2, []]);
});

it("each side is right for itself, and both together leave something open or wrong: that is told", async (t) => {
  const added = (line) => ["vclk clk gnd! DC=1\n", `vclk clk gnd! DC=1\n${line}\n`];
  // here nothing is on the net any more, and there something new is
  const alone = await carried(
    t,
    [
      ["mm7 net1 clk gnd!", "mm7 net1 inp gnd!"],
      ["vclk clk gnd! DC=1\n", ""],
    ],
    [added("c5 clk gnd! 1e-15")],
  );
  assert.deepEqual(
    [alone.count, alone.left, alone.found],
    [2, [], ["amp: One end of c5 is open. Its net clk has no other connection."]],
  );
  // a resistor before a gate, and the gate is on another net there, so it stays there
  const inSeries = await carried(
    t,
    [["mm0 out inn net1", "mm0 out mid net1"], added("r1 inn mid 1000")],
    [["mm0 out inn net1", "mm0 out inp net1"]],
  );
  assert.deepEqual(
    [inSeries.words, inSeries.left, inSeries.found],
    [
      ["amp: new r1 (1 kΩ)"],
      ["amp mm0 Gate inn → mid: it was changed in Virtuoso, too, to Gate inp"],
      ["amp: One end of r1 is open. Its net mid has no other connection."],
    ],
  );
  // a cell has one more pin here, and is used once more there
  const pins = await carried(
    t,
    [
      [".subckt amp inn inp out", ".subckt amp inn inp out en"],
      ["mm7 net1 clk gnd!", "mm7 net1 en gnd!"],
      ["xi0 a b c amp", "xi0 a b c a amp"],
    ],
    [["c0 c gnd! 5e-15\n", "c0 c gnd! 5e-15\nxi1 b a c amp\n"]],
  );
  assert.deepEqual(
    [pins.count, pins.left, pins.found],
    [
      3,
      [],
      [
        ": xi1 has 3 pins, its cell has 4. The cell is amp. A simulator refuses such a line, so the block is drawn without its cell.",
      ],
    ],
  );
  // so it is in a netlist with more open ends than the list of the checks tells, also when the
  // first one of these cells is gone here
  const many = change(
    WAS,
    [
      "** Library name: comp_lib\n** Cell name: amp",
      `.subckt dummy a\n${Array.from({ length: 1100 }, (_, k) => `r${k} a n${k} 1000\n`).join("")}.ends dummy\n** Library name: comp_lib\n** Cell name: amp`,
    ],
    ["xi0 a b c amp\n", "xi9 a dummy\nxi0 a b c amp\nxi1 b a c amp\n"],
  );
  for (const more of [[], [["xi0 a b c amp\n", ""]]]) {
    assert.deepEqual(
      (
        await carried(
          t,
          [["mm7 net1 clk gnd!", "mm7 net1 inp gnd!"], ["vclk clk gnd! DC=1\n", ""], ...more],
          [added("c5 clk gnd! 1e-15")],
          many,
        )
      ).found,
      alone.found,
    );
  }
  // what one of the two has already is nothing new: here a resistor that ends nowhere, and there
  // another one; and in both of them a line that nobody can read
  const known = await carried(
    t,
    [added("r1 inn here 1000")],
    [["c0 c gnd! 5e-15\n", "c0 c gnd! 5e-15\nr2 a there 1000\n"]],
    change(WAS, ["c0 c gnd! 5e-15\n", "c0 c gnd! 5e-15\n( )\n"]),
  );
  assert.deepEqual([known.count, known.left, known.found], [1, [], []]);
  // and if nobody can look at it, what is missing is told all the same
  let begun = 0;
  const dark = await carried(t, [added("r1 inn here 1000")], [], WAS, () =>
    ++begun > 2 ? "/nowhere/engine" : process.env.CIRCUIT_ENGINE,
  );
  assert.deepEqual([begun, dark.count, dark.words, dark.found], [3, 1, ["amp: new r1 (1 kΩ)"], []]);
});

it("a statement that both have changed, word by word", () => {
  const go = (old, own, next) => {
    const { lines, isLeft } = merged(...[old, own, next].map((one) => one.split("\n")));
    return [lines.join("\n"), Boolean(isLeft)];
  };
  assert.deepEqual(
    go("m1 a b c d nch w=1u l=30n", "m1 a b c d nch w=2u l=30n", "m1 a b c d nch w=1u l=40n m=2"),
    ["m1 a b c d nch w=2u l=40n m=2", false],
  );
  assert.deepEqual(
    go(
      "m1 a b c d nch w=1u l=30n",
      "m1 a b c d nch l=30n w = '2 * wn'\n+ nf=4",
      "m1 a b c d nch\n+ w=1e-6 $ w=3\n* w=4\n+ l=40n",
    ),
    ["m1 a b c d nch\n+ w = '2 * wn' $ w=3\n* w=4\n+ l=40n nf=4", false],
  );
  assert.deepEqual(
    go("m1 a b c d nch w=1u m=2", "m1 a b c x nch w=1u", "m1 a z c d pch w=1u m=2"),
    ["m1 a z c x pch w=1u ", false],
  );
  assert.deepEqual(
    go("v1 a 0 PULSE(0 1 1n 2n)", "v1 a 0 PULSE(0 1 1n 3n)", "v1 a 0 PULSE(0 2 1n 2n)"),
    ["v1 a 0 PULSE(0 2 1n 2n)", true],
  ); // (one word)
  assert.deepEqual(go("v1 a 0 DC=1", "v1 a 0 SIN 0 1 1meg", "v1 a b DC=1"), ["v1 a b ", true]);
});
