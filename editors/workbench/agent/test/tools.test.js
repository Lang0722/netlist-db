// node --test editors/workbench/agent/test/*.test.js      CIRCUIT_ENGINE: the program that engine/ is built to
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { toolsOf } = require("../tools");
const { circuitOf, tool, tools } = require("./circuit");

const EXAMPLE = path.join(__dirname, "../../circuit/example/ldo.sp"), VIRTUOSO = path.join(__dirname, "virtuoso.sp"), skip = !tool && "CIRCUIT_ENGINE is not set";
// Files in a folder of their own, `{ name: text }`; the path of the first one
function written(t, files) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-")), names = Object.keys(files);
  t.after(() => fs.rmSync(folder, { recursive: true }));
  for (const name of names) fs.writeFileSync(path.join(folder, name), files[name]);
  return path.join(folder, names[0]);
}
// A copy of this netlist with other texts in it
const changed = (t, deck, ...changes) => written(t, { "new.sp": changes.reduce((text, [from, to]) => { assert.ok(text.includes(from), from); return text.replace(from, to); }, fs.readFileSync(deck, "utf8")) });
async function open(t, deck, listing) {
  const circuit = await circuitOf(deck, listing);
  t.after(() => circuit.dispose());
  const tools = toolsOf(circuit, () => path.dirname(deck)), { tools: list } = await tools.list();
  // (the harness refuses a call with an argument that the tool does not have)
  const call = (name, given = {}) => { const { schema } = list.find((one) => one.name === `circuit_${name}`) || {}; if (schema) assert.deepEqual(Object.keys(given).filter((key) => !schema.properties[key]), []); return tools.call(`circuit_${name}`, given); };
  const say = async (name, given) => { const { text, isError } = await call(name, given); assert.ok(!isError, text); return text; };
  const refuse = async (name, given) => { const { text, isError } = await call(name, given); assert.ok(isError, text); return text; };
  return { circuit, tools, say, refuse };
}

// The harness asks the person before a file is read or written, and only for these arguments (harness/workbench.go). In "Only look" it
// takes the tools that write nothing
test("each tool says which of its arguments are files, and whether it writes one", { skip }, async () => {
  const { about, tools: list } = await toolsOf({ state: () => undefined, tools }, () => "/").list(), read = (...files) => ({ files, writes: [], readOnly: true });
  assert.deepEqual(Object.fromEntries(list.map(({ name, files, writes, readOnly }) => [name.replace("circuit_", ""), { files, writes, readOnly }])), {
    overview: read(), level: read(), net: read(), trace: read(), find: read(), devices: read(), values: read(), checks: read(), compare: read("file"), text: read(), save_cell: { files: [], writes: ["file"], readOnly: false }, show: read(), history: read(), open: read("file"),
  });
  for (const { name, schema, files, writes } of list) for (const [key, { description }] of Object.entries(schema.properties)) assert.equal(/\bfile\b/i.test(key), [...files, ...writes].includes(key), `${name}: ${key} (${description})`);
  // what the window adds to the tools of the library
  const { circuit_level: level, circuit_compare: compare } = Object.fromEntries(list.map((one) => [one.name, one]));
  assert.deepEqual([Object.keys(level.schema.properties), level.schema.required], [["path", "only", "first", "selected"], []]);
  assert.deepEqual([Object.keys(compare.schema.properties), compare.schema.required, /With `version` it is an earlier state/.test(compare.description)], [["file", "cell", "first", "version"], [], true]);
  // (an agent that reads only the beginning of it knows what the tools are for, and how things are named)
  assert.match(about, /^The person designs circuits\. [^]*The tools circuit_… know a netlist[^]*A path names an instance[^]*They can select several/);
  assert.ok(about.indexOf("They can select several") < 2000, String(about.indexOf("They can select several")));
});

test("the netlist and a level of it", { skip }, async (t) => {
  const { say, refuse, tools, circuit } = await open(t, EXAMPLE);
  const all = await say("overview");
  for (const part of ["50 transistors, 8 cells", "84 XLDO vin=vin vout=vcore vref=vref pd=pd vss=0 ldo", "83 VEN en 0 pwl(0 0 1n 0 1.1n 1.2)", "inv: 2 transistors, used 13 times, first at XOSC.XI2", "0 errors, 2 warnings", ".tran 10p 40n (ldo.sp:92)", "Options: scale=1, post", "Parameters: vsup=1.8, vref=0.6", "No operating point"]) assert.ok(all.includes(part), part);
  const level = await say("level", { path: "xldo.xamp" });
  for (const part of ["XLDO.XAMP is an instance of the cell error_amp (ldo.sp:59)", "inp = XLDO.vfb (in)", "\n60 MN0 d=tail g=vbn s=vss b=vss nch w=4u l=500n m=2\n", "Current mirror MP3 : MP4 = 1 : 1; Differential pair MN1, MN2 (the same size)", "warning: The gate of MPD2 is open."]) assert.ok(level.includes(part), part);
  assert.match(await say("level", { path: "inv" }), /13 copies in the circuit, 11 of them with these parameters[^]*wn=1u \(default\)/);
  assert.match(await say("level", { path: "XLDO", first: 6 }), /Elements, 6 to 6 of 6[^]*\nChecks in it and in all levels below: 1 \(circuit_checks with this path\)$/);
  assert.match(await say("level", { path: "" }), /\nChecks of the whole netlist: 2 \(circuit_checks\)$/);
  for (const [name, given, most] of [["level", { path: "XLDO", first: 7 }, "6 entries"], ["devices", { path: "inv", first: 3 }, "2 entries"], ["devices", { where: "vsource", first: 9 }, /\d entries/], ["checks", { first: 3 }, "2 entries"]]) assert.match(await refuse(name, given), new RegExp(`^The list has only ${most.source || most}\\.$`));
  assert.match(await say("checks", { path: "inv", first: 1 }), /^The checks find nothing in XOSC\.XI2 \(cell inv\) and all below it\.$/); // (1 is not behind the end of an empty list)
  assert.equal(await say("level", { path: "ldo.sp" }), await say("level", { path: "" })); // (so "Ask the Agent About This" names the whole netlist)
  assert.match(await say("text", { path: "nand2" }), /^ldo\.sp:17 to 22\n {4}17\t\.subckt nand2 [^]*\.ends nand2$/);
  assert.match(await say("text", { path: "XLDO.XAMP.MPD2" }), /67\tMPD2 mirror pd_n/);
  await circuit.show("XLDO.XAMP", { part: "MPD2" });
  assert.match(await tools.context({ file: EXAMPLE, line: 67, text: "  MPD2 x " }), /open in the schematic: XLDO\.XAMP \(cell error_amp\)\nSelected: XLDO\.XAMP\.MPD2, line 67: MPD2 d=mirror g=pd_n [^]*Cursor: .*ldo\.sp:67: MPD2 x$/);
  assert.match(await say("text"), /\.subckt error_amp/);
});

test("nets, names and uses", { skip }, async (t) => {
  const { say, refuse, circuit } = await open(t, EXAMPLE);
  const net = await say("net", { net: "XLDO.gate" });
  assert.match(net, /^XLDO\.gate, all[^]*\n {2}XLDO\.XAMP\.MN2 d: d=out g=inn s=tail b=vss nch w=10u l=200n\n[^]*\nGates \(1\):\n {2}XLDO\.MPASS g: d=vout g=gate .* m=16$/);
  for (const given of [{ net: "gate", path: "ldo" }, { net: "out", path: "XLDO.XAMP" }, { net: "V(xldo.gate)" }]) assert.equal(await say("net", given), net);
  assert.match(await say("net", { net: "vcore" }), /\n {2}XLDO\.CFF 1: vout vfb c=2p\nBulks \(17\): XOSC\.XEN\.MPA b \(pmos\), /); // (their sources are above, most often)
  assert.match(await say("net", { net: "gnd" }), /^0 \(ground\), 49 pins in all levels:\n[^]*\nBy model and pin:\n {2}24 nch b, as [^]*\nOn gates, registers and other small cells:\n {2}3 inv vss, as XDIV\.XCKB\n[^]*\n {2}XDIV div2 vss: 18 pins\n[^]*circuit_devices with net=NAME/); // (of many how many there are, and where)
  assert.match(await say("find", { text: "inv" }), /^inv is a cell \(ldo\.sp:12\)\. It stands in 11 places of the netlist, 13 copies in the circuit:\n[^]*XDIV\.XM\.XQB, in cell latch, 2 copies/);
  assert.match(await say("find", { text: "mp" }), /14 found[^]*XLDO\.MPASS pmos pch, in cell ldo/);
  assert.match(await refuse("net", { net: "MN0", path: "XLDO.XAMP" }), /is an element, not a net/);
  assert.match(await refuse("show", { names: ["mp"] }), /Similar names: XOSC\.XI2\.MP/);
  assert.match(await refuse("level", { path: "XLDO.R1" }), /is a device/);
  assert.match(await refuse("nix"), /no tool/);
  await say("show", { names: ["XLDO.XAMP.MN0"] });
  await say("show", { names: ["XLDO.XAMP"], inside: true });
  await say("show", { names: ["tail"] }); // in the level that is open now
  await say("show", { names: ["XDIV.XM.MNK"] });
  assert.deepEqual(circuit.shown, [["XLDO.XAMP", { part: "MN0" }], ["XLDO.XAMP", undefined], ["XLDO.XAMP", { net: "tail" }], ["XDIV.XM", { part: "MNK" }]]);
});

test("a part of the circuit: several devices and nets, which the person has selected, or which the agent shows", { skip }, async (t) => {
  const { say, refuse, circuit, tools } = await open(t, EXAMPLE, EXAMPLE.replace(/sp$/, "lis"));
  await circuit.show("XLDO.XAMP");
  assert.match(await refuse("level", { selected: true }), /^The person has selected nothing/);
  circuit.select({ parts: ["MN1", "MN2", "MN0"], nets: ["pd_n"] });
  const told = await tools.context();
  assert.match(told, /\nSelected: 3 elements and 1 net of this level:\n60 MN0 d=tail [^\n]*\n61 MN1 [^\n]*\n62 MN2 [^\n]*\nNets only between them: tail\nNets to the rest of the circuit: /);
  for (const part of ["mirror (MP3, MP4, MPD2)", "out (a port of the cell, MP4, MPD)", "inp (a port of the cell)", "\nSupplies: vss\n", "\nThe nets that are selected: pd_n (MPD2)\n", "\nTo match: Differential pair MN1, MN2 (the same size)\n"]) assert.ok(told.includes(part), part);
  assert.ok(!told.includes("MP3 :"), "a mirror that is not in this part");
  const level = await say("level", { selected: true });
  assert.match(level, /^In XLDO\.XAMP \(cell error_amp, ldo\.sp:59\) the person has selected 3 elements and 1 net\.\nThese elements, with their lines, and behind \| the operating point of ldo\.lis:\n60 MN0 /);
  for (const part of ["Nets only between them: tail", "Voltages: ", "tail=144.3u", "warning: MN0, the tail current of the differential pair MN1, MN2, is not in saturation"]) assert.ok(level.includes(part), part);
  assert.ok(!/MPD2 is open/.test(level.replace(/pd_n \(MPD2\)/, "")), "a check of a device that is not in this part");
  // nets alone
  circuit.select({ nets: ["tail", "vbn"] });
  assert.match(await tools.context(), /\nSelected: 2 nets of this level:\nThe nets that are selected: tail \(MN0, MN1, MN2\); vbn \(a port of the cell, MN0\)\n/);

  // what the agent shows
  assert.equal(await say("show", { names: ["XLDO.XAMP.MP3", "MP4", "XLDO.XAMP.mirror"], alone: true }), "The person now sees only MP3, MP4 and the net mirror in the schematic of XLDO.XAMP.");
  assert.equal(await say("show", { names: ["COUT"] }), "The person now sees COUT in the schematic of the top level.");
  assert.equal(await say("show", { names: ["XLDO", "COUT"] }), "The person now sees XLDO and COUT in the schematic of the top level.");
  assert.deepEqual(circuit.shown.slice(1), [["XLDO.XAMP", { parts: ["MP3", "MP4"], nets: ["mirror"] }, "alone"], ["", { part: "COUT" }], ["", { parts: ["XLDO", "COUT"], nets: [] }]]);
  assert.match(await refuse("show", { names: ["XLDO.XAMP.MN1", "XLDO.R1"] }), /^MN1 in the schematic of XLDO\.XAMP, but R1 in the schematic of XLDO: the person sees one level at a time/);
  assert.match(await refuse("show", { names: ["XLDO.R1", "error_amp"] }), /^The schematic of XLDO\.XAMP \(cell error_amp\) is a level of its own/);

  // of a large part the messages have only the beginning
  const many = await open(t, written(t, { "many.sp": `* many\n${Array.from({ length: 300 }, (_, k) => `R${k} n${k} n${k + 1} ${k + 1}`).join("\n")}\n.end\n` }));
  many.circuit.select({ parts: Array.from({ length: 250 }, (_, k) => `R${k}`) });
  assert.match(await many.tools.context(), /\nSelected: 250 elements of this level\. circuit_level with selected: true has all of them, and their nets\. The first 40:\n2 R0 n0 n1 r=1\n[^]*\n41 R39 [^\n]*$/);
  assert.match(await many.say("level", { selected: true, first: 201 }), /These elements, 201 to 250 of 250, with their lines:\n202 R200 [^]*\nNets only between them: n0; n1; [^]*; and 190 more\nNets to the rest of the circuit: n250 \(R250\)\n/);
});

test("devices, and an operating point", { skip }, async (t) => {
  const { say, refuse } = await open(t, EXAMPLE, EXAMPLE.replace(/sp$/, "lis"));
  assert.match(await say("devices", { where: "pch l<150n net=out" }), /^34 devices \(60 in the circuit\) in the top level and all below\. 1 \(1 in the circuit\) fits pch l<150n net=out\.[^]*XLDO\.XAMP \(cell error_amp\):\n {2}66 MPD d=out g=pdb/);
  assert.match(await say("devices", { path: "XLDO.XAMP", where: "region=linear" }), /^9 devices in XLDO\.XAMP and all below\. 4 fit region=linear\.\n[^]*60 MN0 .* \| linear id=148\.8n/);
  assert.match(await refuse("devices", { where: "nch l<" }), /^l< has no value\. The filter takes/);
  assert.equal(await say("devices", { where: "pch and l < 150n, net=out" }), (await say("devices", { where: "pch l<150n net=out" })).replace("pch l<150n net=out", "pch and l < 150n, net=out"));
  assert.match(await say("overview"), /Operating point: .*ldo\.lis, 25 °C, power 713\.2m W/);
  assert.match(await say("level", { path: "XLDO" }), /MPASS .* \| linear id=-396\.1m[^]*Voltages: .*gate=144\.3u/);
  assert.match(await say("net", { net: "XLDO.gate" }), /XLDO\.MPASS g: .* \| linear id=-396\.1m [^]*\nVoltage in the operating point: 144\.33u$/);
  assert.match(await say("checks", { path: "error_amp" }), /^0 errors, 2 warnings, 0 notes in XLDO\.XAMP \(cell error_amp\) and all below it:\n[^]*is not in saturation/);
});

test("a netlist as Virtuoso writes it", { skip }, async (t) => {
  const { say, circuit } = await open(t, VIRTUOSO);
  assert.match(await say("level", { path: "xi0" }), /36 mm7 d=net1 g=clk s=0 b=0 nch l=30n w=4u m=2[^]*Differential pair mm1, mm0 \(do not match\)/);
  assert.match(await say("net", { net: "gnd!" }), /^0 \(ground\)/);
  assert.match(await say("net", { net: "vdd!" }), /^vdd! \(global\)[^]*xi1<1>\.mm1 b/);
  await say("show", { names: ["/I0/M7"] });
  await say("show", { names: ["M7"] }); // xi0 is open now
  await say("show", { names: ["q<1>"] });
  assert.deepEqual(circuit.shown, [["xi0", { part: "mm7" }], ["xi0", { part: "mm7" }], ["", { net: "q<1>" }]]);
});

test("names as the schematic in Virtuoso has them, without the letter of the netlister", { skip }, async (t) => {
  // (as in most designs: M1 is not the only name that begins so, and there is an I0 in more than one cell)
  const { say, refuse, circuit, tools } = await open(t, changed(t, VIRTUOSO, ["mm8 outp", "mm10 net4 clk vdd! vdd! pch l=30e-9 w=1e-6 m=1\nxi0 net3 net4 inv\nmm8 outp"]));
  for (const path of ["/I0/M1", "I0.M1", "xi0/M1"]) assert.match(await say("text", { path }), /^new\.sp:34 to 41\n[^]* 37\tmm1 net3 inp/, path);
  assert.match(await say("text", { path: "/I0/M10" }), / 44\tmm10 net4 clk/);
  assert.match(await say("text", { path: "/I0/I0/M1" }), /\tmm1 y a vdd!/);
  assert.match(await say("text", { path: "/I1<1>" }), /^new\.sp:26 to 29\n {4}26\t\.subckt inv a y/);
  for (const [name, given] of [["level", { path: "xi0" }], ["net", { net: "xi0.net3" }], ["net", { net: "net10" }]]) {
    const [[key, value]] = Object.entries(given), drawn = `/${value.replace("xi0", "I0").replace(".", "/")}`;
    assert.equal(await say(name, { [key]: drawn }), await say(name, given), drawn);
  }
  assert.match(await say("devices", { path: "/I0", where: "l>50n" }), /^12 devices in xi0 and all below\. 2 fit l>50n\./);
  assert.match(await say("find", { text: "/I0" }), /xi0/);
  // from the top, wherever the person is; and a name alone is looked for there, too
  await circuit.show("xi1<1>");
  assert.deepEqual([(await tools.places.known("/I0/M1")).at, (await tools.places.known("I0")).what], ["xi0", { part: "xi0" }]);
  assert.match(await refuse("text", { path: "/I0/M99" }), /^Nothing in the netlist is called \/I0\/M99\./);
  assert.match(await refuse("level", { path: "/I0/M1" }), /is a device/);
});

test("a netlist with the devices of a PDK: formulas, values of the layout, the corner", { skip }, async (t) => {
  const layout = "ad=36e-15 as=36e-15 pd=980e-9 ps=980e-9 nrd=0.1 nrs=0.1 sa=90e-9 sb=90e-9 sca=1.5 spa1=2e-7";
  const deck = written(t, { "tb.sp": `* tb
.lib "pdk.lib" tt
.option post scale=1
.param wn=400n
.subckt inv a y vdd vss wp='2*wn'
xmn y a vss vss nch_mac l=30e-9 w=wn multi=1 ${layout}
xmp y a vdd vdd pch_mac l=30n w='wp*1.5' multi=2 ${layout}
.ends
xi0 a b vdd 0 inv
xi1 b c vdd 0 inv wp=3u sa=2
.temp 85
.end
`, "pdk.lib": `* pdk
.lib tt
${["n", "p"].map((x) => `.subckt ${x}ch_mac d g s b l=30n w=100n multi=1 ad=0 as=0 pd=0 ps=0 nrd=0 nrs=0 sa=0 sb=0 sca=0 spa1=0\nm1 d g s b ${x}ch l=l w=w\n.ends\n.model ${x}ch ${x}mos level=1`).join("\n")}
.endl tt
` });
  const { say } = await open(t, deck), all = await say("overview");
  for (const part of ["4 transistors, 1 cell. Devices: 2 nch_mac, 2 pch_mac", "Sections of libraries (the corner): tt of ", "pdk.lib (tb.sp:2)", "Options: post, scale=1", "Temperature: 85 °C", "Parameters: wn=400n", "10 xi1 a=b y=c vdd=vdd vss=0 inv wp=3u sa=2"]) assert.ok(all.includes(part), part); // (of a block all values are told)
  const level = await say("level", { path: "xi0" });
  assert.match(level, /\nParameters: wp='2\*wn'=800n \(default\)\n[^]*\n6 xmn d=y g=a s=vss b=vss nch_mac l=30n w=wn=400n multi=1\n7 xmp d=y g=a s=vdd b=vdd pch_mac l=30n w='wp\*1\.5'=1\.2u multi=2\n\(Values of the layout, as ad and pd, are left out/);
  assert.match(await say("level", { path: "xi1" }), /\nParameters: wp=3u, sa=2\n[^]*w='wp\*1\.5'=4\.5u multi=2\n/);
  assert.match(await say("net", { net: "xi1.y" }), /\n {2}xi1\.xmp d: d=y g=a s=vdd b=vdd pch_mac l=30n w='wp\*1\.5'=4\.5u multi=2\n/);
  assert.match(await say("devices", { where: "pch w>1u" }), /^4 devices in the top level and all below\. 2 fit pch w>1u\./); // (what a formula is counts, too)
  assert.match(await say("devices", { where: "w>1.3u" }), /1 fits w>1\.3u\.\nxi1 \(cell inv\):\n {2}7 xmp /);
  assert.match(await say("text", { path: "xi0.xmp" }), /^tb\.sp:4 to 11\n[^]*\t.*w='wp\*1\.5' multi=2 ad=36e-15 /); // (the lines around it, not the cell of the PDK)
});

test("a level with more than 100,000 elements, and more devices than are looked at in one go", { skip }, async (t) => {
  const N = 100200, deck = written(t, { "large.sp": `* large\n.subckt inv a y vdd vss\nmn y a vss vss nch w=1u l=100n\nmp y a vdd vdd pch w=2u l=100n\n.ends\nv1 n0 0 1\nxi1 n0 out vdd 0 inv\n${Array.from({ length: N }, (_, k) => `r${k} n${k} n${k + 1} ${k % 2 ? 10 : 20}`).join("\n")}\nd1 n5 0 dio area=3\n.end\n` });
  const { say, refuse, circuit, tools } = await open(t, deck);
  const rows = "xi1 inv: in a=n0; out y=out; supply vdd=vdd vss=0\nr{i} resistor r=20 for i=0..100198..2 (50,100 of them): 1=n{i} 2=n{i+1}\nr{i} resistor r=10 for i=1..100199..2 (50,100 of them): 1=n{i} 2=n{i+1}\n";
  assert.ok((await say("overview")).includes(`\n\nThe top level has 100,203 elements. Those that are alike are in one row, {i} is their number:\n${rows}`));
  assert.ok((await say("level", { path: "" })).includes(rows));
  assert.match(await say("net", { net: "n5" }), /\nResistors, capacitors and others \(3\):\n {2}r4 2: n4 n5 r=20\n {2}r5 1: n5 n6 r=10\n {2}d1 p: p=n5 n=0 dio area=3$/);
  assert.match(await say("text", { path: "r50000" }), /^large\.sp:50005 to 50012\n[^]*50008\tr50000 n50000 n50001 20\n/);
  assert.match(await say("text", { path: "" }), /^large\.sp:1 to 400 of 100209 \(go on with first: 401\)\n/);
  assert.match(await say("text", { path: "", first: 100205 }), /^large\.sp:100205 to 100209\n/);
  assert.match(await refuse("text", { path: "", first: 100210 }), /^It has only 100,209 lines/);
  // the devices are looked at in portions: the diode is in the last one, and only there is an `area`
  assert.match(await say("devices", { where: "area>2" }), /^100,204 devices in the top level and all below\. 1 fits area>2\.\nthe top level:\n {2}100208 d1 /);
  assert.match(await say("devices", { where: "r=10" }), /\. 50,100 fit r=10\.\nBy model and size:\n {2}50,100: resistor value=10\nHere are 1 to 100:\n/);
  assert.match(await say("devices", { where: "resistor", first: 100151 }), /\. 100,200 fit resistor\.\nHere are 100,151 to 100,200:\n/);
  assert.match(await refuse("devices", { where: "nix>2" }), /^No device here has a value nix/);
  // and names in such a level
  await say("show", { names: ["R70000"] });
  await say("show", { names: ["N70000"] });
  assert.deepEqual(circuit.shown, [["", { part: "r70000" }], ["", { net: "n70000" }]]);
  circuit.select({ part: "r70000" });
  assert.match(await tools.context(), /\nSelected: r70000, line 70008: r70000 n70000 n70001 r=20$/);
  for (const [word, isOne] of [["r70000", true], ["INV", true], ["r999999", false], ["n70000", false]]) assert.equal(Boolean(await tools.places.known(word, [""], true)), isOne, word);
  assert.match(await refuse("show", { names: ["r999999"] }), /^Nothing in the netlist is called r999999\./);
});

test("very many checks, and long lines", { skip }, async (t) => {
  const deck = written(t, { "open.sp": `* open\n.subckt load a\n${Array.from({ length: 1500 }, (_, k) => `r${k} a n${k} 1k`).join("\r\n")}\n.ends\n.subckt gate a y\nm1 y a 0 0 nch w=1u l=1u\nm2 y open 0 0 nch w=1u l=1u\n.ends\nx1 b load\nx2 b c gate\nv1 b 0 pwl(${Array.from({ length: 3000 }, (_, k) => `${k}n ${k % 2}`).join(" ")})\n.end\n` }), { say } = await open(t, deck);
  const all = await say("checks");
  assert.match(all, /^\d+ errors?, \d+ warnings?, 1,50\d notes:\n\(Only the first [\d,]+ are known here\.\)\n\([^)]*1,000 one end[^)]*Here are 1 to 80 of [\d,]+\.\)\n/);
  // (the level above has more than the engine tells, and what is about x2 is not among the first ones)
  assert.match(await say("checks", { path: "x2" }), /^On the line of x2 itself, in the level above:\nnote: The pin y of x2 is not used\.[^\n]*\n0 errors, 1 warning, 0 notes in x2 \(cell gate\) and all below it:\nwarning: The gate of m2 is open/);
  assert.match(await say("text", { path: "v1" }), /v1 b 0 pwl\(0n 0 1n 1[^\n]{1900,2100} … \([\d,]+ letters\)\n/);
  assert.match(await say("text", { path: "x1" }), /^open\.sp:2 to 401 of 1503 \(go on with first: 401\)\n {5}2\t\.subckt load a\n {5}3\tr0 a n0 1k\n/); // (without the other half of the end of a line)
});

test("the pins of a block: the level above it finds what is wrong with them, and the block tells it, too", { skip }, async (t) => {
  const cells = ".subckt sw d s b\nm1 d g s b pch w=2u l=1u\nr1 g 0 1k\n.ends\n.subckt pair p s b\nx1 p s s sw\nx2 p s b sw\n.ends\n", uses = "x3 out vdd vdd pair\nx4 out vdd 0 pair\nr1 out 0 10k\n";
  const all = written(t, { "two.sp": `* two\n${cells}${uses}v1 vdd 0 1\n.end\n`, "cells.sp": `* cells\n${cells}.subckt both out vdd\n${uses}.ends\n` });
  const { say } = await open(t, all), found = "On the line of x4 itself, in the level above:\nwarning: The PMOS bulks in x4 are on 0. They are on its pin b. [x4, two.sp:11]\n";
  assert.equal(await say("checks", { path: "X4" }), `${found}The checks find nothing in x4 (cell pair) and all below it.`);
  assert.ok(`${await say("level", { path: "x4" })}\n`.endsWith(`\n8 x2 d=p s=s b=b sw\n${found}`));
  for (const path of ["x3", "x4.x2", "pair"]) assert.match(await say("checks", { path }), /^The checks find nothing in /, path);
  assert.match(await say("checks", { path: "" }), /^0 errors, 1 warning, 1 note in the top level and all below it:\nwarning: The PMOS bulks in x4 /);

  const library = await open(t, path.join(path.dirname(all), "cells.sp")); // (there the level above is a cell)
  assert.match(await library.say("checks", { path: "both.x4" }), /^On the line of both\.x4 itself, in the level above:\nwarning: The PMOS bulks in x4 are on 0\. [^\n]*\nThe checks find nothing in both\.x4 /);
  assert.match(await library.say("checks", { path: "both" }), /^0 errors, 1 warning, \d notes? in both \(cell both\) and all below it:\n/);
});

test("a block with very many pins: its line alone is longer than an answer", { skip }, async (t) => {
  const pins = Array.from({ length: 3000 }, (_, k) => `bus${k}`), deck = written(t, { "pins.sp": `* pins\n.subckt macro ${pins.join(" ")}\nr1 bus0 bus1 1k\n.ends\nx1 ${pins.map((pin) => `net_${pin}`).join(" ")} macro\n.end\n` }), { say } = await open(t, deck);
  const all = await say("level", { path: "" });
  assert.match(all, /\n5 x1 bus0=net_bus0 bus1=net_bus1 [^\n]*\n… cut here: ask for a smaller part\.$/);
  assert.ok(all.length > 30000 && all.length < 30100, `${all.length} letters`);
});

test("the history of the netlist, as the circuit plugin tells it", { skip }, async (t) => {
  const { say, refuse, circuit, tools } = await open(t, EXAMPLE), ids = ["aaaa1111", "aaaa2222", "bbbb3333", "cccc4444"].map((id) => id.padEnd(40, "0")), time = new Date(2020, 2, 3, 14, 5).getTime(), asked = [];
  const all = [
    { id: ids[0], time, by: "back", title: "Took back: M1 is wider", words: ["inv: M1 W 2 → 1 µm"] },
    { id: ids[1], time, by: "agent", title: "M1 is wider", text: "It was\ntoo weak.", turn: "t1", asked: "Make it\nfaster", words: Array.from({ length: 9 }, (_, k) => `c${k}: M1 W 1 → 2 µm`) },
    { id: ids[2], time, by: "virtuoso", title: "New netlist from Virtuoso", name: "Tape-out" },
    { id: ids[3], time, by: "first", title: "First version here" }];
  assert.match(await say("history"), /^No version of this netlist is kept/);
  assert.match(await refuse("compare"), /circuit_history has them/);
  circuit.history = {
    list: async (most) => all.slice(0, most), ofElement: async (cell, element) => ({ found: cell === "ldo" && element === "R1" ? [{ version: all[0], row: { element: "R1", is: "renamed", was: "R9" } }, { version: all[1], row: { element: "R1", is: "new", about: "a b 1k" } }] : [], unknown: element === "CFF" ? 2 : 0 }),
    textsOf: async (was, id) => { asked.push([was, id]); return { [EXAMPLE]: { type: "update" }, [EXAMPLE.replace("ldo", "new")]: { type: "add", content: "* a\n* b" }, [EXAMPLE.replace("ldo", "old")]: { type: "delete" } }; },
    askSince: async (...question) => { asked.push(question); return { text: "the text is not there", isError: true }; },
  };
  assert.equal(await say("history"), `The versions of ldo.sp, the newest first, each with what it has changed in the circuit:
aaaa1111 3 Mar 2020 at 14:05, the person: Took back: M1 is wider\n  inv: M1 W 2 → 1 µm
aaaa2222 3 Mar 2020 at 14:05, the agent: M1 is wider\n  for “Make it faster”\n  It was too weak.\n  ${[0, 1, 2, 3, 4].map((k) => `c${k}: M1 W 1 → 2 µm`).join("\n  ")}\n  … and 4 more
bbbb3333 3 Mar 2020 at 14:05 “Tape-out”, New netlist from Virtuoso\n  (nobody has compared it with the one before)
cccc4444 3 Mar 2020 at 14:05, First version here`);
  assert.match(await refuse("history", { first: 9 }), /^There are only 4 versions/);
  const one = await say("history", { version: "AAAA2" });
  assert.ok(one.includes("c8: M1 W 1 → 2 µm") && one.endsWith("\nldo.sp is different in very many lines\n\nnew.sp is new in it, with 2 lines\n\nold.sp is gone"), one);
  assert.match(await say("history", { version: "“tape-out”" }), /^bbbb3333 /);
  assert.match(await say("history", { version: "cccc4444" }), /It is the first one/);
  assert.deepEqual(asked, [[ids[2], ids[1]], [ids[3], ids[2]]]); // (each from the one before)
  for (const version of ["aaaa", "a", "none"]) assert.match(await refuse("history", { version }), version === "aaaa" ? /^Several versions begin with aaaa/ : /^No version of this netlist begins with/);
  assert.equal(await say("history", { name: "XLDO.R1" }), "What has happened to R1 in the cell ldo, the newest first:\naaaa1111 3 Mar 2020 at 14:05, the person: Took back: M1 is wider: R9 is R1 now\naaaa2222 3 Mar 2020 at 14:05, the agent: M1 is wider: it is new, a b 1k");
  assert.match(await say("history", { name: "XLDO.R2" }), /^Nothing has happened to R2 in the cell ldo/);
  assert.match(await say("history", { name: "XLDO.CFF" }), /^Nothing is known to have happened to CFF in the cell ldo\. Not known for 2 versions: /);
  for (const [name, why] of [["XLDO.gate", /is a net: name a device/], ["error_amp", /is a cell or a level/], ["nix", /Nothing in the netlist/]]) assert.match(await refuse("history", { name }), why);
  asked.length = 0;
  assert.match(await refuse("compare", { version: "tape-out", cell: "ldo", first: 61 }), /^the text is not there/);
  assert.deepEqual(asked, [[ids[2], "told", "“Tape-out” (bbbb3333)", path.dirname(EXAMPLE), "ldo", 61]]);
  assert.match(await refuse("compare", { version: "tape-out", file: EXAMPLE }), /not both/);
  // with each message comes what others have changed since the agent has
  assert.match(await tools.context(), /\nChanged since the agent has changed it last:\n- aaaa1111 3 Mar 2020 at 14:05, the person: Took back: M1 is wider; inv: M1 W 2 → 1 µm$/);
  all.unshift(...Array.from({ length: 7 }, (_, k) => ({ ...all[0], id: `dddd${k}`, title: "Changed by hand", by: "hand", words: undefined })));
  const told = await tools.context();
  assert.ok(told.includes("\nChanged since the agent has changed it last (8 versions, circuit_history has them):\n- dddd0 ") && told.split("\n- ").length === 6, told);
  circuit.history.list = async () => { throw new Error("the disk is gone"); };
  assert.ok(!(await tools.context()).includes("Changed since"));
});

test("another version, and what a change does to the checks", { skip }, async (t) => {
  const deck = changed(t, EXAMPLE, ["MPD2 mirror pd_n", "MPD2 mirror pdb"], ["w=50u", "w=60u"]);
  const { say, refuse, circuit } = await open(t, deck);
  assert.match(await refuse("compare"), /Give the file/);
  const text = await say("compare", { file: EXAMPLE });
  const different = "Cell ldo (XLDO): 1 difference\n  changed MPASS (line 73): w 50u → 60u\nCell error_amp (XLDO.XAMP): 1 difference\n  changed MPD2 (line 67): g pd_n → pdb\nGone from the checks: 1\n- warning: The gate of MPD2 is open. ";
  assert.ok(text.startsWith(`new.sp, compared with the older ${EXAMPLE} (was → now):\n${different}`), text);
  assert.match(await refuse("compare", { file: "none.sp" }), /none\.sp/);
  // what the person has in front now: the file, which the agent has shown them
  assert.ok((await say("compare")).startsWith(`new.sp, compared with ldo.sp (was → now):\n${different}`));
  assert.match(await say("compare", { cell: "ldo" }), /^new\.sp, compared with ldo\.sp \(was → now\):\nCell ldo \(XLDO\): 1 difference\n {2}changed MPASS [^\n]*$/);
  assert.match(await say("overview"), /\nIt is compared with ldo\.sp \(circuit_compare\)$/);
  // what a change did to the checks (answers.js)
  const was = await open(t, EXAMPLE), news = async (before) => (await circuit.ask("news", "", JSON.stringify(before))).text;
  assert.match(await news(await was.circuit.ask("checks")), /^Gone from the checks: 1\n- warning: The gate of MPD2 is open/);
  assert.equal(await news(await circuit.ask("checks")), "The checks find nothing new.");
});

test("a file that only defines cells", { skip }, async (t) => {
  const { say, circuit } = await open(t, path.join(__dirname, "../../../../tests/decks/async_sync_dff.cdl"));
  assert.match(await say("overview"), /only defines cells/);
  const { level } = circuit.state();
  assert.match(await say("level", { path: level.elements[0].name }), /is the cell itself|is the cell/);
});

test("a cell for a testbench: the file, the line of its instance, and what its ports are on in the circuit", { skip }, async (t) => {
  const folder = path.dirname(written(t, { "notes.txt": "mine" })), at = (name) => path.join(folder, name), { say, refuse, circuit } = await open(t, EXAMPLE, EXAMPLE.replace(/sp$/, "lis"));
  const amp = await say("save_cell", { cells: ["XLDO.XAMP"], file: at("verify/error_amp/error_amp.sp") });
  assert.match(amp, /error_amp\.sp has the cell error_amp, 1 cell that it uses and what they need, in 21 lines\. [^\n]*\n\.include 'error_amp\.sp'\nxdut inp inn out vbn pd vdd vss error_amp\nIts ports, and what they are on in the circuit \(XLDO\.XAMP\): inp = XLDO\.vfb \(in, 406\.2m V\), [^\n]*vdd = vin \(supply, 1\.8 V\), vss = 0 \(supply, 0 V\)\nNot in it, [^\n]* its temperature \(25 °C\)/);
  assert.match(fs.readFileSync(at("verify/error_amp/error_amp.sp"), "utf8"), /^\* Written by netlist-db \([0-9a-f]{16}\): the cell error_amp of [^]*\n\.subckt inv [^]*\n\.subckt error_amp [^]*\n\.model pch /);
  assert.match(await say("save_cell", { cells: ["XOSC.XBUF"], file: at("inv.sp") }), /has the cell inv and what it needs, in [^\n]*\n[^\n]*\nxdut a y vdd vss inv wn=4u wp=8u\nIts ports, and [^\n]* \(XOSC\.XBUF\): a = XOSC\.s5 /);
  await circuit.show("XLDO.XAMP");
  // the level that is open; and it can be written again, but not over what somebody has put into it since
  assert.ok(!amp.includes("took the place"));
  assert.match(await say("save_cell", { file: at("verify/error_amp/error_amp.sp") }), /has the cell error_amp,[^\n]* in 21 lines\. It took the place of the one that this tool had written there\. A testbench/);
  fs.appendFileSync(at("verify/error_amp/error_amp.sp"), "vmine a 0 1\n");
  assert.match(await refuse("save_cell", { file: at("verify/error_amp/error_amp.sp") }), /error_amp\.sp is there already, and it is no file of this kind, or somebody has changed it: take another name/);
  assert.match(fs.readFileSync(at("verify/error_amp/error_amp.sp"), "utf8"), /\nvmine a 0 1\n$/);
  for (const [given, why] of [[{ cells: [""], file: at("top.sp") }, /^The top level is no cell/], [{ cells: ["inv", "nix"], file: at("nix.sp") }, /^Nothing in the netlist is called nix/], [{ cells: ["inv"], file: at("notes.txt") }, /notes\.txt/], [{ cells: ["inv"] }, /^file is missing/]]) assert.match(await refuse("save_cell", given), why);
  assert.deepEqual([fs.readFileSync(at("notes.txt"), "utf8"), fs.readdirSync(folder).sort()], ["mine", ["inv.sp", "notes.txt", "verify"]]);

  // values that a formula of the level above gives; supplies that are global; what is included; a line that gets long
  const pins = Array.from({ length: 40 }, (_, k) => `data${k}`).join(" ");
  const deck = written(t, { "top.sp": `* top\n.global vdd!\n.param wide=2\n.lib 'pdk.lib' tt\n.subckt drv a y ${pins} w1=1u\nmp y a vdd! vdd! pch w=w1 l=30n\nmx y b 0 0 lost\n.ends\nx1 in out ${pins} drv w1='wide*1.5u'\nv1 vdd! 0 0.9\n.tran 1n 1u\n.temp 85\n.end\n`, "pdk.lib": "* pdk\n.lib tt\n.model pch pmos level=1\n.endl tt\n" });
  const long = await (await open(t, deck)).say("save_cell", { cells: ["x1"], file: "drv.sp" }), [instance] = /^xdut [^]*?(?=\n[^+])/m.exec(long);
  assert.equal(instance.replace(/\n\+/g, ""), `xdut a y ${pins} drv w1=3u`);
  assert.ok(instance.split("\n").length > 2 && instance.split("\n").every((line) => line.length <= 101), instance);
  for (const part of ["\nNets of all levels, which need a source in the testbench if the cell uses them: vdd!\n", `\nIt includes: ${path.join(path.dirname(deck), "pdk.lib")} tt\n`, "\nIt uses what the netlist does not show here, so the simulator has to find it: lost\n", "its temperature (85 °C)"]) assert.ok(long.includes(part), part);
});

test("several cells for one testbench, with the values that each has in the circuit", { skip }, async (t) => {
  const deck = written(t, { "top.sp": `* top
.option parhier=local
.model nch nmos level=1
.subckt dac out vss code=0 r=1k trim=0 load=0
r1 out vss 'r*(1+code+trim+load)'
.ends
.param spread=agauss(0,5m,3)
.subckt buf a y vdd vss dvt=0
m1 y a vss vss nch w=wn l=1u delvto=dvt
.ends
.subckt chip a y vdd vss wn=2u
x1 a y vdd vss buf dvt='10m+spread'
x2 y vss dac code=1048575 r='temper*1.23456789' trim=1013 load=20000
.ends
xc in out vdd 0 chip wn=3u
v1 vdd 0 1
.mosra reltotaltime=1e8
.op
.end
` }), folder = path.dirname(deck), { say } = await open(t, deck), both = await say("save_cell", { cells: ["xc.x1", "xc.x2"], file: path.join(folder, "both.sp") });
  assert.equal(both.split("\n").slice(0, -1).join("\n"), `both.sp has the cells buf, dac and what they need, in 11 lines. A testbench in the same folder takes it so:
.include 'both.sp'
xdut1 a y vdd vss buf dvt=10m wn=3u
xdut2 out vss dac code=1048575 r=30.86419725 trim=1013 load=20k
With another temperature the netlist gives r another value than this one.
In a Monte Carlo analysis the netlist gives dvt a random value in each run. This one is the nominal value.
Commands of the netlist that are not in it: .mosra
The ports of xdut1, and what they are on in the circuit (xc.x1): a = in (in), y = out (inout), vdd = vdd, vss = 0 (supply)
The ports of xdut2, and what they are on in the circuit (xc.x2): out = out, vss = 0`);
});

test("a cell that is called as the top level, and an instance of a cell that is missing", { skip }, async (t) => {
  const { say, refuse } = await open(t, written(t, { "a.sp": "* a\n.subckt TOP a b\nr1 a b 1k\n.ends\nx1 1 0 TOP\nx2 1 0 gone w=1u\nv1 1 0 1\n.end\n" })), other = await open(t, written(t, { "b.sp": "* b\nr1 top 0 1k\nv1 top 0 1\n.end\n" }));
  assert.match(await say("level", { path: "top" }), /^x1 is an instance of the cell TOP /);
  assert.match(await say("level", { path: "the top level" }), /^The top level of /);
  assert.match(await other.say("level", { path: "Top" }), /^The top level of /); // (nothing else has this name, and a net is no level)
  assert.match(await refuse("level", { path: "x2" }), /^x2 is an instance of gone, and the netlist does not have this cell\./);
});

// (which ones they are: circuit/test/results.test.js)
test("the results of simulations that lie beside the netlist", { skip }, async (t) => {
  const runs = (name, n) => Object.fromEntries(Array.from({ length: n }, (_, k) => [`${name}${k}`, "x".repeat(1000 + k)])), others = Object.fromEntries(Array.from({ length: 25 }, (_, k) => [`tb${k}.raw`, "x"]));
  const deck = written(t, { "ldo.sp": "* ldo\nr1 a 0 1k\nv1 a 0 1\n.end\n", "LDO.mt0": "x", "ldo.sp.ac0": "x", "ota.tr0": "x", "ota.tr1": "x", ...runs("ldo.tr", 30), ...others });
  for (const [name, s] of [["ldo.sp", 100], ["LDO.mt0", 60], ["ldo.sp.ac0", 300]]) fs.utimesSync(path.join(path.dirname(deck), name), new Date(), new Date(Date.now() - s * 1000));
  assert.match(await (await open(t, deck)).say("overview"), /\nResults of a simulation, beside the netlist: ldo\.tr0 to ldo\.tr29 \(30 files, up to 1\.03 kB\), LDO\.mt0 \(1 B\)\nResults from before the last change of the netlist: ldo\.sp\.ac0 \(1 B\)\nResults of other files in this folder: ota\.tr0 to ota\.tr1 \(2 files\), tb0\.raw, tb1\.raw, tb10\.raw, .*, and 6 more\n/);
});
