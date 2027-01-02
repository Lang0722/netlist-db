// The names of the buttons above the drawing (../media/bar.js, ../media/page.js): which of them stay when the window gets narrow. That needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { load } = require("../picture");
const { it } = require("./asker");
const { pageOf } = require("./page");

const Bar = load("bar.js", "Bar"), LDO = fs.readFileSync(path.join(__dirname, "../example/ldo.sp"), "utf8");

test("the widest way that fits is taken, and the last one if none does", () => {
  const taken = (room) => { const tried = [], way = Bar.fit((one) => tried.push(one), () => 100 - 10 * tried.length > room); return [Bar.WAYS.indexOf(way), tried.length, tried.at(-1) === way]; };
  assert.deepEqual([taken(200), taken(90), taken(75), taken(41)], [[0, 1, true], [0, 1, true], [2, 3, true], [5, 6, true]]);
  assert.deepEqual(taken(0), [5, 6, true]);
});

test("the buttons whose picture does not say what they show lose their names last", () => {
  const { WAYS, NAMED, KNOWN } = Bar;
  for (const name of ["checks", "devices", "point", "history"]) assert.ok(NAMED.includes(name), name);
  for (const { names } of WAYS.slice(0, -1)) assert.deepEqual(NAMED.filter((one) => !names.includes(one)), []);
  assert.deepEqual(WAYS.map(({ names }) => KNOWN.filter((one) => names.includes(one)).length), [KNOWN.length, 0, 0, 0, 0, 0]);
  assert.deepEqual(WAYS.at(-1).names, []);
});

// How wide the bar is, about: a name makes a button wider when it is beside the picture, and hardly when it is below it
function widthOf(bar) {
  const isLow = bar.classList.contains("low"), isTight = bar.classList.contains("tight"), rows = [0];
  for (const one of bar.children) {
    const word = one.querySelector(".word"), name = word && !word.hidden ? word.textContent.length : 0, is = (...names) => names.some((name) => one.classList.contains(name));
    if (is("fold") && bar.classList.contains("folded")) rows.push(0);
    else if (is("field")) rows[rows.length - 1] += isTight ? 130 : 220;
    else if (is("gap")) rows[rows.length - 1] += isTight ? 0 : 13;
    else if (is("tool")) rows[rows.length - 1] += (isTight ? 28 : 32) + (isLow ? Math.max(0, 6 * name - 18) : 7 * name);
  }
  return Math.max(...rows);
}
async function barOf(t, width) {
  const page = await pageOf(t, LDO, { width }), bar = page.$("bar");
  page.inside.bar = (node) => [Math.max(widthOf(node), node.clientWidth), 40];
  await page.rest();
  page.resize(width + 1);
  page.resize(width);
  return { page, bar, named: () => bar.querySelectorAll(".tool").filter((one) => one.querySelector(".word") && !one.querySelector(".word").hidden).map((one) => one.id.slice(3)), isFull: () => widthOf(bar) > page.width };
}

it("who has the window at half of the screen can still read what the buttons are", async (t) => {
  const { page, bar, named, isFull } = await barOf(t, 1900), { NAMED, KNOWN } = Bar, has = (names) => assert.deepEqual(named().sort(), [...names].sort(), `${page.width}: ${bar.className}`);
  has([...NAMED, ...KNOWN]);
  assert.equal(bar.className, "");
  const ways = new Set();
  for (let width = 1900; width >= 560; width -= 20) {
    page.resize(width);
    if (width < 1900 && bar.className) has(NAMED);
    assert.ok(!isFull(), `${width}`);
    ways.add(bar.className);
  }
  assert.deepEqual([...ways], ["", "low", "low tight", "low tight folded"]);
  // and back again
  page.resize(1900);
  has([...NAMED, ...KNOWN]);
  // in a very narrow window there is no place for names
  page.resize(300);
  has([]);
  assert.ok(!bar.querySelectorAll(".tool").some((one) => one.classList.contains("is-named")));
});

it("it fits from the first moment that a netlist is open", async (t) => {
  const { page, bar, isFull } = await barOf(t, 1900), { body } = page.document, { bar: wide } = page.inside;
  page.inside.bar = (node) => (body.classList.contains("is-empty") ? [0, 0] : wide(node)); // (without a netlist there is no bar)
  body.classList.add("is-empty");
  page.resize(1000);
  page.see("showBar()");
  page.isHeld = ([what]) => what === "checks"; // (their number is the first thing after that which makes the bar another one)
  page.show(await page.ask("children", "xldo"), { version: 2 });
  await page.rest(() => page.document.body.dataset.drawn === "XLDO");
  assert.deepEqual([bar.classList.contains("low"), isFull()], [true, false]);
});

it("each button says in its tip what it is, whether its name is there or not", async (t) => {
  const { bar } = await barOf(t, 300), tools = bar.querySelectorAll(".tool"), { NAMED, KNOWN } = Bar;
  for (const name of [...NAMED, ...KNOWN]) {
    const one = tools.find(({ id }) => id === `do-${name}`), word = one && one.querySelector(".word");
    assert.ok(word && word.hidden, name);
    assert.equal(one.title.split("\n")[0], word.textContent, name);
    assert.ok(one.title.split("\n")[1].startsWith(one.getAttribute("aria-label")), name);
  }
  for (const one of tools) assert.ok(one.title, one.id);
});

it("the bar is fitted again only when its width or what stands in it is another one", async (t) => {
  const { page, bar } = await barOf(t, 1100);
  page.see("(() => { const { fit } = Bar; Bar.fits = 0; Bar.fit = (...all) => { Bar.fits++; return fit(...all); }; })()");
  const fits = () => { const n = page.see("Bar.fits"); page.see("Bar.fits = 0"); return n; };
  for (const act of ["showBar()", "pick({ part: 'm0' })", "COMMANDS.properties()", "COMMANDS.properties()", "COMMANDS.devices()"]) { page.see(act); await page.rest(); }
  assert.equal(fits(), 0);
  page.resize(1100, 500); // (only lower)
  assert.equal(fits(), 0);
  page.resize(1090);
  assert.equal(fits(), 1);
  page.see("(at.checks = { ...at.checks, errors: 1234, warnings: 0 }, showBar())"); // (the number of the checks is in the button)
  assert.equal(fits(), 1);
  page.send({ type: "light", light: { is: "on", where: "7777" } });
  await page.rest();
  assert.equal(fits(), 1);
  // the height of the bar is given only while it is fitted, so that the drawing does not get another size each time
  assert.equal(bar.style.height, "");
});
