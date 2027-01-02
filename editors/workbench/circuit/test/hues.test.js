// The colours of the nets that are followed (../media/hues.js): who gets which one, that nobody
// takes them for something else, and what the page does with them. That needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { load, toolsOf } = require("../picture");
const { it } = require("./asker");
const { pageOf } = require("./page");

const { make, Symbols } = toolsOf();
const Hues = load("hues.js", "Hues", { make });
const CSS = fs.readFileSync(path.join(__dirname, "../media/page.css"), "utf8");

// -------------------------------------------------------- who gets which colour

// `nets`: "a", or "a b" for a bus with the nets a and b. The answer names the numbers of them, and
// gives back what the page remembers
function given(nets, was) {
  const all = nets.map((net) => net.split(" "));
  const hues = Hues.give(all, was);
  return { hues, now: all.map((keys) => keys.map((key) => hues.get(key)).join(" ")).join(", ") };
}

test("one net alone has the colour of all that lights up, and of several each has its own", () => {
  assert.equal(given(["a"]).now, "1");
  assert.equal(given(["a", "b", "c", "d", "e", "f", "g", "h"]).now, "1, 2, 3, 4, 5, 6, 7, 8");
  // with more than eight no number is there much more often than another one
  assert.equal(
    given(Array.from({ length: 11 }, (_, k) => `n${k}`)).now,
    "1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3",
  );
  assert.equal(Hues.ALL, 8);
});

test("a net keeps its colour whatever else comes and goes", () => {
  const three = given(["a", "b", "c"]).hues;
  assert.equal(given(["b", "c"], three).now, "2, 3");
  assert.equal(given(["c", "b", "a"], three).now, "3, 2, 1");
  const other = given(["b", "c", "d"], three); // (d gets what has become free)
  assert.equal(other.now, "2, 3, 1");
  assert.equal(given(["b", "c", "d", "a"], other.hues).now, "2, 3, 1, 4");
  // who is left alone looks as one that always was
  assert.equal(given(["c"], three).now, "1");
});

test("a bus has one colour for all of its nets, and one of them has its own if it is followed beside it", () => {
  const { hues, now } = given(["a", "d0 d1 d2"]);
  assert.equal(now, "1, 2 2 2");
  assert.equal(given(["a", "d0 d1 d2", "d1"], hues).now, "1, 2 3 2, 3");
  assert.equal(given(["d1", "a", "d0 d1 d2"], hues).now, "2, 1, 3 2 3");
  // in another level it is not drawn as a bus: each of them is followed by itself
  assert.equal(given(["a", "d0", "d1"], hues).now, "1, 2, 3");
});

test("what is drawn of a net has the class of its colour, and a bus with several nets a band of their colours", () => {
  assert.deepEqual([[1], [2], [5], [8], [], [3, 1], [7, 3], [4, 2, 1]].map(Hues.classOf), [
    "",
    "hue-2",
    "hue-5",
    "hue-8",
    "",
    "hues-1-3",
    "hue-7",
    "hues-1-2-4",
  ]);
  assert.equal(Hues.bandsOf(["hue-2", "hue-3"]), undefined);
  const bands = String(Hues.bandsOf(["hue-2", "hues-1-3", "hues-1-2-4"]));
  const stops = [
    ...bands.matchAll(/<stop offset="([\d.]+)" style="stop-color: var\(--lit-(\d)\)">/g),
  ].map(([, at, colour]) => `${Number(at).toFixed(2)}:${colour}`);
  assert.match(bands, /\.hues-1-3 \{ --lit: url\(#hues-1-3\) var\(--lit-1\); \}/);
  assert.deepEqual(stops, [
    "0.00:1",
    "0.50:1",
    "0.50:3",
    "1.00:3",
    "0.00:1",
    "0.33:1",
    "0.33:2",
    "0.67:2",
    "0.67:4",
    "1.00:4",
  ]); // (no colour goes over into the next one)
  // and the same signs beside the names
  assert.equal(Hues.signOf([2], "right"), "linear-gradient(to right, var(--lit-2) 0% 100%)");
  assert.equal(
    Hues.signOf([1, 3], "bottom"),
    "linear-gradient(to bottom, var(--lit-1) 0% 50%, var(--lit-3) 50% 100%)",
  );
  assert.match(
    Hues.signOf([6], "right"),
    /^repeating-linear-gradient\(to right, var\(--lit-2\) 0 5px, transparent 5px 8px\)$/,
  );
});

// ------------------------------------------------------------- how far they are

const light = (v) => ((v /= 255) <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4);
const rgbOf = (colour) => [1, 3, 5].map((k) => light(parseInt(colour.slice(k, k + 2), 16)));
const SIGHT = {
  // what is left of red, green and blue for who does not see one of them at all (Machado, Oliveira,
  // Fernandes 2009)
  all: [
    [1, 0, 0],
    [0, 1, 0],
    [0, 0, 1],
  ],
  "no red": [
    [0.152286, 1.052583, -0.204868],
    [0.114503, 0.786281, 0.099216],
    [-0.003882, -0.048116, 1.051998],
  ],
  "no green": [
    [0.367322, 0.860646, -0.227968],
    [0.280085, 0.672501, 0.047413],
    [-0.01182, 0.04294, 0.968881],
  ],
  "no blue": [
    [1.255528, -0.076749, -0.178779],
    [-0.078411, 0.930809, 0.147602],
    [0.004733, 0.691367, 0.3039],
  ],
};
function labOf(rgb) {
  const [x, y, z] = [
    [0.4124564, 0.3575761, 0.1804375],
    [0.2126729, 0.7151522, 0.072175],
    [0.0193339, 0.119192, 0.9503041],
  ].map((row, k) => row.reduce((sum, one, n) => sum + one * rgb[n], 0) / [0.95047, 1, 1.08883][k]);
  const f = (t) => (t > 216 / 24389 ? Math.cbrt(t) : ((24389 / 27) * t + 16) / 116);
  return [116 * f(y) - 16, 500 * (f(x) - f(y)), 200 * (f(y) - f(z))];
}
// How different two colours look, as CIEDE2000 tells it: 1 can just be seen side by side, and from
// about 10 on nobody takes one for the other
function between([L1, a1, b1], [L2, a2, b2]) {
  const rad = Math.PI / 180;
  const C = (Math.hypot(a1, b1) + Math.hypot(a2, b2)) / 2;
  const G = 0.5 * (1 - Math.sqrt(C ** 7 / (C ** 7 + 25 ** 7)));
  const [A1, A2] = [a1, a2].map((a) => (1 + G) * a);
  const [C1, C2] = [Math.hypot(A1, b1), Math.hypot(A2, b2)];
  const [h1, h2] = [
    [b1, A1],
    [b2, A2],
  ].map(([b, a]) => (a || b ? (Math.atan2(b, a) / rad + 360) % 360 : 0));
  const isGrey = C1 * C2 === 0;
  const isOver = Math.abs(h1 - h2) > 180;
  const turn = isGrey ? 0 : h2 - h1 + (isOver ? (h2 <= h1 ? 360 : -360) : 0);
  const dL = L2 - L1;
  const dC = C2 - C1;
  const dH = 2 * Math.sqrt(C1 * C2) * Math.sin((turn / 2) * rad);
  const L = (L1 + L2) / 2;
  const c = (C1 + C2) / 2;
  const H = isGrey ? h1 + h2 : (h1 + h2 + (isOver ? (h1 + h2 < 360 ? 360 : -360) : 0)) / 2;
  const T =
    1 -
    0.17 * Math.cos((H - 30) * rad) +
    0.24 * Math.cos(2 * H * rad) +
    0.32 * Math.cos((3 * H + 6) * rad) -
    0.2 * Math.cos((4 * H - 63) * rad);
  const SL = 1 + (0.015 * (L - 50) ** 2) / Math.sqrt(20 + (L - 50) ** 2);
  const SC = 1 + 0.045 * c;
  const SH = 1 + 0.015 * c * T;
  const R =
    -Math.sin(60 * Math.exp(-(((H - 275) / 25) ** 2)) * rad) *
    2 *
    Math.sqrt(c ** 7 / (c ** 7 + 25 ** 7));
  return Math.sqrt((dL / SL) ** 2 + (dC / SC) ** 2 + (dH / SH) ** 2 + R * (dC / SC) * (dH / SH));
}
const seen = (colour, sight) =>
  labOf(
    SIGHT[sight].map((row) =>
      Math.min(
        1,
        Math.max(
          0,
          row.reduce((sum, one, k) => sum + one * rgbOf(colour)[k], 0),
        ),
      ),
    ),
  );
const far = (a, b, sight = "all") => between(seen(a, sight), seen(b, sight));
const contrast = (...two) => {
  const [a, b] = two
    .map((colour) =>
      rgbOf(colour).reduce((sum, one, k) => sum + one * [0.2126, 0.7152, 0.0722][k], 0),
    )
    .sort((a, b) => b - a);
  return (a + 0.05) / (b + 0.05);
};

const named = (text, name) => (text.match(new RegExp(`--${name}: (#[0-9a-f]{6})`)) || [])[1];
// what the style sheet says for these elements, whatever the layout of its lines
const RULES = [...CSS.replace(/\/\*.*?\*\//gs, "").matchAll(/([^{}]*)\{([^{}]*)\}/g)].map(
  ([, whom, what]) => [
    whom
      .split(",")
      .map((one) => one.trim())
      .join(),
    what,
  ],
);
const ruleFor = (...whom) => RULES.find(([all]) => all === whom.join())[1];
const dark = ruleFor("body");
const white = ruleFor("body.vscode-light", "body.vscode-high-contrast-light");
const others = (text, ...names) =>
  Object.fromEntries(names.map((name) => [name, named(text, name) || named(dark, name)]));
const THEMES = {
  // the ground, the four, and what else has a colour in the drawing: that of the usual themes of
  // the program, and that of the page itself
  dark: {
    ground: "#1f1f1f",
    four: [named(dark, "lit"), ...[2, 3, 4].map((k) => named(dark, `lit-${k}`))],
    rest: {
      wire: "#3794ff",
      device: "#89d185",
      pin: "#f14c4c",
      ...others(dark, "volt", "new", "gone"),
    },
    near: { supply: "#d18616", ...others(dark, "changed") },
  },
  light: {
    ground: "#ffffff",
    four: [named(white, "lit"), ...[2, 3, 4].map((k) => named(white, `lit-${k}`))],
    rest: {
      wire: "#1a85ff",
      device: "#388a34",
      pin: "#e51400",
      ...others(white, "volt", "new", "gone"),
    },
    near: { supply: "#d18616", ...others(white, "changed") },
  },
  picture: {
    ground: "#ffffff",
    four: [1, 2, 3, 4].map((k) => named(Hues.print, `lit-${k}`)),
    rest: {},
    near: {},
  },
};

test("the colours are far apart, for who does not see all of them as well", () => {
  assert.ok(
    Math.abs(between([50, 2.6772, -79.7751], [50, 0, -82.7485]) - 2.0425) < 0.0001 &&
      Math.abs(between([60.2574, -34.0099, 36.2677], [60.4626, -34.1751, 39.4387]) - 1.2644) <
        0.0001,
  ); // (the measure itself: Sharma, Wu, Dalal 2005)
  for (const [theme, { four }] of Object.entries(THEMES)) {
    for (const sight of Object.keys(SIGHT)) {
      for (const [k, a] of four.entries()) {
        for (const b of four.slice(k + 1)) {
          const is = far(a, b, sight);
          assert.ok(is > 18, `${theme}, ${sight}: ${a} and ${b} are only ${is.toFixed(1)} apart`);
        }
      }
    }
  }
});

test("none of them is taken for a wire, a device, a change or a voltage, and each can be seen on the sheet", () => {
  // the first one is that of all that lights up, and has always been that
  assert.match(CSS, /--lit-1: var\(--lit\);/);
  assert.equal(THEMES.picture.four[0], named(Symbols.print, "lit"));
  for (const [theme, { ground, four, rest, near }] of Object.entries(THEMES)) {
    for (const [k, colour] of four.entries()) {
      for (const [what, other] of Object.entries({ ...rest, ...(k ? near : {}) })) {
        assert.ok(
          far(colour, other) > 20,
          `${theme}: ${colour} is only ${far(colour, other).toFixed(1)} from ${what} ${other}`,
        );
      }
      if (k) {
        assert.ok(
          contrast(colour, ground) >= 4.5,
          `${theme}: ${colour} has the contrast ${contrast(colour, ground).toFixed(1)}`,
        );
      }
    }
  }
});

// --------------------------------------------------------------- in the page

const CHIP = `* nets that go through several levels, and a bus
.subckt inv in out vdd vss
mp out in vdd vdd pch w=2u l=30n
mn out in vss vss nch w=1u l=30n
.ends
.subckt core in out vdd vss
x1 in a vdd vss inv
x2 a b vdd vss inv
x3 b out vdd vss inv
r1 out 0 5k
.ends
.subckt source d<0> d<1> d<2>
r0 d<0> 0 1k
r1 d<1> 0 1k
r2 d<2> 0 1k
.ends
.subckt sink d<0> d<1> d<2> q
r0 d<0> q 1k
r1 d<1> q 1k
r2 d<2> q 1k
.ends
xcore in out vdd 0 core
xa d<0> d<1> d<2> source
xb d<0> d<1> d<2> q sink
c1 d<1> 0 1p
.end
`;

// What lights up in the drawing, and the colour it has: `{ net: class }`. All that is drawn of a
// net looks the same
function litOf(page) {
  const all = new Map();
  for (const node of page.$("sheet").querySelectorAll("[data-net]")) {
    const { net } = node.dataset;
    const cls = node.className
      .split(" ")
      .filter((one) => /^(hot|hues?-.*)$/.test(one))
      .join(" ");
    assert.equal(all.get(net) ?? cls, cls, `all of ${net}`);
    all.set(net, cls);
  }
  return Object.fromEntries(
    [...all]
      .filter(([, cls]) => cls)
      .map(([net, cls]) => {
        assert.match(cls, /^hot\b/);
        return [net, cls.slice(4)];
      }),
  );
}
const nodeOf = (page, net) =>
  page
    .$("sheet")
    .querySelectorAll(".wire")
    .find((one) => one.dataset.net === net) ||
  page
    .$("sheet")
    .querySelectorAll("[data-net]")
    .find((one) => one.dataset.net === net);
async function click(page, net, more) {
  page.click([400, 300], more, nodeOf(page, net));
  await page.rest();
}
const ctrl = { ctrlKey: true };
// The names in the label above the drawing with their colours, and the lines of the panel with
// theirs: `{ net: colour }`
const colourIn = (text) =>
  (text.match(/--lit-\d/g) || [])
    .filter((one, k, all) => all.indexOf(one) === k)
    .map((one) => one.slice(-1))
    .join(" ");
const labelOf = (page) =>
  page
    .$("followed")
    .querySelectorAll(".net")
    .map(
      (one) =>
        `${one.textContent}:${colourIn(one.querySelector(".sign-of").getAttribute("style"))}${one.classList.contains("is-away") ? " away" : ""}`,
    )
    .join(", ");
const panelOf = (page) =>
  page
    .$("side")
    .querySelectorAll(".row")
    .filter((row) => row.hasAttribute("data-lit"))
    .map((row) => `${row.dataset.net}:${colourIn(row.getAttribute("style"))}`)
    .join(", ");

it("each of several nets has its colour in the drawing, in the label and in the panel, and keeps it from level to level", async (t) => {
  const page = await pageOf(t, CHIP);
  await page.go("xcore");
  await click(page, "a");
  assert.deepEqual(
    [litOf(page), page.$("followed").textContent, labelOf(page), panelOf(page)],
    [{ a: "" }, "Following a", "", ""],
  ); // (one alone looks as it always did)
  await click(page, "in", ctrl);
  await click(page, "out", ctrl);
  const all = { in: "hue-2", a: "", out: "hue-3" };
  assert.deepEqual(
    [litOf(page), labelOf(page), panelOf(page)],
    [all, "a:1, in:2, out:3", "a:1, in:2, out:3"],
  );
  // inside of a block the nets have the names that they have there
  await page.go("xcore.x1");
  assert.deepEqual(
    [litOf(page), labelOf(page)],
    [{ in: "hue-2", out: "" }, "a:1, in:2, out:3 away"],
  );
  await page.go("xcore.x3");
  assert.deepEqual([litOf(page), labelOf(page)], [{ out: "hue-3" }, "a:1 away, in:2 away, out:3"]);
  await page.go("");
  assert.deepEqual(
    [litOf(page), labelOf(page)],
    [{ in: "hue-2", out: "hue-3" }, "a:1 away, in:2, out:3"],
  );
  await page.go("xcore");
  assert.deepEqual(litOf(page), all);
});

it("Ctrl+click follows one net more or one less in every level, and the others stay as they are", async (t) => {
  const page = await pageOf(t, CHIP);
  await page.go("xcore");
  await click(page, "a");
  await click(page, "in", ctrl);
  // nothing is selected in another level, and yet it is one more: all that is lit is selected with
  // it
  await page.go("");
  page.key("Escape"); // (the block that one comes from is selected)
  await click(page, "q", ctrl);
  assert.deepEqual(
    [litOf(page), labelOf(page), page.selection, panelOf(page)],
    [
      { in: "hue-2", q: "hue-3" },
      "a:1 away, in:2, q:3",
      { parts: [], nets: ["in", "q"] },
      "in:2, q:3",
    ],
  );
  await page.go("xcore");
  await click(page, "b", ctrl);
  assert.deepEqual(
    [litOf(page), labelOf(page)],
    [{ in: "hue-2", a: "", b: "hue-4" }, "a:1, in:2, q:3 away, b:4"],
  );
  // one less: what is lit goes out, wherever it was chosen. The next one gets its colour
  await page.go("xcore.x1");
  await click(page, "out", ctrl); // (here that is the name of a)
  assert.deepEqual([litOf(page), labelOf(page)], [{ in: "hue-2" }, "in:2, q:3 away, b:4 away"]);
  await page.go("xcore");
  await click(page, "out", ctrl);
  assert.deepEqual(litOf(page), { in: "hue-2", b: "hue-4", out: "" });
  // a click on one that is lit tells about it, and the others stay. Any other net is followed alone
  await click(page, "b");
  assert.deepEqual([litOf(page), page.selection.net], [{ in: "hue-2", b: "hue-4", out: "" }, "b"]);
  await page.go("");
  page.see("COMMANDS.back()");
  await page.rest(() => page.see("at.level.path") === "xcore");
  // (and so they do where one comes back to it)
  assert.deepEqual([page.selection.net, labelOf(page)], ["b", "in:2, q:3 away, b:4, out:1"]);
  await click(page, "a");
  assert.deepEqual([litOf(page), page.$("followed").textContent], [{ a: "" }, "Following a"]);
  // the last one
  await click(page, "a", ctrl);
  assert.deepEqual([litOf(page), page.selection, page.$("followed").hidden], [{}, null, true]);
});

it("a line of the panel does the same as the net in the drawing, and the menu of a net puts out that one, or all", async (t) => {
  const page = await pageOf(t, CHIP);
  const rowOf = (net) =>
    page
      .$("side")
      .querySelectorAll(".row")
      .find((row) => row.dataset.net === net);
  const press = async (net, more) => {
    rowOf(net).click(more);
    await page.rest();
  };
  await page.go("xcore");
  page.see('pick({ part: "x2" })');
  await page.rest();
  await press("a");
  page.see('pick({ part: "x2" })');
  await page.rest();
  assert.deepEqual(
    ["a", "b"].map((net) => rowOf(net).title.split("\n").at(-1)),
    ["Ctrl+click: stop following it", "Ctrl+click: follow it too"],
  );
  await press("b", ctrl);
  assert.deepEqual(
    [litOf(page), page.selection],
    [
      { a: "", b: "hue-2" },
      { parts: ["x2"], nets: ["a", "b"] },
    ],
  );
  // of several things each line takes its net out, or puts it there, also when it is only followed
  // and not selected
  await press("b");
  assert.deepEqual([litOf(page), rowOf("b").getAttribute("aria-pressed")], [{ a: "" }, "false"]);
  page.see('pick({ parts: ["x1", "x2"], nets: [] })');
  await page.rest();
  assert.equal(rowOf("a").getAttribute("aria-pressed"), "true");
  await press("a");
  assert.deepEqual([litOf(page), rowOf("a").getAttribute("aria-pressed")], [{}, "false"]);
  // the menu
  await click(page, "a");
  const menu = (net) => {
    page.see(`showMenu({ net: "${net}" }, 50, 50)`);
    return page
      .$("menu")
      .querySelectorAll("button")
      .filter((one) => /^Stop/.test(one.textContent));
  };
  assert.deepEqual(
    menu("a").map((one) => one.textContent),
    ["Stop following itEsc"],
  );
  await click(page, "b", ctrl);
  await click(page, "out", ctrl);
  await click(page, "b");
  const entries = menu("b");
  assert.deepEqual(
    entries.map((one) => one.textContent),
    ["Stop following this one", "Stop following allEsc"],
  );
  entries[0].click();
  await page.rest();
  assert.deepEqual(litOf(page), { a: "", out: "hue-3" });
  await click(page, "out");
  menu("out")[1].click();
  await page.rest();
  assert.deepEqual(litOf(page), {});
});

it("the tip of a net says what a click does, with Ctrl and without it", async (t) => {
  const page = await pageOf(t, CHIP);
  const hint = (net, more) =>
    page.see(`tipOf(${JSON.stringify({ net, ...more })})`).at(-1).textContent;
  await page.go("xcore");
  assert.deepEqual(
    [hint("a"), hint("in", { isPin: true })],
    [
      "Click: follow it through all levels",
      "Click: follow it · double-click: go up to the net above",
    ],
  );
  await click(page, "a");
  assert.deepEqual(
    [hint("a"), hint("b")],
    [
      "Click: show where it goes · Ctrl+click: stop following it",
      "Click: follow only this one · Ctrl+click: follow it too",
    ],
  );
  assert.equal(
    hint("in", { isPin: true }),
    "Click: follow only this one · Ctrl+click: follow it too · double-click: go up to the net above",
  );
});

it("the nets stay when a device is selected, and go with Esc, or with a click on the cross", async (t) => {
  const page = await pageOf(t, CHIP);
  const follow = async () => {
    await click(page, "a");
    await click(page, "b", ctrl);
  };
  await page.go("xcore");
  await follow();
  const both = { a: "", b: "hue-2" };
  const block = page
    .$("sheet")
    .querySelectorAll("[data-name]")
    .find((one) => one.dataset.name === "x2");
  page.click([400, 300], {}, block);
  await page.rest();
  assert.deepEqual(
    [page.selection, litOf(page), panelOf(page)],
    [{ part: "x2" }, both, "a:1, b:2"],
  ); // (and the panel says where the device has them)
  page.key("Escape");
  await page.rest();
  assert.deepEqual([page.selection, litOf(page), page.$("followed").hidden], [null, both, false]);
  page.key("Escape");
  await page.rest();
  assert.deepEqual([litOf(page), page.$("followed").hidden], [{}, true]);
  await follow();
  page.$("followed").querySelector(".plain").click();
  await page.rest();
  assert.deepEqual([page.selection, litOf(page), page.$("followed").hidden], [null, {}, true]);
});

it("a click on a name in the label shows where the net is", async (t) => {
  const page = await pageOf(t, CHIP);
  const press = async (k) => {
    page.$("followed").querySelectorAll(".net")[k].click();
    await page.rest();
  };
  await page.go("xcore");
  await click(page, "in");
  await click(page, "a", ctrl);
  const was = page.view;
  page.see("canvas.fit()");
  page.drag([
    [100, 100],
    [2100, 100],
  ]);
  await page.rest();
  assert.notEqual(page.view.x, was.x);
  const isSeen = (net) => {
    const [[x, y]] = page.see(
      `at.drawing.wires.filter((one) => one.net === "${net}").map(({ pieces: [[x0, y0]] }) => [x0, y0])`,
    );
    const [a, b] = page.spot([x, y]);
    return a >= 0 && a <= 900 && b >= 0 && b <= 720;
  };
  assert.ok(!isSeen("a"));
  await press(1);
  assert.ok(isSeen("a"));
  // one that is not in this level: back to where it was chosen
  await page.go("xcore.x3");
  await press(1);
  await page.rest(() => page.see("at.level.path") === "xcore");
  assert.deepEqual(
    [page.selection, labelOf(page)],
    [{ parts: [], nets: ["in", "a"] }, "in:1, a:2"],
  );
  // each knows its own level, and the others stay
  await page.go("");
  await click(page, "q", ctrl);
  await page.go("xcore.x3");
  await press(2);
  await page.rest(() => page.see("at.level.path") === "");
  assert.deepEqual([page.selection, labelOf(page)], [{ net: "q" }, "in:1, a:2 away, q:3"]);
});

it("a bus has the colours of those of its nets that are followed, one after the other along its wire", async (t) => {
  const page = await pageOf(t, CHIP);
  const bus = page.see("[...at.drawing.buses.keys()]")[0];
  const bands = () => page.$("sheet").querySelectorAll("#bands");
  assert.ok(bus, "there is a bus");
  // as a whole it is one net
  await click(page, bus);
  assert.deepEqual(
    [litOf(page)[bus], page.$("followed").textContent, bands().length],
    ["", `Following ${bus}`, 0],
  );
  await click(page, "q", ctrl);
  assert.deepEqual([litOf(page), bands().length], [{ [bus]: "", ...litOf(page), q: "hue-2" }, 0]);
  page.key("Escape");
  page.key("Escape");
  // two of its nets, from inside of a block
  await page.go("xb");
  await click(page, "d<0>");
  await click(page, "q", ctrl);
  await click(page, "d<2>", ctrl);
  assert.deepEqual(litOf(page), { "d<0>": "", q: "hue-2", "d<2>": "hue-3" });
  await page.go("");
  assert.deepEqual([litOf(page)[bus], litOf(page).q, bands().length], ["hues-1-3", "hue-2", 1]);
  assert.match(bands()[0].textContent, /\.hues-1-3 \{ --lit: url\(#hues-1-3\)/);
  // from afar the lines are thicker, and the colours on them longer; but not in a picture, which
  // has the drawing at its natural size
  const sizes = () =>
    [page.$("sheet"), page.see("canvas.whole().copy")].map((one) =>
      Number(
        one
          .querySelector("#bands > linearGradient")
          .getAttribute("gradientTransform")
          .match(/^scale\((.+)\)$/)[1],
      ),
    );
  page.see("canvas.zoom(0.1 / canvas.state().view.k)");
  const [far, picture] = sizes();
  assert.ok(far > 4, `${far}`);
  assert.equal(picture, 1);
  page.see("canvas.zoom(10)");
  assert.deepEqual(sizes(), [1, 1]);
  await page.go("xcore"); // (nothing of it is there)
  assert.equal(bands().length, 0);
});

// ------------------------------------------------------- what stays as it was

test("a bus and one of its nets beside it keep their colours, whatever else is followed", () => {
  const one = given(["d0 d1 d2", "d0"]);
  assert.equal(one.now, "2 1 1, 2");
  const two = given(["d0 d1 d2", "d0", "e"], one.hues);
  const three = given(["d0 d1 d2", "d0", "e", "f"], two.hues);
  assert.deepEqual([two.now, three.now], ["2 1 1, 2, 3", "2 1 1, 2, 3, 4"]);
  assert.deepEqual(
    ["d0 d1 d2", "d0"].map((net) => three.hues.get(Hues.entry(net.split(" ")))),
    [1, 2],
  );
});

it("the label has the colour of the bus beside its name, also when one of its nets has its own", async (t) => {
  const page = await pageOf(t, CHIP);
  const bus = page.see("[...at.drawing.buses.keys()]")[0];
  await page.go("xb");
  await click(page, "d<0>");
  await page.go("");
  page.key("Escape");
  page.see(`toggle({ net: ${JSON.stringify(bus)} })`);
  await page.rest();
  assert.equal(labelOf(page), `d<0>:1, ${bus}:2`);
});

it("one more net in a block that has only a part of a bus leaves the bus and the others followed", async (t) => {
  const page = await pageOf(
    t,
    CHIP.replace("c1 d<1> 0 1p", "xp d<0> d<1> part").replace(
      ".subckt source",
      ".subckt part p r\nr0 p 0 1k\nr1 r 0 1k\nr2 p s 1k\n.ends\n.subckt source",
    ),
  );
  const bus = page.see("[...at.drawing.buses.keys()]")[0];
  const names = () => page.see("at.followed.all.map(({ net }) => net)").join(" ");
  await click(page, bus);
  await click(page, "q", ctrl);
  await page.go("xp");
  await click(page, "s", ctrl);
  assert.equal(names(), `${bus} q s`);
});

it("Back does not follow again what is not followed any more", async (t) => {
  const page = await pageOf(t, CHIP);
  const names = () => page.see("at.followed.all.map(({ net }) => net)").join(" ");
  await page.go("xcore");
  await click(page, "a");
  await click(page, "in", ctrl);
  await page.go("");
  await click(page, "q", ctrl);
  await click(page, "in", ctrl);
  assert.equal(names(), "a q");
  page.see("COMMANDS.back()");
  await page.rest(() => page.see("at.level.path") === "xcore");
  assert.deepEqual([names(), page.selection], ["a q", { net: "a" }]);
});

it("a net that is not in the part that is drawn comes into it, from the label and with Ctrl+click in the panel", async (t) => {
  const page = await pageOf(t, CHIP);
  const isDrawn = (net) => page.see(`canvas.has("${net}")`);
  const part = async () => {
    page.see('pick({ parts: ["x1", "x2"], nets: [] })');
    await page.rest();
    page.see("showChosen()");
    await page.rest();
  };
  await page.go("xcore");
  await click(page, "out");
  await click(page, "a", ctrl);
  await part();
  assert.ok(!isDrawn("out") && isDrawn("a"));
  page
    .$("followed")
    .querySelectorAll(".net")
    .find((one) => one.textContent === "out")
    .click();
  await page.rest();
  assert.ok(isDrawn("out"));
  assert.deepEqual(
    [labelOf(page), ["x1", "x2"].every((name) => page.see(`canvas.hasPart("${name}")`))],
    ["out:1, a:2", true],
  );
  // the same with Ctrl+click
  page.see("showOnly()");
  await page.rest();
  page.see("stopFollowing()");
  await part();
  assert.ok(!isDrawn("out"));
  await page.see('toggleSoon({ net: "out" })');
  await page.rest();
  assert.ok(isDrawn("out") && "out" in litOf(page));
  assert.ok(["x1", "x2"].every((name) => page.see(`canvas.hasPart("${name}")`)));
});
