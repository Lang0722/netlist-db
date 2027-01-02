// A cell with all that it needs, as a netlist of its own (src/view/cell_file.h). It needs the
// engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { it, asker } = require("./asker");
const { Engine } = require("../client");

const DECKS = path.join(__dirname, "../../../../tests/decks");
const LDO = path.join(__dirname, "../example/ldo.sp");
// As Virtuoso writes it: an own option on each line, cells with a header, and the testbench of ADE
// behind them
const OPTIONS =
  ".OPTION\n+    ARTIST=2\n+    PARHIER=LOCAL\n+    PSF=2\n+    HIER_DELIM=0\n.option scale=0.9 post\n.option gmindc=1e-14 $ as the PDK wants it\n";
const headed = (name, text) =>
  `** Library name: demo\n** Cell name: ${name}\n** View name: schematic\n${text}** End of subcircuit definition.\n\n`;
const MIRROR =
  ".subckt mirror in out vss w1=1u\nm1 in in vss vss nch w=w1 l=0.5u\nm2 out in vss vss nch w=w1 l=0.5u m=2\n.ends mirror\n";
const OTA =
  ".subckt ota inp inn out vss\nxb nb tail vss mirror w1='wn*2'\nm1 x inp tail vss nch w=wn l=0.2u\nm2 out inn tail vss nch w=wn \\\n  l=0.2u\nm3 x x vdd! vdd! pch w=4u l=0.2u\nm4 out x vdd! vdd! pch w=4u l=0.2u\nib vdd! nb ibias\n.ends ota\n";
const MODELS = ".model nch nmos level=1 vto=vtn\n.model pch pmos level=1 vto=-0.4\n";
const CORNERS = `* corners\n.lib tt\n.param vtn=0.4\n${MODELS}.endl tt\n.lib ff\n.param vtn=0.3\n${MODELS}.endl ff\n`;
const BENCH =
  "xi0 ip in o 0 ota\nxi1 o b other\nv0 vdd! 0 vsup\n.tran 1n 1u\n.ic v(o)=0.5\n.probe v(o)\n.measure tran top max v(o)\n.alter\n.param wn=3u\n.end\n";
const DECK = `** Generated for: hspiceD\n.GLOBAL vdd!\n.PARAM wn=2u vsup=1.2 $ design variables\n+ ibias=10u\n.TEMP 85\n${OPTIONS}.LIB "models.lib" tt\n\n${headed("mirror", MIRROR)}${headed("other", ".subckt other a b\nr1 a b 5k\n.ends other\n")}${headed("ota", OTA)}${BENCH}`;

// Writes the cells of one or several levels, and has the text behind the first line
async function write(ask, levels, name = "cell.sp") {
  const file = ask.file(name);
  const said = await ask("write", file, ...[levels].flat());
  const [first, , ...lines] = said.error ? [] : fs.readFileSync(file, "latin1").split("\n");
  return { ...said, file, first, text: lines.join("\n") };
}
// Writes the cell of a level of the netlist `top`, which can have more files. `D` stands for the
// folder of all of them
async function written(t, top, files = {}, level = "x1") {
  const ask = await asker(t, { "top.sp": `* top\n${top}.end\n`, ...files });
  const one = await write(ask, level, "verify/cell.sp");
  const short = (text) => text.replaceAll(path.dirname(ask.file("top.sp")), "D");
  return {
    ...one,
    text: short(one.text),
    missing: one.missing?.map(short),
    included: one.included?.map(short),
  };
}
// The lines of its instances, with the parameters that they have in the netlist
const linesOf = ({ instances }) =>
  instances.map(({ cell, params }) =>
    [cell, ...params.map(({ name, value, text }) => `${name}=${value ?? text}`)].join(" "),
  );
// The testbench of the cell of a level
async function bench(ask, level) {
  const { ports } = await ask("children", level);
  const one = await write(ask, level);
  return `* a testbench\n.include '${one.file}'\nxdut ${ports.map((_, k) => `n${k}`).join(" ")} ${linesOf(one)[0]}\n.end\n`;
}
const small = ({ line, file, definition, inside, copies, ...one }) => ({
  ...one,
  name: one.name.toLowerCase(),
  pins: one.pins.map(([pin, net]) => [pin, net.toLowerCase()]),
});
// All that is in a level and below it: its elements, and each device with its values
async function inside(ask, level) {
  const { elements, mosfets, error } = await ask("children", level);
  const { cells } = await ask("devices", level, 100000);
  assert.equal(error, undefined);
  return {
    mosfets,
    elements: elements.map(small).sort((a, b) => (a.name < b.name ? -1 : 1)),
    cells: cells.map(({ cell, path: at, copies, devices }) => [
      cell,
      at.slice(level.length),
      copies,
      devices.map(small),
    ]),
  };
}
// The cell of a level is the same one in a testbench of its own. The answer: the line of its
// instance
async function same(t, ask, level) {
  const text = await bench(ask, level);
  const now = await asker(t, { "bench.sp": text });
  assert.deepEqual(await inside(now, "xdut"), await inside(ask, level), `${level}, with ${text}`);
  return text.match(/^xdut (?:n\d+ )*(.*)$/m)[1];
}

it("a cell of a netlist from Virtuoso: the cells that it uses, what counts for all levels, and nothing of the testbench around it", async (t) => {
  const ask = await asker(t, { "input.ckt": DECK, "models.lib": CORNERS });
  const one = await write(ask, "xi0");
  const lib = ask.file("models.lib");
  assert.equal(
    one.first.replace(/\([0-9a-f]{16}\)/, "(…)"),
    `* Written by netlist-db (…): the cell ota of ${ask.file("input.ckt")}, with all that it needs`,
  );
  const above = (name) => `** Library name: demo\n** Cell name: ${name}\n** View name: schematic\n`;
  assert.equal(
    one.text,
    `.GLOBAL vdd!\n.PARAM wn=2u vsup=1.2 $ design variables\n+ ibias=10u\n.option PARHIER=LOCAL\n.option scale=0.9\n.option gmindc=1e-14 $ as the PDK wants it\n.lib '${lib}' tt\n${above("mirror")}${MIRROR}${above("ota")}${OTA}`,
  );
  assert.deepEqual(
    [one.instances, one.cells, one.lines, one.included, one.missing, one.left],
    [
      [{ path: "xi0", cell: "ota", params: [] }],
      1,
      one.text.split("\n").length + 1,
      [`${lib} tt`],
      [],
      [],
    ],
  );
  assert.deepEqual(
    [
      (await write(ask, "xi1", "a/new/folder/other.sp")).cells,
      linesOf(await write(ask, "xi0.xb", "mirror.sp")),
    ],
    [0, ["mirror w1=0.000004"]],
  );
});

it("the testbench has the same cell: of the example, and of the decks that the library is tested with", async (t) => {
  let instances = 0;
  for (const deck of [
    LDO,
    ...[
      "hierarchy.sp",
      "library.sp",
      "elab_nodes.sp",
      "async_sync_dff.cdl",
      "dspf_hier/pre.sp",
    ].map((name) => path.join(DECKS, name)),
  ]) {
    const was = await asker(t, deck);
    const here = await asker(t, { "a.sp": "* nothing\nr1 a 0 1\n.end\n" });
    const ask = Object.assign((...question) => was(...question), { file: here.file });
    for (const { cell, first } of await ask("cells")) {
      if (cell.includes(">")) continue; // (it is defined in another one)
      const { elements } = await ask("children", first.split(".").slice(0, -1).join("."));
      const others = elements
        .filter((one) => one.cell === cell)
        .map(({ name }) => [...first.split(".").slice(0, -1), name].join("."));
      for (const at of new Set([first, ...others])) {
        instances += (await same(t, ask, at)) !== undefined;
      }
    }
  }
  assert.ok(instances > 30, `only ${instances} instances`);
});

const NCH = ".model nch nmos level=1 vto=0.4\n";
const OWN = ".subckt ota a b\nm1 a b 0 0 nch w=wn l=1u\n.ends\n";
const LOCAL = ".option parhier=local\n";
it("an instance alone has the values that it has in the netlist, also those that it reads from the levels around it", async (t) => {
  const line = async (text, level) =>
    same(t, await asker(t, { "a.sp": `* a\n${text}v1 1 0 1\n.end\n` }), level);
  // A name that its cell reads and does not define, from the line of the instance around it, or
  // from a line in the cell around it
  assert.equal(
    await line(
      `${LOCAL}.param wn=1u\n${NCH}${OWN}.subckt amp a b wn=3u\nx1 a b ota\n.ends\nxa 1 2 amp\nxb 1 2 amp wn=4u\n`,
      "xa.x1",
    ),
    "ota wn=0.000003",
  );
  assert.equal(
    await line(
      `${LOCAL}.param wn=1u\n${NCH}${OWN}.subckt amp a b wn=3u\nx1 a b ota\n.ends\nxa 1 2 amp\nxb 1 2 amp wn=4u\n`,
      "xb.x1",
    ),
    "ota wn=0.000004",
  );
  assert.equal(
    await line(
      `${LOCAL}.param k=2u\n${NCH}${OWN}.subckt amp a b k=3u\n.param wn='k*2'\nx1 a b ota\n.ends\nxa 1 2 amp\n`,
      "xa.x1",
    ),
    "ota wn=0.000006",
  );
  // (without the option the name at the top counts, and that one is in the file)
  assert.equal(
    await line(
      `.param wn=1u\n${NCH}${OWN}.subckt amp a b wn=3u\nx1 a b ota\n.ends\nxa 1 2 amp\n`,
      "xa.x1",
    ),
    "ota",
  );
  // A name that an instance in it reads
  assert.equal(
    await line(
      `${LOCAL}${NCH}${OWN}.subckt two a b\nx1 a b ota\nx2 b a ota\n.ends\n.subckt amp a b wn=3u\nxt a b two\n.ends\nxa 1 2 amp\n`,
      "xa.xt",
    ),
    "two wn=0.000003",
  );
  // Two levels define it: without the option the outer one counts, for the default of the cell and
  // for the value on its line, too
  const INV =
    ".subckt inv a y wn=2u\nm1 y a 0 0 nch w=wn l=1u\n.ends\n.subckt buf a y wn=1u\nx1 a b inv\nx2 b y inv wn='wn*4'\n.ends\nxa 1 2 buf wn=5u\n";
  assert.deepEqual(
    [await line(NCH + INV, "xa.x1"), await line(NCH + INV, "xa.x2")],
    ["inv wn=0.000005", "inv wn=0.000005"],
  );
  assert.deepEqual(
    [await line(LOCAL + NCH + INV, "xa.x1"), await line(LOCAL + NCH + INV, "xa.x2")],
    ["inv", "inv wn=0.00002"],
  );
  // How many of them are in parallel is a formula of the level around, and so is a value with a
  // function
  assert.equal(
    await line(
      `${LOCAL}.param k=1 twice(x)='2*x'\n${NCH}.subckt inv a y\nm1 y a 0 0 nch w=1u l=1u\n.ends\n.subckt buf a y k=3\nx1 a y inv m='k*2'\n.ends\nxa 1 2 buf\n`,
      "xa.x1",
    ),
    "inv m=6",
  );
  assert.equal(
    await line(
      `${LOCAL}.param twice(x)='2*x'\n${NCH}${OWN}.subckt amp a b k=3\nx1 a b ota wn='twice(k)*1u'\n.ends\nxa 1 2 amp\n`,
      "xa.x1",
    ),
    "ota wn=0.000006",
  );
  // What a function in the cell reads is not known: then it gets all that the levels around it
  // define
  assert.equal(
    await line(
      `${LOCAL}.param wn=1u\n${NCH}.subckt ota a b\n.param half(x)='wn/x'\nm1 a b 0 0 nch w='half(2)' l=1u\n.ends\n.subckt amp a b wn=3u other=5\nx1 a b ota\n.ends\nxa 1 2 amp\n`,
      "xa.x1",
    ),
    "ota wn=0.000003 other=5",
  );
});

it("what is no number stays as it is written, and what belongs to a sweep or to the temperature is told", async (t) => {
  const text = (at) =>
    `* a\n${LOCAL}${NCH}${OWN}.subckt res a b kind=str('rpoly') tc=0 rl=1k\nr1 a b rl tc1=tc\n.ends\n.subckt amp a b\n${at}\n.ends\nxa 1 2 amp\nv1 1 0 1\n.tran 1n 1u sweep data=all\n.data all wn\n+ 2u\n+ 3u\n.enddata\n.end\n`;
  const paramsOf = async (line) => {
    const ask = await asker(t, { "a.sp": text(line) });
    return (await write(ask, "xa.x1")).instances[0].params;
  };
  assert.deepEqual(await paramsOf("x1 a b res kind=str('fast') rl='2*nobody'"), [
    { name: "kind", text: "str('fast')" },
    { name: "rl", text: "'2*nobody'" },
  ]);
  assert.deepEqual(await paramsOf("x1 a b res tc='temper*1m' rl=2k"), [
    { name: "tc", value: 0.025, warm: true },
    { name: "rl", value: 2000 },
  ]);
  // (only the sweep defines it: its first value)
  assert.deepEqual(await paramsOf("x1 a b ota"), [{ name: "wn", value: 2e-6 }]);
  assert.deepEqual(await paramsOf("x1 a b res kind=str(wn) rl=2k"), [
    { name: "kind", text: "str(wn)" },
    { name: "rl", value: 2000 },
  ]); // (and that is no text)
});

it("with parhier=local a name that the cell sets itself is none for its line; what is random is told", async (t) => {
  const text = `* a\n${LOCAL}.param fast=0 start=opt1(2u,1u,3u)\n.subckt res a b w=1u kind=str('n') k=1\n.if (fast==1)\n.param leff='w*2'\n.else\n.param leff='w*3'\n.endif\nr1 a b 'leff*1e6*k'\n.ends
.subckt amp a b leff=9u kindname=str('p')\nx1 a b res w=start kind=str(kindname) k='agauss(1,0.1,3)'\n.ends\nxa 1 0 amp\nv1 1 0 1\n.end\n`;
  const ask = await asker(t, { "a.sp": text });
  const [{ params }] = (await write(ask, "xa.x1")).instances;
  assert.deepEqual(params, [
    { name: "w", value: 2e-6 },
    { name: "kind", text: "str('p')" },
    { name: "k", value: 1, random: true },
  ]); // (nothing defines `kindname` in a testbench; what an optimization starts with is not random)
  assert.equal(await same(t, ask, "xa.x1"), "res w=0.000002 kind=str('p') k=1");
});

it("a text that several levels hand down: each one reads its name in the level above it, or where the text is defined", async (t) => {
  const cell = (name, own, body) => `.subckt ${name} a b ${own}\n${body}\n.ends\n`;
  const fileOf = async (text, level) =>
    (await written(t, `${text}xa 1 0 coil file=str('coil.s2p')\n`, {}, level)).instances[0].params;
  // Under one name all the way down
  const one = `${cell("line", "file=str('none')", ".model sm s tstonefile=str(file)\ns1 a b 0 0 mname=sm")}${cell("mid", "file=str('none')", "x1 a b line file=str(file)")}${cell("coil", "file=str('none')", "x1 a b mid file=str(file)")}`;
  for (const option of [LOCAL, ""]) {
    assert.deepEqual(await fileOf(option + one, "xa.x1.x1"), [
      { name: "file", text: "str('coil.s2p')" },
    ]);
  }
  // A level between has another text for the name that a text further up reads
  const reader = `${cell("load", "of=str('none')", "r1 a b 1")}${cell("line", "", "x1 a b load of=text")}`;
  assert.deepEqual(
    await fileOf(
      `${LOCAL}${reader}${cell("mid", "file=str('mid')", "x1 a b line")}${cell("coil", "file=str('none')", ".param text=str(file)\nx1 a b mid")}`,
      "xa.x1.x1",
    ),
    [{ name: "text", text: "str('coil.s2p')" }],
  );
  // (one that leads back to itself is wrong in the netlist, too)
  assert.deepEqual(
    await fileOf(
      `${LOCAL}${reader}${cell("coil", "file=str('none')", ".param text=str(other) other=str(text)\nx1 a b line")}`,
      "xa.x1",
    ),
    [{ name: "text", text: "str(other)" }],
  );
});

it("a cell that cannot stand alone is refused, with the cell that can", async (t) => {
  const inv = ".subckt inv a y\nm1 y a 0 0 nch w='two(1u)' l=1u\nxr y 0 load\n.ends\n";
  const model = ".model nch nmos level=1 vto=0.2\n";
  const load = ".subckt load a b\nr1 a b 5k\n.ends\n";
  const two = ".param two(x)='x*3'\n";
  const refused = async (top, around, level = "xb.x1") =>
    (
      await write(
        await asker(t, {
          "a.sp": `* a\n${top}${inv}.subckt block a y\n${around}x1 a y inv\n.ends\nxb 1 2 block\nv1 1 0 1\n.end\n`,
        }),
        level,
      )
    ).error;
  assert.equal(
    await refused("", model + load + two),
    "the cell inv uses the model nch, which is defined inside the cell block: take that one",
  );
  assert.equal(
    await refused(NCH, load + two),
    "the cell inv uses the cell load, which is defined inside the cell block: take that one",
  );
  assert.equal(
    await refused(NCH + load.replace("5k", "1k"), two),
    "the cell inv uses the function two(), which is defined inside the cell block: take that one",
  );
  assert.equal(await refused(NCH + load + two, ""), undefined);
  assert.equal(await refused("", model + load + two, "xb"), undefined);
});

it("a cell that decides in an .if with a name that it sets itself is refused where alone it would be another circuit", async (t) => {
  const cell =
    ".subckt pick p q\n.if (w<1)\nr1 p q 1\n.param w=5\n.else\nr2 p q 2\n.endif\n.ends\n";
  const why =
    /^the cell pick takes another branch of an \.if where it stands alone, .*: take the cell around it, or the netlist itself$/;
  const top = (w) =>
    `.param w=${w}\n${cell}.subckt amp p q w=0.5\nx1 p q pick\n.ends\nxa 1 0 amp\nv1 1 0 1\n`;
  const alone = async (w, level) => written(t, LOCAL + top(w), {}, level);
  assert.match((await alone(7, "xa.x1")).error, why);
  assert.equal((await alone(7, "xa")).error, undefined);
  // (there the top level leads to the same branch)
  assert.deepEqual(linesOf(await alone(0.7, "xa.x1")), ["pick"]);
  assert.deepEqual(linesOf(await written(t, cell + "xa 1 0 pick w=0.5\nv1 1 0 1\n", {}, "xa")), [
    "pick w=0.5",
  ]); // (without the option the line counts for both)
});

it("only what a cell really uses of the text around it is a reason to refuse it, and that is one also in a file for several cells", async (t) => {
  const res = ".subckt res p q\nr1 p q 10\n.ends\n";
  const around = (own, cell = "res") =>
    `.subckt amp p q\n${own}x1 p q ${cell}\nr9 p q 'size(5)'\n.ends\nxa 1 0 amp\nv1 1 0 1\n`;
  const size = ".param size(x)='x*2'\n";
  // A word in a comment, a function of the top level with the same name, and one that only the cell
  // around calls
  for (const [top, of] of [
    ["* its size (in um) is fixed\n", "xa.x1"],
    [".param size(x)='x*3'\n", "xa.x1"],
    ["", ["xa.x1", "xa"]],
  ]) {
    assert.equal((await written(t, top + res + around(size), {}, of)).error, undefined);
  }
  // It calls the function, in a file with models that is only included
  const called = await written(
    t,
    `.include 'cells.inc'\n${around(size)}`,
    { "cells.inc": `.model rm r\n${res.replace("10", "'size(10)'")}` },
    "xa.x1",
  );
  assert.equal(
    called.error,
    "the cell res uses the function size(), which is defined inside the cell amp: take that one",
  );
  // Two instances of one cell are in it, and only the cell around the first one has a function of
  // its own (`parhier=local`)
  const leaf_ = ".subckt leaf p q\nr1 p q 'size(10)'\n.ends\n";
  const mid = (name, own) => `.subckt ${name} p q\n${own}x1 p q leaf\n.ends\n`;
  const both = (own) =>
    `${leaf_}${mid("mid", size)}${mid("mid2", own)}.subckt low p q\nx1 p q mid2\n.ends\n.subckt cell p q\nx1 p q mid\nx2 p q low\n.ends\n${around(size, "cell")}`;
  assert.equal(
    (await written(t, LOCAL + both(""), {}, "xa.x1")).error,
    "the cell cell uses the function size(), which is defined inside the cell amp: take that one",
  );
  assert.equal((await written(t, LOCAL + both(size), {}, "xa.x1")).error, undefined);
  assert.equal(
    (await written(t, both(size), {}, "xa.x1")).error,
    "the cell cell uses the function size(), which is defined inside the cell amp: take that one",
  ); // (without the option the outer one counts)
  // An instance in it is a cell that only the text around it defines: alone, and with that cell in
  // the same file
  const inner = `.subckt sub p q\nr1 p q 5k\n.ends\n`;
  const leaf = ".subckt leaf p q\nx1 p q sub\n.ends\n";
  const why =
    "the cell leaf uses the cell sub, which is defined inside the cell amp: take that one";
  for (const of of ["xa.x1", ["xa", "xa.x1"]]) {
    assert.equal(
      (await written(t, inner.replace("5k", "1k") + leaf + around(size + inner, "leaf"), {}, of))
        .error,
      why,
    );
  }
  assert.equal(
    (
      await written(
        t,
        `.subckt load p q\nx1 p q leaf\n.ends\n${leaf.replace("q sub", "q load")}.subckt amp p q\n.subckt load p q\nr1 p q 5k\n.ends\nx1 p q leaf\n.ends\nxa 1 0 amp\nv1 1 0 1\n`,
        {},
        "xa.x1",
      )
    ).error,
    why.replace("sub", "load"),
  ); // (alone it would call itself)
});

it("several cells go into one file: each once, with all that they need", async (t) => {
  const ask = await asker(t, { "input.ckt": DECK, "models.lib": CORNERS });
  const both = await write(ask, ["xi1", "xi0", "xi0.xb"]);
  assert.match(both.first, /: the cells mirror, ota, other of /);
  assert.deepEqual(
    [linesOf(both), both.instances.map((one) => one.path), both.cells],
    [["other", "ota", "mirror w1=0.000004"], ["xi1", "xi0", "xi0.xb"], 0],
  );
  assert.deepEqual(
    [...both.text.matchAll(/^\.subckt (\w+)/gm)].map(([, name]) => name),
    ["mirror", "other", "ota"],
  ); // (in the order of the netlist)
  assert.equal([...both.text.matchAll(/^\.lib /gm)].length, 1);
  assert.match((await write(ask, ["xi1", "xi7"])).error, /no instance has this path/);
});

it("the mark at the start of a file of Windows does not get into the middle of another one", async (t) => {
  const mark = "\ufeff";
  const ask = await asker(t, {
    "a.sp": "* a\n.include 'cells.inc'\nx1 1 0 a\nv1 1 0 1\n.end\n",
    "cells.inc": `${mark}.subckt a b c\nr1 b c 1\n.ends\n`,
  });
  assert.equal((await write(ask, "x1")).text, ".subckt a b c\nr1 b c 1\n.ends\n");
});

it("an encrypted text and the letters of other languages stay as they are, byte by byte; so do the ends of the lines", async (t) => {
  const secret = ".prot freelib\n{x'(9=.subckt \xff\xfe\n+ ')}\x01\n.unprot\n";
  const text =
    `* \xb5\n.param r0=1k $ in \xb5m\n${secret}.subckt a in out\nr1 in out r0 $ 5 \xb5\n.ends\nx1 1 0 a\nv1 1 0 1\n.end\n`.replaceAll(
      "\n",
      "\r\n",
    );
  const ask = await asker(t, { "a.sp": "* a\n.end\n" });
  const file = ask.file("b.sp");
  fs.writeFileSync(file, text, "latin1");
  const engine = new Engine(process.env.CIRCUIT_ENGINE, file, () => {});
  t.after(() => engine.dispose());
  const own = Object.assign((...question) => engine.ask(...question), { file: ask.file });
  assert.equal(
    (await write(own, "x1")).text,
    text
      .split("\r\n")
      .slice(1, 9)
      .map((line) => `${line}\r\n`)
      .join(""),
  );
});

it("a CR alone ends a line, too: one that got lost in a comment, or all of them in a file of an old Mac", async (t) => {
  const cell = (at) =>
    `.subckt a in out\nr1 in out r0\n+ m=2\nv1 in out pwl pwlfile='${at("w.txt")}'\n.ends\n`;
  const deck = `* a\n* lost: \r in a comment\n.param r0=1k\n${cell((name) => name)}x1 1 0 a\nv1 1 0 1\n.end\n`;
  const ask = await asker(t, { "lost.sp": deck });
  const mac = await asker(t, { "mac.sp": deck.replace("\r", "").replaceAll("\n", "\r") });
  assert.equal((await write(ask, "x1")).text, `.param r0=1k\n${cell(ask.file)}`);
  assert.equal(
    (await write(mac, "x1")).text.replace(/\r\n?/g, "\n"),
    `.param r0=1k\n${cell(mac.file)}`,
  );
});

it("files: one with models is included, one with cells is copied, and each path is a full one", async (t) => {
  const ask = await asker(t, {
    "top.sp":
      "* top\n.include 'cells.inc'\n.include 'all.inc'\n.include 'gone/away.inc'\n.lib 'gone/k.lib' ss\n.hdl \"amp.va\"\n.option search='more' $ a folder\nx1 a b amp\nv1 a 0 1\n.end\n",
    "cells.inc":
      ".subckt amp a b\n.include 'inner.inc'\nx1 a b buf\nx2 a b nch_mac w=1u\nx3 a b lost\n.ends\n.subckt buf a b\nm1 a b 0 0 nch w=1u l=1u\nm2 a b 0 0 gone w=1u l=1u\n.ends\n.subckt unused a b\nr1 a b 1\n.ends\n",
    "inner.inc": "r1 a b 1k\n",
    "all.inc": ".include 'nch.mod'\n.subckt nch_mac a b w=1u\nm1 a b 0 0 nch w=w l=1u\n.ends\n",
    "nch.mod": ".model nch nmos\n",
    "amp.va": "module amp;\nendmodule\n",
  });
  const one = await write(ask, "x1");
  const at = ask.file;
  // (the simulator looks for what is not here where it did before: in the folder of the netlist,
  // and in those of `.option search`)
  assert.equal(
    one.text,
    `.option search='${path.dirname(at("top.sp"))}'\n.subckt amp a b\n.include '${at("inner.inc")}'\nx1 a b buf\nx2 a b nch_mac w=1u\nx3 a b lost\n.ends\n.subckt buf a b\nm1 a b 0 0 nch w=1u l=1u\nm2 a b 0 0 gone w=1u l=1u\n.ends\n` +
      `.include '${at("all.inc")}'\n.include 'gone/away.inc'\n.lib 'gone/k.lib' ss\n.hdl "${at("amp.va")}"\n.option search='${at("more")}'\n`,
  );
  assert.deepEqual(
    [one.included, one.missing],
    [
      [at("inner.inc"), at("all.inc")],
      ["gone", "gone/away.inc", "gone/k.lib", "lost"],
    ],
  );
});

it("names of files in the lines get their full paths: what is written goes into another folder", async (t) => {
  const top = (at) => `* names
.hdl "${at("amp")}" $ hdl 'x.va'
.hdl
+ '${at("va/b.va")}' b_alias
.hdl \\
 '${at("c.va")}'
.model smod S tstonefile='${at("chan.s4p")}' z0=50
.option sim_dspf='xamp ${at("amp.spf")}' sim_spef = '${at("gone.spef")}'
.param wave=str('in.txt')
.subckt amp a y
* pwlfile='in.txt'
v1 a y pwl file="${at("in.txt")}" r=0 $ file='in.txt'
v2 a y pwl
+ PWLFile = ${at("in.txt")} td=1n
v3 a y pwl pwlfile=wave
v4 a y pwl pwlfile='${at("not here.txt")}'
v5 a y pwl \\
  pwlfile='${at("in.txt")}' \\\\
  r=0
xa a y ampva
xb a y other
xc a y third
xd a y nobody
.prot freelib
pwlfile='in.txt'
.unprot
.ends
`;
  const plain = (name) => name;
  const ask = await asker(t, {
    "top.sp": `${top(plain)}x1 1 0 amp\nv1 1 0 1\n.end\n`,
    "amp.va": "// amp\nmodule ampva(a, y);\nendmodule\n",
    "c.va": "module third(a, y);\nendmodule\n",
    "chan.s4p": "",
    "amp.spf": "",
    "in.txt": "",
  });
  fs.mkdirSync(ask.file("va"));
  fs.writeFileSync(ask.file("va/b.va"), "module\n  Other (a, y);\nendmodule");
  const { text, missing } = await write(ask, "x1", "verify/amp/amp.sp");
  const at = (name) => ask.file(name === "amp" ? "amp.va" : name);
  // (a file that is not there: its folder is known, and where the simulator runs it can be there.
  // With a blank in the name it stays)
  assert.equal(
    text,
    top((name) => (name === "not here.txt" ? name : at(name))).replace("* names\n", ""),
  );
  assert.deepEqual(missing, [at("gone.spef"), "nobody", "not here.txt"].sort());
});

it("where the simulator has to look for files: also in the folder of the netlist, if a name in another file counts from there", async (t) => {
  const files = {
    "top.sp":
      "* top\n.lib 'all.lib' tt\n.subckt cell a b\nm1 a b 0 0 nch w=1u l=1u\n.ends\nx1 1 0 cell\nv1 1 0 1\n.end\n",
    "all.lib": "* all\n.lib tt\n.include 'nch.inc'\n.endl\n",
    "nch.inc": ".model nch nmos level=1\n",
  };
  const cell = ".subckt cell a b\nm1 a b 0 0 nch w=1u l=1u\n.ends\n";
  const beside = await asker(t, files);
  const above = await asker(t, {
    "top.sp": files["top.sp"].replace("all.lib", "models/all.lib"),
    "nch.inc": files["nch.inc"],
  });
  assert.equal(
    (await write(beside, "x1", "verify/cell.sp")).text,
    `.lib '${beside.file("all.lib")}' tt\n${cell}`,
  );
  fs.mkdirSync(above.file("models"));
  fs.writeFileSync(above.file("models/all.lib"), files["all.lib"]);
  const again = await asker(t, above.file("top.sp"));
  const one = await write(
    Object.assign((...question) => again(...question), { file: above.file }),
    "x1",
    "verify/cell.sp",
  );
  assert.equal(
    one.text,
    `.option search='${path.dirname(above.file("top.sp"))}'\n.lib '${above.file("models/all.lib")}' tt\n${cell}`,
  );
  // A name that only the shell knows stays as it is
  const home = await asker(t, {
    "top.sp": `* top\n.include "$PDK/x.inc"\n.lib '~/m.lib' tt\n${cell}x1 1 0 cell\nv1 1 0 1\n.end\n`,
  });
  const two = await write(home, "x1");
  assert.deepEqual(
    [two.text, two.missing],
    [`.include '$PDK/x.inc'\n.lib '~/m.lib' tt\n${cell}`, ["$PDK/x.inc", "nch", "~/m.lib"]],
  );
});

const RVA =
  ".subckt a p q\nx1 p q rva\n.model s1 s tstonefile='chan.s2p'\n.ends\nx1 1 0 a\nv1 1 0 1\n";
const rva = "module rva(a, b);\nendmodule\n";
it("names of other files in a file that stays as it is: they count from the folder of the netlist, or are told", async (t) => {
  // (`models` is a folder of the netlist: the file in it is there before the netlist is opened)
  const under = async (files) => {
    const ask = await asker(t, {
      "top.sp": `* top\n.lib 'models/all.lib' tt\n${RVA}.end\n`,
      ...files,
    });
    fs.mkdirSync(ask.file("models"));
    fs.writeFileSync(
      ask.file("models/all.lib"),
      "* all\n.lib tt\n.hdl 'rva.va'\n.model s2 s tstonefile='chan.s2p'\n.endl tt\n",
    );
    const again = await asker(t, ask.file("top.sp"));
    const { text, missing } = await write(
      Object.assign((...question) => again(...question), { file: ask.file }),
      "x1",
      "verify/cell.sp",
    );
    return [text.split("\n")[0].replace(path.dirname(ask.file("top.sp")), "D"), missing];
  };
  assert.deepEqual(await under({ "rva.va": rva, "chan.s2p": "" }), [".option search='D'", []]);
  assert.deepEqual(await under({ "chan.s2p": "" }), [".option search='D'", ["rva"]]);
});

it("a file of modules that is not here: where the simulator looks for more files, its name stays, as that of other files", async (t) => {
  const { text, missing } = await written(
    t,
    `.option search='/pdk/va'\n.hdl 'rva.va'\n.include 'models.inc'\n${RVA}`,
  );
  assert.equal(
    text,
    `.option search='D'\n.option search='/pdk/va'\n.hdl 'rva.va'\n.include 'models.inc'\n${RVA.split("x1 1 0 a")[0]}`,
  );
  assert.deepEqual(missing, ["chan.s2p", "models.inc", "rva", "rva.va"]);
});

it("a formula is no name of a file, and names stand in new lines of options, in the next line, and in str(), too", async (t) => {
  const cap =
    ".subckt cap a b profile=1\nc1 a b '1f*profile'\n.ends\n.subckt a y w0=1\nxc y 0 cap profile='w0*1e6'\n.ends\n";
  const own = await written(t, `${cap}x1 1 a\nv1 1 0 1\n`);
  assert.deepEqual([own.text, own.missing], [cap, []]);
  const inv = (at) =>
    `.subckt inv a y\nv1 a 0 pwl pwlfile=\n+ '${at}in.txt'\nx1 a y nport file=str('${at}chan.s2p')\n.ends\n.subckt nport a y file=str('x')\ns1 a y 0 0 mname=sm\n.model sm s tstonefile=str(file)\n.ends\n`;
  const names = await written(
    t,
    `.option post=2 sim_dspf='inv inv.spf' scale=1\n${inv("")}x1 1 2 inv\nv2 1 0 1\n`,
    { "inv.spf": "*|DSPF 1.5\n", "in.txt": "0 0\n", "chan.s2p": "" },
  );
  assert.deepEqual(
    [names.text, names.missing],
    [`.option sim_dspf='inv D/inv.spf'\n.option scale=1\n${inv("D/")}`, []],
  );
});

it("a file that a cell includes and that cannot be read here: the simulator can have it, so it gets the full path, and the answer names it", async (t) => {
  const ask = await asker(t, {
    "top.sp":
      "* top\n.subckt ota a b\n.include 'rc/ota.spf'\nr1 a b 1\n.subckt in a b\n.lib \"k.lib\" ss\n.ends\nx1 a b in\n.ends\nx1 a b ota\nv1 a 0 1\n.end\n",
  });
  const one = await write(ask, "x1", "verify/ota.sp");
  const at = ask.file;
  assert.equal(
    one.text,
    `.subckt ota a b\n.include '${at("rc/ota.spf")}'\nr1 a b 1\n.subckt in a b\n.lib '${at("k.lib")}' ss\n.ends\nx1 a b in\n.ends\n`,
  );
  assert.deepEqual([one.included, one.missing], [[], [at("k.lib"), at("rc/ota.spf")]]);
});

// The netlist `top` with more files, for what it lacks
async function withMore(t, files, ...more) {
  const ask = await asker(t, files);
  const engine = new Engine(
    process.env.CIRCUIT_ENGINE,
    ask.file("top.sp"),
    () => {},
    more.map(ask.file),
  );
  t.after(() => engine.dispose());
  return Object.assign((...question) => engine.ask(...question), { file: ask.file });
}

it("the files that a person adds for what the netlist lacks: only that is taken from them, and it counts less", async (t) => {
  const more =
    "* more\n.param w0=5u l0=2u\n.model nch nmos\n.model pch pmos\n.subckt amp a b\nm1 a b 0 0 nch w=w0 l=l0\n.ends\n.subckt other a b\nr1 a b 1\n.ends\nr9 a b 1\n.end\n";
  const secret = "* secret\n.prot freelib\n{x'\n.unprot\n";
  const top = "* top\n.param w0=1u\nx1 a b amp\nv1 a 0 1\n.end\n";
  const ask = await withMore(
    t,
    { "top.sp": top, "more.sp": more, "secret.inc": secret },
    "more.sp",
    "secret.inc",
  );
  const taken =
    ".param w0=5u l0=2u\n.model nch nmos\n.model pch pmos\n.subckt amp a b\nm1 a b 0 0 nch w=w0 l=l0\n.ends\n";
  assert.equal((await write(ask, "x1")).text, `${taken}.param w0=1u\n`);
  // Something is still missing: it can be in the text that nobody here can read
  const lacks = await withMore(
    t,
    { "top.sp": top, "more.sp": more.replace(".model nch nmos\n", ""), "secret.inc": secret },
    "more.sp",
    "secret.inc",
  );
  const one = await write(lacks, "x1");
  assert.equal(
    one.text,
    `${taken.replace(".model nch nmos\n", "")}.include '${lacks.file("secret.inc")}'\n.param w0=1u\n`,
  );
  assert.deepEqual([one.missing, one.included], [["nch"], [lacks.file("secret.inc")]]);
});

it("such a file can be a whole testbench: its other runs do not end the netlist, and a corner of its own does not come along", async (t) => {
  const amp = ".subckt amp a b\nm1 b a 0 0 nch w=2u l=1u\n.ends\n";
  const top = ".subckt two a y\nx1 a b amp\nx2 b y amp\n.ends\n";
  const runs = "xt 5 0 amp\nv5 5 0 1\n.op\n.alter\n.temp 125\n.end\n";
  const ask = await withMore(
    t,
    {
      "top.sp": `* top\n.model nch nmos\n${top}x1 1 2 two\nv1 1 0 1\n.op\n.end\n`,
      "amp.sp": `* its own testbench\n${amp}${runs}`,
    },
    "amp.sp",
  );
  assert.equal((await write(ask, "x1")).text, `${amp}.model nch nmos\n${top}`);
  const lib =
    "* pdk\n.lib tt\n.model nch nmos vto=0.4\n.endl\n.lib ss\n.model nch nmos vto=0.5\n.endl\n.lib pmos\n.model pch pmos\n.endl\n";
  const own = await withMore(
    t,
    {
      "top.sp": "* top\n.lib 'pdk.lib' ss\nx1 1 0 amp\nv1 1 0 1\n.end\n",
      "amp.sp": `* amp\n.lib 'pdk.lib' tt\n${amp}${runs}`,
      "pdk.lib": lib,
    },
    "amp.sp",
  );
  assert.equal((await write(own, "x1")).text, `${amp}.lib '${own.file("pdk.lib")}' ss\n`);
  // (but the section that has a model which is used)
  const both = amp.replace("nch", "pch");
  const needs = await withMore(
    t,
    {
      "top.sp": "* top\n.lib 'pdk.lib' ss\nx1 1 0 amp\nv1 1 0 1\n.end\n",
      "amp.sp": `* amp\n.lib 'pdk.lib' tt\n.lib 'pdk.lib' pmos\n${both}${runs}`,
      "pdk.lib": lib,
    },
    "amp.sp",
  );
  assert.equal(
    (await write(needs, "x1")).text,
    `.lib '${needs.file("pdk.lib")}' pmos\n${both}.lib '${needs.file("pdk.lib")}' ss\n`,
  );
});

it("an extracted netlist, or one that includes it, is included as it is: not all of its lines are read", async (t) => {
  const spf =
    "*|DSPF 1.5\n*|DIVIDER /\n.SUBCKT INV A Y VSS\n*|GROUND_NET VSS\n*|NET Y 1f\n*|I (M1:D M1 D B 0)\nCg1 Y VSS 1f\nM1 Y A VSS VSS nch W=1u L=1u\n.ENDS\n";
  const ask = await asker(t, {
    "inv.spf": spf,
    "top.sp": "* top\n.include 'inv.spf'\n.model nch nmos\nx1 1 2 0 INV\nv1 1 0 1\n.end\n",
  });
  const alone = await write(ask, "INV");
  assert.deepEqual(
    [alone.error, alone.text, alone.included, alone.missing],
    [undefined, `.include '${ask.file("inv.spf")}'\n`, [ask.file("inv.spf")], ["nch"]],
  );
  const top = await asker(t, ask.file("top.sp"));
  const one = await write(
    Object.assign((...question) => top(...question), { file: ask.file }),
    "x1",
    "two.sp",
  );
  assert.equal(one.text, `.include '${ask.file("inv.spf")}'\n.model nch nmos\n`);
  // What an extractor writes above its cells is no reason against it, neither for this cell nor for
  // another one
  const titled = `*|DSPF 1.5\n.TITLE chip\n${spf.slice(spf.indexOf("*|DIV"))}`;
  const buf = `${NCH}.subckt buf a y\nm1 y a 0 0 nch w=1u l=1u\n.ends\n`;
  const use = (more) => `${more}${buf}x1 1 2 buf\nx2 1 3 0 INV\nv1 1 0 1\n`;
  for (const of of ["x1", "x2"]) {
    assert.equal(
      (await written(t, use(".include 'inv.spf'\n"), { "inv.spf": titled }, of)).text,
      `.include 'D/inv.spf'\n${NCH}${of === "x1" ? buf.slice(NCH.length) : ""}`,
    );
  }
  assert.equal(
    (
      await write(
        await withMore(t, { "top.sp": `* top\n${use("")}.end\n`, "inv.spf": titled }, "inv.spf"),
        "x1",
      )
    ).text,
    buf,
  );
  // With devices of its own it is no file for a testbench
  const chip = await asker(t, { "chip.spf": `${spf}X1 A Y 0 INV\nV1 A 0 1\n` });
  assert.match(
    (await write(chip, "X1")).error,
    /chip\.spf is a DSPF file with devices outside of its cells: include it in the testbench as it is/,
  );
});

it("what a cell can need and the parser does not read goes along, and what does not is told", async (t) => {
  const cell =
    ".subckt cell a b\nm1 a b 0 0 nch w=1 l=1\nm2 a b 0 0 late w=1 l=1\nm3 a b 0 0 nch_mac w=1 l=1\nm4 a b 0 0 bin w=9 l=1\n.ends\n";
  const mac = ".subckt nch_mac d g s b w=1 l=1\nm1 d g s b nch w=w l=l\n.ends\n";
  const kept =
    ".option macmod=1\n.model nch nmos level=1\n.model bin.1 nmos level=54 lmin=0.1 lmax=2 wmin=1 wmax=2\n.material copper metal conductivity=5.8e7\n.malias nch=nmos_1\n.variation\n.global_variation\nnmos nch vth0=0.07\n.end_global_variation\n.end_variation\n";
  const faults = ".option scale=1u bogus==3\n.model late nmos level=1 vto='0.4\n";
  const ask = await asker(t, {
    "a.sp": `* a\n${kept}${faults}${mac}${cell}.subckt unused a b\n.param bad='1\n.ends\nx1 1 0 cell\nv1 1 0 1\n.mosra reltotaltime=1e8\n.temp 85\n.op\n.wrong 5\n.alter\n.option later==2\n.end\n`,
  });
  const one = await write(ask, "x1");
  // (the simulator says what is wrong with them)
  assert.equal(one.text, `${kept}${faults}${mac}${cell}`);
  assert.deepEqual([one.missing, one.left], [[], [".mosra", ".wrong"]]);
});

it("a statement that the parser cannot read, or not all of it, keeps its place and is there once", async (t) => {
  const inv = ".subckt inv a y\nm1 y a 0 0 nch w=1u l=1u\n.ends\n";
  const use = `${inv}x1 1 2 inv\nv1 1 0 1\n`;
  const textOf = async (top, files) => (await written(t, top + use, files)).text;
  // In a branch of an `.if` it counts, or it does not
  const branches =
    ".param c=1\n.if (c==2)\n.param vt=0.4 )\n.else\n.param vt=0.5\n.endif\n.model nch nmos level=1 vto=vt\n";
  assert.equal(await textOf(branches), branches + inv);
  // What is wrong stands behind what is copied
  const files = {
    "m.inc": NCH,
    "m.lib": `* m\n.lib tt\n${NCH}.endl tt\n`,
    "runs.inc": "* runs\n.alter\n.param c=2\n",
  };
  assert.equal(
    await textOf(
      ".option artist=2 psf=2 scale=1u ; from Virtuoso\n.include m.inc ; the models\n.lib m.lib tt ; the corner\n",
      files,
    ),
    `.option scale=1u\n.include 'D/m.inc'\n.lib 'D/m.lib' tt\n${inv}`,
  );
  // What is only wrong with a comment, or with the rest of a line, is no statement for the cell:
  // neither in a cell, nor in a section
  assert.equal(
    await textOf(`.subckt other a y\n.param wn=9u ; of another cell\nr1 a y wn\n.ends\n${NCH}`),
    NCH + inv,
  );
  const own = ".subckt load a\n.include r.inc ; the resistor\n.ends\n";
  const sections =
    ".lib tt\n.param vt=0.4\n.endl tt typical corner\n.lib ff ; the fast one\n.param vt=0.3 ; faster\n.endl ff\n.lib 'top.sp' tt\n";
  assert.equal(
    (await written(t, `${own}x2 1 load\nv1 1 0 1\n`, { "r.inc": "r1 a 0 1k\n" }, "x2")).text,
    ".subckt load a\n.include 'D/r.inc'\n.ends\n",
  );
  assert.equal(await textOf(sections + NCH), `.lib 'D/top.sp' tt\n${NCH}${inv}`);
  // (behind an `.alter` it is one of another run)
  assert.equal(await textOf(`${use}${NCH}.include 'runs.inc'\n.param c=3 )\n* `, files), inv + NCH);
});

it("a .connect of two nets of all levels makes one net in each cell: it is told, and one that only the top level has is not", async (t) => {
  const cell = ".subckt a p\nr1 p vddx 1\n.ends\n";
  const { left, text } = await written(
    t,
    `.global vdd! vddx\n.connect vdd! vddx\n.connect o1 o2\n.mosra reltotaltime=1\n${cell}x1 1 a\nr1 o1 1 1\nr2 o2 1 1\nr3 vdd! vddx 1\nv1 vdd! 0 1\n`,
  );
  assert.deepEqual([left, text], [[".connect vdd! vddx", ".mosra"], `.global vdd! vddx\n${cell}`]);
});

it("files that include each other", async (t) => {
  assert.equal(
    (
      await written(t, ".include 'a.inc'\n.subckt a p q\nr1 p q 1\n.ends\nx1 1 0 a\nv1 1 0 1\n", {
        "a.inc": "* a\n.param c=1\n.include 'b.inc'\n",
        "b.inc": "* b\n.param d=1\n.include 'a.inc'\n",
      })
    ).text,
    ".param c=1\n.param d=1\n.subckt a p q\nr1 p q 1\n.ends\n",
  );
});

it("a file of one line that is included twice is there twice: the last value of a parameter counts", async (t) => {
  const text =
    "* top\n.include 'one.inc'\n.include 'models.inc'\n.include 'one.inc'\n.subckt inv a y\nm1 y a 0 0 nch w=wn l=1u\n.ends\nx1 1 2 inv\nv1 1 0 1\n.end\n";
  assert.equal(
    await same(
      t,
      await asker(t, {
        "top.sp": text,
        "one.inc": "* a size\n.param wn=1u\n",
        "models.inc": `* another one\n.param wn=2u\n${NCH}`,
      }),
      "x1",
    ),
    "inv",
  );
});

it("nets that only a comment of a CDL file makes global are global for the simulator, too", async (t) => {
  const ask = await asker(t, {
    "a.cdl":
      "*.GLOBAL VDD! VSS!\n.SUBCKT INV A Y\nM1 Y A VSS! VSS! nch W=1u L=1u\nM2 Y A VDD! VDD! pch W=1u L=1u\n.ENDS\n.SUBCKT TOP A Y\nX1 A Y INV\n.ENDS\n",
  });
  const one = await write(ask, "TOP.X1");
  assert.match(one.text, /^\.global VDD! VSS!\n[^]*\.SUBCKT INV A Y\n/);
  assert.deepEqual([one.cells, one.missing], [0, ["nch", "pch"]]);
});

it("each branch of an .if can have a cell of its own", async (t) => {
  const ask = await asker(t, {
    "a.sp":
      "* a\n.param v=2\n.if (v==1)\n.subckt pick a b\nr1 a b 1\n.ends\n.else\nr5 q 0 1\n.subckt pick a b\nr1 a b 2\n.ends\n.endif\nx1 a 0 pick\nv1 a 0 1\n.end\n",
  });
  assert.equal(
    (await write(ask, "x1")).text,
    ".param v=2\n.if (v==1)\n.subckt pick a b\nr1 a b 1\n.ends\n.else\n.subckt pick a b\nr1 a b 2\n.ends\n.endif\n",
  );
});

it("it takes the place of no other file, and does not write what is no longer so", async (t) => {
  const deck =
    "* a\n.subckt a b c\n.subckt in b c\nr1 b c 1\n.ends\nx1 b c in\n.ends\nx1 1 0 a\nv1 1 0 1\n.end\n";
  const ask = await asker(t, { "a.sp": deck, "mine.sp": "* mine\n" });
  const refused = async (...given) => (await write(ask, ...given)).error;
  assert.match(await refused("x1", "mine.sp"), /mine\.sp is there already/);
  assert.match(await refused("x1", "a.sp"), /a\.sp belongs to the netlist that is open/);
  assert.match(await refused("x1", "mine.sp/b.sp"), /cannot be written: Not a directory/);
  assert.match(await refused(""), /the top level is no cell/);
  assert.match(
    await refused("x1.x1"),
    /in is defined inside the cell a and needs it: take that one/,
  );
  assert.match(await refused("x7"), /no instance has this path/);
  assert.equal((await write(ask, "x1")).replaced, false);
  assert.equal((await write(ask, "x1")).replaced, true); // (it takes the place of its own)
  fs.writeFileSync(ask.file("a.sp"), deck.replace("x1 b c in", "x1 c b in"));
  assert.match(
    await refused("x1"),
    /a\.sp has another text now than the one that was read: ask again/,
  );
  assert.deepEqual(
    [fs.readFileSync(ask.file("mine.sp"), "utf8"), fs.existsSync(ask.file("b.sp"))],
    ["* mine\n", false],
  );
});

it("a file that it has written is not replaced any more once somebody has changed it, or has it open as the netlist", async (t) => {
  const ask = await asker(t, {
    "a.sp": "* a\n.subckt a b c\nr1 b c 1\n.ends\nx1 1 0 a\nv1 1 0 1\n.end\n",
  });
  const one = await write(ask, "x1");
  const was = fs.readFileSync(one.file, "utf8");
  const refused = async (from, text) => (
    fs.writeFileSync(one.file, text),
    (await write(from, "x1")).error
  );
  for (const text of [
    was.replace("b c 1", "b c 2"),
    was + "x1 1 0 a\n.tran 1n 1u\n.end\n",
    was.replace("(", "(0"),
    "* Written by the Circuit Workbench: the cell a\n",
  ]) {
    assert.match(
      await refused(ask, text),
      /cell\.sp is there already, and it is no file of this kind, or somebody has changed it: take another name/,
    );
    assert.equal(fs.readFileSync(one.file, "utf8"), text);
  }
  // As it was written, but the netlist that is open: by its own name, or by a link
  fs.writeFileSync(one.file, was);
  fs.symlinkSync(one.file, ask.file("link.sp"));
  const open = Object.assign((...question) => itself.ask(...question), { file: ask.file });
  const itself = new Engine(process.env.CIRCUIT_ENGINE, one.file, () => {}, []);
  t.after(() => itself.dispose());
  assert.match(
    (await open("write", one.file, "a")).error ?? "",
    /cell\.sp belongs to the netlist that is open: take another name/,
  );
  assert.match(
    (await open("write", ask.file("link.sp"), "a")).error ?? "",
    /link\.sp belongs to the netlist that is open/,
  );
  assert.equal(fs.readFileSync(one.file, "utf8"), was);
  assert.equal((await write(ask, "x1")).replaced, true);
});
