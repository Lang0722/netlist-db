const test = require("node:test");
const assert = require("node:assert/strict");
const {
  plain,
  loose,
  spread,
  bare,
  nameFor,
  namesIn,
  chainsOf,
  howFar,
  netsOf,
} = require("../names");

test("names of devices and nets", () => {
  assert.deepEqual([plain("I1<0>"), loose("net$1"), loose("a_b")], ["i1_0", "net_1", "a_b"]);
  for (const [text, all] of [
    ["I1<1:0>", "I1<1> I1<0>"],
    ["a,b<0:1>", "a b<0> b<1>"],
    ["<*2>a", "a a"],
    ["<*2>(a,b)", "a b a b"],
    ["d<0:6:2>", "d<0> d<2> d<4> d<6>"],
    ["d<0:1*2>", "d<0> d<0> d<1> d<1>"],
    ["d<(0:1)*2>", "d<0> d<1> d<0> d<1>"],
    ["vdd!", "vdd!"],
  ]) {
    assert.equal(spread(text).join(" "), all);
  }
  assert.deepEqual([bare("<*4>vss"), bare("a,b"), bare(null)], ["vss", "a,b", null]);
  // a new device is called like the others: MM7 in the netlist is M7, C0 is C0
  assert.deepEqual(
    [
      nameFor("mm20", [["mm7", "M7"]]),
      nameFor("m20", [["m7", "M7"]]),
      nameFor("c5", [
        ["mm7", "M7"],
        ["c0", "C0"],
      ]),
      nameFor("mtail", [["mm1", "mm1"]]),
    ],
    ["M20", "M20", "C5", "mtail"],
  );
});

test("the element of the netlist that an instance became", () => {
  const of = (name, ...names) =>
    (namesIn({ elements: names.map((one) => ({ name: one })) }).elementOf(name) || {}).name;
  assert.deepEqual(
    [
      of("m9", "mm8", "mm9"),
      of("m9", "mm9", "M9"),
      of("m9", "xm9"),
      of("i1_0", "XI1_0"),
      of("m9", "m90"),
    ],
    ["mm9", "M9", "xm9", "XI1_0", undefined],
  );
  assert.deepEqual(
    [of("i1_1", "xi1<0>", "xi1<1>"), of("i1_1", "xi1<1>", "xi1_1"), of("m1_2", "XM1[2]")],
    ["xi1<1>", "xi1_1", "XM1[2]"],
  ); // (the CDL export writes I1<1> as it is)
});

test("the net of the netlist that a net became", () => {
  const level = {
    ports: [
      ["A", "a"],
      ["VDD", "vdd!"],
    ],
    elements: [
      {
        name: "mm0",
        pins: [
          ["d", "out<3>"],
          ["g", "a"],
          ["s", "0"],
          ["b", "VBN"],
        ],
      },
      { name: "r1" },
    ],
  };
  const { netOf: of } = namesIn(level);
  assert.deepEqual(
    [
      of("a"),
      of("vbn"),
      of("out_3"),
      of("vdd!"),
      of("gnd!"),
      of("b"),
      namesIn({ elements: [] }).netOf("a"),
    ],
    ["a", "VBN", "out<3>", "vdd!", "0", undefined, undefined],
  );
});

// Rows of the engine, in short: +m1 is new, -m1 is gone, m1>m2 is m2 now, and m1 has another change
const rowsOf = (text) =>
  text.split(" ").map((one) => {
    const [, sign, was, element = was] = /^([+-]?)(\w+)(?:>(\w+))?$/.exec(one);
    return {
      is: { "+": "new", "-": "gone", "": "changed" }[sign],
      element,
      ...(element !== was && { was }),
    };
  });
const inShort = ({ is, element, was }) =>
  `${is === "new" ? "+" : is === "gone" ? "-" : was ? `${was}>` : ""}${element}`;

test("names that go from one device to the next", () => {
  const all = (text) =>
    chainsOf(rowsOf(text)).map(
      ({ rows, isRing }) => `${rows.map(inShort).join(" ")}${isRing ? " …" : ""}`,
    );
  for (const [text, chains] of [
    ["m9>m10 m3 m8>m9 +m20 -m21 m4>m5 m7>m8", ["m7>m8 m8>m9 m9>m10"]],
    ["-m9 m8>m9", ["m8>m9 -m9"]],
    ["m0>m50 +m0", ["+m0 m0>m50"]],
    ["-m9 m8>m9 +M8", ["+M8 m8>m9 -m9"]], // (a name can come back in capitals)
    ["m9>m10 m8>m9 m10>m8", ["m9>m10 m10>m8 m8>m9 …"]],
    ["m1>m2 m2>m1 m5>m6 m6>m7", ["m5>m6 m6>m7", "m1>m2 m2>m1 …"]],
    ["m1 m2>M2", []],
  ]) {
    assert.deepEqual(all(text), chains, text);
  }
});

test("how far a schematic is with these, by the names that it has", () => {
  const far = (text, names) =>
    [...howFar(chainsOf(rowsOf(text)), (name) => names.split(" ").includes(name)).values()]
      .map((is) => (is === null ? "?" : is ? "is" : "do"))
      .join(" ");
  for (const [text, names, is] of [
    ["m7>m8 m8>m9 m9>m10", "m7 m8 m9", "do do do"],
    ["m7>m8 m8>m9 m9>m10", "m7 m8 m10", "do do is"],
    ["m7>m8 m8>m9 m9>m10", "m7 m9 m10", "do is is"],
    ["m7>m8 m8>m9 m9>m10", "m8 m9 m10", "is is is"],
    ["m8>m9 -m9", "m8 m9", "do do"],
    ["m8>m9 -m9", "m8", "do is"],
    ["m8>m9 -m9", "m9", "is is"], // (m8 with the old m9, m8 alone, and m9 that was m8)
    ["+m0 m0>m50", "m0", "do do"],
    ["+m0 m0>m50", "m50", "do is"],
    ["+m0 m0>m50", "m0 m50", "is is"],
    ["m1>m2 m2>m1", "m1 m2", "? ?"],
    ["+m8 m8>m9 -m9", "m8 m9", "? ? ?"],
    ["m7>m8 m8>m9", "m9", "? ?"], // (both could be; and one of them is not there)
  ]) {
    assert.equal(far(text, names), is, `${text}: ${names}`);
  }
});

test("nets that have another name than in the schematic", () => {
  const of = (nets, pins = [], renamed) => {
    const { before, after, fresh } = netsOf(
      { nets, ports: renamed && { renamed } },
      { elements: [{ pins }] },
    );
    return [Object.fromEntries(before), Object.fromEntries(after), [...fresh]];
  };
  assert.deepEqual(
    of(
      [
        ["", "net1", "Tail"],
        ["", "net5", ""],
        ["", "", "net9"],
      ],
      [],
      [["", "INP", "vip"]],
    ),
    [{ tail: "net1", vip: "INP" }, { net1: "Tail", net5: "", inp: "vip" }, ["net9"]],
  );
  // a new net has the name that another one had: the schematic has that still, so this one gets a
  // free one there
  assert.deepEqual(
    of(
      [
        ["", "net1", "tail"],
        ["", "", "net1"],
        ["", "q<0>", "r<0>"],
        ["", "", "q<0>"],
      ],
      [["d", "net1_2"]],
    )[0],
    { tail: "net1", net1: "net1_3", "r<0>": "q<0>", "q<0>": "q_2<0>" },
  );
  assert.deepEqual(netsOf({}, { elements: [] }), {
    before: new Map(),
    after: new Map(),
    fresh: new Set(),
  });
});
