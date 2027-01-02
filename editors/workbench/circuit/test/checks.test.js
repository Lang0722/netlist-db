// What looks like a mistake (src/view/checks.cc): of the whole netlist, and of a level with all
// that is below it. It needs the engine: CIRCUIT_ENGINE=…/circuit-engine node --test
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { it, asker } = require("./asker");

// The answer to `checks` is kept, because it takes seconds for a very large netlist. But it is
// another one with a simulation
it("the checks are those of the operating point that is open", async (t) => {
  const example = (name) => fs.readFileSync(path.join(__dirname, "../example", name), "utf8");
  const listing = example("ldo.lis");
  const at = listing.indexOf(" ****** operating point information");
  // two points: in the first one no bulk conducts
  const quiet = listing
    .slice(at)
    .replace("temp=  25.000", "temp= 125.000")
    .replace(/^ +(ibs|ibd) .*\n/gm, "")
    .replace(/^.*job concluded[^]*/m, "");
  const ask = await asker(t, {
    "tb.sp": example("ldo.sp"),
    "two.lis": listing.slice(0, at) + quiet + listing.slice(at),
  });
  const said = async () =>
    (await ask("checks")).rows
      .filter(({ kind }) => kind === "bulk_current")
      .map(({ title }) => title);
  const conducts = ["The bulk of MPB conducts 396 mA"];
  assert.deepEqual(await said(), []);
  const { points, open } = await ask("results", ask.file("two.lis"));
  assert.deepEqual(
    [points.map(({ temperature }) => temperature), open, await said()],
    [[125, 25], 0, []],
  );
  await ask("point", 1);
  assert.deepEqual([await said(), await said()], [conducts, conducts]);
  await ask("point", 0);
  assert.deepEqual(await said(), []);
  await ask("point", 1);
  await ask("results", "");
  assert.deepEqual(await said(), []);
});

it("the checks of a level are those in it and below it, with the instances that are there", async (t) => {
  const ask = await asker(t, {
    "tb.sp": `* open gates
.subckt inv a y
m1 y a 0 0 nch w=1u l=1u
m2 y lost 0 0 nch w=1u l=1u
.ends
.subckt pair a y
x1 a n inv
x2 n y inv
.ends
.subckt load a
r1 a 0 1k
.ends
x0 in t inv
x9 t out pair
x8 out load
v1 in 0 1
.model nch nmos level=1
.end
`,
  });
  const open = async (...level) => {
    const { rows, warnings } = await ask("checks", ...level);
    return [
      warnings,
      ...rows
        .filter(({ kind }) => kind === "open_gate")
        .map(({ path, element, copies }) => `${path}.${element} ${copies}`),
    ];
  };
  assert.deepEqual(
    [await open(), await open("x9"), await open("x9.x2"), await open("x8")],
    [[1, "x0.m2 3"], [1, "x9.x1.m2 2"], [1, "x9.x2.m2 1"], [0]],
  );
  assert.match((await ask("checks", "x7")).error, /no instance has this path/);
});

it("what is wrong with the values of a copy of a cell is told where it is: in that copy, and in each block that has it", async (t) => {
  const said = async (deck) => {
    const ask = await asker(t, { "tb.sp": `* values\n${deck}\n.end\n` });
    return async (...level) => {
      const { errors, rows } = await ask("checks", ...level);
      assert.equal(rows.filter(({ level }) => level === "error").length, errors);
      return rows
        .filter(({ level }) => level === "error")
        .map(({ path, element, title, line }) => `${path}.${element} ${line}: ${title}`);
    };
  };
  // A size that fits no model, in some copies
  const sizes = await said(`.subckt amp a b w1=2u
m3 a b 0 0 nch w=w1 l=1u
.ends
.model nch.1 nmos level=54 lmin=1u lmax=9u wmin=1u wmax=10u
x1 a b amp
x2 a b amp w1=100u
x3 a b amp w1=200u`);
  const bad = (path) => `${path}.m3 3: The size of m3 fits no model`;
  assert.deepEqual(
    [await sizes(), await sizes("x1"), await sizes("x2"), await sizes("x3")],
    [[bad("x2"), bad("x3")], [], [bad("x2")], [bad("x3")]],
  );

  // A name that nothing defines, in two cells: each one has it (and the model is there, even if the
  // size is not known)
  const names = await said(`.subckt aa a b
m1 a b 0 0 nch w=wx l=1u
.ends
.subckt bb a b
m7 a b 0 0 nch w=wx l=1u
m8 a b 0 0 nch w=2u l=1u
.ends
.subckt cc a b
m1 a b 0 0 nch w=2u l=1u
.ends
.model nch nmos level=54 lmin=1u lmax=9u wmin=1u wmax=9u
xa a b aa
xb a b bb
xc a b cc`);
  const unknown = (path, element, line) =>
    `${path}.${element} ${line}: A value of ${element} cannot be computed`;
  assert.deepEqual(
    [await names(), await names("xa"), await names("xb"), await names("xc")],
    [[unknown("xa", "m1", 3)], [unknown("xa", "m1", 3)], [unknown("xb", "m7", 6)], []],
  );

  // The cell that stands for a transistor of a PDK: the size is on its X line, so the row leads
  // there
  const macro = await said(`.subckt nch_mac d g s b w=1u l=1u
main d g s b nch w=w l=l
.ends
.model nch.1 nmos level=54 lmin=1u lmax=9u wmin=1u wmax=10u
.subckt amp a b
xm1 a b 0 0 nch_mac w=2u
.ends
.subckt big a b
xm2 a b 0 0 nch_mac w=100u
xm3 a b 0 0 nch_mac w=lost
.ends
x1 a b amp
x2 a b big`);
  const both = [
    "x2.xm2 10: The size of xm2 fits no model",
    "x2.xm3 11: A value of xm3 cannot be computed",
  ];
  assert.deepEqual([await macro(), await macro("x1"), await macro("x2")], [both, [], both]);
});

it("a cell and a model that several blocks miss: each of them says so, with its own lines", async (t) => {
  const ask = await asker(t, {
    "tb.sp": `* missing
.subckt aa a b
x1 a b gone
m1 a b 0 0 nmiss w=1u l=1u
m2 a b 0 0 nch w=1u l=1u
.ends
.subckt bb a b
x7 a b gone
x8 b a gone
${[1, 2, 3, 4, 5].map((k) => `m${k} a b 0 0 nmiss w=1u l=1u`).join("\n")}
.ends
.subckt cc a b
d1 a b nch
m2 a b 0 0 nch w=1u l=1u
.ends
.model nch nmos level=1
xa a b aa
xb a b bb
xc a b cc
.end
`,
  });
  const said = async (...level) =>
    (await ask("checks", ...level)).rows
      .filter(({ kind }) => /^no_/.test(kind))
      .map(
        ({ path, element, title, more }) =>
          `${path}.${element}: ${title}. ${more.replace(/ The netlist .*| Other .*/, "")}`,
      );
  assert.deepEqual(await said(), [
    "xa.x1: The cell gone is missing. x1, x7, x8 use it.",
    "xa.m1: The device model nmiss is missing. m1, m1, m2 and 3 more use it.",
  ]);
  assert.deepEqual(await said("xa"), [
    "xa.x1: The cell gone is missing. x1 uses it.",
    "xa.m1: The device model nmiss is missing. m1 uses it.",
  ]);
  assert.deepEqual(await said("xb"), [
    "xb.x7: The cell gone is missing. x7, x8 use it.",
    "xb.m1: The device model nmiss is missing. m1, m2, m3 and 2 more use it.",
  ]);
  // (its diode has the model of a transistor: that is another mistake)
  assert.deepEqual(await said("xc"), []);
  assert.match(
    (await ask("checks", "xc")).rows.find(({ element }) => element === "d1").title,
    /nch/,
  );
});

it("what a simulation shows in some copies of a cell is only told of a level that has one of them", async (t) => {
  const deck = `* a switch, four times
.subckt sw d s b
m1 d 0 s b pch w=2u l=1u
.ends
.subckt pair p s b
x1 p s s sw
x2 p s b sw
.ends
x3 out vdd vdd pair
x4 out vdd low pair
v1 vdd 0 0.75
v2 low 0 0
r1 out 0 10k
.model pch pmos level=1
.op
.end
`;
  const listing = ` ****** circuit name directory ******
 circuit number to circuit name directory
   number circuitname                     definition         multiplier
        0 main circuit
        1 x3.                              pair               1.00
        2 x4.                              pair               1.00
        3 x3.x1.                           sw                 1.00
        4 x3.x2.                           sw                 1.00
        5 x4.x1.                           sw                 1.00
        6 x4.x2.                           sw                 1.00

 ****** operating point information tnom=  25.000 temp=  25.000 ******
 ****** operating point status is all       simulation time is     0.
    node    =voltage      node    =voltage      node    =voltage

 +0:out     = 472.3941m  0:vdd     = 750.0000m  0:low     =   0.

 **** mosfets

 subckt   x3.x1       x3.x2       x4.x1       x4.x2
 element  3:m1        4:m1        5:m1        6:m1
 model    0:pch       0:pch       0:pch       0:pch
 region   Linear      Linear      Linear      Linear
  id      -12.0514u   -12.0514u   -12.0514u   -11.0851u
  ibs       0.          0.          0.         -47.6000m
  ibd       0.          0.          0.          -1.0000u
  vgs    -750.0000m  -750.0000m  -750.0000m  -750.0000m
  vds    -277.6059m  -277.6059m  -277.6059m  -277.6059m
  vbs       0.          0.          0.        -750.0000m

          ***** job concluded
`;
  const ask = await asker(t, { "tb.sp": deck, "tb.lis": listing });
  const { points, error } = await ask("results", ask.file("tb.lis"));
  assert.equal(points && points.length, 1, error);
  const said = async (...level) => {
    const { warnings, rows } = await ask("checks", ...level);
    return [warnings, ...rows.map((c) => `${c.path}.${c.element}: ${c.title}. ${c.more}`)];
  };
  const why = "Its source is 750 mV above its bulk, so the diode between them is on.";
  assert.deepEqual(await said("x4"), [
    1,
    `x4.x2.m1: The bulk of m1 conducts 47.6 mA. ${why} In 1 of 2 instances.`,
  ]);
  assert.deepEqual(await said("x4.x2"), [1, `x4.x2.m1: The bulk of m1 conducts 47.6 mA. ${why}`]);
  assert.deepEqual([await said("x3"), await said("x4.x1")], [[0], [0]]);
  assert.equal((await said()).filter((one) => /In 1 of 4 instances\.$/.test(one)).length, 1);
});

// ------------------------------------------------------------------------ the text of a cell

const placeOf = ({ path, cell, element, line }) =>
  `${path === undefined ? "-" : path || "top"} ${cell || "-"}${element ? ` ${element}` : ""} ${line}`;

it("a line that cannot be read is a mistake of the cell that has it, also in a file that the cell includes", async (t) => {
  const ask = await asker(t, {
    "tb.sp": `* lines that cannot be read, and files that are missing
.subckt first a y
r1 a y 1k
.ends
.subckt second a y
r1 a y 1k
q7 y a
.subckt nested p
r1 p 0 1k
q8 p
.ends
xn y nested
.include 'body.inc'
.ends
.include 'more.inc'
xa 1 2 first
xb 1 2 second
xc 1 3 second
xd 1 4 third
v1 1 0 1
q9 1
.end
`,
    "body.inc": "* a part of the cell second\nr5 a y 1k\nq6 a\n.include 'gone.inc'\n",
    "more.inc": "* cells\n.subckt third a y\nr1 a y 1k\nq5 a\n.ends\nq4 a\n",
  });
  const said = async (...level) => {
    const { errors, rows } = await ask("checks", ...level);
    const wrong = rows.filter(({ level }) => level === "error");
    assert.equal(wrong.length, errors);
    return wrong.map(placeOf).sort();
  };
  assert.deepEqual(await said(), [
    "- - 21",
    "- - 6",
    "xb second 3",
    "xb second 4",
    "xb second 7",
    "xb.xn second>nested 10",
    "xd third 4",
  ]);
  assert.deepEqual(
    [await said("xa"), await said("xc"), await said("xc.xn"), await said("xd")],
    [
      [],
      ["xc second 3", "xc second 4", "xc second 7", "xc.xn second>nested 10"],
      ["xc.xn second>nested 10"],
      ["xd third 4"],
    ],
  );
  // the title is not said again
  const { title, more } = (await ask("checks", "xd")).rows[0];
  assert.deepEqual(
    [title, more],
    ["A BJT needs 3 or 4 nodes, but this line has 0", "The statement was skipped"],
  );
});

it("the title of a message is its first sentence, whole, and says what it is about; the rest is the text", async (t) => {
  const ask = await asker(t, {
    "tb.sp": `* messages of the loader
.param c=1
.if (c==1)
.model rm r rsh=1
.endif
.model rm r rsh=2
.model nch nmos level=1 vto='agauss(0.4,0.1,3)'
.model half.1 nmos level=1
.global vdd
.include 'one.inc'
m1 a a 0 0 nch w=1u l=1u
m2 a a 0 0 half w=1u l=1u
r1 a 0 rm l=1u w=1u
v1 a 0 pwl 0 0 1n
v2 b 0 pwl 0 0 2n 1 r=2n
r2 b 0 1
x1 a s
.connect a a
.subckt s p
r1 p 0 1
.connect p vdd
.ends
.end
`,
    "one.inc": "* it includes itself\n.include 'one.inc'\n",
  });
  const { rows } = await ask("checks");
  const ring = ask.file("one.inc");
  assert.deepEqual(
    rows.filter(({ kind }) => kind === "text").map(({ title, more }) => [title, more]),
    [
      ["rm: another .model of this name is read at the same level, which HSPICE rejects", ""],
      [
        "vto: agauss cannot be called directly in an element value or a model card",
        "It belongs in a .param (first at m1)",
      ],
      ["Circular definition", `${ring} -> ${ring}`], // (the names of the files stay as they are)
      [
        "m2: model half.1 has a . in its name",
        "It must set LMIN, LMAX, WMIN and WMAX (at level 72: LMIN, LMAX, and NFINMIN and NFINMAX, or WSHEETMIN and WSHEETMAX), and HSPICE stops at a bin without them",
      ],
      [
        "The PWL has an odd number of values (3), so its last time point 1n has no value",
        "HSPICE uses a value for it, with a warning (missing terminal voltage). The values are kept as written",
      ],
      [
        "The repeat time R of the PWL (2e-9 s) is not before its last time point 2n",
        "So HSPICE drops the repeat, with a warning (delay greater than piece-wise). R is kept as written",
      ],
      [
        ".connect of a node to itself at the top level",
        "It joins nothing, and answers ignore it, as HSPICE does",
      ],
      [
        ".connect p vdd in subckt s names vdd, which no element line and no port of this level uses",
        'HSPICE ignores the statement ("Node vdd defined in .connect is invalid, the .connect ignored"). Answers join nothing',
      ],
    ],
  );
});

it("a file that two cells include is a part of both, and each section of a library of the cells that take it", async (t) => {
  const ask = await asker(t, {
    "tb.sp": `* one file in two cells
.subckt one a
.include 'part.inc'
.ends
.subckt two a
r2 a 0 1k
.include 'part.inc'
.lib 'parts.lib' first
.ends
.subckt three a
.lib 'parts.lib' second
.ends
xa 1 one
xb 1 two
xc 1 three
v1 1 0 1
.end
`,
    "part.inc": "* a part\nr1 a 0 1k\nq1 a\n",
    "parts.lib": "* parts\n.lib first\nr3 a 0 1k\n.endl\n.lib second\nr4 a 0 1k\nq4 a\n.endl\n",
  });
  const said = async (...level) => (await ask("checks", ...level)).rows.map(placeOf);
  assert.deepEqual(
    [await said(), await said("xa"), await said("xb"), await said("xc")],
    [["xa one 3", "xc three 7"], ["xa one 3"], ["xb two 3"], ["xc three 7"]],
  );
});

it("a cell that nothing uses: what is wrong in it is told when somebody asks for it", async (t) => {
  const ask = await asker(t, {
    "tb.sp": `* a cell that nothing uses
.model nch nmos level=1
.subckt spare a y
m1 y open_one 0 0 nch w=1u l=1u
m2 y a 0 0 nch w=not_there l=1u
x1 a y lost_cell
x2 a y y pair_of_pins
q7 a
.ends
.subckt pair_of_pins a y
r1 a y 1k
.ends
xb 1 2 pair_of_pins
v1 1 0 1
r2 2 0 1k
.end
`,
  });
  const rows = async (...level) =>
    (await ask("checks", ...level)).rows.map((c) => `${placeOf(c)} ${c.kind}`);
  const whole = await rows();
  assert.deepEqual(whole, ["- spare 8 text"]); // (that line was not read)
  assert.deepEqual((await rows("(spare)")).sort(), [
    "(spare) spare 8 text",
    "(spare) spare m1 4 open_gate",
    "(spare) spare m2 5 text",
    "(spare) spare x1 6 no_cell",
    "(spare) spare x2 7 pin_count",
  ]);
  assert.deepEqual(await rows(), whole);
});

it("the line of a block has its own mistakes, however many there are in the level above", async (t) => {
  const count = 25000;
  const ask = await asker(t, {
    "tb.sp": `* more than anybody reads
.model nch nmos level=1
.subckt first a
${Array.from({ length: count }, (_, k) => `m${k} a gate${k} 0 0 nch w=1u l=1u`).join("\n")}
.ends
.subckt second a y
m1 a one 0 0 nch w=1u l=1u
m2 y two 0 0 nch w=1u l=1u
.ends
x1 1 first
${Array.from({ length: 1500 }, (_, k) => `xb${k} 1 out${k} second`).join("\n")}
v1 1 0 1
.end
`,
  });
  const said = async (level) => {
    const { errors, warnings, notes, rows, line } = await ask("checks", level);
    return {
      counts: [errors, warnings, notes],
      rows: rows.length,
      line: line && line.map(({ element, net, title }) => `${element} ${net}: ${title}`),
    };
  };
  assert.deepEqual(await said(""), { counts: [0, count + 2, 1500], rows: 2000, line: undefined });
  assert.deepEqual(await said("x1"), { counts: [0, count, 0], rows: 1000, line: [] });
  assert.deepEqual(await said("xb1400"), {
    counts: [0, 2, 0],
    rows: 2,
    line: ["xb1400 out1400: The pin y of xb1400 is not used"],
  });
});

it("the answer has the mistakes of the level itself, however many there are below it", async (t) => {
  const open = (count) => Array.from({ length: count }, (_, k) => `r${k} a n${k} 1k`).join("\n");
  const ask = await asker(t, {
    "tb.sp": `* a block with two cells that have more than an answer
.subckt large a\n${open(20001)}\n.ends
.subckt small a\n${open(1500)}\n.ends
.subckt block a\nx1 a large\nx2 a small\nr1 a mine 1k\n.ends
x0 1 large
x1 1 small
x2 1 block
r2 1 mine 1k
v1 1 0 1
.end
`,
  });
  const said = async (level) => {
    const { notes, rows } = await ask("checks", level);
    const { definition } = await ask("children", level);
    return [
      notes,
      rows.length,
      rows.filter((one) => one.definition === definition).map(({ element }) => element),
    ];
  };
  assert.deepEqual(
    [await said("x2"), await said(""), await said("x2")],
    [
      [21502, 1001, ["r1"]],
      [21503, 1001, ["r2"]],
      [21502, 1001, ["r1"]],
    ],
  );
  assert.deepEqual((await said("x1")).slice(0, 2), [1500, 1000]);
  // So it is with lines that cannot be read. One outside of all cells is one of the top level
  const unread = await asker(t, {
    "tb.sp": `* a cell with more of them than are kept
.subckt large a\n${Array.from({ length: 20001 }, (_, k) => `q${k} what`).join("\n")}\nr1 a 0 1k\n.ends
.subckt block a\nx1 a large\nqb what\n.ends
x1 1 block
qt what
v1 1 0 1
.end
`,
  });
  const own = async (level, line) => {
    const { errors, rows } = await unread("checks", level);
    return [errors, rows.length, rows.filter((one) => one.line === line).length];
  };
  assert.deepEqual(
    [await own("x1", 20008), await own("", 20011)],
    [
      [20002, 1001, 1],
      [20003, 1001, 1],
    ],
  );
});

it("a netlist without a device or a cell has an answer, too", async (t) => {
  const said = async (text) => {
    const { errors, warnings, notes, rows } = await (await asker(t, { "tb.sp": text }))("checks");
    return [errors, warnings, notes, ...rows.map(({ kind }) => kind)];
  };
  for (const text of ["", "* models alone\n.model nch nmos level=1\n.end\n"]) {
    assert.deepEqual(await said(text), [0, 0, 0]);
  }
  assert.deepEqual(await said("* no netlist\nhello world\n"), [1, 0, 0, "text"]);
});

it("large levels are looked at once: the second answer is the first one, also after those of others", async (t) => {
  const letters = [..."abcdef"];
  const open = (cell) =>
    Array.from({ length: 20001 }, (_, k) => `m${k} p ${cell}${k} 0 0 nch w=1u l=1u`).join("\n");
  const ask = await asker(t, {
    "tb.sp": `* more large cells than are kept
.model nch nmos level=1
${letters.map((cell) => `.subckt big_${cell} p\n${open(cell)}\nx1 p lost_${cell} small\n.ends`).join("\n")}
.subckt small a y
r1 a y 1k
r2 a open 1k
.ends
${letters.map((cell) => `x${cell} 1 big_${cell}`).join("\n")}
v1 1 0 1
.end
`,
  });
  const said = async () => {
    const all = [];
    for (const cell of letters) {
      all.push(await ask("checks", `x${cell}`), await ask("checks", `x${cell}.x1`));
    }
    return all;
  };
  const first = await said();
  assert.deepEqual(
    first.map(({ warnings, line }) => [warnings, line.map(({ net }) => net)]),
    letters.flatMap((cell) => [
      [20001, []],
      [0, [`lost_${cell}`]],
    ]),
  );
  assert.deepEqual(await said(), first);
});

// Its resistors and capacitors are not in memory, so each pin of a transistor seems to be alone on
// its net
it("a netlist with parasitics (DSPF): the pins that they connect are not open", async (t) => {
  const extracted = `*|DSPF 1.0
*|GROUND_NET VSS
.SUBCKT inv A Y VDD VSS
*|NET A 1.2e-15
*|P (A I 0 0 0)
*|I (MN1:G MN1 G I 1e-16 0 0)
*|I (MP1:G MP1 G I 1e-16 0 0)
R1 A MN1:G 10
R2 A MP1:G 5
C1 A VSS 1e-16
*|NET Y 8e-16
*|P (Y O 0 0 0)
*|I (MN1:D MN1 D B 0 0 0)
*|I (MP1:D MP1 D B 0 0 0)
R4 MN1:D Y 20
R5 MP1:D Y 20
* Instance Section
MN1 MN1:D MN1:G VSS VSS nch W=1u L=0.1u
MP1 MP1:D MP1:G VDD VDD pch W=2u L=0.1u
.ENDS
`;
  const top = `* it drives a gate, through another cell
.include 'inv.spf'
.model nch nmos level=1
.model pch pmos level=1
.subckt buffer a y vdd
xi a y vdd 0 inv
.ends
xb a y vdd buffer
m5 z y 0 0 nch w=1u l=1u
m6 z lost 0 0 nch w=1u l=1u
r5 z vdd 1k
vdd vdd 0 1
va a 0 0
.end
`;
  const said = async (files, ...level) =>
    (await (await asker(t, files))("checks", ...level)).rows
      .filter(({ kind }) => kind !== "models")
      .map(({ title }) => title);
  assert.deepEqual(await said({ "tb.sp": top, "inv.spf": extracted }), ["The gate of m6 is open"]);
  assert.deepEqual(await said({ "tb.sp": top, "inv.spf": extracted }, "xb"), []);
  assert.deepEqual(await said({ "inv.spf": extracted }), []);
});
