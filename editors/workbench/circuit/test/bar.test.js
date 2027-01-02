// The names of the buttons above the drawing (../media/bar.js, ../media/page.js): which of them
// stay when the window gets narrow. That needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { load } = require("../picture");
const { it } = require("./asker");
const { pageOf } = require("./page");

const Bar = load("bar.js", "Bar");
const LDO = fs.readFileSync(path.join(__dirname, "../example/ldo.sp"), "utf8");

test("the widest way that fits is taken, and the last one if none does", () => {
  const taken = (room) => {
    const tried = [];
    const way = Bar.fit(
      (one) => tried.push(one),
      () => 100 - 10 * tried.length > room,
    );
    return [Bar.WAYS.indexOf(way), tried.length, tried.at(-1) === way];
  };
  assert.deepEqual(
    [taken(200), taken(90), taken(75), taken(51)],
    [
      [0, 1, true],
      [0, 1, true],
      [2, 3, true],
      [4, 5, true],
    ],
  );
  assert.deepEqual(taken(0), [4, 5, true]);
});

test("the button whose picture does not say what it shows loses its name last", () => {
  const { WAYS, NAMED, KNOWN } = Bar;
  assert.ok(NAMED.includes("checks"));
  assert.deepEqual(
    WAYS.map(({ names }) => [NAMED, KNOWN].map((all) => all.every((one) => names.includes(one)))),
    [
      [true, true],
      [true, false],
      [true, false],
      [false, false],
      [false, false],
    ],
  );
});

// How wide the bar is, about
function widthOf(bar) {
  const isTight = bar.classList.contains("tight");
  const isShort = bar.classList.contains("short");
  let width = 20;
  for (const one of bar.children) {
    const word = one.querySelector(".word");
    const is = (name) => one.classList.contains(name);
    if (one.id === "crumbs") width += isShort ? 60 : 8 * one.textContent.length;
    else if (is("field")) width += isTight ? 118 : 226;
    else if (is("tool") && !one.hidden) {
      width += (isTight ? 30 : 34) + (word && !word.hidden ? 7 * word.textContent.length : 0);
    }
  }
  return width;
}
async function barOf(t, width) {
  const page = await pageOf(t, LDO, { width });
  const bar = page.$("bar");
  page.inside.bar = (node) => [Math.max(widthOf(node), node.clientWidth), 40];
  await page.rest();
  page.resize(width + 1);
  page.resize(width);
  return {
    page,
    bar,
    named: () =>
      bar
        .querySelectorAll(".tool")
        .filter((one) => one.querySelector(".word") && !one.querySelector(".word").hidden)
        .map((one) => one.id.slice(3)),
    isFull: () => widthOf(bar) > page.width,
  };
}

it("in a narrow window the names go first, then the path", async (t) => {
  const { page, bar, named, isFull } = await barOf(t, 1400);
  const { NAMED, KNOWN } = Bar;
  const has = (names) =>
    assert.deepEqual(named().sort(), [...names].sort(), `${page.width}: ${bar.className}`);
  // (the button is there only if another plugin has an agent)
  page.send({ type: "offers", offers: [["Ask", undefined, true]] });
  has([...NAMED, ...KNOWN]);
  const ways = new Set();
  for (let width = 1400; width >= 420; width -= 20) {
    page.resize(width);
    assert.ok(!isFull(), `${width}`);
    ways.add(`${bar.className} ${named().length}`);
  }
  assert.deepEqual([...ways].slice(0, 4), [" 3", " 1", "tight 1", "tight 0"]);
  // and back again
  page.resize(1400);
  has([...NAMED, ...KNOWN]);
  page.resize(300);
  has([]);
});

it("the agent has a button only if there is one, and a netlist beside the drawing another only while it is open", async (t) => {
  const { page } = await barOf(t, 1400);
  const isThere = (id) => !page.$(id).hidden;
  assert.deepEqual([isThere("do-ask"), isThere("do-beside")], [false, false]);
  page.send({
    type: "offers",
    offers: [
      ["Explain", "Ctrl+F9"],
      ["Ask", undefined, true],
    ],
  });
  page.sent = [];
  page.$("do-ask").click();
  assert.deepEqual(
    page.sent.find(({ type }) => type === "offer"),
    { type: "offer", number: 1 },
  );
  assert.deepEqual(page.see("offered().map(([title]) => title)"), ["Explain"]);
  page.$("do-text").click();
  assert.ok(isThere("do-beside"));
  page.sent = [];
  page.$("do-beside").click();
  assert.deepEqual(
    [
      page.see("look.isBeside"),
      page.sent.find(({ type }) => type === "look").look.isBeside,
      page.sent.find(({ type }) => type === "text").isTurned,
    ],
    [true, true, true],
  );
});

it("a netlist with edits that are not saved has a mark at its button", async (t) => {
  const { page } = await barOf(t, 1400);
  const is = () => [
    page.$("do-text").classList.contains("is-unsaved"),
    /Not saved yet: ldo\.sp/.test(page.$("do-text").title),
  ];
  page.send({ type: "unsaved", names: ["ldo.sp"] });
  assert.deepEqual(is(), [true, true]);
  page.send({ type: "unsaved", names: [] });
  assert.deepEqual(is(), [false, false]);
});

it("the button of the agent has a mark while that waits for an answer", async (t) => {
  const { page } = await barOf(t, 1400);
  const is = () => [
    page.$("do-ask").classList.contains("is-waiting"),
    /waits for your answer/.test(page.$("do-ask").title),
  ];
  page.send({ type: "offers", offers: [["Ask", undefined, true]] });
  page.send({ type: "waiting", count: 1 });
  assert.deepEqual(is(), [true, true]);
  page.send({ type: "waiting", count: 0 });
  assert.deepEqual(is(), [false, false]);
});

it("while the panel is closed, one line says what is selected", async (t) => {
  const { page } = await barOf(t, 1400);
  const brief = () => !page.$("brief").hidden && page.$("brief").textContent;
  assert.equal(brief(), false);
  const { name } = page.see("at.level.elements.find((e) => Schematic.kindOf(e) !== 'block')");
  page.see(`pick({ part: "${name}" })`);
  assert.ok(brief().startsWith(name) && brief().endsWith("All properties"), brief());
  page.$("brief").querySelector("button").click();
  assert.deepEqual([brief(), page.see("isShown('properties')")], [false, true]);
  page.see("COMMANDS.properties()");
  assert.ok(brief());
  page.see("COMMANDS.clear()");
  assert.equal(brief(), false);
});

it("it fits from the first moment that a netlist is open", async (t) => {
  const { page, isFull } = await barOf(t, 1900);
  const { body } = page.document;
  const { bar: wide } = page.inside;
  // (without a netlist there is no bar)
  page.inside.bar = (node) => (body.classList.contains("is-empty") ? [0, 0] : wide(node));
  body.classList.add("is-empty");
  page.resize(560);
  page.see("showBar()");
  // (their number is the first thing after that which makes the bar another one)
  page.isHeld = ([what]) => what === "checks";
  page.show(await page.ask("children", "xldo"), { version: 2 });
  await page.rest(() => page.document.body.dataset.drawn === "XLDO");
  assert.equal(isFull(), false);
});

it("each button says in its tip what it is, whether its name is there or not", async (t) => {
  const { bar, page } = await barOf(t, 300);
  const tools = [bar, page.$("views")].flatMap((one) => one.querySelectorAll(".tool"));
  const { NAMED, KNOWN } = Bar;
  for (const name of [...NAMED, ...KNOWN]) {
    const one = tools.find(({ id }) => id === `do-${name}`);
    const word = one && one.querySelector(".word");
    assert.ok(word && word.hidden, name);
    assert.equal(one.title.split("\n")[0], word.textContent, name);
    assert.ok(one.title.split("\n")[1].startsWith(one.getAttribute("aria-label")), name);
  }
  for (const one of tools) assert.ok(one.title, one.id);
});

it("the bar is fitted again only when its width or what stands in it is another one", async (t) => {
  const { page } = await barOf(t, 1100);
  page.see(
    "(() => { const { fit } = Bar; Bar.fits = 0; Bar.fit = (...all) => { Bar.fits++; return fit(...all); }; })()",
  );
  const fits = () => {
    const n = page.see("Bar.fits");
    page.see("Bar.fits = 0");
    return n;
  };
  for (const act of [
    "showBar()",
    "pick({ part: 'm0' })",
    "COMMANDS.properties()",
    "COMMANDS.properties()",
    "COMMANDS.devices()",
  ]) {
    page.see(act);
    await page.rest();
  }
  assert.equal(fits(), 0);
  page.resize(1100, 500); // (only lower)
  assert.equal(fits(), 0);
  page.resize(1090);
  assert.equal(fits(), 1);
  // (the number of the checks is in the button)
  page.see("(at.checks = { ...at.checks, errors: 1234, warnings: 0 }, showBar())");
  assert.equal(fits(), 1);
  page.send({ type: "light", light: { is: "on", where: "7777" } });
  await page.rest();
  assert.equal(fits(), 1);
});
