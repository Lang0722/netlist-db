const test = require("node:test");
const assert = require("node:assert/strict");
const Told = require("../media/told");

// A tree of blocks in short: `p(…)`, `list(…; …)`
const inline = (text) => Told.inlineOf(text).map((one) => (typeof one === "string" ? one : one.is === "code" ? `<${one.text}>` : `${one.is}(${one.inside.map((x) => (typeof x === "string" ? x : `${x.is}(${x.text || x.inside})`)).join("")}${one.is === "a" ? ` → ${one.url}` : ""})`)).join("");
const short = (text) => Told.blocksOf(text).map((one) => {
  if (one.is === "list") return `${one.isCounted ? `from ${one.from}` : "list"}(${one.items.map((item) => short(item.map(({ source }) => source).join("\n\n")).join("+")).join("; ")})`;
  if (one.is === "table") return `table(${[one.head, ...one.rows].map((row) => row.join("|")).join("; ")})`;
  return one.is === "quote" ? `quote(${short(one.blocks.map(({ source }) => source).join("\n\n")).join("+")})` : one.is === "hr" ? "hr" : `${one.is}${one.level || ""}(${one.text})`;
});

test("blocks of a text", () => {
  assert.deepEqual(short("# The amplifier\n\nIt has a pair\nand a mirror.\n\n---\n> a note\nthat goes on\n"), ["h1(The amplifier)", "p(It has a pair\nand a mirror.)", "hr", "quote(p(a note\nthat goes on))"]);
  assert.deepEqual(short("Two parts:\n- `MN1`, `MN2`\n- the mirror\n  - MP3\n  - MP4\n\n  and more of it\n- the tail\n\nAfter it"), ["p(Two parts:)", "list(p(`MN1`, `MN2`); p(the mirror)+list(p(MP3); p(MP4))+p(and more of it); p(the tail))", "p(After it)"]);
  assert.deepEqual(short("1. one\n2. two\n\n3. three\n- other"), ["from 1(p(one); p(two); p(three))", "list(p(other))"]);
  assert.deepEqual(short("```spice\nM1 a b c d nch\n+ w=1u\n```\nthen"), ["code(M1 a b c d nch\n+ w=1u)", "p(then)"]);
  assert.deepEqual(short("```\nit is not\nfinished"), ["code(it is not\nfinished)"]);
  assert.deepEqual(short("| device | w |\n|---|--:|\n| `a|b` | 2u |\n| M\\|2 | |\n\nend"), ["table(device|w; `a|b`|2u; M|2|)", "p(end)"]);
  assert.deepEqual(Told.blocksOf("|a|b|\n|:-:|--:|\n|1|2|")[0].sides, ["center", "right"]);
  assert.deepEqual(short("W/L = 2\n- is a line, and\n* another\n\n* * *"), ["p(W/L = 2)", "list(p(is a line, and); p(another))", "hr"]);
  assert.deepEqual(short(""), []);
  assert.equal(Told.blocksOf("a\n\n- b\n  c\n\nd").map(({ source }) => source).join("|"), "a|- b\n  c|d");
});

test("marks in a line", () => {
  assert.equal(inline("the **gate of `MPD2`** is *open*"), "the b(gate of code(MPD2)) is i(open)");
  assert.equal(inline("W*L*Cox and net_a_b, _net1 and _net2, 2 * 3 * 4"), "W*L*Cox and net_a_b, _net1 and _net2, 2 * 3 * 4");
  assert.equal(inline("`a*b*c` ``x`y`` __bold__ ~~old~~ \\*no\\*"), "<a*b*c> <x`y> b(bold) s(old) *no*");
  assert.equal(inline("see [the manual](https://a.b/c_d) or https://x.y/z_1."), "see a(the manual → https://a.b/c_d) or a(https://x.y/z_1 → https://x.y/z_1).");
  assert.equal(inline("data[3](x) a &lt; b<br>c"), "data[3](x) a < b\nc");
  assert.equal(inline("**a**b**c**"), "b(a)bb(c)");
  const long = "a_b ".repeat(20000), start = Date.now();
  assert.equal(inline(long), long);
  assert.ok(Date.now() - start < 500, "it is fast");
});

test("a text that is still being written", () => {
  const all = "The **error amp** has a `pair` of *n* devices";
  for (let k = 0; k <= all.length; k++) assert.doesNotMatch(inline(Told.closed(all.slice(0, k))), /[*`]/, all.slice(0, k));
  assert.equal(Told.closed("```\na * b"), "```\na * b");
  assert.equal(Told.closed("a `b` c"), "a `b` c");
});

test("what a message cites", () => {
  const kinds = (text) => Told.partsOf(text).map((one) => (typeof one === "string" ? one : [one.kind, one.name, one.full]));
  assert.deepEqual(kinds("What does XLDO.XAMP do with XLDO.XAMP.pd_n?\n\n(From the netlist ldo.sp: XLDO.XAMP is a block of the cell error_amp; XLDO.XAMP.pd_n is a net)"), ["What does ", ["block", "XAMP", "XLDO.XAMP"], " do with ", ["net", "pd_n", "XLDO.XAMP.pd_n"], "?"]);
  assert.deepEqual(kinds("Is XLDO.vfb right, and ldo.sp?\n\n(From the netlist ldo.sp: XLDO.vfb is a net (inp in XLDO.XAMP); ldo.sp is the whole netlist)\n\n(I have undone your change of ldo.sp.)"), ["Is ", ["net", "inp", "XLDO.vfb"], " right, and ", ["netlist", "ldo.sp", "ldo.sp"], "?"]);
  assert.deepEqual(kinds("/explain XLDO.MPASS\n\n(From the netlist ldo.sp: XLDO.MPASS is a PMOS transistor (pch))"), ["Explain ", ["device", "MPASS", "XLDO.MPASS"]]);
  assert.deepEqual(kinds("Look at a/ldo.sp:67 to 70\n\n(a/ldo.sp:67 to 70 is a place in the text)"), ["Look at ", ["text", "ldo.sp:67 to 70", "a/ldo.sp:67 to 70"]]);
  assert.deepEqual(kinds("Is this right? (I think so)\n\n(but this is a place for doubts)"), ["Is this right? (I think so)\n\n(but this is a place for doubts)"]);
  assert.deepEqual(["/checks", "/checks XLDO", "/testbench", "/testbench ldo", "/explain the whole netlist", "/tmp/a.sp is it"].map(Told.wordsOf), ["Go through the checks", "Go through the checks of XLDO", "Write a test bench", "Write a test bench for ldo", "Explain the whole netlist", "/tmp/a.sp is it"]);
});

test("the work of the agent in plain words", () => {
  const words = (m, isDone) => { const { now, done, what, rest } = Told.stepOf(m); return [isDone ? done : now, what, rest].filter(Boolean).join(" "); };
  const tool = (tool, given, server = "circuit") => ({ type: "tool_call_begin", server, tool, arguments: JSON.stringify(given) }), command = (command, ...parsed_cmd) => ({ type: "exec_command_begin", command, parsed_cmd });
  assert.equal(words(tool("circuit_level", { path: "XLDO.XAMP" })), "Looking at XLDO.XAMP");
  assert.equal(words(tool("level", { path: "" }), true), "Looked at the top level");
  assert.equal(words(tool("mcp__circuit__circuit_uses", { cell: "inv" }, "other")), "Looking where inv is used");
  assert.equal(words(tool("circuit_devices", { where: "nch l<40n" }), true), "Went through the devices of the whole netlist (nch l<40n)");
  assert.equal(words(tool("circuit_show", { name: "XLDO.MPASS" }), true), "Showed XLDO.MPASS in the drawing");
  assert.equal(words(tool("lookup", "no JSON", "lab"), true), "Used lookup of lab");
  assert.equal(words(command(["bash", "-lc", "hspice a.sp"])), "Running hspice a.sp");
  assert.equal(words(command([], { type: "read", cmd: "read a/ldo.sp", path: "/x/a/ldo.sp" }), true), "Read ldo.sp");
  assert.equal(words(command([], { type: "search", query: "vdd", path: "/x/ldo.sp" })), "Searching for vdd in ldo.sp");
  assert.equal(Told.stepOf({ type: "agent_message" }), undefined);
});

test("the lines of a change", () => {
  assert.deepEqual(Told.linesOf({ type: "update", unified_diff: "@@ -66,2 +66,3 @@\n MPD out\n-MPD2 a\n+MPD2 b\n+-x\n@@ -90 +91 @@\n-z\n\\ No newline at end of file\n+y\n" }), [[" ", "MPD out", 66], ["-", "MPD2 a", 67], ["+", "MPD2 b", 67], ["+", "-x", 68], ["…", "", 0], ["-", "z", 90], ["+", "y", 91]]);
  assert.deepEqual(Told.linesOf({ type: "add", content: "* a\n.end\n" }), [["+", "* a", 1], ["+", ".end", 2]]);
});

test("names in a line", () => {
  assert.deepEqual(Told.namesIn("The pair (XLDO.XAMP.MN1/MN2) at ldo.sp:67.").map(({ word, at }) => [word, at]).filter(([word]) => /\d|\./.test(word)), [["XLDO.XAMP.MN1/MN2", 10], ["XLDO.XAMP.MN1", 10], ["MN2", 24], ["ldo.sp:67", 32], ["ldo.sp", 32]]);
});
