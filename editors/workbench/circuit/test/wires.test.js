// Random changes of the wires of a schematic. What Virtuoso finds connected after them has to be
// what was wanted, and nothing else.
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const { bare, isMade } = require("../names");
const { valueOf, written } = require("../virtuoso");
const { Sheet, Refusal } = require("../wires");
const { Cadence } = require("./cadence");
const { samples, calls } = require("./library");

const skill = fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8");
const read = (v, cell) =>
  Object.fromEntries(
    valueOf(v.ask(`CwbRead("comp_lib" "${cell}" "schematic" nil nil t 'hspiceD)`)),
  );
const isSupply = (name) => /^(GND|VDD)/.test(name); // (they go with the last device on them)
// The pins on each net
function nets(look) {
  const all = new Map();
  const add = (net, pin) => {
    const own = bare(net);
    if (own) all.set(own, [...(all.get(own) || []), pin]);
  };
  for (const [name, , , , , , , , , pins] of look.parts || []) {
    for (const [pin, net] of pins) add(net, `${name}.${pin}`);
  }
  for (const [name, net] of look.ports || []) add(net, `port ${name}`);
  return all;
}
const groups = (all) =>
  [...all.values()]
    .map((pins) => [...pins].filter((pin) => !isSupply(pin)).sort())
    .filter((pins) => pins.length > 1)
    .map((pins) => pins.join(" "))
    .sort();

const NEW = {
  lib: "tech",
  cell: "nch",
  view: "symbol",
  box: [
    [-4, -44],
    [110, 44],
  ],
  body: [
    [0, -40],
    [40, 40],
  ],
  pins: [
    [
      "D",
      null,
      [
        [36, 36],
        [44, 44],
      ],
    ],
    [
      "G",
      null,
      [
        [-4, -4],
        [4, 4],
      ],
    ],
    [
      "S",
      null,
      [
        [36, -44],
        [44, -36],
      ],
    ],
    [
      "B",
      null,
      [
        [36, -4],
        [44, 4],
      ],
    ],
  ],
};

for (const [labelsFollow, isRepeated] of [
  [true, true],
  [false, true],
  [true, false],
  [false, false],
]) {
  test(`random changes; labels ${labelsFollow ? "go" : "stay"} when their wire goes, nets of I1<0:1> are told as ${isRepeated ? "<*2>a" : "a"}`, () => {
    let seed = 5;
    let done = 0;
    const chance = (n) => {
      seed = (seed * 1103515245 + 12345) % 2147483648;
      return Math.floor((seed / 2147483648) * n);
    };
    const one = (all) => all[chance(all.length)];
    const refused = new Set();
    for (let round = 0; round < 90; round++) {
      const v = calls(new Cadence(samples(), { labelsFollow, isRepeated }));
      const cell = ["strongarm", "inv", "tb_comp"][round % 3];
      const said = [];
      v.ask(skill);
      const look = read(v, cell);
      const sheet = new Sheet(look);
      const want = new Map([...nets(look)].map(([net, all]) => [net, new Set(all)]));
      assert.equal(sheet.unclear.size, 0, cell);
      const put = (net, pin) => want.set(net, new Set([...(want.get(net) || []), pin]));
      for (let k = 0; k < 1 + chance(5); k++) {
        const parts = sheet.parts.filter(({ name }) => !isSupply(name));
        if (!parts.length) break;
        const names = [...want.keys(), "fresh"];
        const part = one(parts);
        const pin = one(part.pins);
        const net = one(names);
        const what = chance(5);
        try {
          if (what === 0) {
            if (/^NEW/.test(part.name)) continue; // (no plan takes away what it has made)
            sheet.remove(part);
            for (const all of want.values()) {
              for (const other of [...all]) {
                if (other.startsWith(`${part.name}.`)) all.delete(other);
              }
            }
            said.push(`without ${part.name}`);
          } else if (what === 1) {
            const own = Object.fromEntries(["D", "G", "S", "B"].map((name) => [name, one(names)]));
            sheet.add(`NEW${k}`, NEW, own, part);
            for (const [name, other] of Object.entries(own)) put(other, `NEW${k}.${name}`);
            said.push(`new ${JSON.stringify(own)}`);
          } else if (pin.net !== net) {
            const was = pin.net;
            sheet.connect(pin, net);
            if (was) want.get(was).delete(`${part.name}.${pin.name}`);
            put(net, `${part.name}.${pin.name}`);
            said.push(`${part.name}.${pin.name} ${was} -> ${net}`);
          }
          done++;
        } catch (e) {
          if (!(e instanceof Refusal)) throw e;
          refused.add(e.message);
        }
      }
      if (!sheet.steps.length) continue;
      const answer = Object.fromEntries(
        valueOf(v.ask(`CwbChange("comp_lib" "${cell}" "schematic" '${written(sheet.steps)} nil)`)),
      );
      const after = read(v, cell);
      const now = nets(after);
      const about = `round ${round}, ${cell}: ${said.join("; ")}`;
      assert.equal(answer.state, "changed", about);
      assert.deepEqual(groups(now), groups(want), about);
      for (const [net, pins] of want) {
        if (!isMade(net) && [...pins].some((pin) => !isSupply(pin))) {
          assert.ok(now.has(net), `${about}: the name ${net} is lost`);
        }
      }
      assert.equal(new Sheet(after).unclear.size, 0, about); // (the next change can be made, too)
    }
    assert.ok(done > 150, `${done} changes`);
    for (const why of refused) {
      assert.match(
        why,
        /^(it is a (pin|wire) of a bus|it lies directly on .+|there is no room for a wire at .+|the wires of .+ are in the way)$/,
      );
    }
  });
}

// A place is found with squares, in which everything is once. So whatever has changed in the
// meantime, that has to be all that is there
test("what is near a place, and where there is room, also after changes", () => {
  let seed = 11;
  let found = 0;
  const chance = (n) => {
    seed = (seed * 1103515245 + 12345) % 2147483648;
    return Math.floor((seed / 2147483648) * n);
  };
  const on = (span) => 10 * (chance(2 * span) - span);
  const at = () => [on(400), on(400)];
  const isOver = ([[a, b], [c, d]], [[x, y], [u, v]]) => a < u && c > x && b < v && d > y;
  const wider = ([[a, b], [c, d]], by) => [
    [a - by, b - by],
    [c + by, d + by],
  ];
  const boxOf = (points) =>
    [0, 1].map((end) =>
      [0, 1].map((k) => Math[end ? "max" : "min"](...points.map((one) => one[k]))),
    );
  const moved = (box, [x, y]) => box.map(([a, b]) => [a + x, b + y]);
  const fresh = () => {
    const points = [at()];
    for (let k = 0; k <= chance(3); k++) {
      points.push(k % 2 ? [on(400), points[k][1]] : [points[k][0], on(400)]);
    }
    return points;
  };
  for (let round = 0; round < 40; round++) {
    const parts = Array.from({ length: 1 + chance(80) }, (_, k) => {
      const place = at();
      return [
        `M${k}`,
        "tech",
        "nch",
        "symbol",
        place,
        "R0",
        1,
        moved(NEW.box, place),
        moved(NEW.body, place),
        NEW.pins.map(([pin, , box]) => [pin, `n${chance(30)}`, moved(box, place)]),
      ];
    });
    const wires = Array.from({ length: chance(90) }, () => [fresh(), `n${chance(30)}`, false]);
    const labels = wires.map(([[place], net], k) => [
      net,
      place,
      "lowerLeft",
      chance(2) ? "R0" : "R90",
      0.0625,
      k,
    ]);
    const ports = [
      [
        "in",
        "in",
        1,
        moved(
          [
            [-4, -4],
            [4, 4],
          ],
          at(),
        ),
      ],
    ];
    const sheet = new Sheet({ unit: 160, parts, wires, labels, ports, isFixed: true });
    for (let k = 0; k < 8; k++) {
      // all that is known by its box, with and without the squares
      const box = boxOf(
        [at(), at()].map(([x, y], n) => (n || chance(4) ? [x, y] : [x / 9, y / 9])),
      );
      const far = chance(300);
      const isHere = (one) => isOver(wider(box, far), wider(one, 1));
      const { parts: some, wires: lines, pins, labels: texts } = sheet.near(box, far);
      const set = (all) => new Set(all);
      assert.deepEqual(
        set(some),
        set(sheet.parts.filter((one) => isHere(boxOf([...one.box, ...one.body])))),
      );
      assert.deepEqual(
        set(lines),
        set(
          sheet.wires.filter(({ points }) =>
            points.slice(1).some((end, n) => isHere(boxOf([points[n], end]))),
          ),
        ),
      );
      assert.deepEqual(
        [set(pins), set(texts)],
        [
          set(sheet.pins().filter(({ boxes }) => boxes.some(isHere))),
          set(sheet.labels.filter((one) => isHere(sheet.covers(one.text, one)))),
        ],
      );
      found += some.length + lines.length;
      // one more, and some of them less
      const beside = sheet.parts[chance(sheet.parts.length)];
      const before = [...sheet.parts];
      const lined = sheet.wires.flatMap(({ points }) =>
        points.slice(1).map((end, n) => boxOf([points[n], end])),
      );
      const part = sheet.put(`NEW${k}`, NEW, { D: "a", G: "a_long_name", S: "b", B: "b" }, beside);
      assert.ok(
        !before.some((one) => isOver(part.box, boxOf([...one.box, ...one.body]))) &&
          !lined.some((one) => isOver(part.box, wider(one, 1))),
        `${part.at}`,
      );
      for (const pin of part.pins) {
        try {
          sheet.stub(pin, pin.net);
        } catch (e) {
          if (!(e instanceof Refusal)) throw e;
        }
      }
      if (chance(3) === 0 && sheet.wires.length) sheet.cut(sheet.wires[chance(sheet.wires.length)]);
    }
  }
  assert.ok(found > 2000, `${found}`);
});
