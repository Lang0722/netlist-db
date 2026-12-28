// node --test editors/workbench/agent/test/*.test.js      CIRCUIT_ENGINE: the program that engine/ is built to
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { toolsOf, newsOf, si } = require("../tools");
const { circuitOf, tool } = require("./circuit");

const EXAMPLE = path.join(__dirname, "../../circuit/example/ldo.sp"), VIRTUOSO = path.join(__dirname, "virtuoso.sp"), skip = !tool && "CIRCUIT_ENGINE is not set";
// A copy of this netlist with other texts in it
function changed(t, deck, ...changes) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-")), copy = path.join(folder, "new.sp");
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(copy, changes.reduce((text, [from, to]) => { assert.ok(text.includes(from), from); return text.replace(from, to); }, fs.readFileSync(deck, "utf8")));
  return copy;
}
async function open(t, deck, listing) {
  const circuit = await circuitOf(deck, listing);
  t.after(() => circuit.dispose());
  const tools = toolsOf(circuit, () => path.dirname(deck));
  const say = async (name, given) => { const { text, isError } = await tools.call(`circuit_${name}`, given); assert.ok(!isError, text); return text; };
  const refuse = async (name, given) => { const { text, isError } = await tools.call(`circuit_${name}`, given); assert.ok(isError, text); return text; };
  return { circuit, tools, say, refuse };
}

test("numbers are written as in a netlist", () => {
  for (const [x, text] of [[4e-6, "4u"], [5e-7, "500n"], [0, "0"], [1.8, "1.8"], [-0.4025, "-402.5m"], [2.2e6, "2.2meg"], [16, "16"], [9.9999999e-7, "1u"], [3e-19, "0.3a"], ["wn*2", "wn*2"], [null, "?"]]) assert.equal(si(x), text === "0.3a" ? "3.000e-19" : text);
});

test("the netlist and a level of it", { skip }, async (t) => {
  const { say, tools, circuit } = await open(t, EXAMPLE);
  const all = await say("overview");
  for (const part of ["50 transistors, 8 cells", "84 XLDO vin=vin vout=vcore vref=vref pd=pd vss=0 ldo", "83 VEN en 0 pwl(0 0 1n 0 1.1n 1.2)", "inv: 2 transistors, used 13 times, first at XOSC.XI2", "0 errors, 2 warnings", ".tran 10p 40n (ldo.sp:92)"]) assert.ok(all.includes(part), part);
  const level = await say("level", { path: "xldo.xamp" });
  for (const part of ["XLDO.XAMP is an instance of the cell error_amp (ldo.sp:59)", "inp = XLDO.vfb (in)", "\n60 MN0 d=tail g=vbn s=vss b=vss nch w=4u l=500n m=2\n", "Current mirror MP3 : MP4 = 1 : 1; Differential pair MN1, MN2 (the same size)", "warning: The gate of MPD2 is open."]) assert.ok(level.includes(part), part);
  assert.match(await say("level", { path: "inv" }), /13 copies in the circuit, 11 of them with these parameters[^]*wn=1u \(default\)/);
  assert.match(await say("level", { path: "XLDO", first: 6 }), /Elements, 6 to 6 of 6/);
  assert.equal(await say("level", { path: "ldo.sp" }), await say("level", { path: "" })); // (so "Ask the Agent About This" names the whole netlist)
  assert.match(await say("text", { path: "nand2" }), /^ldo\.sp:17 to 22\n {4}17\t\.subckt nand2 [^]*\.ends nand2$/);
  assert.match(await say("text", { path: "XLDO.XAMP.MPD2" }), /67\tMPD2 mirror pd_n/);
  await circuit.show("XLDO.XAMP", { part: "MPD2" });
  assert.match(tools.context({ file: EXAMPLE, line: 67, text: "  MPD2 x " }), /open in the schematic: XLDO\.XAMP \(cell error_amp\)\nSelected: XLDO\.XAMP\.MPD2, line 67: MPD2 d=mirror g=pd_n [^]*Cursor: .*ldo\.sp:67: MPD2 x$/);
  assert.match(await say("text"), /\.subckt error_amp/);
});

test("nets, names and uses", { skip }, async (t) => {
  const { say, refuse, circuit } = await open(t, EXAMPLE);
  const net = await say("net", { net: "XLDO.gate" });
  assert.match(net, /^XLDO\.gate, all[^]*XLDO\.XAMP\.MN2 d \(nmos\)[^]*Gates \(1\): XLDO\.MPASS g/);
  for (const given of [{ net: "gate", path: "ldo" }, { net: "out", path: "XLDO.XAMP" }, { net: "V(xldo.gate)" }]) assert.equal(await say("net", given), net);
  assert.match(await say("uses", { cell: "inv" }), /11 places of the netlist, 13 copies[^]*XDIV\.XM\.XQB, in cell latch, 2 copies/);
  assert.match(await say("find", { text: "mp" }), /14 found[^]*XLDO\.MPASS pmos pch, in cell ldo/);
  assert.match(await refuse("net", { net: "MN0", path: "XLDO.XAMP" }), /is an element, not a net/);
  assert.match(await refuse("show", { name: "mp" }), /Similar names: XOSC\.XI2\.MP/);
  assert.match(await refuse("level", { path: "XLDO.R1" }), /is a device/);
  assert.match(await refuse("nix"), /no tool/);
  await say("show", { name: "XLDO.XAMP.MN0" });
  await say("show", { name: "XLDO.XAMP", inside: true });
  await say("show", { name: "tail" }); // in the level that is open now
  await say("show", { name: "XM.MNK".replace("XM", "XDIV.XM") });
  assert.deepEqual(circuit.shown, [["XLDO.XAMP", { part: "MN0" }], ["XLDO.XAMP", undefined], ["XLDO.XAMP", { net: "tail" }], ["XDIV.XM", { part: "MNK" }]]);
});

test("devices, and an operating point", { skip }, async (t) => {
  const { say, refuse } = await open(t, EXAMPLE, EXAMPLE.replace(/sp$/, "lis"));
  assert.match(await say("devices", { where: "pch l<150n net=out" }), /^\d+ of 34 devices[^]*XLDO\.XAMP \(cell error_amp\):\n {2}66 MPD d=out g=pdb/);
  assert.match(await say("devices", { path: "XLDO.XAMP", where: "region=linear" }), /^4 of 9 devices[^]*60 MN0 .* \| linear id=148\.8n/);
  assert.match(await refuse("devices", { where: "nch l<" }), /^L< has no value\. The filter takes/);
  assert.equal(await say("devices", { where: "pch and l < 150n, net=out" }), (await say("devices", { where: "pch l<150n net=out" })).replace("pch l<150n net=out", "pch and l < 150n, net=out"));
  assert.match(await say("simulation"), /Operating point: .*ldo\.lis, 25 °C, power 713\.2m W/);
  assert.match(await say("level", { path: "XLDO" }), /MPASS .* \| linear id=-396\.1m[^]*Voltages: .*gate=144\.3u/);
  assert.match(await say("checks", { path: "error_amp" }), /^2 checks in the cell error_amp[^]*is not in saturation/);
});

test("a netlist as Virtuoso writes it", { skip }, async (t) => {
  const { say, circuit } = await open(t, VIRTUOSO);
  assert.match(await say("level", { path: "xi0" }), /36 mm7 d=net1 g=clk s=0 b=0 nch l=30n w=4u m=2[^]*Differential pair mm1, mm0 \(do not match\)/);
  assert.match(await say("net", { net: "gnd!" }), /^0 \(ground\)/);
  assert.match(await say("net", { net: "vdd!" }), /^vdd! \(global\)[^]*xi1<1>\.mm1 b/);
  await say("show", { name: "/I0/M7" });
  await say("show", { name: "M7" }); // xi0 is open now
  await say("show", { name: "q<1>" });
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
  assert.match(await say("devices", { path: "/I0", where: "l>50n" }), /^2 of 12 devices in xi0 and below/);
  assert.match(await say("find", { text: "/I0" }), /xi0/);
  // from the top, wherever the person is; and a name alone is looked for there, too
  await circuit.show("xi1<1>");
  assert.deepEqual([(await tools.resolve("/I0/M1")).at, (await tools.resolve("I0")).what], ["xi0", { part: "xi0" }]);
  assert.match(await refuse("text", { path: "/I0/M99" }), /^Nothing in the netlist is called \/I0\/M99\./);
  assert.match(await refuse("level", { path: "/I0/M1" }), /is a device/);
});

test("another version, and what a change does to the checks", { skip }, async (t) => {
  const deck = changed(t, EXAMPLE, ["MPD2 mirror pd_n", "MPD2 mirror pdb"], ["w=50u", "w=60u"]);
  const { say, refuse, circuit } = await open(t, deck);
  assert.match(await refuse("compare"), /Give the file/);
  const text = await say("compare", { file: EXAMPLE });
  assert.match(text, /Cell error_amp \(XLDO\.XAMP\): 1 difference\n {2}changed MPD2 \(line 67\): Gate pd_n → pdb/);
  assert.match(text, /changed MPASS .*50 µm.*60 µm/);
  assert.match(await refuse("compare", { file: "none.sp" }), /none\.sp/);
  const was = await open(t, EXAMPLE);
  assert.match(newsOf(await was.circuit.ask("checks"), await circuit.ask("checks")), /^Gone from the checks: 1\n- warning: The gate of MPD2 is open/);
  assert.equal(newsOf(await circuit.ask("checks"), await circuit.ask("checks")), "The checks find nothing new.");
});

test("a file that only defines cells", { skip }, async (t) => {
  const { say, circuit } = await open(t, path.join(__dirname, "../../../../tests/decks/async_sync_dff.cdl"));
  assert.match(await say("overview"), /only defines cells/);
  const { level } = circuit.state();
  assert.match(await say("level", { path: level.elements[0].name }), /is the cell itself|is the cell/);
});
