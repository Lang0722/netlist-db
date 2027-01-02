const test = require("node:test");
const assert = require("node:assert/strict");
const path = require("path");
const { namesIn } = require("../media/names");
const { namesOf } = require("../names");
const { placesOf } = require("../places");
const { circuitOf, tool } = require("./circuit");

const skip = !tool && "CIRCUIT_ENGINE is not set";
async function open(t, deck) {
  const circuit = await circuitOf(path.join(__dirname, deck));
  t.after(() => circuit.dispose());
  const names = namesOf(circuit, placesOf(circuit));
  const calls = (tool, given) => {
    names.hear({
      type: "tool_call_begin",
      server: "circuit",
      tool,
      arguments: JSON.stringify(given),
    });
    names.hear({ type: "tool_call_end", result: "" });
  };
  const says = (message) => names.hear({ type: "agent_message", message });
  // The names in a line of the terminal: `mm1 → Show mm1 in …`
  const links = async (line) =>
    Object.entries(await names.known(line.match(/[\w.<>!]+/g), line)).map(
      ([word, one]) => `${word}: ${one.title}`,
    );
  return { circuit, names, calls, says, links };
}

test("a short name in an answer means the level that the answer is about", { skip }, async (t) => {
  const { circuit, names, calls, says, links } = await open(t, "virtuoso.sp");
  names.hear({ type: "task_started" });
  calls("level", { path: "xi0" });
  says(
    "`xi0.mm7` switches the tail with `clk`, the pair **`mm1`**/`mm0` compares.\n\n| device | w |\n|---|---|\n| mm3 | 2u |",
  );
  const comparator = [
    "mm1: Show mm1 in the schematic of xi0",
    "mm0: Show mm0 in the schematic of xi0",
  ];
  assert.deepEqual(await links("the pair mm1/mm0 compares."), comparator);
  // the person goes on: an inverter, with an mm1 and an mm0 of its own
  await circuit.show("xi1<0>");
  assert.deepEqual(await links("  the pair mm1/mm0"), comparator);
  assert.deepEqual(await links("│ mm3    │ 2u │"), ["mm3: Show mm3 in the schematic of xi0"]);
  // the next question, on that inverter; its answer is not there yet, and then it is
  names.hear({ type: "task_started" });
  const inverter = ["mm1: Show mm1 in the schematic of xi1<0>"];
  assert.deepEqual(await links("mm1 pulls up"), inverter);
  says("`mm1` pulls up.");
  await circuit.show("");
  assert.deepEqual(
    [await links("mm1 pulls up."), await links("the pair mm1/mm0 compares.")],
    [inverter, comparator],
  );
  // a question after it, without a look at the circuit: it is about the same
  names.hear({ type: "task_started" });
  says("And `mm0` pulls down.");
  assert.deepEqual(await links("And mm0 pulls down."), [
    "mm0: Show mm0 in the schematic of xi1<0>",
  ]);
});

test("helpers of the agent that look at levels of their own", { skip }, async (t) => {
  const { names, links } = await open(t, "virtuoso.sp");
  const looksAt = (path, helper) =>
    names.hear(
      {
        type: "tool_call_begin",
        server: "circuit",
        tool: "level",
        arguments: JSON.stringify({ path }),
      },
      helper,
    );
  const says = (message, helper) => names.hear({ type: "agent_message", message }, helper);
  names.hear({ type: "task_started" });
  looksAt("xi0");
  names.hear({ type: "task_started" }, "t1");
  looksAt("xi1<0>", "t1");
  says("The helper: `mm1` pulls up", "t1");
  says("The pair is `mm1`/`mm0`");
  assert.deepEqual(
    [await links("The helper: mm1 pulls up"), await links("The pair is mm1/mm0")],
    [
      ["mm1: Show mm1 in the schematic of xi1<0>"],
      ["mm1: Show mm1 in the schematic of xi0", "mm0: Show mm0 in the schematic of xi0"],
    ],
  );
});

test("a conversation that is opened again", { skip }, async (t) => {
  const { circuit, names, links } = await open(t, "virtuoso.sp");
  // nothing was said: the level that is open
  assert.deepEqual(await links("mm1 of xi0"), ["xi0: Show xi0 in the schematic of the top level"]);
  await circuit.show("xi1<0>");
  names.hear({
    type: "session_configured",
    initial_messages: [
      { type: "user_message", message: "/explain xi0" },
      { type: "tool_call_begin", server: "circuit", tool: "show", arguments: '{"name":"xi0.mm7"}' },
      { type: "agent_message", message: "The latch: `mm3`, and `mm1` below it" },
    ],
  });
  assert.deepEqual(await links("The latch: mm3, and mm1 below it"), [
    "mm3: Show mm3 in the schematic of xi0",
    "mm1: Show mm1 in the schematic of xi0",
  ]);
  names.hear({ type: "session_configured" }); // a new one
  assert.deepEqual(await links("mm3 mm1"), ["mm1: Show mm1 in the schematic of xi1<0>"]);
});

test("words that are names, and those that are not", { skip }, async (t) => {
  const { circuit, names, says, links } = await open(t, "../../circuit/example/ldo.sp");
  assert.deepEqual(
    await links("the latch of XLDO.gate and XLDO.XAMP.MN1 in out 1.8 4u 60e-9 inv M9 XLDO.M9"),
    [
      "latch: Show the schematic of XDIV.XM (cell latch)",
      "XLDO.gate: Show the net gate in the schematic of XLDO",
      "XLDO.XAMP.MN1: Show MN1 in the schematic of XLDO.XAMP",
      "inv: Show the schematic of XOSC.XI2 (cell inv)",
    ],
  );
  await circuit.show("XLDO");
  assert.deepEqual(await links("MPASS vin gate"), ["MPASS: Show MPASS in the schematic of XLDO"]);
  await circuit.show("");
  assert.deepEqual(
    [await links("vin"), await links("VREF"), await links("Vref")],
    [
      [],
      ["VREF: Show VREF in the schematic of the top level"],
      ["Vref: Show VREF in the schematic of the top level"],
    ],
  );
  // the name of a net can be any word: it counts where the agent has written it as a name
  names.hear({ type: "task_started" });
  says("The input `vin` and `nothing` else, not vcore");
  assert.deepEqual(await links("The input vin and nothing else, not vcore"), [
    "vin: Show the net vin in the schematic of the top level",
  ]);
});

test("what can be a name in a line", () => {
  assert.deepEqual(
    namesIn("The pair (XLDO.XAMP.MN1/MN2) at ldo.sp:67.")
      .map(({ word, at }) => [word, at])
      .filter(([word]) => /\d|\./.test(word)),
    [
      ["XLDO.XAMP.MN1/MN2", 10],
      ["XLDO.XAMP.MN1", 10],
      ["MN2", 24],
      ["ldo.sp:67", 32],
      ["ldo.sp", 32],
    ],
  );
  // a part knows what it is a part of, and a name can stand in any language
  assert.deepEqual(
    namesIn("nach Prüfung/tb.sp").map(({ word, whole }) => [word, whole]),
    [
      ["nach", undefined],
      ["Prüfung/tb.sp", undefined],
      ["Prüfung", 1],
      ["tb.sp", 1],
    ],
  );
  assert.deepEqual(
    namesIn("打开ldo.sp看看，网络vout。").map(({ word, at }) => [word, at]),
    [
      ["ldo.sp", 2],
      ["vout", 13],
    ],
  );
  // what grep has found, `file:line:text`: the place, and the first word of the text
  const partsOf = (text) =>
    namesIn(text).map(({ word, at, whole, isPlace }) =>
      [word, at, whole, isPlace].filter((one) => one !== undefined),
    );
  assert.deepEqual(partsOf("a/b.sp:67:R1/R2 vfb"), [
    ["a/b.sp:67:R1/R2", 0],
    ["a/b.sp:67", 0, 0, true],
    ["R1", 10, 0],
    ["R2", 13, 0],
    ["vfb", 16],
  ]);
  assert.deepEqual(partsOf("b.sp:.subckt"), [
    ["b.sp:.subckt", 0],
    ["b.sp", 0, 0, true],
    [".subckt", 5, 0],
  ]);
  assert.deepEqual(
    [partsOf("b.sp:67:3"), partsOf("b.sp:6-9")],
    [
      [
        ["b.sp:67:3", 0],
        ["b.sp", 0, 0],
      ],
      [
        ["b.sp:6-9", 0],
        ["b.sp", 0, 0],
      ],
    ],
  );
});
