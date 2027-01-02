// The signs at the edges of the drawing that say what is different outside of the window
// (../media/edges.js), and what a click on one does (../media/canvas.js). That needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { load, toolsOf } = require("../picture");
const { it } = require("./asker");
const { pageOf } = require("./page");

const { Words, Schematic } = toolsOf();
const Edges = load("edges.js", "Edges", { Words, Schematic });
const LDO = fs.readFileSync(path.join(__dirname, "../example/ldo.sp"), "utf8");
const isOver = ([a, b, c, d], [x0, y0, x1, y1]) => c > x0 && d > y0 && a < x1 && b < y1;

// ------------------------------------------------- what is where, and its sign

test("each change counts once, as what it is, and what only Virtuoso does not have is none", () => {
  const rooms = {
    m1: [0, 0, 10, 10],
    m2: [20, 0, 30, 10],
    m3: [40, 0, 50, 10],
    m9: [60, 0, 70, 10],
  };
  const chips = [
    { part: "m1", elements: ["m1", "m1b"] },
    { part: "m1", elements: ["m1b", "m1c"] },
    { part: "m2", elements: ["m2"] },
    { net: "out", elements: ["r1", "r2", "r3"], room: [80, 0, 84, 4] },
    { net: "far", elements: ["r4"] },
  ];
  const marks = [
    { part: "m1", is: "changed" },
    { part: "m2", is: "new" },
    { part: "m3", is: "added" },
    { part: "m3", is: "inside" },
    { left: "m9", is: "gone" },
  ];
  assert.deepEqual(
    Edges.placesOf({ marks, chips }, ({ part, left }) => rooms[part ?? left]),
    [
      { name: "m1", is: "changed", count: 3, room: rooms.m1, what: { part: "m1" } },
      { name: "m2", is: "new", count: 1, room: rooms.m2, what: { part: "m2" } },
      // (inside of this block)
      { name: "m3", is: "changed", count: 1, room: rooms.m3, what: { part: "m3" } },
      { name: "m9", is: "gone", count: 1, room: rooms.m9, what: undefined },
      { name: Words.names(["r1", "r2", "r3"], 2), is: "gone", count: 3, room: [80, 0, 84, 4] },
    ],
  );
});

const place = (name, x, y, more) => ({
  name,
  is: "changed",
  count: 1,
  room: [x - 5, y - 5, x + 5, y + 5],
  what: { part: name },
  ...more,
});
const WINDOW = [0, 0, 200, 100];
const told = (all) =>
  Object.fromEntries(
    Object.entries(all).map(([side, { count, several, is, near, along }]) => [
      side,
      `${count} in ${several}, ${is}, ${near.name}, ${along.toFixed(2)}`,
    ]),
  );

test("what is outside belongs to the edge where the way to it leaves the window, and the nearest one is pointed at", () => {
  const all = [
    place("in", 100, 50),
    place("half", 203, 50),
    place("r1", 300, 50, { count: 4 }),
    place("r2", 500, 90),
    place("l", -50, 20),
    place("t1", 90, -400, { is: "new" }),
    place("t2", 130, -80, { is: "new" }),
    place("b", 100, 400, { is: "gone" }),
  ];
  assert.deepEqual(told(Edges.outside(all, WINDOW)), {
    right: "5 in 2, changed, r1, 0.50",
    left: "1 in 1, changed, l, 0.30",
    top: "2 in 2, new, t2, 0.56",
    bottom: "1 in 1, gone, b, 0.50",
  });
  // of several kinds the sign has the colour of a change
  assert.equal(
    Edges.outside(
      [place("a", 100, 400, { is: "gone" }), place("b", 100, 500, { is: "new" })],
      WINDOW,
    ).bottom.is,
    "changed",
  );
  // what can be seen, if only a part of it, needs no sign
  assert.deepEqual(
    Edges.outside([place("in", 100, 50), place("half", 203, 50), place("corner", -4, -4)], WINDOW),
    {},
  );
  assert.deepEqual(Edges.outside([], WINDOW), {});
  // a corner belongs to one edge only
  assert.equal(Object.keys(Edges.outside([place("corner", 400, 200)], WINDOW)).length, 1);
});

test("a sign stands at its edge, and covers neither what lies there already nor another sign", () => {
  const size = { width: 900, height: 600 };
  const { GAP, HIGH } = Edges;
  assert.deepEqual(Edges.placeOf("left", 0.5, 100, size, []), [
    GAP,
    300 - HIGH / 2,
    GAP + 100,
    300 + HIGH / 2,
  ]);
  assert.deepEqual(Edges.placeOf("bottom", 0, 100, size, []), [
    GAP,
    600 - GAP - HIGH,
    GAP + 100,
    600 - GAP,
  ]);
  // a label lies at the upper edge: it gets beside it, and where that has no room, below it
  const label = [300, 10, 620, 38];
  const beside = Edges.placeOf("top", 0.5, 100, size, [label]);
  const below = Edges.placeOf("top", 0.5, 100, { width: 400, height: 600 }, [[10, 10, 390, 38]]);
  assert.deepEqual(
    [beside, below],
    [
      [300 - 100 - GAP, GAP, 300 - GAP, GAP + HIGH],
      [150, 38 + GAP, 250, 38 + GAP + HIGH],
    ],
  );
  let seed = 7;
  const random = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  for (let k = 0; k < 2000; k++) {
    const now = { width: 500 + 900 * random(), height: 300 + 600 * random() };
    const taken = [
      [10, 10, 10 + 250 * random(), 38],
      [now.width - 10 - 200 * random(), 10, now.width - 10, 38],
    ];
    const lie = [...taken];
    for (const side of ["left", "right", "top", "bottom"]) {
      const room = Edges.placeOf(side, random(), 60 + 160 * random(), now, lie);
      assert.ok(
        room[0] >= 0 && room[1] >= 0 && room[2] <= now.width && room[3] <= now.height,
        `${side}: ${room}`,
      );
      assert.ok(
        !lie.some((one) => isOver(one, room)),
        `${side}: ${room} is on ${JSON.stringify(lie)}`,
      );
      lie.push(room);
    }
  }
});

test("with hundreds of changes a movement costs no more than the places of four signs", () => {
  const writes = [];
  const watched = (own, name) =>
    new Proxy(own, {
      set(all, key, value) {
        writes.push(`${name}.${String(key)}`);
        all[key] = value;
        return true;
      },
    });
  const Seen = load("edges.js", "Edges", {
    Words,
    Schematic,
    icon: () => ({}),
    h: (tag, props = {}) => watched({ ...props, style: watched({}, "style") }, tag),
  });
  const all = Array.from({ length: 600 }, (_, k) =>
    place(`m${k}`, (k % 30) * 100, Math.floor(k / 30) * 100),
  );
  const show = Seen.signsOf({ append() {} }, () => {});
  const size = { width: 900, height: 600 };
  const look = (x, y) => {
    writes.length = 0;
    show(Seen.outside(all, [x, y, x + 300, y + 200]), size, []);
    return [...writes];
  };
  assert.ok(look(1420, 920).length > 8);
  assert.deepEqual(look(1420, 920), []);
  // it goes over the whole drawing: each sign gets at most its words, their width, the tip, its
  // look and its place
  for (let k = 0; k < 60; k++) {
    const now = look(1420 - 20 * k, 920 - 10 * k);
    assert.ok(now.length <= 4 * 6, `${now}`);
  }
  // and where the same changes stay outside, only its place
  look(1437, 907);
  const moved = [1, 2, 3, 4, 5].flatMap((k) => look(1437 + k / 10, 907));
  assert.ok(moved.length && moved.every((one) => one === "style.transform"), `${moved}`);
});

// --------------------------------------------------------------- in the page

const CHANGES = [
  ["MN1 mirror inp tail vss nch w=10u l=0.2u", "MN1 mirror inp tail vss nch w=20u l=0.4u"],
  ["MN2 out inn tail vss nch w=10u l=0.2u", "MN2 out inn tail vss nch w=20u l=0.4u"],
  ["MPD out pdb vdd vdd", "MPD out pd vdd vdd"],
  ["MPD2 mirror pd_n vdd vdd pch w=2u l=0.1u\n", ""],
];
const NOW = CHANGES.reduce((text, [was, is]) => {
  assert.ok(text.includes(was), was);
  return text.replace(was, is);
}, LDO);
const nodesOf = (page) => page.$("edges").querySelectorAll(".edge");
const signsOf = (page) =>
  Object.fromEntries(
    nodesOf(page)
      .filter((one) => !one.hidden)
      .map((one) => [
        one.classList.contains("left")
          ? "left"
          : one.classList.contains("right")
            ? "right"
            : one.classList.contains("top")
              ? "top"
              : "bottom",
        one.textContent,
      ]),
  );
// The view so that this point of the drawing is in the middle of the sheet
async function lookAt(page, [x, y], k) {
  page.see(`canvas.zoom(${k} / canvas.state().view.k)`);
  await page.rest();
  const [a, b] = page.spot([x, y]);
  page.drag([
    [400, 300],
    [400 + 450 - a, 300 + 360 - b],
  ]);
  await page.rest();
}
const spotOf = (page, name) =>
  page.see(`(({ x, y }) => [x, y])(at.drawing.parts.find((one) => one.name === "${name}"))`);
const isSeen = (page, name) => {
  const [x, y] = page.spot(spotOf(page, name));
  return x > 0 && x < 900 && y > 0 && y < 720;
};

it("a sign says how much is different outside of the window, and a click on it goes there; the view does not move by itself", async (t) => {
  const page = await pageOf(t, NOW, { others: { "old.sp": LDO } });
  await page.go("xldo.xamp");
  await lookAt(page, spotOf(page, "MP4"), 5);
  const was = page.view;
  assert.deepEqual(signsOf(page), {}); // (nothing is compared)
  await page.compare("old.sp");
  const { is } = { is: page.view };
  // what is different is told, and the window stays where it is. (The drawing gets a little larger
  // with the marks: the place in it stays the same)
  const middle = ({ x, y, k }) => [(450 - x) / k, (360 - y) / k].map(Math.round);
  assert.deepEqual([middle(is), is.k.toFixed(1)], [middle(was), was.k.toFixed(1)]);
  assert.deepEqual(signsOf(page), { left: "2 changes", right: "MPD", bottom: "MN2" });
  // the sign of several goes to the nearest one: that is the one that is gone, and it stands in no
  // netlist any more
  const press = async (side) => {
    nodesOf(page)
      .find((one) => one.classList.contains(side))
      .click();
    await page.rest();
  };
  await press("right");
  assert.deepEqual(
    [page.selection, isSeen(page, "MPD"), isSeen(page, "MP4")],
    [{ part: "MPD" }, true, false],
  );
  assert.ok(!signsOf(page).right);
  await lookAt(page, spotOf(page, "MP4"), 5);
  page.key("Escape");
  await press("left");
  assert.equal(page.selection, null);
  assert.equal(page.document.activeElement, page.$("sheet"));
  // all of it is in the window
  page.see("canvas.fit()");
  await page.rest();
  assert.deepEqual(signsOf(page), {});
});

it("the signs go when the comparison is over, and with the drawing", async (t) => {
  const page = await pageOf(t, NOW, { others: { "old.sp": LDO } });
  await page.go("xldo.xamp");
  await page.compare("old.sp");
  await lookAt(page, spotOf(page, "MP4"), 5);
  assert.equal(Object.keys(signsOf(page)).length, 3);
  await page.go("xldo.xamp.xpdb"); // (nothing is different there)
  assert.deepEqual(signsOf(page), {});
  await page.go("xldo.xamp");
  await lookAt(page, spotOf(page, "MP4"), 5);
  assert.equal(Object.keys(signsOf(page)).length, 3);
  page.send({ type: "changes" });
  await page.rest();
  assert.deepEqual(signsOf(page), {});
});
