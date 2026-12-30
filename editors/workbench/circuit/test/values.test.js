// The values that a netlist has as formulas, and what it says of the simulation: what the engine makes of them (../engine/parameters.h,
// ../engine/facts.cc), and how the page has them in words. It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const Words = require("../media/words");
const { toolsOf } = require("../picture");
const { it, asker } = require("./asker");

const near = (all) => all && Object.fromEntries(Object.entries(all).map(([name, x]) => [name, +x.toPrecision(6)]));
const calculatedOf = ({ elements }) => Object.fromEntries(elements.map((one) => [one.name, near(one.calculated)]));

const PDK = ["n", "p"].map((x) => `.subckt ${x}ch_mac d g s b l=30n w=100n multi=1\nm1 d g s b ${x}ch l=l w=w m=multi\n.ends\n.model ${x}ch ${x}mos level=1\n`).join("");
const DECK = `* formulas
.param wn=400n k=3
.param twice(x)='2*x'
.subckt inv a y vdd vss wp='2*wn' lp=30n
xmn y a vss vss nch_mac l=lp w=wn multi=1
xmp y a vdd vdd pch_mac l=lp w='wp*1.5' multi='k-1'
xmq y a vdd vdd pch_mac l=60n w='twice(wp)'
xmr y a vdd vdd pch_mac l=60n w='wp*nobody'
.ends
.subckt buf a y vdd vss wx=1u
xi0 a n vdd vss inv wp='wx*2'
xi1 n y vdd vss inv WP='3*wx' lp=40n
.ends
xb a b vdd 0 buf wx='k*1u'
xd a b vdd 0 buf
xe a b vdd 0 inv
`;

it("a formula on an X line comes with its number, also in a cell in a cell", async (t) => {
  const ask = await asker(t, { "tb.sp": `${DECK}${PDK}.end\n` }), level = (at) => ask("children", at), [xe, inner, deep, other] = await Promise.all(["xe", "xb", "xb.xi0", "xd.xi1"].map(level));
  assert.deepEqual(calculatedOf(xe), { xmn: { l: 3e-8, w: 4e-7 }, xmp: { l: 3e-8, w: 1.2e-6, multi: 2 }, xmq: { w: 1.6e-6 }, xmr: undefined }); // (nobody knows what `nobody` is)
  assert.deepEqual([xe, inner, deep, other].map((one) => near(one.calculated)), [{ wp: 8e-7 }, { wx: 3e-6 }, { wp: 6e-6 }, { WP: 3e-6 }]); // (its own ones: as passed, or by default)
  assert.deepEqual([calculatedOf(inner).xi0, calculatedOf(deep).xmp, calculatedOf(other).xmn], [{ wp: 6e-6 }, { l: 3e-8, w: 9e-6, multi: 2 }, { l: 4e-8, w: 4e-7 }]);
  // what is written stays as it is, and so the values of the circuit
  assert.deepEqual([xe.elements[1].given, inner.elements[0].given], [{ l: "lp", w: "wp*1.5", multi: "k-1" }, { wp: "wx*2" }]);
  // one element, and the list of all devices, have them too
  assert.deepEqual(near((await ask("element", "xb.xi0", "xmp")).element.calculated), { l: 3e-8, w: 9e-6, multi: 2 });
  const { cells } = await ask("devices", "xb.xi0", 100);
  assert.deepEqual(cells[0].devices.map((one) => near(one.calculated)).slice(0, 2), [{ l: 3e-8, w: 4e-7 }, { l: 3e-8, w: 9e-6, multi: 2 }]);
});

it("where a parameter comes from is what the options say", async (t) => {
  const deck = (more) => `* scope\n${more}.param w=5u\n.subckt pair d g w=1u\nxm d g 0 0 nch_mac w='2*w' l=30n\n.ends\nx1 a b pair\nx2 a b pair w=3u\n${PDK}.end\n`;
  // The value on the line of the device of a PDK is the one that its transistor has
  const widths = async (more) => {
    const ask = await asker(t, { "tb.sp": deck(more) });
    return Promise.all(["x1", "x2"].map(async (at) => {
      const [line, device] = await Promise.all([at, `${at}.xm`].map((level) => ask("children", level))), { w } = near(line.elements[0].calculated);
      assert.equal(near(device.elements[0].params).w, w);
      return w;
    }));
  };
  // (HSPICE without the option: global. Then the `w` at the top counts for each `w`, whatever a line says)
  assert.deepEqual([await widths(".option parhier=local\n"), await widths(".option parhier=global\n"), await widths("")], [[2e-6, 6e-6], [5e-6, 5e-6], [5e-6, 5e-6]]);
});

it("a netlist of definitions alone has the numbers of its defaults", async (t) => {
  const cells = `* cells\n.param wn=100n\n.subckt inv a y vdd vss wp='2*wn'\nxmp y a vdd vdd pch_mac l=30n w='wp*2'\n.ends\n`;
  const [one, alone] = await Promise.all([cells + PDK, cells].map(async (text) => (await asker(t, { "cells.cdl": text }))("children", "inv")));
  assert.deepEqual([near(one.calculated), calculatedOf(one), near(alone.calculated)], [{ wp: 2e-7 }, { xmp: { w: 4e-7 } }, { wp: 2e-7 }]);
  assert.deepEqual([alone.elements[0].calculated, near(alone.elements[0].params)], [undefined, { l: 3e-8, w: 4e-7 }]); // (without the cell of the PDK it is a device of the circuit, with its numbers)
});

it("the corner: which sections of which libraries, and the options", async (t) => {
  const ask = await asker(t, {
    "tb.sp": "* tb\n.lib 'models.lib' tt\n.lib \"models.lib\" res_typ\n.option post ingold=2\n+ scale=1u\n.temp -40 25\nr1 a 0 rpoly l=1 w=1\n.op\n.end\n",
    "models.lib": "* models\n.lib tt\n.lib 'nmos.lib' nmos_tt\n.endl tt\n.lib ff\n.model nch nmos level=1 vto=0.3\n.endl ff\n.lib res_typ\n.model rpoly r rsh=100\n.endl\n", "nmos.lib": ".lib nmos_tt\n.model nch nmos level=1 vto=0.4\n.endl\n",
  });
  const { libraries, options, temperatures } = await ask("simulation");
  // (the section that `tt` itself takes from another file is no choice of who has written this netlist)
  assert.deepEqual(libraries.map(({ section, library, file, line }) => [section, path.basename(library), path.basename(file), line]), [["tt", "models.lib", "tb.sp", 2], ["res_typ", "models.lib", "tb.sp", 3]]);
  assert.deepEqual([options.map(({ name, text, line }) => [name, text, line]), temperatures.length], [[["post", undefined, 4], ["ingold", "2", 4], ["scale", "1u", 5]], 2]);
  assert.equal(Words.corner(libraries[0]), "tt of models.lib");
});

it("two versions of a netlist: values that follow from the layout are no change of the circuit", async (t) => {
  const deck = (layout, w) => `* pdk\nx1 d g s b nch_mac l=30n w=${w} ${layout}\nx2 d g s b nch_mac l=30n w=1u ${layout}\n${PDK}.end\n`;
  const ask = await asker(t, { "new.sp": deck("sa=2u sa1=3u spa2=0.3u sodx1=1u enx=2u sca=1.5", "2u"), "old.sp": deck("sa=1u sa1=2u spa2=0.2u sodx1=2u enx=1u sca=2.5", "1u") }), { cells: [{ rows }] } = await ask("compare", ask.file("old.sp"));
  assert.deepEqual(rows.map(({ element, is, values = [] }) => [element, is, values]), [["x1", "changed", [["w", "1u", "2u"]]], ["x2", "changed", []]], JSON.stringify(rows));
});

// The answer to `checks` is kept, because it takes seconds for a very large netlist. But it is another one with a simulation
it("the checks are those of the operating point that is open", async (t) => {
  const example = (name) => fs.readFileSync(path.join(__dirname, "../example", name), "utf8"), listing = example("ldo.lis"), at = listing.indexOf(" ****** operating point information");
  // two points: in the first one no bulk conducts
  const quiet = listing.slice(at).replace("temp=  25.000", "temp= 125.000").replace(/^ +(ibs|ibd) .*\n/gm, "").replace(/^.*job concluded[^]*/m, "");
  const ask = await asker(t, { "tb.sp": example("ldo.sp"), "two.lis": listing.slice(0, at) + quiet + listing.slice(at) });
  const said = async () => (await ask("checks")).rows.filter(({ kind }) => kind === "bulk_current").map(({ title }) => title), conducts = ["The bulk of MPB conducts 396 mA"];
  assert.deepEqual(await said(), []);
  const { points, open } = await ask("results", ask.file("two.lis"));
  assert.deepEqual([points.map(({ temperature }) => temperature), open, await said()], [[125, 25], 0, []]);
  await ask("point", 1);
  assert.deepEqual([await said(), await said()], [conducts, conducts]);
  await ask("point", 0);
  assert.deepEqual(await said(), []);
  await ask("point", 1);
  await ask("results", "");
  assert.deepEqual(await said(), []);
});

it("the checks of a level are those in it and below it, with the instances that are there", async (t) => {
  const ask = await asker(t, { "tb.sp": `* open gates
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
` });
  const open = async (...level) => { const { rows, warnings } = await ask("checks", ...level); return [warnings, ...rows.filter(({ kind }) => kind === "open_gate").map(({ path, element, copies }) => `${path}.${element} ${copies}`)]; };
  assert.deepEqual([await open(), await open("x9"), await open("x9.x2"), await open("x8")], [[1, "x0.m2 3"], [1, "x9.x1.m2 2"], [1, "x9.x2.m2 1"], [0]]);
  assert.match((await ask("checks", "x7")).error, /no instance has this path/);
});

it("what is wrong with the values of a copy of a cell is told where it is: in that copy, and in each block that has it", async (t) => {
  const said = async (deck) => {
    const ask = await asker(t, { "tb.sp": `* values\n${deck}\n.end\n` });
    return async (...level) => { const { errors, rows } = await ask("checks", ...level); assert.equal(rows.filter(({ level }) => level === "error").length, errors); return rows.filter(({ level }) => level === "error").map(({ path, element, title, line }) => `${path}.${element} ${line}: ${title}`); };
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
  assert.deepEqual([await sizes(), await sizes("x1"), await sizes("x2"), await sizes("x3")], [[bad("x2"), bad("x3")], [], [bad("x2")], [bad("x3")]]);

  // A name that nothing defines, in two cells: each one has it (and the model is there, even if the size is not known)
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
  const unknown = (path, element, line) => `${path}.${element} ${line}: A value of ${element} cannot be computed`;
  assert.deepEqual([await names(), await names("xa"), await names("xb"), await names("xc")], [[unknown("xa", "m1", 3)], [unknown("xa", "m1", 3)], [unknown("xb", "m7", 6)], []]);

  // The cell that stands for a transistor of a PDK: the size is on its X line, so the row leads there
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
  const both = ["x2.xm2 10: The size of xm2 fits no model", "x2.xm3 11: A value of xm3 cannot be computed"];
  assert.deepEqual([await macro(), await macro("x1"), await macro("x2")], [both, [], both]);
});

it("a cell and a model that several blocks miss: each of them says so, with its own lines", async (t) => {
  const ask = await asker(t, { "tb.sp": `* missing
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
` });
  const said = async (...level) => (await ask("checks", ...level)).rows.filter(({ kind }) => /^no_/.test(kind)).map(({ path, element, title, more }) => `${path}.${element}: ${title}. ${more.replace(/ The netlist .*| Other .*/, "")}`);
  assert.deepEqual(await said(), ["xa.x1: The cell gone is missing. x1, x7, x8 use it.", "xa.m1: The device model nmiss is missing. m1, m1, m2 and 3 more use it."]);
  assert.deepEqual(await said("xa"), ["xa.x1: The cell gone is missing. x1 uses it.", "xa.m1: The device model nmiss is missing. m1 uses it."]);
  assert.deepEqual(await said("xb"), ["xb.x7: The cell gone is missing. x7, x8 use it.", "xb.m1: The device model nmiss is missing. m1, m2, m3 and 2 more use it."]);
  assert.deepEqual(await said("xc"), []); // (its diode has the model of a transistor: that is another mistake)
  assert.match((await ask("checks", "xc")).rows.find(({ element }) => element === "d1").title, /nch/);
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
`, listing = ` ****** circuit name directory ******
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
  const ask = await asker(t, { "tb.sp": deck, "tb.lis": listing }), { points, error } = await ask("results", ask.file("tb.lis"));
  assert.equal(points && points.length, 1, error);
  const said = async (...level) => { const { warnings, rows } = await ask("checks", ...level); return [warnings, ...rows.map((c) => `${c.path}.${c.element}: ${c.title}. ${c.more}`)]; }, why = "Its source is 750 mV above its bulk, so the diode between them is on.";
  assert.deepEqual(await said("x4"), [1, `x4.x2.m1: The bulk of m1 conducts 47.6 mA. ${why} In 1 of 2 instances.`]);
  assert.deepEqual(await said("x4.x2"), [1, `x4.x2.m1: The bulk of m1 conducts 47.6 mA. ${why}`]);
  assert.deepEqual([await said("x3"), await said("x4.x1")], [[0], [0]]);
  assert.equal((await said()).filter((one) => /In 1 of 4 instances\.$/.test(one)).length, 1);
});

// ------------------------------------------------------------------------ in words

test("a value that is a formula has its number, and the formula beside it", () => {
  const { main, more } = Words.values("nmos", { given: { l: "30n", w: "2*wn", multi: "1", spa1: "2e-7", vfin: "a+b" }, calculated: { w: 8e-7 } });
  assert.deepEqual([main, more], [[["Width", "800 nm", "w", "2*wn"], ["Length", "30 nm", "l"], ["In parallel", "1", "multi"]], [["spa1", "2e-7", "spa1"], ["vfin", "a+b", "vfin"]]]);
});

test("the parameters of a level: a name is the same in small and in capital letters", () => {
  assert.deepEqual(Words.parameters({ defaults: { wp: "2*wn", LP: "30n", n: "1" }, passed: { WP: "wx*2", lp: "40n" }, calculated: { wp: 6e-6 } }), [["WP", "wx*2", false, 6e-6], ["lp", "40n", false, undefined], ["n", "1", true, undefined]]);
  assert.deepEqual(Words.parameters({}), []);
});

test("which values follow from the layout", () => {
  const all = ["ad", "PS", "nrd", "sca", "sa", "sa1", "spa2", "sodx1", "enx"], others = ["w", "l", "nf", "multi", "m", "fingers", "spice", "delvto"];
  assert.deepEqual([all.filter(Words.isLayout), others.filter(Words.isLayout)], [all, []]);
});

test("the list of the devices finds them by what a formula is", () => {
  const { Devices } = toolsOf(), place = { path: "x1", cell: "inv", copies: 1 }, rows = [["xmn", "wn", 4e-7], ["xmp", "wp*1.5", 1.2e-6]].map(([name, w, x]) => Devices.rowOf({ name, kind: "instance", device: "nmos", model: "nch_mac", given: { w, l: "30n" }, calculated: { w: x }, pins: [] }, place));
  const found = (text) => { const { test: is, fault } = Devices.filterOf(text, rows); return fault || rows.filter(is).map(({ name }) => name); };
  assert.deepEqual([found("w>1u"), found("w=400n"), found("l=30n"), found("w>2u")], [["xmp"], ["xmn"], ["xmn", "xmp"], []]);
});
