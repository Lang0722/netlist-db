// The whole way of a change, from the netlist into the schematics, at the desk of a designer (desk.js). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { desk, tool } = require("./desk");
const { samples, sized } = require("./library");

const WIDTH = ["net1 clk gnd! gnd! nch l=30e-9 w=4e-6", "net1 clk gnd! gnd! nch l=30e-9 w=8e-6"], LOAD = ["c0 q<0> gnd! 5e-15", "c0 q<0> gnd! 7e-15"]; // of mm7 in strongarm, and of c0 in tb_comp
const at = (name) => `"comp_lib" "${name}" "schematic"`, IDS = { strongarm: "comp_lib/strongarm/schematic", tb_comp: "comp_lib/tb_comp/schematic" };
const it = (name, run) => test(name, { skip: !tool }, run);
const sheetOf = (d, name) => d.view().sheets.find((one) => one.name === name), unsaved = (d) => d.view().unsaved.map(({ name }) => name).join(), widthOf = (d) => d.schematic("strongarm").parts.M7[4].w;
// What somebody does in Virtuoso itself
const byHand = {
  width: (d, from, to) => { d.v.ask(`CwbChange(${at("strongarm")} '(("value" "M7" (("w" "${from}" "${to}")))) nil)`); d.v.ask(`CwbKeep(${at("strongarm")})`); },
  edit: (d, name, part) => d.v.ask(`dbDeleteObject(car(setof(i geOpen(?lib "comp_lib" ?cell "${name}" ?view "schematic" ?viewType "schematic" ?mode "a")~>cellView~>instances i~>name == "${part}")))`),
};

it("a change of two schematics: looked at, made, saved, and netlisted again", async (t) => {
  const d = await desk(t);
  assert.deepEqual([d.view().count, d.view().sheets.length, d.view().isSure], [0, 0, true]);
  await d.change(WIDTH, LOAD);
  assert.deepEqual([d.view().count, d.list()], [2, ["tb_comp c0 changed ?", "strongarm mm7 changed ?"]]);
  assert.equal(d.virtuoso.lines.length, 0); // (nobody has asked Virtuoso yet)
  await d.sync.look();
  assert.deepEqual(d.list(), ["tb_comp c0 value c: 5e-15 -> 7e-15 do", "strongarm mm7 value w: 4e-6 -> 8e-6 do"]);
  assert.deepEqual([sheetOf(d, "strongarm").check, unsaved(d), widthOf(d), d.v.memory.every((cv) => cv.mode === "r")], [{ devices: 9, isAll: true, wrong: [], missing: [] }, "", "4u", true]);
  await d.sync.change();
  assert.deepEqual(d.list(), ["tb_comp c0 value c: 5e-15 -> 7e-15 is", "strongarm mm7 value w: 4e-6 -> 8e-6 is"]);
  assert.deepEqual([d.view().count, unsaved(d), widthOf(d)], [0, "tb_comp,strongarm", "4u"]); // (what is on the disk is as before)
  await d.sync.keep();
  assert.deepEqual([d.list().map((one) => one.split(" ").pop()), unsaved(d), widthOf(d), sheetOf(d, "strongarm").said], [["done", "done"], "", "8u", ["good", "It is checked and saved", ""]]);
  assert.deepEqual(d.again(), []);
  await d.read();
  assert.deepEqual([d.view().count, d.view().sheets.length], [0, 0]);
  // and the page was told of each step
  const steps = d.views.filter(Boolean).map(({ atWork, now }) => [atWork, now].filter(Boolean).join(" "));
  for (const step of ["look strongarm", "change strongarm", "keep tb_comp"]) assert.ok(steps.includes(step), step);
});

it("a change that is left out stays in the list", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  await d.sync.change({ [IDS.strongarm]: ["mm7"] });
  assert.deepEqual([d.list(), unsaved(d)], [["tb_comp c0 value c: 5e-15 -> 7e-15 is", "strongarm mm7 value w: 4e-6 -> 8e-6 do"], "tb_comp"]);
  await d.sync.keep();
  await d.read();
  assert.deepEqual([d.view().count, d.list(), widthOf(d)], [1, ["strongarm mm7 changed ?"], "4u"]);
});

it("the open schematic is changed last, so it is in front", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  await d.sync.change({}, sheetOf(d, "tb_comp").definition);
  assert.equal(d.v.current.cv.cell, "tb_comp");
});

it("devices and wires: a new one, one that goes away, another net", async (t) => {
  const d = await desk(t);
  await d.change(["mm8 outp clk vdd! vdd! pch l=30e-9 w=1e-6 m=1\n", "mm20 outp clk vdd! vdd! pch l=30e-9 w=3e-6 m=1\n"], ["c1 q<1> gnd! 5e-15", "c1 q<0> gnd! 5e-15"]);
  await d.sync.look();
  assert.deepEqual(d.list().map((one) => one.split(" ").pop()), ["do", "do", "do"]);
  await d.sync.change();
  await d.sync.keep();
  assert.deepEqual([d.again(), Object.keys(d.schematic("strongarm").parts).includes("M8"), sheetOf(d, "strongarm").check.isAll], [[], false, true]);
});

it("one of two devices with one name is changed by hand", async (t) => {
  const d = await desk(t);
  await d.change(["xi1<0> net10 q<0> inv", "xi1<0> net10 q<1> inv"]);
  await d.sync.look();
  assert.deepEqual(d.list(), ["tb_comp xi1<0> pin y: q<0> -> q<1> hand (I1<0:1> stands for 2 devices)"]);
  const { length } = d.virtuoso.lines;
  await d.sync.change();
  assert.deepEqual([d.virtuoso.lines.length, unsaved(d), d.view().count], [length, "", 1]);
  // it is done there, and the designer says so
  await d.sync.settle(IDS.tb_comp, "xi1<0>");
  assert.deepEqual([d.view().count, sheetOf(d, "tb_comp").rows[0].isDone], [0, true]);
  await d.read();
  assert.equal(d.view().sheets.length, 0);
});

it("somebody changes the schematic between the look and the change", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  byHand.width(d, "4u", "5u");
  await d.sync.change();
  assert.deepEqual([d.list(), sheetOf(d, "strongarm").said[1], widthOf(d), unsaved(d)], [["strongarm mm7 value w: 4e-6 -> 8e-6 other [5u]"], "Nothing is changed yet: it was changed in Virtuoso meanwhile", "5u", ""]);
  await d.sync.change(); // (what somebody has changed there is never written over)
  assert.equal(widthOf(d), "5u");
});

it("a change that the schematic has already is not one any more", async (t) => {
  const d = await desk(t);
  d.v.ask(fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8"));
  byHand.width(d, "4u", "8u");
  await d.change(WIDTH);
  assert.equal(d.view().count, 1);
  await d.sync.look();
  assert.deepEqual([d.view().count, d.list()], [0, ["strongarm mm7 value w: 4e-6 -> 8e-6 done"]]);
});

it("schematics that cannot be changed now, and why", async (t) => {
  const d = await desk(t), file = d.v.file("comp_lib", "strongarm", "schematic"), why = async () => { await d.sync.look(); const { length } = d.virtuoso.lines; await d.sync.change(); return [sheetOf(d, "strongarm").no[0], d.virtuoso.lines.length - length, sheetOf(d, "strongarm").rows[0].state]; };
  await d.change(WIDTH);
  file.lock = "LoginName anna\nHostName ws12\nProcessIdentifier 4711\n";
  assert.deepEqual(await why(), ["anna has it open to edit it on ws12", 0, "do"]);
  file.lock = "";
  file.isReadOnly = true;
  assert.deepEqual(await why(), ["You may not write it", 0, "do"]);
  file.isReadOnly = false;
  byHand.edit(d, "strongarm", "M9");
  assert.deepEqual([await why(), unsaved(d)], [["It has changes in Virtuoso that are not saved", 0, "do"], ""]);
  assert.match(sheetOf(d, "strongarm").check.missing.join(), /mm9/); // (and what the designer has done there is told)
});

it("somebody opens it right after the look", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  d.v.file("comp_lib", "strongarm", "schematic").lock = "LoginName anna\n";
  await d.sync.change();
  assert.deepEqual([sheetOf(d, "strongarm").no[0], unsaved(d), widthOf(d)], ["anna has it open to edit it", "", "4u"]);
});

it("the change is taken back", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  await d.sync.back();
  assert.deepEqual([d.list(), unsaved(d), sheetOf(d, "strongarm").said, widthOf(d), d.view().count], [["strongarm mm7 value w: 4e-6 -> 8e-6 do"], "", ["good", "The change is taken back", "The schematic is as it was saved."], "4u", 1]);
  await d.sync.change();
  await d.sync.keep();
  assert.deepEqual([widthOf(d), d.again()], ["8u", []]);
});

it("the designer saves it in Virtuoso, or closes it there", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  await d.sync.change();
  await d.sync.lookBack();
  assert.equal(unsaved(d), "tb_comp,strongarm"); // (nothing has happened to them)
  d.v.ask(`CwbKeep(${at("strongarm")})`);
  d.v.ask(`CwbBack(${at("tb_comp")})`);
  await d.sync.lookBack();
  assert.deepEqual([unsaved(d), d.list(), d.view().count], ["", ["tb_comp c0 value c: 5e-15 -> 7e-15 do", "strongarm mm7 value w: 4e-6 -> 8e-6 done"], 1]);
});

it("the designer saves it in Virtuoso and goes on there: that is never thrown away, and not saved from here", async (t) => {
  for (const next of ["lookBack", "look", "back", "keep"]) {
    const d = await desk(t), cv = () => d.v.held("comp_lib", "strongarm", "schematic");
    await d.change(WIDTH);
    await d.sync.look();
    await d.sync.change();
    d.v.save(cv());
    byHand.edit(d, "strongarm", "M9");
    await d.sync[next]();
    const { no, said = [] } = sheetOf(d, "strongarm");
    assert.deepEqual([unsaved(d), no[0], cv().insts.some(({ name }) => name === "M9"), cv().isEdited, widthOf(d)], ["", "It has changes in Virtuoso that are not saved", false, true, "8u"], next);
    assert.equal(said[1], next === "back" ? "It was saved in Virtuoso meanwhile, so it is not taken back" : undefined);
  }
});

it("the check of Virtuoso finds errors, so it is not saved", async (t) => {
  const d = await desk(t), [form, check] = d.v.functions.schCheck;
  await d.change(WIDTH);
  await d.sync.look();
  d.v.functions.schCheck = [form, (...all) => { const [, warnings] = check(...all); return [2, warnings]; }];
  await d.sync.change();
  assert.equal(sheetOf(d, "strongarm").said[1], "The check of Virtuoso finds 2 errors in it");
  await d.sync.keep();
  assert.deepEqual([sheetOf(d, "strongarm").said[1], unsaved(d), widthOf(d)], ["The check of Virtuoso finds 2 errors, so it is not saved", "strongarm", "4u"]);
  d.v.functions.schCheck = [form, check];
  await d.sync.keep();
  assert.deepEqual([unsaved(d), widthOf(d)], ["", "8u"]);
});

it("the form makes another value of it", async (t) => {
  const d = await desk(t);
  await d.change(["net1 clk gnd! gnd! nch l=30e-9 w=4e-6", "net1 clk gnd! gnd! nch l=20e-9 w=4e-6"]); // (nothing shorter than 30 nm can be made)
  await d.sync.look();
  await d.sync.change();
  const { said, rows } = sheetOf(d, "strongarm");
  assert.deepEqual([said[0], said[1], rows[0].isDone], ["warning", "Virtuoso has not taken all of it as it is in the netlist: M7", false]);
});

it("a fault of this program is told, and the next look begins anew", async (t) => {
  const d = await desk(t), { read } = d.virtuoso;
  await d.change(WIDTH);
  d.virtuoso.read = () => { throw new TypeError("x is not a function"); };
  await assert.rejects(d.sync.look(), /x is not a function/);
  assert.deepEqual([d.view().fault, d.view().atWork, d.view().count], [["A fault of this program", "x is not a function"], undefined, 1]);
  d.virtuoso.read = read;
  await d.sync.look();
  assert.deepEqual([d.view().fault, sheetOf(d, "strongarm").isLooked], [undefined, true]);
});
it("no Virtuoso answers", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  d.virtuoso.fault = "off";
  await d.sync.look();
  assert.deepEqual([d.view().fault[0], d.view().atWork, sheetOf(d, "strongarm").isLooked, d.view().count], ["off", undefined, false, 1]);
  await d.sync.look();
  assert.deepEqual([d.view().fault, sheetOf(d, "strongarm").isLooked], [undefined, true]);
});

it("the answer to a change does not come: the next look finds what has become of it", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  d.virtuoso.fault = "slow";
  await d.sync.change();
  assert.deepEqual([d.view().fault[0], unsaved(d), sheetOf(d, "strongarm").isLooked], ["slow", "", false]);
  await d.sync.look();
  assert.deepEqual([d.view().fault, unsaved(d), d.list()], [undefined, "strongarm", ["strongarm mm7 value w: 4e-6 -> 8e-6 is"]]);
});

it("Virtuoso is closed, and the change was not saved", async (t) => {
  for (const next of [(d) => d.sync.lookBack(), (d) => d.sync.keep()]) {
    const d = await desk(t);
    await d.change(WIDTH);
    await d.sync.look();
    await d.sync.change();
    d.virtuoso.fault = "off";
    await next(d);
    assert.deepEqual([unsaved(d), d.view().count, sheetOf(d, "strongarm").isLooked], ["", 1, false]);
  }
});

it("a library, a cell or a view that this Virtuoso does not have", async (t) => {
  const why = async (change) => { const libraries = samples(); change(libraries); const d = await desk(t, { text: WAS, libraries }); await d.change(WIDTH); await d.sync.look(); const { why: [text], rows, isLooked } = sheetOf(d, "strongarm"); return [text, rows[0].state, isLooked]; };
  const WAS = (await desk(t)).was;
  assert.deepEqual(await why((all) => { delete all.comp_lib; }), ["This Virtuoso does not know the library comp_lib", undefined, true]);
  assert.deepEqual(await why((all) => { delete all.comp_lib.strongarm; }), ["The library comp_lib has no cell strongarm", undefined, true]);
  assert.deepEqual(await why((all) => { delete all.comp_lib.strongarm.schematic; }), ["The cell strongarm has no view schematic", undefined, true]);
});

it("a value is changed once more before the schematic is saved", async (t) => {
  for (const end of ["keep", "back", "by hand"]) {
    const d = await desk(t);
    await d.change(WIDTH);
    await d.sync.look();
    await d.sync.change();
    await d.change([WIDTH[1], WIDTH[1].replace("8e-6", "9e-6")], LOAD);
    assert.deepEqual([unsaved(d), d.view().count, d.list()], ["strongarm", 2, ["tb_comp c0 changed ?", "strongarm mm7 changed ?", "strongarm mm7 value w: 4e-6 -> 8e-6 is"]]); // (what is in it, and not saved, stays in the list)
    await d.sync.look();
    assert.deepEqual(d.list(), ["tb_comp c0 value c: 5e-15 -> 7e-15 do", "strongarm mm7 value w: 8e-6 -> 9e-6 do", "strongarm mm7 value w: 4e-6 -> 8e-6 is"]);
    if (end === "keep") { // the first change is saved, and then the second one
      await d.sync.keep();
      assert.deepEqual([d.list()[1], widthOf(d), unsaved(d)], ["strongarm mm7 value w: 8e-6 -> 9e-6 do", "8u", ""]);
      await d.sync.look();
    } else if (end === "back") {
      await d.sync.back();
      assert.deepEqual([d.list()[1], widthOf(d), unsaved(d)], ["strongarm mm7 value w: 4e-6 -> 9e-6 do", "4u", ""]);
      await d.sync.look();
    }
    await d.sync.change();
    if (end === "by hand") { d.v.ask(`CwbKeep(${at("strongarm")})`); await d.sync.lookBack(); }
    await d.sync.keep();
    assert.deepEqual([d.again(), widthOf(d), d.view().count], [[], "9u", 0]);
    await d.read();
    assert.deepEqual([d.view().count, d.view().sheets], [0, []]);
  }
});

it("the netlist is changed back while the schematic is not saved", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  await d.change([WIDTH[1], WIDTH[0]]);
  assert.equal(d.view().count, 1); // (the netlist is as Virtuoso wrote it, and the schematic in Virtuoso is not)
  await d.sync.look();
  assert.equal(d.list()[0], "strongarm mm7 value w: 8e-6 -> 4e-6 do");
  await d.sync.change();
  await d.sync.keep();
  await d.read();
  assert.deepEqual([d.again(), widthOf(d), d.view().count], [[], "4u", 0]);
});

it("the netlist is read again while the first of two schematics is changed: the other one is left", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH, LOAD);
  await d.sync.look();
  const { change } = d.virtuoso;
  let changed = 0;
  d.virtuoso.change = async (...all) => { changed++; const is = await change.apply(d.virtuoso, all); await d.change([WIDTH[1], WIDTH[1].replace("8e-6", "9e-6")]); return is; };
  await d.sync.change();
  assert.deepEqual([changed, unsaved(d), d.view().sheets.map(({ isLooked }) => isLooked)], [1, "tb_comp", [false, false]]);
});

it("the netlist gets another value while Virtuoso saves the schematic", async (t) => {
  const d = await desk(t), { read } = d.virtuoso;
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  d.virtuoso.read = (...all) => { d.write(fs.readFileSync(d.file, "utf8").replace("w=8e-6", "w=9e-6")); return read.apply(d.virtuoso, all); }; // (and nobody has read it yet)
  await d.sync.keep();
  d.virtuoso.read = read;
  await d.read();
  await d.sync.look();
  assert.deepEqual([widthOf(d), d.list()], ["8u", ["strongarm mm7 value w: 8e-6 -> 9e-6 do"]]);
});

it("another netlist is opened while a schematic is not saved", async (t) => {
  const d = await desk(t), other = path.join(d.folder, "own.sp");
  await d.change(WIDTH);
  await d.sync.look();
  await d.sync.change();
  fs.writeFileSync(other, "* made by hand\nr1 a 0 1k\n");
  await d.sync.read({ deck: other, files: [other], stamp: "", ask: async () => ({}), since: async () => ({}), isOpen: () => true });
  assert.deepEqual([unsaved(d), d.view().sheets, d.view().count], ["strongarm", [], 0]);
  d.v.functions.dbSave = [d.v.functions.dbSave[0], () => null];
  await d.sync.keep();
  assert.deepEqual(d.view().fault, ["strongarm: Virtuoso did not save it", "Its main window says why."]);
  await d.sync.back();
  assert.equal(d.view(), undefined); // (nothing to say of a netlist that Virtuoso has not written)
});

it("the netlist to compare with: another file, or the one that is there now", async (t) => {
  const d = await desk(t), copy = path.join(d.folder, "copy.sp");
  await d.change(WIDTH);
  await d.sync.take();
  assert.deepEqual([d.view().count, d.view().isSure], [0, true]);
  fs.writeFileSync(copy, d.was);
  await d.sync.take(copy);
  assert.deepEqual([d.view().count, d.list()], [1, ["strongarm mm7 changed ?"]]);
});

it("a netlist that does not say when it was written", async (t) => {
  const d = await desk(t, { text: undefined }), text = d.was.replace(/^\*\* Generated.*\n/gm, ""), copy = path.join(d.folder, "copy.sp");
  d.write(text.replace(...WIDTH));
  await d.read();
  assert.deepEqual([d.view().isUnknown, d.view().count], [true, 0]);
  fs.writeFileSync(copy, text);
  await d.sync.take(copy);
  assert.deepEqual([d.view().isUnknown, d.view().count], [false, 1]);
  await d.sync.look();
  assert.deepEqual(d.list(), ["strongarm mm7 value w: 4e-6 -> 8e-6 do"]);
});

it("Virtuoso writes the netlist anew: nothing is ahead", async (t) => {
  const d = await desk(t);
  await d.change(WIDTH);
  assert.equal(d.view().count, 1);
  d.write(d.netlist());
  fs.utimesSync(d.file, new Date("Mar  4 09:00:01 2025"), new Date("Mar  4 09:00:01 2025"));
  await d.read();
  assert.deepEqual([d.view().count, d.view().made], [0, "Mar  4 09:00:00 2025"]);
});

it("a new cell in a place that is hard to read, and a new pin of a cell", async (t) => {
  const d = await desk(t);
  await d.change([".subckt strongarm clk inn", ".subckt keeper a y\nr0 a y 1e3\n.ends keeper\n.subckt strongarm clk en inn"], ["xi0 clk vin", "xi2 net10 q2 keeper\nxi0 clk vdd! vin"], ["nch l=30e-9 w=4e-6 m=2", "nch l=30e-9 w=8e-6 m=2"]);
  await d.sync.look();
  assert.deepEqual(d.view().sheets.map(({ name, ports }) => [name, Boolean(ports)]), [["tb_comp", false], ["strongarm", true]]);
  assert.deepEqual(d.list().sort(), ["strongarm mm7 value w: 4e-6 -> 8e-6 do", "tb_comp xi0 pin en:  -> vdd! hand (the symbol of strongarm has no pin en yet)", "tb_comp xi2 new xi2:  -> keeper hand (no library has a symbol for keeper yet)"]);
  await d.sync.change();
  await d.sync.keep();
  assert.match(d.again().join(), /en/); // (what is left is to be done by hand)
});
it("a cell with a parameter: formulas go over as they are written, also those of a new device", async (t) => {
  const d = await desk(t, { libraries: sized() }), partsOf = (name) => d.schematic(name).parts;
  await d.change(["gnd! gnd! nch l=30e-9 w='wn' m=1", "gnd! gnd! nch l=30e-9 w='2 * wn' m=1\nmm5 y a gnd! gnd! nch l=30e-9 w='wn\n+ + 1u' m=1"],
    ["q<0> inv wn=1e-6", "q<0> inv wn='wx / 2'"], ["q<1> inv wn=1e-6", "q<1> inv wn='wx / 2'\nxi7 net10 q7 inv wn='3 * wx'\nr3 q7 gnd! '2 * rx'\nv5 vb gnd! DC='vh / 2'"]);
  await d.sync.look();
  assert.deepEqual(d.list().sort(), ["inv mm0 value w: wn -> 2 * wn do", "inv mm5 new mm5:  -> nch l=30e-9 w=wn + 1u do", "tb_comp r3 new r3:  -> r=2 * rx do", "tb_comp v5 new v5:  -> dc=vh / 2 do",
    "tb_comp xi1<0> value wn: 1e-6 -> wx / 2 do", "tb_comp xi1<1> value wn: 1e-6 -> wx / 2 do", "tb_comp xi7 new xi7:  -> inv wn=3 * wx do"]);
  await d.sync.change();
  assert.deepEqual(d.list().filter((line) => !/ is$/.test(line)), []); // (what is there now is compared with the netlist)
  await d.sync.keep();
  assert.deepEqual([partsOf("inv").M0[4].w, partsOf("inv").M5[4].w, partsOf("tb_comp")["I1<0:1>"][4].wn, partsOf("tb_comp").I7[4].wn, partsOf("tb_comp").R3[4].r, partsOf("tb_comp").V5[4].vdc], ['2 * pPar("wn")', 'pPar("wn") + 1u', "wx / 2", "3 * wx", "2 * rx", "vh / 2"]);
  assert.deepEqual(d.again(), []);
});

it("waveforms: a formula with blanks is one value, and a PWL goes over as a whole or not at all", async (t) => {
  const d = await desk(t), PULSE = "PULSE 0 900e-3 1e-9 20e-12 20e-12 480e-12 1e-9", points = (n) => Array.from({ length: n }, (_, k) => `${k}e-9 ${k % 2 ? "'vh / 2'" : 0}`).join(" ");
  await d.change([PULSE, "PULSE 0 '0.9 * vh' 1e-9 20e-12 20e-12"], ["v0 vip vin", `v5 n5 gnd! SIN 'vh / 2' 0.4 1e9\nv6 n6 gnd! PWL ${points(4)}\nv7 n7 gnd! PWL ${points(20)}\nv0 vip vin`]);
  await d.sync.look();
  const [{ rows }] = d.view().sheets;
  assert.deepEqual(d.list().filter((line) => /v1/.test(line)), ["tb_comp v1 value v2: 900e-3 -> 0.9*vh do", "tb_comp v1 value pw: 480e-12 ->  do", "tb_comp v1 value per: 1e-9 ->  do"]);
  assert.deepEqual(rows.filter(({ is }) => is === "new").map(({ element, items: [{ state, note }] }) => [element, state, note]), [["v5", "do", undefined], ["v6", "do", undefined], ["v7", "do", "Then set the waveform in its form"]]);
  await d.sync.change();
  await d.sync.keep();
  const { V1, V5, V6, V7 } = d.schematic("tb_comp").parts;
  assert.deepEqual([V1[4], V5[4], V7[4]], [{ v1: "0", v2: "0.9*vh", td: "1n", tr: "20p", tf: "20p", pw: "", per: "" }, { sinedc: "vh/2", va: "400m", freq: "1G" }, {}]);
  assert.deepEqual(V6[4], { tvpairs: "4", t1: "0", v1: "0", t2: "1n", v2: "vh/2", t3: "2n", v3: "0", t4: "3n", v4: "vh/2" });
  assert.deepEqual(d.again().map((line) => line.slice(0, 9)), [": v7 wave"]); // (that one is left to the designer)
});

it("values of the layout, commands, parameters and new cells", async (t) => {
  const d = await desk(t);
  await d.change(["nch l=30e-9 w=4e-6 m=2", "nch l=30e-9 w=4e-6 m=2 ad=1e-12 as=1e-12"]);
  assert.deepEqual([d.view().count, d.view().sheets], [0, []]); // (the kit works them out)
  await d.change([".TRAN 10e-12 20e-9 START=0.0", ".TRAN 10e-12 40e-9 START=0.0\n.PARAM vcm=0.5"], [".END\n", "xi9 clk net77 buf\n.subckt buf a y\nr1 a y 1000\n.ends buf\n.END\n"]);
  await d.sync.look();
  const { new: added, params, lines, count } = d.view();
  assert.deepEqual([added.map(({ cell }) => cell), params, lines.length, d.list(), count], [["buf"], [["vcm", "", "0.5"]], 1, ["tb_comp xi9 new xi9:  -> buf hand (no library has a symbol for buf yet)"], 2]);
});

it("a net becomes one of all levels", async (t) => {
  const d = await desk(t), [line] = /^\.GLOBAL .*$/m.exec(d.was);
  await d.change([line, `${line} vss! net77`]); // (vss! is one in Virtuoso by its name)
  const { globals, lines, count, sheets } = d.view();
  assert.deepEqual([globals, lines, count, sheets], [[["", ".global net77"]], [], 1, []]);
  await d.sync.take();
  assert.equal(d.view().count, 0);
});

// Netlists that are changed at random. After it the netlist that Virtuoso writes has to be the same circuit, as far as it could be
// brought over
it("random changes, in both ways in which Virtuoso can treat labels and buses", async (t) => {
  let seed = 11, whole = 0;
  const chance = (n) => { seed = (seed * 1103515245 + 12345) % 2147483648; return Math.floor((seed / 2147483648) * n); }, one = (all) => all[chance(all.length)];
  const mutate = (text) => {
    const lines = text.split("\n"), rows = [];
    let cell = "";
    lines.forEach((line, k) => { const [, name] = /^\.subckt (\S+)/.exec(line) || []; if (name) cell = name; if (/^\.ends/.test(line)) cell = ""; if (/^[mc]/.test(line)) rows.push([cell, k]); });
    const [own, k] = one(rows), nets = [...new Set(rows.filter(([other]) => other === own).flatMap(([, n]) => lines[n].split(" ").slice(1, lines[n][0] === "m" ? 5 : 3)))], words = lines[k].split(" "), pins = words[0][0] === "m" ? 4 : 2, what = chance(4);
    if (what === 0 && rows.length > 6) return lines.filter((_, n) => n !== k).join("\n");
    if (what === 1) words[1 + chance(pins)] = one(nets);
    else if (what === 2) { const last = words.length - 1, value = `${1 + chance(90)}e-${pins === 2 ? 15 : 7}`, text = chance(3) ? value : `'${value}~*~wn'`; words[pins === 2 ? 3 : 7] = pins === 2 ? text : `w=${text}`; if (pins === 4) words[last] = `m=${1 + chance(6)}`; }
    else { const fresh = [...words]; fresh[0] = `${words[0].replace(/\d+$/, "")}${20 + chance(900)}`; for (let pin = 1; pin <= pins; pin++) if (chance(2)) fresh[pin] = one(nets); lines.splice(k + 1, 0, fresh.join(" ")); return lines.join("\n"); }
    lines[k] = words.join(" ");
    return lines.join("\n");
  };
  for (let round = 0; round < 16; round++) {
    const d = await desk(t, { libraries: round % 8 > 3 ? sized() : samples(), options: { labelsFollow: round % 2 > 0, isRepeated: round % 4 > 1 } });
    let text = d.was;
    for (let n = 1 + chance(5); n; n--) text = mutate(text);
    d.write(text.replace(/~/g, " ")); // (a formula with blanks is one word above)
    await d.read();
    await d.sync.look();
    const before = d.list();
    await d.sync.change();
    assert.equal(d.view().fault, undefined);
    const after = d.list(), byHands = before.filter((line) => !/ do( |$)/.test(line));
    for (const [k, line] of before.entries()) if (/ do( |$)/.test(line)) assert.match(after[k], / is( |$)/, `round ${round}: ${line}`);
    await d.sync.keep();
    assert.equal(unsaved(d), "", `round ${round}: ${JSON.stringify(d.view().sheets.map(({ said }) => said))}`);
    if (!byHands.length) { whole++; assert.deepEqual(d.again().filter((line) => !/is in one of them only/.test(line)), [], `round ${round}: ${before.join("; ")}`); }
  }
  assert.ok(whole > 9, `${whole} of 16 came over as a whole`);
});
