// The table of the devices (../media/table.js) in the whole page: what it shows of a level that has
// only blocks, and of very many devices. That needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const { toolsOf } = require("../picture");
const { it } = require("./asker");
const { pageOf } = require("./page");

const { Devices } = toolsOf();

// A chip of blocks: some have devices, some only blocks again, and some have nothing that the
// netlist knows of
const CHIP = `* a chip
.subckt inv in out vdd vss
mp out in vdd vdd pch w=2u l=30n
mn out in vss vss nch w=1u l=30n
.ends
.subckt core in out vdd vss
xb1 in a vdd vss inv
xb2 a out vdd vss inv
r1 out 0 5k
.ends
.subckt empty a b
.ends
.subckt shell a b
xe1 a b empty
.ends
.subckt strange a b
xq a b nowhere
.ends
.subckt chip in out vdd vss
xcore in out vdd vss core
xshell in out shell
xlost in out strange
.ends
xchip in out vdd 0 chip
.end
`;

test("without a row the table says why, and what one can do", () => {
  const level = (elements, more = {}) => ({
    path: "x1",
    elements,
    count: elements.length,
    blocks: elements.filter(({ kind }) => kind === "instance").length,
    mosfets: 0,
    ...more,
  });
  const block = { name: "x1", kind: "instance", cell: "inv" };
  const lost = { name: "x2", kind: "instance" };
  const device = { name: "r1", kind: "resistor" };
  const said = (...all) => {
    const { words, act } = Devices.noneOf(...all);
    return act ? [words, act] : [words];
  };
  assert.deepEqual(
    [[block], [block, device], [], [lost]].map((all) => Devices.isOnlyBlocks(level(all))),
    [true, false, false, true],
  );
  assert.deepEqual(said(level([block, block], { mosfets: 1541376 }), false, 0), [
    "This level has only blocks: 2, with 1,541,376 transistors inside.",
    "below",
  ]);
  assert.deepEqual(said(level([block]), true, 0), [
    "There is no device on this level or below it.",
  ]);
  assert.deepEqual(
    [said(level([lost]), false, 0), said(level([lost, block]), true, 0)],
    [
      [
        "There is no device on this level. The netlist does not have the cell of one of its blocks.",
      ],
      [
        "There is no device on this level or below it. The netlist does not have the cell of one of its blocks.",
      ],
    ],
  );
  assert.deepEqual(said(level([]), false, 0), ["There is nothing on this level."]);
  assert.deepEqual(
    [said(level([device]), false, 1), said(level([device, device]), true, 2)],
    [
      ["The filter does not fit the only device here.", "clear"],
      ["The filter fits none of the 2 devices here.", "clear"],
    ],
  );
  // the page has no elements of a very large level, but it knows how many of them are blocks
  assert.ok(
    Devices.isOnlyBlocks({ count: 20000, blocks: 20000, elements: [] }) &&
      !Devices.isOnlyBlocks({ count: 20000, blocks: 19999, elements: [] }),
  );
});

// What the table shows now: `[of which levels, how many it says, the names of its rows, what stands
// in place of them]`
function tableOf(page) {
  const table = page.$("table");
  const all = (selector) => table.querySelectorAll(selector);
  const none = all(".table-none")[0];
  return [
    all(".choice").find((one) => one.getAttribute("aria-pressed") === "true").textContent,
    all(".hint")[0].textContent,
    all(".table-row")
      .map((row) => row.children[0].textContent)
      .join(" "),
    none.hidden ? "" : none.children.map((one) => one.textContent).join(" | "),
  ];
}
async function press(page, words) {
  page
    .$("table")
    .querySelectorAll("button")
    .find((one) => one.textContent === words)
    .click();
  await page.rest();
}
const OWN = "This level";
const DEEP = "All levels below too";
const ONLY = ", each cell once. This level itself has only blocks";

it("of a level that has only blocks the table shows the devices of all levels below at once", async (t) => {
  const page = await pageOf(t, CHIP);
  page.see("COMMANDS.devices()");
  await page.rest();
  assert.deepEqual(tableOf(page), [DEEP, `3 devices${ONLY}`, "r1 mp mn", ""]);
  // whoever wants only this level hears why there is nothing, and comes back with one click
  await press(page, OWN);
  assert.deepEqual(tableOf(page), [
    OWN,
    "0 devices",
    "",
    "This level has only blocks: 1, with 4 transistors inside. | Show the devices of all levels below",
  ]);
  await press(page, "Show the devices of all levels below");
  assert.deepEqual(tableOf(page), [DEEP, `3 devices${ONLY}`, "r1 mp mn", ""]);
  assert.equal(page.document.activeElement, page.$("table-filter"));
  // the same where it is opened from the panel
  page.see("COMMANDS.devices()");
  page.see('openTable({ isDeep: undefined, filter: "" })');
  await page.rest();
  assert.equal(tableOf(page)[0], DEEP);
});

it("as long as nobody has chosen, the table goes along from level to level, and it is never empty without a reason", async (t) => {
  const page = await pageOf(t, CHIP);
  const at = async (path) => {
    await page.go(path);
    await page.rest();
    return tableOf(page);
  };
  page.see("COMMANDS.devices()");
  await page.rest();
  assert.deepEqual(await at("xchip.xcore"), [OWN, "1 device", "r1", ""]);
  assert.deepEqual(await at("xchip.xcore.xb1"), [OWN, "2 devices", "mp mn", ""]);
  assert.deepEqual(await at("xchip"), [DEEP, `3 devices${ONLY}`, "r1 mp mn", ""]);
  assert.deepEqual(await at("xchip.xshell"), [
    DEEP,
    "0 devices",
    "",
    "There is no device on this level or below it.",
  ]);
  assert.deepEqual(await at("xchip.xshell.xe1"), [
    OWN,
    "0 devices",
    "",
    "There is nothing on this level.",
  ]);
  assert.deepEqual((await at("xchip.xlost")).slice(1), [
    "0 devices",
    "",
    "There is no device on this level or below it. The netlist does not have the cell of one of its blocks.",
  ]);
  // a row leads into a block: then the list stays, and says of which level it is
  await at("");
  page.$("table").querySelectorAll(".table-row")[1].click();
  await page.rest(() => page.document.body.dataset.drawn !== "top");
  assert.deepEqual(
    [page.see("at.level.path"), page.selection],
    ["xchip.xcore.xb1", { part: "mp" }],
  );
  assert.deepEqual(tableOf(page), [
    DEEP,
    "3 devices in the top level and below, each cell once",
    "r1 mp mn",
    "",
  ]);
  // what somebody has chosen stays so everywhere
  await press(page, OWN);
  assert.deepEqual(await at("xchip"), [
    OWN,
    "0 devices",
    "",
    "This level has only blocks: 3, with 4 transistors inside. | Show the devices of all levels below",
  ]);
});

it("a filter that fits nothing is told as well", async (t) => {
  const page = await pageOf(t, CHIP);
  const field = () => page.$("table-filter");
  const write = (text) => {
    field().value = text;
    field().fire("input");
  };
  page.see("COMMANDS.devices()");
  await page.rest();
  write("w>1.5u");
  assert.deepEqual(tableOf(page).slice(1), [`1 of 3 devices${ONLY}`, "mp", ""]);
  write("w>9u");
  assert.deepEqual(tableOf(page).slice(1), [
    `0 of 3 devices${ONLY}`,
    "",
    "The filter fits none of the 3 devices here. | Clear the filter",
  ]);
  await press(page, "Clear the filter");
  assert.deepEqual([field().value, ...tableOf(page).slice(2)], ["", "r1 mp mn", ""]);
  write("w>wide"); // (what is no condition is told in the line above, as before)
  assert.deepEqual(
    [tableOf(page)[3], page.$("table").querySelector(".hint").classList.contains("is-fault")],
    ["", true],
  );
});

it("of very many devices the first ones are there at once, and the rest comes meanwhile", async (t) => {
  const many = Array.from({ length: 12000 }, (_, k) => `r${k} a b ${k + 1}`).join("\n");
  const page = await pageOf(
    t,
    `* many\n.subckt big a b\n${many}\n.ends\nx1 a b big\nx2 a b big\n.end\n`,
  );
  const asked = () =>
    page.sent
      .filter(({ type, question }) => type === "ask" && question[0] === "devices")
      .map(({ question }) => question.slice(1));
  page.isHeld = ([what, , , after]) => what === "devices" && after > 0;
  page.see("COMMANDS.devices()");
  await page.rest();
  assert.equal(tableOf(page)[1], `5,000 devices${ONLY}. Reading more of 12,000 …`);
  // it is used already, and that stays when the rest is there
  const field = page.$("table-filter");
  field.value = "r>11998";
  field.fire("input");
  assert.equal(
    tableOf(page)[3],
    "The filter fits none of the 5,000 devices here. | Clear the filter",
  );
  page.free();
  await page.rest();
  assert.deepEqual(tableOf(page).slice(1), [`2 of 12,000 devices${ONLY}`, "r11998 r11999", ""]);
  assert.deepEqual(asked(), [
    ["", 5000, 0],
    ["", 5000, 5000],
    ["", 5000, 10000],
  ]);
  // only the rows in the window are in the page
  field.value = "";
  field.fire("input");
  assert.ok(page.$("table").querySelectorAll(".table-row").length < 40);
});

it("what comes too late for a level that is left is not shown", async (t) => {
  const many = Array.from({ length: 6000 }, (_, k) => `r${k} a b ${k + 1}`).join("\n");
  const page = await pageOf(
    t,
    `* many\n.subckt big a b\n${many}\n.ends\n.subckt small a b\nc1 a b 1p\n.ends\n.subckt both a b\nx1 a b big\n.ends\nx1 a b both\nx2 a b small\n.end\n`,
  );
  page.isHeld = ([what, , , after]) => what === "devices" && after > 0;
  page.see("COMMANDS.devices()");
  await page.rest();
  assert.match(tableOf(page)[1], /Reading more of 6,001 …$/);
  await page.go("x2");
  assert.deepEqual(tableOf(page), [OWN, "1 device", "c1", ""]);
  page.free();
  await page.rest();
  assert.deepEqual(tableOf(page), [OWN, "1 device", "c1", ""]);
});

const MANY = `* many\n.subckt big a b\n${Array.from({ length: 12000 }, (_, k) => `r${k} a b ${k + 1}`).join("\n")}\n.ends\nx1 a b big\n.end\n`;

it("the table is copied, saved and selected only when all of it is there", async (t) => {
  const page = await pageOf(t, MANY);
  const buttons = () =>
    page
      .$("table")
      .querySelectorAll("button")
      .filter((one) => /^(Select all|Copy the|Save the)/.test(one.title));
  const off = () => buttons().filter((one) => one.hasAttribute("disabled")).length;
  page.isHeld = ([what, , , after]) => what === "devices" && after > 0;
  page.see("COMMANDS.devices()");
  await page.rest();
  assert.deepEqual([buttons().length, off()], [3, 3]);
  page.free();
  await page.rest();
  assert.equal(off(), 0);
  buttons()
    .find((one) => one.title.startsWith("Save"))
    .click();
  assert.equal(page.sent.findLast(({ type }) => type === "save").text.split("\n").length, 12001);
});

it("when the engine does not give all devices, the table says so", async (t) => {
  const page = await pageOf(t, MANY);
  const ask = page.ask;
  let from = 5000;
  page.ask = (...question) =>
    question[0] === "devices" && question[3] >= from
      ? Promise.resolve({ error: "the engine is gone" })
      : ask(...question);
  page.see("COMMANDS.devices()");
  await page.rest();
  assert.equal(
    tableOf(page)[1],
    `5,000 devices${ONLY}. Only the first 5,000 of 12,000 could be read: the engine is gone`,
  );
  from = 0;
  page.see("COMMANDS.devices()");
  await page.rest();
  page.see("COMMANDS.devices()");
  await page.rest();
  assert.equal(
    tableOf(page)[3],
    "The devices could not be read: the engine is gone | Read them again",
  );
  from = Infinity;
  await press(page, "Read them again");
  assert.deepEqual([tableOf(page)[1], tableOf(page)[3]], [`12,000 devices${ONLY}`, ""]);
});
