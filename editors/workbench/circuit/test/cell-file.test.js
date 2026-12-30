// A cell with all that it needs, as a netlist of its own (../engine/cell_file.h). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { it, asker } = require("./asker");
const { Engine } = require("../client");

const DECKS = path.join(__dirname, "../../../../tests/decks"), LDO = path.join(__dirname, "../example/ldo.sp");
// As Virtuoso writes it: an own option on each line, cells with a header, and the testbench of ADE behind them
const OPTIONS = ".OPTION\n+    ARTIST=2\n+    PARHIER=LOCAL\n+    PSF=2\n+    HIER_DELIM=0\n.option scale=0.9 post\n.option gmindc=1e-14 $ as the PDK wants it\n";
const headed = (name, text) => `** Library name: demo\n** Cell name: ${name}\n** View name: schematic\n${text}** End of subcircuit definition.\n\n`;
const MIRROR = ".subckt mirror in out vss w1=1u\nm1 in in vss vss nch w=w1 l=0.5u\nm2 out in vss vss nch w=w1 l=0.5u m=2\n.ends mirror\n";
const OTA = ".subckt ota inp inn out vss\nxb nb tail vss mirror w1='wn*2'\nm1 x inp tail vss nch w=wn l=0.2u\nm2 out inn tail vss nch w=wn \\\n  l=0.2u\nm3 x x vdd! vdd! pch w=4u l=0.2u\nm4 out x vdd! vdd! pch w=4u l=0.2u\nib vdd! nb ibias\n.ends ota\n";
const MODELS = ".model nch nmos level=1 vto=vtn\n.model pch pmos level=1 vto=-0.4\n", CORNERS = `* corners\n.lib tt\n.param vtn=0.4\n${MODELS}.endl tt\n.lib ff\n.param vtn=0.3\n${MODELS}.endl ff\n`;
const BENCH = "xi0 ip in o 0 ota\nxi1 o b other\nv0 vdd! 0 vsup\n.tran 1n 1u\n.ic v(o)=0.5\n.probe v(o)\n.measure tran top max v(o)\n.alter\n.param wn=3u\n.end\n";
const DECK = `** Generated for: hspiceD\n.GLOBAL vdd!\n.PARAM wn=2u vsup=1.2 $ design variables\n+ ibias=10u\n.TEMP 85\n${OPTIONS}.LIB "models.lib" tt\n\n${headed("mirror", MIRROR)}${headed("other", ".subckt other a b\nr1 a b 5k\n.ends other\n")}${headed("ota", OTA)}${BENCH}`;

// Writes the cell of a level, and has its text behind the first line
async function write(ask, level, name = "cell.sp") {
  const file = ask.file(name), said = await ask("write", level, file), [first, , ...lines] = said.error ? [] : fs.readFileSync(file, "latin1").split("\n");
  return { ...said, file, first, text: lines.join("\n") };
}
// The testbench of the cell of a level, with the parameters that it has there
async function bench(ask, level) {
  const { ports, passed = {}, calculated = {} } = await ask("children", level), { cell, file } = await write(ask, level);
  return `* a testbench\n.include '${file}'\nxdut ${ports.map((_, k) => `n${k}`).join(" ")} ${cell} ${Object.entries(passed).map(([name, text]) => `${name}=${calculated[name] ?? text}`).join(" ")}\n.end\n`;
}
const inside = ({ elements, mosfets }) => ({ mosfets, elements: elements.map(({ line, file, definition, inside, copies, ...one }) => ({ ...one, name: one.name.toLowerCase(), pins: one.pins.map(([pin, net]) => [pin, net.toLowerCase()]) })).sort((a, b) => (a.name < b.name ? -1 : 1)) });

it("a cell of a netlist from Virtuoso: the cells that it uses, what counts for all levels, and nothing of the testbench around it", async (t) => {
  const ask = await asker(t, { "input.ckt": DECK, "models.lib": CORNERS }), one = await write(ask, "xi0"), lib = ask.file("models.lib");
  assert.equal(one.first.replace(/\([0-9a-f]{16}\)/, "(…)"), `* Written by the Circuit Workbench (…): the cell ota of ${ask.file("input.ckt")}, with all that it needs`);
  const above = (name) => `** Library name: demo\n** Cell name: ${name}\n** View name: schematic\n`;
  assert.equal(one.text, `.GLOBAL vdd!\n.PARAM wn=2u vsup=1.2 $ design variables\n+ ibias=10u\n.option PARHIER=LOCAL\n.option scale=0.9\n.option gmindc=1e-14 $ as the PDK wants it\n.lib '${lib}' tt\n${above("mirror")}${MIRROR}${above("ota")}${OTA}`);
  assert.deepEqual([one.cell, one.cells, one.lines, one.included, one.missing], ["ota", 1, one.text.split("\n").length + 1, [`${lib} tt`], []]);
  assert.deepEqual([(await write(ask, "xi1", "a/new/folder/other.sp")).cells, (await write(ask, "xi0.xb", "mirror.sp")).cell], [0, "mirror"]);
});

it("the testbench has the same cell: of the example, and of the decks that the library is tested with", async (t) => {
  let cells = 0;
  for (const deck of [LDO, ...["hierarchy.sp", "library.sp", "elab_nodes.sp", "async_sync_dff.cdl", "dspf_hier/pre.sp"].map((name) => path.join(DECKS, name))]) {
    const was = await asker(t, deck), here = await asker(t, { "a.sp": "* nothing\nr1 a 0 1\n.end\n" }), ask = Object.assign((...question) => was(...question), { file: here.file });
    for (const { cell, first } of await ask("cells")) {
      if (cell.includes(">")) continue; // (it is defined in another one)
      const now = await asker(t, { "bench.sp": await bench(ask, first) });
      assert.deepEqual(inside(await now("children", "xdut")), inside(await ask("children", first)), `${cell} of ${deck}`);
      cells++;
    }
  }
  assert.ok(cells > 20, `only ${cells} cells`);
});

it("an encrypted text and the letters of other languages stay as they are, byte by byte; so do the ends of the lines", async (t) => {
  const secret = ".prot freelib\n{x'(9=.subckt \xff\xfe\n+ ')}\x01\n.unprot\n", text = `* \xb5\n.param r0=1k $ in \xb5m\n${secret}.subckt a in out\nr1 in out r0 $ 5 \xb5\n.ends\nx1 1 0 a\nv1 1 0 1\n.end\n`.replaceAll("\n", "\r\n");
  const ask = await asker(t, { "a.sp": "* a\n.end\n" }), file = ask.file("b.sp");
  fs.writeFileSync(file, text, "latin1");
  const engine = new Engine(process.env.CIRCUIT_ENGINE, file, () => {});
  t.after(() => engine.dispose());
  const own = Object.assign((...question) => engine.ask(...question), { file: ask.file });
  assert.equal((await write(own, "x1")).text, text.split("\r\n").slice(1, 9).map((line) => `${line}\r\n`).join(""));
});

it("a CR alone ends a line, too: one that got lost in a comment, or all of them in a file of an old Mac", async (t) => {
  const cell = ".subckt a in out\nr1 in out r0\n+ m=2\n.ends\n", deck = `* a\n* lost: \r in a comment\n.param r0=1k\n${cell}x1 1 0 a\nv1 1 0 1\n.end\n`;
  const ask = await asker(t, { "lost.sp": deck }), mac = await asker(t, { "mac.sp": deck.replace("\r", "").replaceAll("\n", "\r") });
  assert.equal((await write(ask, "x1")).text, `.param r0=1k\n${cell}`);
  assert.equal((await write(mac, "x1")).text.replace(/\r\n?/g, "\n"), `.param r0=1k\n${cell}`);
});

it("files: one with models is included, one with cells is copied, and each path is a full one", async (t) => {
  const ask = await asker(t, {
    "top.sp": "* top\n.include 'cells.inc'\n.include 'all.inc'\n.include 'gone/away.inc'\n.lib 'gone/k.lib' ss\n.hdl \"amp.va\"\n.option search='more' $ a folder\nx1 a b amp\nv1 a 0 1\n.end\n",
    "cells.inc": ".subckt amp a b\n.include 'inner.inc'\nx1 a b buf\nx2 a b nch_mac w=1u\nx3 a b lost\n.ends\n.subckt buf a b\nm1 a b 0 0 nch w=1u l=1u\nm2 a b 0 0 gone w=1u l=1u\n.ends\n.subckt unused a b\nr1 a b 1\n.ends\n",
    "inner.inc": "r1 a b 1k\n", "all.inc": ".include 'nch.mod'\n.subckt nch_mac a b w=1u\nm1 a b 0 0 nch w=w l=1u\n.ends\n", "nch.mod": ".model nch nmos\n", "amp.va": "module amp;\nendmodule\n",
  }), one = await write(ask, "x1"), at = ask.file;
  assert.equal(one.text, `.subckt amp a b\n.include '${at("inner.inc")}'\nx1 a b buf\nx2 a b nch_mac w=1u\nx3 a b lost\n.ends\n.subckt buf a b\nm1 a b 0 0 nch w=1u l=1u\nm2 a b 0 0 gone w=1u l=1u\n.ends\n`
    + `.include '${at("all.inc")}'\n.include '${at("gone/away.inc")}'\n.lib '${at("gone/k.lib")}' ss\n.hdl "${at("amp.va")}"\n.option search='${at("more")}'\n`);
  assert.deepEqual([one.included, one.missing], [[at("inner.inc"), at("all.inc")], [at("gone/away.inc"), at("gone/k.lib"), "gone", "lost"]]);
});

it("a file that a cell includes and that cannot be read here: the simulator can have it, so it gets the full path, and the answer names it", async (t) => {
  const ask = await asker(t, { "top.sp": "* top\n.subckt ota a b\n.include 'rc/ota.spf'\nr1 a b 1\n.subckt in a b\n.lib \"k.lib\" ss\n.ends\nx1 a b in\n.ends\nx1 a b ota\nv1 a 0 1\n.end\n" }), one = await write(ask, "x1", "verify/ota.sp"), at = ask.file;
  assert.equal(one.text, `.subckt ota a b\n.include '${at("rc/ota.spf")}'\nr1 a b 1\n.subckt in a b\n.lib '${at("k.lib")}' ss\n.ends\nx1 a b in\n.ends\n`);
  assert.deepEqual([one.included, one.missing], [[], [at("k.lib"), at("rc/ota.spf")]]);
});

it("the files that a person adds for what the netlist lacks: only that is taken from them, and it counts less", async (t) => {
  const ask = await asker(t, {
    "top.sp": "* top\n.param w0=1u\nx1 a b amp\nv1 a 0 1\n.end\n", "more.sp": "* more\n.param w0=5u l0=2u\n.model nch nmos\n.model pch pmos\n.subckt amp a b\nm1 a b 0 0 nch w=w0 l=l0\n.ends\n.subckt other a b\nr1 a b 1\n.ends\nr9 a b 1\n.end\n",
    "secret.inc": "* secret\n.prot freelib\n{x'\n.unprot\n",
  }), engine = new Engine(process.env.CIRCUIT_ENGINE, ask.file("top.sp"), () => {}, [ask.file("more.sp"), ask.file("secret.inc")]);
  t.after(() => engine.dispose());
  const one = await write(Object.assign((...question) => engine.ask(...question), { file: ask.file }), "x1");
  assert.equal(one.text, `.param w0=5u l0=2u\n.model nch nmos\n.model pch pmos\n.subckt amp a b\nm1 a b 0 0 nch w=w0 l=l0\n.ends\n.include '${ask.file("secret.inc")}'\n.param w0=1u\n`);
});

it("nets that only a comment of a CDL file makes global are global for the simulator, too", async (t) => {
  const ask = await asker(t, { "a.cdl": "*.GLOBAL VDD! VSS!\n.SUBCKT INV A Y\nM1 Y A VSS! VSS! nch W=1u L=1u\nM2 Y A VDD! VDD! pch W=1u L=1u\n.ENDS\n.SUBCKT TOP A Y\nX1 A Y INV\n.ENDS\n" }), one = await write(ask, "TOP.X1");
  assert.match(one.text, /^\.global VDD! VSS!\n[^]*\.SUBCKT INV A Y\n/);
  assert.deepEqual([one.cells, one.missing], [0, ["nch", "pch"]]);
});

it("each branch of an .if can have a cell of its own", async (t) => {
  const ask = await asker(t, { "a.sp": "* a\n.param v=2\n.if (v==1)\n.subckt pick a b\nr1 a b 1\n.ends\n.else\nr5 q 0 1\n.subckt pick a b\nr1 a b 2\n.ends\n.endif\nx1 a 0 pick\nv1 a 0 1\n.end\n" });
  assert.equal((await write(ask, "x1")).text, ".param v=2\n.if (v==1)\n.subckt pick a b\nr1 a b 1\n.ends\n.else\n.subckt pick a b\nr1 a b 2\n.ends\n.endif\n");
});

it("it takes the place of no other file, and does not write what is no longer so", async (t) => {
  const deck = "* a\n.subckt a b c\n.subckt in b c\nr1 b c 1\n.ends\nx1 b c in\n.ends\nx1 1 0 a\nv1 1 0 1\n.end\n", ask = await asker(t, { "a.sp": deck, "mine.sp": "* mine\n" }), refused = async (...given) => (await write(ask, ...given)).error;
  assert.match(await refused("x1", "mine.sp"), /mine\.sp is there already/);
  assert.match(await refused("x1", "a.sp"), /a\.sp belongs to the netlist that is open/);
  assert.match(await refused("x1", "mine.sp/b.sp"), /cannot be written: Not a directory/);
  assert.match(await refused(""), /the top level is no cell/);
  assert.match(await refused("x1.x1"), /in is defined inside the cell a and needs it: take that one/);
  assert.match(await refused("x7"), /no instance has this path/);
  assert.equal((await write(ask, "x1")).replaced, false);
  assert.equal((await write(ask, "x1")).replaced, true); // (it takes the place of its own)
  fs.writeFileSync(ask.file("a.sp"), deck.replace("x1 b c in", "x1 c b in"));
  assert.match(await refused("x1"), /a\.sp has another text now than the one that was read: ask again/);
  assert.deepEqual([fs.readFileSync(ask.file("mine.sp"), "utf8"), fs.existsSync(ask.file("b.sp"))], ["* mine\n", false]);
});

it("a file that it has written is not replaced any more once somebody has changed it, or has it open as the netlist", async (t) => {
  const ask = await asker(t, { "a.sp": "* a\n.subckt a b c\nr1 b c 1\n.ends\nx1 1 0 a\nv1 1 0 1\n.end\n" }), one = await write(ask, "x1"), was = fs.readFileSync(one.file, "utf8");
  const refused = async (from, text) => (fs.writeFileSync(one.file, text), (await write(from, "x1")).error);
  for (const text of [was.replace("b c 1", "b c 2"), was + "x1 1 0 a\n.tran 1n 1u\n.end\n", was.replace("(", "(0"), "* Written by the Circuit Workbench: the cell a\n"]) {
    assert.match(await refused(ask, text), /cell\.sp is there already, and it is no file of this kind, or somebody has changed it: take another name/);
    assert.equal(fs.readFileSync(one.file, "utf8"), text);
  }
  // As it was written, but the netlist that is open: by its own name, or by a link
  fs.writeFileSync(one.file, was);
  fs.symlinkSync(one.file, ask.file("link.sp"));
  const open = Object.assign((...question) => itself.ask(...question), { file: ask.file }), itself = new Engine(process.env.CIRCUIT_ENGINE, one.file, () => {}, []);
  t.after(() => itself.dispose());
  assert.match((await open("write", "a", one.file)).error ?? "", /cell\.sp belongs to the netlist that is open: take another name/);
  assert.match((await open("write", "a", ask.file("link.sp"))).error ?? "", /link\.sp belongs to the netlist that is open/);
  assert.equal(fs.readFileSync(one.file, "utf8"), was);
  assert.equal((await write(ask, "x1")).replaced, true);
});
