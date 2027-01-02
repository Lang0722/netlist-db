// How the wheel and the keys move the drawing: the numbers (../media/moves.js), and what the keys
// do in the whole page (../media/page.js, ../media/canvas.js). That needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { load } = require("../picture");
const { it } = require("./asker");
const { pageOf } = require("./page");

const Moves = load("moves.js", "Moves");
const LDO = fs.readFileSync(path.join(__dirname, "../example/ldo.sp"), "utf8");
const isNear = (a, b, by = 1e-6) => assert.ok(Math.abs(a - b) <= by, `${a} is not ${b}`);

// ----------------------------------------------------------------- the wheel

const turn = (more, ...rest) =>
  Moves.turn({ deltaX: 0, deltaY: 0, ctrlKey: false, shiftKey: false, ...more }, ...rest);
const NOTCH = 120;

test("a notch of the wheel zooms as much with Ctrl as without it, and two fingers as they always did", () => {
  const { by } = turn({ deltaY: -NOTCH });
  isNear(by, 1.197, 0.001);
  isNear(turn({ deltaY: NOTCH }).by, 1 / by);
  for (const deltaY of [-NOTCH, NOTCH, 3 * NOTCH]) {
    assert.deepEqual(turn({ deltaY, ctrlKey: true }, true), turn({ deltaY }));
  }
  // the browser tells fingers that go apart as a wheel with Ctrl, a few px at a time, and nobody
  // holds the key
  const fingers = (deltaY) => turn({ deltaY, ctrlKey: true }, false).by;
  isNear(fingers(-3) ** 20, Math.exp(0.6));
  isNear(fingers(3) ** 20, Math.exp(-0.6));
  // where the keyboard is elsewhere, nobody knows of the key: the size of a notch tells it, and
  // nothing turns back when it gets larger
  isNear(fingers(-NOTCH), by);
  const all = Array.from({ length: 400 }, (_, k) => fingers(-k));
  assert.ok(
    all.every(
      (one, k) => !k || (one >= all[k - 1] && one <= Math.max(by, turn({ deltaY: -k }).by) + 1e-9),
    ),
  );
});

test("to the side the wheel moves the drawing, and with Shift each wheel does", () => {
  assert.deepEqual(
    [
      turn({ deltaX: 40 }),
      turn({ deltaX: -NOTCH }),
      turn({ deltaY: NOTCH, shiftKey: true }),
      turn({ deltaY: -NOTCH, shiftKey: true }),
    ],
    [{ x: 40 }, { x: -NOTCH }, { x: NOTCH }, { x: -NOTCH }],
  );
  // (macOS has turned it already)
  assert.deepEqual(turn({ deltaX: NOTCH, shiftKey: true }), { x: NOTCH });
  // two fingers never go straight: what they have begun with goes on
  const slanted = { deltaX: 5, deltaY: 7 };
  const flat = { deltaX: 7, deltaY: 5 };
  const ways = (one) =>
    [undefined, true, false].map((isAside) =>
      "x" in turn(one, false, isAside) ? "aside" : "zoom",
    );
  assert.deepEqual(
    [ways(slanted), ways(flat)],
    [
      ["zoom", "aside", "zoom"],
      ["aside", "aside", "zoom"],
    ],
  );
  assert.deepEqual(
    [ways({ deltaX: 1, deltaY: 9 }), ways({ deltaX: 9, deltaY: 1 })],
    [
      ["zoom", "zoom", "zoom"],
      ["aside", "aside", "aside"],
    ],
  ); // (until they really turn)
});

// ------------------------------------------------------------ the arrow keys

// Where the window goes: `time` ms in pictures of `ms` each, as a list of steps
const goes = (push, time, ms) => Array.from({ length: Math.round(time / ms) }, () => push.next(ms));
const sum = (all) => all.reduce((a, b) => a + b, 0);
const STEP = 0.2;

test("a press of an arrow key goes one step, however fast the pictures come", () => {
  for (const isSoft of [true, false]) {
    for (const ms of [4, 1000 / 60, 50]) {
      for (const way of [1, -1]) {
        const push = new Moves.Push(isSoft);
        push.press(way);
        const first = goes(push, 50, ms);
        push.release(0);
        isNear(sum([...first, ...goes(push, 1500, ms)]), way * STEP, 0.001);
        assert.ok(push.isOver);
      }
    }
  }
});

test("who holds the key goes on evenly, without a halt after the first step", () => {
  const push = new Moves.Push(true);
  const ms = 1000 / 60;
  push.press(1);
  const all = goes(push, 1000, ms);
  for (const one of all) isNear(one, all[0]);
  // (the whole window in less than a second)
  assert.ok(sum(all) > 1 && sum(all) < 1.5, `${sum(all)}`);
  // and it stops softly: each step is shorter than the one before, until the rest is less than a px
  push.release(0);
  const last = goes(push, 1000, ms).filter(Boolean);
  assert.ok(
    last.every((one, k) => one > 0 && (one < (k ? last[k - 1] : all[0]) || one < 0.001)) &&
      sum(last) < 0.03,
    `${last}`,
  );
  // without motion it waits after the step, as the keyboard does before it repeats a key
  const still = new Moves.Push(false);
  still.press(1);
  const jumps = goes(still, 1000, ms);
  const from = jumps.findIndex((one, k) => k && one);
  assert.deepEqual([jumps[0], jumps.slice(1, 10).every((one) => one === 0)], [STEP, true]);
  assert.ok(
    from * ms > 240 && from * ms < 300 && jumps.slice(from).every((one) => one === jumps[from]),
    `${from}`,
  );
});

test("quick presses add up, the other key turns at once, and a remote screen that lets a held key go and presses it again does not halt it", () => {
  const ms = 10;
  const push = new Moves.Push(true);
  const press = (way, time) => {
    push.press(way);
    const one = sum(goes(push, 40, ms));
    push.release(0);
    return one + sum(goes(push, time, ms));
  };
  isNear(press(1, 60) + press(1, 60) + press(1, 1500), 3 * STEP, 0.002);
  const back = new Moves.Push(true);
  back.press(1);
  goes(back, 40, ms);
  back.release(0);
  goes(back, 40, ms);
  back.press(-1);
  assert.ok(goes(back, 300, ms).every((one) => one < 0));
  const remote = new Moves.Push(true);
  const all = [];
  for (let k = 0; k < 20; k++) {
    remote.press(1);
    all.push(...goes(remote, 30, ms));
    remote.release(0);
    all.push(...goes(remote, 10, ms));
  }
  assert.ok(sum(all) < 1.2, `${sum(all)}`); // (20 steps would be 4 windows)
});

test("nothing goes beyond its limit, and what is beyond it can come back", () => {
  const { within } = Moves;
  assert.deepEqual([within(5, 3, 0, 10), within(9, 3, 0, 10), within(1, -3, 0, 10)], [8, 10, 0]);
  assert.deepEqual(
    [within(14, 3, 0, 10), within(14, -3, 0, 10), within(-7, -2, 0, 10), within(-7, 2, 0, 10)],
    [14, 11, -7, -5],
  );
});

// --------------------------------------------------------------- in the page

// `[x, y, zoom]` of what an act has changed of the view: px, px and a factor
async function movedBy(page, act) {
  const was = page.view;
  await act();
  page.picture(120);
  const { x, y, k } = page.view;
  return [x - was.x, y - was.y, k / was.k].map((v) => Math.round(v * 1000) / 1000 || 0);
}
const WIDE = 900;
const HIGH = 720; // px of the sheet, in this page

it("the arrow keys move the window over the drawing", async (t) => {
  const page = await pageOf(t, LDO, { isStill: false });
  await page.go("xldo.xamp");
  const press = (key, more) => movedBy(page, () => assert.ok(page.key(key, more).isPrevented));
  for (const [key, by] of [
    ["ArrowRight", [-STEP * WIDE, 0, 1]],
    ["ArrowLeft", [STEP * WIDE, 0, 1]],
    ["ArrowDown", [0, -STEP * HIGH, 1]],
    ["ArrowUp", [0, STEP * HIGH, 1]],
  ]) {
    assert.deepEqual(await press(key), by, key);
  }
  // the keyboard repeats a key that is held. That moves nothing: the page goes on by itself
  const was = page.view;
  const at = [];
  page.down("ArrowLeft");
  for (let k = 0; k < 20; k++) {
    for (let n = 0; n < 2; n++) page.down("ArrowLeft", { repeat: true });
    page.picture();
    at.push(page.view.x);
  }
  page.down("ArrowUp"); // (and now both)
  page.picture(20);
  page.up("ArrowLeft");
  page.up("ArrowUp");
  page.picture(60);
  const steps = at.map((x, k) => x - (k ? at[k - 1] : was.x));
  for (const one of steps.slice(1)) isNear(one, steps[1], 0.01);
  assert.ok(page.view.y > was.y + 100 && page.view.k === was.k);
  // nobody loses the drawing: something of it stays in the middle of the window
  page.see("canvas.fit()");
  for (const [key, axis, from, size, long] of [
    ["ArrowRight", "x", "x", "width", WIDE],
    ["ArrowLeft", "x", "x", "width", WIDE],
    ["ArrowDown", "y", "y", "height", HIGH],
    ["ArrowUp", "y", "y", "height", HIGH],
  ]) {
    const box = page.see("Symbols.boxOf(at.drawing, Schematic.style.measure)");
    page.down(key);
    page.picture(600);
    const { [axis]: v, k } = page.view;
    const [a, b] = [v + box[from] * k, v + (box[from] + box[size]) * k];
    assert.ok(b >= long / 4 - 1 && a <= 0.75 * long + 1, `${key}: ${a} … ${b}`);
    page.picture(5);
    assert.equal(page.view[axis], v);
    page.up(key);
  }
  // another window takes the keyboard while a key is down
  page.see("canvas.fit()");
  page.down("ArrowRight");
  page.picture(3);
  page.window.fire("blur");
  page.picture(80);
  const end = page.view.x;
  page.picture(80);
  assert.equal(page.view.x, end);
});

it("the brackets zoom, and Z zooms into a box that is drawn with the left button, or has a click on two of its corners", async (t) => {
  const page = await pageOf(t, LDO);
  const middle = [WIDE / 2, HIGH / 2];
  await page.go("xldo.xamp");
  const place = () => {
    const { x, y, k } = page.view;
    return middle.map((v, n) => (v - [x, y][n]) / k);
  };
  const was = place(); // (what is in the middle)
  for (const [key, more, by] of [
    ["]", {}, 2],
    ["[", {}, 0.5],
    ["[", { altKey: true }, 0.5],
    ["]", { ctrlKey: true, altKey: true }, 2],
    ["Z", { shiftKey: true }, 0.5],
    ["]", {}, 2],
  ]) {
    const [, , zoom] = await movedBy(page, () => assert.ok(page.key(key, more).isPrevented));
    assert.equal(zoom, by, key);
    place().forEach((v, n) => isNear(v, was[n]));
  }
  // the corners of the box are in the window afterwards, and it fills that in one way
  const from = [200, 150];
  const to = [500, 330];
  const inDrawing = ([x, y]) => {
    const { view } = page;
    return [(x - view.x) / view.k, (y - view.y) / view.k];
  };
  const isAiming = () => page.$("sheet").classList.contains("is-aiming");
  for (const draw of [
    () => page.drag([from, [300, 200], to]),
    () => {
      page.click(from);
      page.mouse("mousemove", [400, 300]);
      assert.ok(!page.$("box").hidden);
      page.click(to);
    },
    () => page.drag([to, from]),
  ]) {
    page.see("canvas.fit()");
    page.picture(5);
    const corners = [from, to].map(inDrawing);
    assert.ok(page.key("z").isPrevented && isAiming());
    assert.match(page.$("note").textContent, /^Zoom into a box: .* Esc: give up$/);
    draw();
    assert.deepEqual([isAiming(), page.$("box").hidden, page.selection], [false, true, null]);
    const [[x0, y0], [x1, y1]] = corners.map(page.spot, page);
    isNear(x0, 0, 0.01);
    isNear(x1, WIDE, 0.01);
    isNear(y0 + y1, HIGH, 0.01);
  }
  // Esc gives it up, also while it is drawn: the button means nothing then until it is up. So do
  // another level and another window
  const { view } = page;
  page.key("z");
  page.mouse("mousedown", from, { buttons: 1 });
  page.mouse("mousemove", to, { buttons: 1 });
  page.key("Escape");
  page.mouse("mousemove", [520, 340], { buttons: 1 });
  page.mouse("mouseup", [520, 340]);
  page.mouse("click", [520, 340]);
  assert.deepEqual(
    [isAiming(), page.$("box").hidden, page.view, page.selection],
    [false, true, view, null],
  );
  page.key("z");
  page.window.fire("blur");
  assert.ok(!isAiming());
  page.key("z");
  await page.go("xldo");
  assert.ok(!isAiming());
  // what is smaller than a finger nobody can have meant
  page.key("z");
  const before = page.view;
  page.drag([
    [300, 300],
    [305, 304],
  ]);
  assert.deepEqual([isAiming(), page.view], [true, before]);
  page.key("Escape");
  // without it, the left button moves the drawing, and the right one zooms into a box at any time
  assert.deepEqual(await movedBy(page, () => page.drag([from, to])), [300, 180, 1]);
  const [, , zoom] = await movedBy(page, () => page.drag([from, to], { button: 2 }));
  isNear(zoom, 3, 0.01);
});

it("every other key does what it did, and in a field, a menu, the help, the table and a long panel the arrow keys stay theirs", async (t) => {
  const page = await pageOf(t, LDO);
  const done = [];
  const commands = page.see("COMMANDS");
  const real = { ...commands };
  await page.go("xldo.xamp");
  for (const name of Object.keys(commands)) commands[name] = () => done.push(name);
  const KEYS = {
    e: "into",
    b: "up",
    Backspace: "up",
    f: "fit",
    q: "properties",
    "+": "zoomIn",
    "=": "zoomIn",
    "-": "zoomOut",
    "?": "help",
    v: "virtuoso",
    c: "copied",
    o: "only",
    n: "nextChange",
    p: "previousChange",
    x: "turnVersion",
    Delete: "leaveOut",
    Escape: "clear",
    E: "into",
    F: "fit",
  };
  for (const [key, name] of Object.entries(KEYS)) {
    page.key(key);
    assert.deepEqual(done.splice(0), [name], key);
  }
  for (const [key, more] of [
    ["z", { ctrlKey: true }],
    ["f", { ctrlKey: true }],
    ["c", { ctrlKey: true }],
    ["ArrowLeft", { altKey: true }],
    ["ArrowDown", { ctrlKey: true }],
    ["[", { ctrlKey: true }],
    ["ArrowUp", { metaKey: true }],
    ["PageDown", {}],
    ["a", {}],
    ["Tab", {}],
  ]) {
    assert.deepEqual([page.key(key, more).isPrevented, done.length], [false, 0], key);
  } // (they belong to the editor)
  Object.assign(commands, real);

  const ARROWS = ["ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown"];
  const NEW = [...ARROWS, "[", "]", "z"];
  const view = page.view;
  // none of these keys does anything to the drawing while the keyboard is there, and the browser
  // gets those of `free`
  const isLeft = (where, keys, free = keys) => {
    for (const key of keys) {
      const { isPrevented } = page.key(key);
      page.picture(20);
      assert.ok(!isPrevented || !free.includes(key), `${where}: ${key}`);
    }
    assert.deepEqual([page.view, page.see("canvas.isAiming()")], [view, false], where);
  };
  page.$("find").focus();
  isLeft("find", NEW, ["ArrowLeft", "ArrowRight", "[", "]", "z"]);
  page.see("openTable()");
  await page.rest();
  page.see("canvas.look()");
  Object.assign(view, page.view); // (the table has taken some room)
  page.$("table-filter").focus();
  isLeft(
    "the filter",
    NEW.filter((key) => key !== "ArrowDown"),
  );
  const current = () =>
    page
      .$("table")
      .querySelectorAll(".table-row")
      .findIndex((row) => row.getAttribute("aria-selected") === "true");
  page.$("table").querySelector(".table-body").focus();
  const rows = ["ArrowDown", "ArrowDown", "ArrowUp"].map((key) => {
    page.key(key);
    return current();
  });
  assert.deepEqual(rows, [0, 1, 0]);
  Object.assign(view, page.view);
  isLeft("the table", ["ArrowLeft", "ArrowRight"]);
  page.see("COMMANDS.devices()");
  await page.rest();
  page.see("canvas.fit()");
  page.picture(5);
  Object.assign(view, page.view);
  // in a menu they go from entry to entry
  page.see("showMenu(undefined, 50, 50)");
  const entry = () => page.document.activeElement.textContent;
  const first = entry();
  page.key("ArrowDown");
  assert.notEqual(entry(), first);
  page.key("ArrowUp");
  assert.equal(entry(), first);
  isLeft("the menu", ["ArrowLeft", "ArrowRight"], []);
  page.key("Escape");
  page.see("showHelp()");
  isLeft("the help", ARROWS);
  page.key("Escape");
  assert.ok(page.$("help").hidden);
  // a panel that has more than it shows goes up and down with them; there is nothing at its sides
  const panel = page.$("side").querySelector(".body");
  const line = panel.querySelector(".row");
  page.inside.body = () => [300, 2000];
  for (const act of [
    () => line.focus(),
    () => {
      page.active = undefined;
      line.fire("mousedown");
    },
  ]) {
    act();
    isLeft("the panel", ["ArrowUp", "ArrowDown"]);
  }
  assert.notDeepEqual(await movedBy(page, () => page.key("ArrowRight")), [0, 0, 1]);
  delete page.inside.body;
  assert.notDeepEqual(await movedBy(page, () => page.key("ArrowUp")), [0, 0, 1]);
});

it("the wheel in the page", async (t) => {
  const page = await pageOf(t, LDO);
  const at = [300, 200];
  await page.go("xldo.xamp");
  const wheel = (more) => movedBy(page, () => assert.ok(page.mouse("wheel", at, more).isPrevented));
  const zoomOf = async (more) => (await wheel(more))[2];
  const place = () => at.map((v, n) => (v - [page.view.x, page.view.y][n]) / page.view.k);
  const was = place();
  const notch = await zoomOf({ deltaY: -NOTCH });
  isNear(notch, 1.197, 0.001);
  // with the key: the page has seen that it is down, here or while the mouse moved
  page.down("Control", { ctrlKey: true });
  assert.equal(await zoomOf({ deltaY: -NOTCH, ctrlKey: true }), notch);
  page.up("Control");
  // (two fingers on a touchpad)
  isNear(await zoomOf({ deltaY: -10, ctrlKey: true }), Math.exp(0.1), 0.001);
  page.mouse("mousemove", at, { ctrlKey: true });
  assert.equal(await zoomOf({ deltaY: -NOTCH, ctrlKey: true }), notch);
  page.mouse("mousemove", at);
  place().forEach((v, n) => isNear(v, was[n])); // what is under the mouse stays there
  assert.deepEqual(
    [await wheel({ deltaY: 60, shiftKey: true }), await wheel({ deltaX: -60 })],
    [
      [-60, 0, 1],
      [60, 0, 1],
    ],
  );
});

it("a level that comes while a zoom box is drawn is not zoomed, and nothing fails", async (t) => {
  for (const isMoved of [false, true]) {
    const page = await pageOf(t, LDO);
    const path = page.see("at.level.elements.find((e) => e.cell).name");
    page.key("z");
    page.mouse("mousedown", [100, 100], { buttons: 1 });
    if (isMoved) page.mouse("mousemove", [300, 300], { buttons: 1 });
    await page.go(path);
    const was = page.view;
    page.mouse("mouseup", [300, 300]);
    page.mouse("click", [300, 300]);
    await page.rest();
    assert.deepEqual([page.view, page.see("canvas.isAiming()")], [was, false]);
  }
});

it("after a click in the panel the arrow keys still scroll it, though the click has made its rows anew", async (t) => {
  const page = await pageOf(t, LDO);
  const path = page.see("at.level.elements.find((e) => e.cell).name");
  await page.go(path);
  page.see("pick({ part: at.level.elements[0].name })");
  await page.rest();
  page.inside.body = () => [300, 5000];
  const row = page
    .$("side")
    .querySelectorAll(".row")
    .find((one) => one.dataset.net !== undefined);
  row.fire("mousedown");
  row.click();
  await page.rest();
  assert.ok(!row.isConnected);
  const was = page.view;
  page.key("ArrowDown");
  page.picture(40);
  assert.deepEqual(page.view, was);
  page.$("sheet").fire("mousedown");
  page.key("ArrowDown");
  page.picture(40);
  assert.notDeepEqual(page.view, was);
});
