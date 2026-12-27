// What the chat and the drawing say of an element that a change brings or takes away: as a designer reads it, not as the netlist
// writes it
const test = require("node:test"), assert = require("node:assert");
const Words = require("../../circuit/media/words.js");

test("an element that is new, in one line", () => {
  const lines = {
    "resistor r=2k": "2 kΩ", "capacitor c=5p m=2": "5 pF × 2", "resistor rpoly w=1u l=10u": "rpoly 1 µm / 10 µm",
    "nmos nch w=10u l=0.2u m=2": "nch 10 µm / 200 nm × 2", "pmos pch w=wn*2 + 1u l=0.2u nf=4": "pch wn*2 + 1u / 200 nm, fingers 4",
    "vsource dc=0.9 ac=1": "900 mV, AC 1 V", "vsource waveform=pulse 0 1.8 0 10p 10p 1n 2n": "pulse 0 1.8 0 10p 10p 1n 2n",
    "f gain=2 controls=V1": "current gain 2, controlled by V1", "k inductors=L1 L2 coupling=0.9": "L1 L2, coupling 0.9",
    "block inv wn=4u wp=8u": "inv wn=4u wp=8u", "block inv": "inv", "resistor r=a==b ? 1 : 2": "a==b ? 1 : 2",
  };
  for (const [one, words] of Object.entries(lines)) {
    const [kind, ...about] = one.split(" ");
    assert.equal(Words.about({ kind, about: about.join(" ") }), words);
  }
});

test("a value whose meaning nobody knows keeps its name", () => {
  assert.equal(Words.brief("block", { given: { wn: "4u", wp: "8u" } }), "wn=4u wp=8u");
  assert.equal(Words.brief("nmos", { params: { w: 1e-5, l: 2e-7, m: 2, nf: 4 } }), "10 µm / 200 nm × 2"); // (a list has no room for the rest)
});
