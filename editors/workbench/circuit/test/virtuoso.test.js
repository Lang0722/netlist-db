// The functions of ../virtuoso.il one by one: those for the way back from a schematic, and those that change it
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Fault, valueOf, written, elementOf, netOf } = require("../virtuoso");
const { Cadence } = require("./cadence");
const { samples, nested, calls } = require("./library");
const { SkillError } = require("./skill");

const skill = fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8"), HERE = `"comp_lib" "strongarm" "schematic"`, WIDTH = '("value" "M7" (("w" "4u" "8u")))';
function start() {
  const v = calls(new Cadence(samples()));
  v.ask(skill);
  const ask = (line) => Object.fromEntries(valueOf(v.ask(line))), own = () => v.held("comp_lib", "strongarm", "schematic");
  return { v, ask, own, file: v.file("comp_lib", "strongarm", "schematic"), read: () => ask(`CwbRead(${HERE} nil nil t 'hspiceD)`), change: (steps, shown = "nil") => ask(`CwbChange(${HERE} '(${steps}) ${shown})`), state: () => ask(`CwbStates('((${HERE})))`).states[0].slice(0, 2), has: (name) => own().insts.some((one) => one.name === name),
    byHand: { save: () => v.save(own()), drop: (name) => v.functions.dbDeleteObject[1](own().insts.find((one) => one.name === name).thing) } }; // (what the designer does there)
}

test("the names that it uses are its own", () => {
  assert.deepEqual([...skill.matchAll(/^procedure\((\w+)/gm)].map(([, name]) => name).filter((name) => !/^Cwb[A-Z]/.test(name)), []);
  assert.deepEqual([...new Cadence(samples()).unknown(skill)], ["CwbVersion", "CwbPosts", "CwbNote", "CwbItem"]); // (functions that the stand-in does not know, and variables that are not local)
});

test("a schematic that is open for reading is changed, looked at, changed again and saved", () => {
  const { v, ask, own, file, read, change, state } = start();
  v.ask(`CwbJump(${HERE} nil nil)`);
  assert.equal(own().mode, "r");
  assert.deepEqual([change('("drop" "M8")').state, own().mode, state()], ["changed", "a", [true, true]]);
  const { edited, ours } = read();
  assert.deepEqual([edited, ours], [true, true]);
  assert.equal(change(WIDTH, `'("M7")`).state, "changed");
  assert.deepEqual([file.what.parts.M7[4].w, "M8" in file.what.parts], ["4u", true]); // (not saved)
  assert.equal(ask(`CwbKeep(${HERE})`).state, "saved");
  assert.deepEqual([own().mode, state(), file.what.parts.M7[4].w, file.what.parts.M7[4].fw, "M8" in file.what.parts], ["r", [true, null], "8u", "8u", false]); // (the width of a finger follows from the form)
});

test("taken back, and open as it was before", () => {
  const { v, ask, own, change, state, has } = start();
  v.ask(`CwbJump(${HERE} nil nil)`);
  change('("drop" "M8")');
  assert.deepEqual([ask(`CwbBack(${HERE})`).state, own().mode, has("M8"), state()], ["back", "r", true, [true, null]]);
});

test("a jump to a schematic that is changed and not saved loses nothing", () => {
  const { v, ask, own, change, state, has, file } = start();
  change('("drop" "M8")', `'("M7")`);
  const cv = own(), windows = v.windows.length, there = ask(`CwbJump(${HERE} '(("mm7" "nch")) nil)`);
  assert.deepEqual([there.found, own() === cv, own().mode, state(), v.windows.length], [[["mm7", "M7", "M7"]], true, "a", [true, true], windows]);
  assert.deepEqual([has("M8"), "M8" in file.what.parts, ask(`CwbKeep(${HERE})`).state, "M8" in file.what.parts], [false, true, "saved", false]);
});

test("a schematic that somebody has open, or that nobody may write, is not touched", () => {
  const { v, file, change } = start();
  file.lock = "LoginName anna\nHostName ws12\nProcessIdentifier 4711\n";
  assert.deepEqual([change('("drop" "M8")').state, v.windows.length], ["locked", 0]);
  file.lock = "";
  file.isReadOnly = true;
  assert.equal(change('("drop" "M8")').state, "locked");
});

// ------------------------------------------------------------------- the way back

const ENTRY = "Show in Circuit Workbench", entriesOf = (v) => [...v.menus.read, ...v.menus.edit].map(([, { items }]) => items.filter(({ text }) => text === ENTRY).length);
// Virtuoso with a folder for what it writes. `wish()`: what is in the file
function startBack(t, options) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "back-")), post = path.join(folder, "wanted"), v = calls(new Cadence(nested(), options));
  t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
  v.ask(skill);
  return { v, post, ask: (line) => Object.fromEntries(valueOf(v.ask(line))), enter: (file = post) => Object.fromEntries(valueOf(v.ask(`CwbMenu("${file}")`))), open: (cell) => v.ask(`CwbJump("comp_lib" "${cell}" "schematic" nil nil)`), isThere: () => fs.existsSync(post), wish: () => Object.fromEntries(valueOf(fs.readFileSync(post, "utf8"))) };
}

test("the menus of a right click get our entry once, whatever they tell of what is in them", (t) => {
  for (const menusTell of ["items", "names", "nothing"]) {
    const { v, enter, open } = startBack(t, { menusTell });
    assert.deepEqual([enter(), v.told], [{ state: "later", trouble: null }, []]); // (no schematic is open yet, so there are no menus)
    open("tb_comp");
    assert.deepEqual([enter().state, enter("/tmp/other").state, v.triggers.length, new Set(entriesOf(v)), v.told], ["there", "there", 1, new Set([1]), ['Circuit Workbench: a right click in a schematic has the entry "Show in Circuit Workbench".\n']]);
    // a newer version of the definitions comes, and the older one goes on where it was
    v.ask(skill.replaceAll(/\bCwbVersion (=+) (\d+)/g, (_, is, version) => `CwbVersion ${is} ${+version + 1}`));
    assert.deepEqual([enter().state, v.triggers.length, new Set(entriesOf(v)), v.told.length, valueOf(v.ask("CwbPosts")).length], ["there", 1, new Set([1]), 1, 2]);
  }
});

test("what is right-clicked, in which schematic, and on which way the designer came there", (t) => {
  for (const isUpward of [false, true]) {
    const { v, enter, open, wish } = startBack(t, { isUpward }), click = (name) => { v.rightClick(name, ENTRY); return wish(); }, is = (cell, way, insts, nets) => ({ lib: "comp_lib", cell, view: "schematic", way, insts, nets });
    enter();
    open("tb_comp");
    assert.deepEqual([click("I0"), click("I1<0:1>"), click()], [is("tb_comp", null, ["i0"], null), is("tb_comp", null, ["i1_0", "i1_1"], null), is("tb_comp", null, null, null)]);
    v.descend("I1<0:1>", 1);
    const way = [["comp_lib", "tb_comp", "schematic", "i1_1"]];
    assert.deepEqual([click("M0"), click("M0.G"), click("PIN_A"), click("A")], [is("inv", way, ["m0"], null), is("inv", way, ["m0"], null), is("inv", way, null, ["a"]), is("inv", way, null, ["a"])]);
    open("tb_chain");
    v.descend("I1");
    v.descend("I2");
    assert.deepEqual(click("M1"), is("inv", [["comp_lib", "tb_chain", "schematic", "i1"], ["comp_lib", "chain", "schematic", "i2"]], ["m1"], null));
    // edited in its place: what is selected is inside, and the window is that of the schematic around it
    open("tb_comp");
    v.editInPlace("I0");
    assert.deepEqual(click("M9"), is("strongarm", [["comp_lib", "tb_comp", "schematic", "i0"]], ["m9"], null));
  }
});

test("somebody takes the file away, or nobody does", (t) => {
  const { v, post, enter, open, isThere } = startBack(t);
  enter();
  open("strongarm");
  v.rightClick("M9", ENTRY);
  fs.rmSync(post); // (a window of ours has it)
  v.pass(6);
  assert.deepEqual([v.boxes, v.timers], [[], []]);
  v.rightClick("M9", ENTRY);
  v.pass(3);
  v.rightClick("M8", ENTRY);
  v.pass(3); // (that the first one was not taken does not matter any more)
  assert.deepEqual([v.boxes, isThere()], [[], true]);
  v.pass(3);
  assert.deepEqual([v.boxes, isThere()], [["No answer. Open the netlist that has this schematic there, and try again."], false]);
  // one of two programs is not there any more
  enter(path.join(path.dirname(post), "other"));
  v.rightClick("M9", ENTRY);
  fs.rmSync(post);
  v.pass(6);
  assert.deepEqual([v.boxes.length, fs.readdirSync(path.dirname(post))], [1, []]);
  // the folder is gone
  fs.rmSync(path.dirname(post), { recursive: true });
  v.rightClick("M9", ENTRY);
  assert.match(v.boxes.at(-1), /^What is selected could not be written into a file\./);
});

test("a program on another machine comes to ask", (t) => {
  const { v, ask, enter, open, isThere } = startBack(t);
  open("strongarm");
  assert.equal(enter("").state, "there");
  assert.equal(v.ask("CwbTake()"), "nil");
  v.rightClick("M9", ENTRY);
  assert.deepEqual([isThere(), v.boxes, v.told.at(-1)], [false, [], "Circuit Workbench: click into its window now.\n"]);
  assert.deepEqual([ask("CwbTake()").insts, v.ask("CwbTake()")], [["m9"], "nil"]);
  v.rightClick("M9", ENTRY);
  v.pass(301);
  assert.equal(v.ask("CwbTake()"), "nil"); // (nobody came for five minutes)
});

test("a Virtuoso whose menus are not as they should be", (t) => {
  const { v, enter, open } = startBack(t);
  for (const name of ["schGetPopUpMenu", "schGetViewPopUpMenu"]) delete v.functions[name];
  assert.equal(enter().state, "later");
  open("strongarm");
  assert.deepEqual([enter(), v.told.length], [{ state: "failed", trouble: null }, 1]);
  const other = startBack(t);
  other.v.functions.hiInsertMenuItem = [null, () => { throw new SkillError("hiInsertMenuItem", "this menu is full"); }];
  other.open("strongarm");
  const { state, trouble } = other.enter();
  assert.equal(state, "failed");
  assert.match(trouble, /this menu is full/);
});

// ------------------------------------------------------------------- a change

test("what the designer has changed there and not saved stays", () => {
  const { v, read, change, has } = start();
  v.ask(`dbDeleteObject(car(setof(i geOpen(?lib "comp_lib" ?cell "strongarm" ?view "schematic" ?viewType "schematic" ?mode "a")~>cellView~>instances i~>name == "M9")))`);
  const { edited, ours } = read();
  assert.deepEqual([edited, ours, change('("drop" "M8")').state, has("M8"), has("M9")], [true, null, "edited", true, false]);
});

test("the designer saves our change there and goes on: what is not saved then is their own work", () => {
  const { ask, own, file, read, change, state, has, byHand } = start();
  change('("drop" "M8")');
  byHand.save();
  assert.deepEqual([ask(`CwbStates('((${HERE})))`).states[0].slice(0, 3), "M8" in file.what.parts], [[true, null, null], false]);
  byHand.drop("M9");
  const { edited, ours } = read();
  assert.deepEqual([edited, ours], [true, null]);
  for (const [line, is] of [[() => change('("make" "M20" "tech" "none" "symbol" (0 0) "R0")'), "edited"], [() => ask(`CwbBack(${HERE})`), "closed"], [() => ask(`CwbKeep(${HERE})`), "closed"]]) assert.deepEqual([line().state, has("M9"), state(), "M9" in file.what.parts], [is, false, [true, true], true]);
  // and when that is saved, too, the next change is one of ours again
  byHand.save();
  assert.deepEqual([change(WIDTH).state, read().ours, ask(`CwbBack(${HERE})`).state, own().isEdited], ["changed", true, "back", false]);
});

test("all steps have to fit, or none is done", () => {
  const { v, change, own } = start(), { state, wrong } = change('("drop" "M9") ("value" "M7" (("w" "5u" "8u"))) ("drop" "M77") ("make" "M8" "tech" "pch" "symbol" (0 0) "R0") ("cut" ((1 2) (3 4)))');
  assert.deepEqual([state, wrong.map(([what, name]) => [what, name])], ["moved", [["value", "M7"], ["drop", "M77"], ["make", "M8"], ["cut", [[1, 2], [3, 4]]]]]);
  assert.deepEqual([own(), v.windows.length], [undefined, 0]);
});

test("the name of a device that goes, or gets another one, is free for the next", () => {
  const { change, own } = start(), named = (name) => own().insts.filter((one) => one.name === name).length;
  assert.deepEqual(change('("name" "M8" "M9") ("drop" "M9")').wrong.map(([what, name]) => [what, name]), [["name", "M8"]]); // (it is not free yet)
  assert.equal(change('("drop" "M9") ("name" "M8" "M9") ("name" "M7" "M8") ("make" "M7" "tech" "nch" "symbol" (1200 0) "R0")').state, "changed");
  assert.deepEqual([["M7", "M8", "M9"].map(named), own().insts.find(({ name }) => name === "M9").at], [[1, 1, 1], [520, 440]]); // (M9 is where M8 was)
});

test("a step that fails in the middle: the schematic is as it was", () => {
  const { v, change, own, state, has } = start();
  v.ask(`CwbJump(${HERE} nil nil)`);
  const { state: is, trouble } = change('("drop" "M8") ("make" "M20" "tech" "none" "symbol" (0 0) "R0")');
  assert.deepEqual([is, has("M8"), own().mode, state()], ["failed", true, "r", [true, null]]);
  assert.match(trouble, /no symbol none in tech/);
});

test("the check finds an error: it is not saved", () => {
  const { ask, change, state } = start();
  assert.equal(change('("label" "other" (-80 7) "lowerLeft" "R0" 0.0625 ((-80 0) (-40 0)))').errors, 1); // (the net has two names)
  assert.deepEqual([ask(`CwbKeep(${HERE})`).state, state()], ["errors", [true, true]]);
});

test("a form whose callback fails", () => {
  const { v, change, own } = start();
  v.functions.techWidth = [[], () => { throw new SkillError("techWidth", "no such device"); }];
  const { state, trouble } = change(WIDTH, `'("M7")`);
  assert.equal(state, "changed");
  assert.match(trouble, /techWidth: no such device/);
  assert.equal(own().isEdited, true);
});

test("the answer for a large schematic is read in a moment", () => {
  const device = (k) => `("M${k}" "nch" (${k}.5 -160) nil t R0 (("w" "4u") ("l" "30n")))`, text = `(("state" "read") ("parts" (${Array.from({ length: 15000 }, (_, k) => device(k)).join(" ")})))`, start = performance.now();
  const { state, parts } = Object.fromEntries(valueOf(text)), time = performance.now() - start;
  assert.deepEqual([state, parts.length, parts[14999]], ["read", 15000, ["M14999", "nch", [14999.5, -160], null, true, { word: "R0" }, [["w", "4u"], ["l", "30n"]]]]);
  assert.ok(time < 3000, `${time} ms`); // (it takes about 0.1 s, and took more than a minute when each word was taken out of the array)
  for (const part of ["", "(", '("a" (1 2)', text.slice(0, -1)]) assert.throws(() => valueOf(part), /half an answer/);
});

test("values as they stand in a line of SKILL", () => {
  for (const [value, text] of [['a "b" \\c', '"a \\"b\\" \\\\c"'], ["two\nlines", '"two\\nlines"'], [[1, [], [-2.5, null, true]], "(1 nil (-2.5 nil t))"], [{ float: 3 }, "3.0"], [{ float: 1e-7 }, "1e-7"]]) assert.equal(written(value), text);
  for (const value of ["bell\x07", NaN, Infinity]) assert.throws(() => written(value), Fault);
});

test("the element of the netlist that an instance became", () => {
  const of = (name, ...names) => (elementOf(names.map((one) => ({ name: one })), name) || {}).name;
  assert.deepEqual([of("m9", "mm8", "mm9"), of("m9", "mm9", "M9"), of("m9", "xm9"), of("i1_0", "XI1_0"), of("m9", "m90")], ["mm9", "M9", "xm9", "XI1_0", undefined]);
  assert.deepEqual([of("i1_1", "xi1<0>", "xi1<1>"), of("i1_1", "xi1<1>", "xi1_1"), of("m1_2", "XM1[2]")], ["xi1<1>", "xi1_1", "XM1[2]"]); // (the CDL export writes I1<1> as it is)
});

test("the net of the netlist that a net became", () => {
  const level = { ports: [["A", "a"], ["VDD", "vdd!"]], elements: [{ name: "mm0", pins: [["d", "out<3>"], ["g", "a"], ["s", "0"], ["b", "VBN"]] }, { name: "r1" }] }, of = (name) => netOf(level, name);
  assert.deepEqual([of("a"), of("vbn"), of("out_3"), of("vdd!"), of("gnd!"), of("b"), netOf({ elements: [] }, "a")], ["a", "VBN", "out<3>", "vdd!", "0", undefined, undefined]);
});
