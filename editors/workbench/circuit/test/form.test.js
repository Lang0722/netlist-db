const test = require("node:test");
const assert = require("node:assert/strict");
const { Form, inForm, isSame, waveOf, written } = require("../form");

test("a value in a form, where M is a million, and one of a netlist, where m is a thousandth", () => {
  assert.deepEqual(["4u", "30n", "1K Ohms", "1M", "10m", "1e-06", 0.5, "wn*2", ""].map(inForm), [
    4e-6,
    3e-8,
    1000,
    1e6,
    0.01,
    1e-6,
    0.5,
    undefined,
    undefined,
  ]);
  for (const [held, value] of [
    ["4u", "4e-06"],
    ["1M", "1x"],
    ["1M", "1meg"],
    ["10m", "10m"],
    ["0.03u", "30n"],
    ['pPar("wn")*2', "'wn*2'"],
    ['iPar("w")/2', "w/2"],
  ]) {
    assert.ok(isSame(held, value), `${held} is ${value}`);
  }
  for (const [held, value] of [
    ["1M", "1m"],
    ["4u", "4.1u"],
    ["wn", "4u"],
    ["", "0"],
  ]) {
    assert.ok(!isSame(held, value), `${held} is not ${value}`);
  }
});

test("a new value is written as the old one was", () => {
  const all = [
    ["8e-6", "4u", "8u"],
    ["30e-9", "1u", "30n"],
    ["2k", "1K Ohms", "2K Ohms"],
    ["1meg", "10K", "1M"],
    ["0.45", "0.9", "0.45"],
    ["450m", "900m", "450m"],
    ["3e-6", "4e-06", "0.000003"],
    ["0", "1n", "0"],
    ["1e-3", "", "1m"],
    ["1.23456789u", "1u", "1.23457u"],
    ["'2*wn'", "1u", '2*pPar("wn")'],
    ["'2*vdd'", "1", "2*vdd"],
    ["'max(wn,1u)'", "1u", 'max(pPar("wn"),1u)'],
  ];
  for (const [value, old, to] of all) {
    assert.equal(written(value, old, ["wn"]), to);
    assert.ok(isSame(to, value.startsWith("1.2345") ? "1.23457u" : value), `${to} is ${value}`);
  }
});

const field = (name, value, type = "string", isLocked = false) => [
  name,
  value,
  { word: type },
  isLocked,
];
test("the field for a value of the netlist", () => {
  const form = new Form([
    [
      field("Wfg", "1u"),
      field("w", "4u"),
      field("l", "30n"),
      field("fingers", "4"),
      field("simM", 2, "int"),
      field("model", "nch", "string", true),
    ],
    [[[{ word: "m" }, { word: "simM" }]], null],
  ]);
  const change = (name, was, now, more) => {
    const { state, place, to, why, here } = form.change(name, was, now, more);
    return [state, place ? place.name : why || here, to].filter((one) => one !== undefined);
  };
  assert.deepEqual(change("w", "4e-6", "8e-6"), ["do", "w", "8u"]);
  assert.deepEqual(change("w", "3e-6", "4e-6"), ["is"]);
  assert.deepEqual(form.change("w", "3e-6", "8e-6"), {
    state: "other",
    here: "4u",
    place: form.places("w")[0],
    to: "8u",
  }); // (it says how it would go in all the same)
  assert.deepEqual(form.change("w", "3e-6", "8e-6", { fingers: [4, 4] }), {
    state: "other",
    here: "4u",
  }); // (but not when it can be the width of one finger)
  assert.deepEqual(change("m", "2", "3"), ["do", "simM", 3]);
  assert.deepEqual(change("m", "2", "2.5"), ["hand", "its form does not take this value"]);
  assert.deepEqual(change("nf", "4", "6"), ["do", "fingers", "6"]);
  assert.deepEqual(change("nrd", "1", "2"), ["hand", "its form has no field for nrd"]);
  assert.deepEqual(change("model", "nch", "pch"), [
    "hand",
    "its form does not let this be changed",
  ]);
});

test("a form that has the width of one finger", () => {
  const form = new Form([[field("w", "1u"), field("fingers", "4")]]);
  const { state, to } = form.change("w", "4e-6", "8e-6", { fingers: [4, 4] });
  assert.deepEqual([state, to], ["do", "2u"]);
  // (is it the new width of all, or the old one of one finger?)
  assert.equal(form.change("w", "4e-6", "1e-6", { fingers: [4, 4] }).state, "hand");
  // (the same for each finger: the old one, or the new one?)
  assert.equal(form.change("w", "4e-6", "8e-6", { fingers: [4, 8] }).state, "hand");
});

test("a value of a new device goes into the field that a device like it uses", () => {
  const form = new Form([
    [
      field("wtot", 8e-6, "float"),
      field("fw", "4u"),
      field("nf", 1, "int"),
      field("ad", "1p", "string", true),
    ],
  ]);
  const put = (...of) => {
    const { place, to, why } = form.put(...of);
    return why || [place.name, to];
  };
  assert.deepEqual(
    [put("w", "wn*2", { old: "4e-6" }), put("w", "wn*2"), put("w", "2e-6")],
    [["fw", "wn*2"], "its form does not take this value", ["wtot", { float: 2e-6 }]],
  );
  assert.deepEqual(
    [put("nf", "2"), put("nf", "nfn"), put("ad", "2p"), put("tc1", "1e-3")],
    [
      ["nf", 2],
      "its form does not take this value",
      "its form does not let this be changed",
      "its form has no field for tc1",
    ],
  );
});

test("a waveform by its arguments", () => {
  assert.deepEqual(
    waveOf("PULSE 0 0.9 1n 20p").values.map(([name, , value]) => `${name}=${value}`),
    ["v1=0", "v2=0.9", "td=1n", "tr=20p", "tf=", "pw=", "per="],
  );
  assert.deepEqual(
    waveOf("PWL 0 0 1n 0.9").values.map(([name, , value]) => `${name}=${value}`),
    ["points=2", "time 1=0", "value 1=0", "time 2=1n", "value 2=0.9"],
  );
  assert.equal(waveOf("PL 0 0 0.9 1n").values, undefined); // (the value comes first there)
  assert.equal(waveOf("SFFM 0 1 1k").values, undefined);
});
