// What the text of a netlist says at a line (../text.js): where a statement ends, and where nets are named in it
const test = require("node:test");
const assert = require("node:assert/strict");
const { cellAt, elementAt, rangeOf, netsAt, GOES_ON } = require("../text");

const TEXT = `* title
.subckt inv a y vdd
+ vss
MN y a vss vss nch w=1u l='a*2'
* a comment, y
+ m=2 y=3

MP y a vdd vdd pch
X1 a \\
 y gnd! inv y
R1 y Y 1k $ y here
.ends
V1 vdd 0 dc 'vdd' pulse(0 vdd 0 1n)`;
const document = (text) => { const lines = text.split("\n"); return { lineCount: lines.length, lineAt: (k) => ({ text: lines[k] }) }; }, own = document(TEXT);
const at = (start) => TEXT.split("\n").findIndex((line) => line.startsWith(start));

test("the lines of a statement", () => {
  const of = (start) => rangeOf(own, at(start));
  assert.deepEqual([of(".subckt"), of("MN"), of("MP"), of("X1"), of("V1")], [[1, 0, 2, 5], [3, 0, 5, 9], [7, 0, 7, 18], [8, 0, 9, 13], [12, 0, 12, 35]]); // (behind a comment it can go on)
  // the same rule in one expression, for a text that only the editor has: it can take a line too many, but never one too few
  const more = new RegExp(GOES_ON), lines = TEXT.split("\n");
  for (let k = 0; k < lines.length; k++) if (elementAt(own, k) || cellAt(own, k)) for (let n = k; n < rangeOf(own, k)[2]; n++) assert.ok(more.test(`${lines[n]}\n${lines[n + 1]}`), `line ${n + 1} of the text`);
  assert.deepEqual([["a", "R1 b"], ["a", "+ b"], ["a \\ ", "b"], ["a", "  * b"], ["a", ""]].map((two) => more.test(two.join("\n"))), [false, true, true, true, true]);
});

test("the names of nets in a statement", () => {
  const words = (start, ...nets) => netsAt(own, at(start), new Set(nets)).map(([line, from, to, end]) => { assert.equal(line, to); return [line - at(start), from, own.lineAt(line).text.slice(from, end)]; });
  assert.deepEqual([words("MN", "y"), words("MP", "y", "vdd"), words("R1", "y")], [[[0, 3, "y"]], [[0, 3, "y"], [0, 7, "vdd"], [0, 11, "vdd"]], [[0, 3, "y"], [0, 5, "Y"]]]); // (not in a comment, nor a parameter that is called the same)
  assert.deepEqual([words(".subckt", "vss", "inv"), words("MN", "mn", "nch")], [[[1, 2, "vss"]], [[0, 15, "nch"]]]); // (the first words are names of the cell and of the element)
  assert.deepEqual([words("X1", "0"), words("X1", "ground")], [[[1, 3, "gnd!"]], [[1, 3, "gnd!"]]]); // (one ground, whatever it is called)
  assert.deepEqual([netsAt(own, at("V1"), new Set(["vdd", "0"]), 2), netsAt(own, at("MN"), new Set(["nch"]), 4)], [[[12, 3, 12, 6], [12, 7, 12, 8]], []]); // (the values of a source, and a model)
});
