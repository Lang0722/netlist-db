// What the engine finds to be different in two versions of a netlist (src/view/changes.cc). It
// needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const assert = require("node:assert/strict");
const Words = require("../media/words");
const { it, asker } = require("./asker");

const PORTS = ["inp", "inn", "outp", "outn", "clk"];
// A netlist with cells, { name: [its lines] }
const textOf = (cells) =>
  `* a version\n.global vdd! gnd!\n${Object.entries(cells)
    .map(([name, lines]) => `.subckt ${name} ${PORTS.join(" ")}\n${lines.join("\n")}\n.ends\n`)
    .join("")}.model nch nmos\n.model pch pmos\n${Object.keys(cells)
    .map((name, k) => `x${k} a b c d e ${name}`)
    .join("\n")}\n.end\n`;
async function changesOf(t, was, now) {
  const [old, text] = [was, now].map((cells) =>
    typeof cells === "string" ? cells : textOf(cells),
  );
  const ask = await asker(t, { netlist: text, before: old });
  return ask("since", ask.file("netlist"), ask.file("before"));
}

// Circuits that are the same but for the names of their nets
it("another name of a net is no change of the circuit", async (t) => {
  let seed = 7;
  const chance = (n) => {
    seed = (seed * 1103515245 + 12345) % 2147483648;
    return Math.floor((seed / 2147483648) * n);
  };
  const one = (all) => all[chance(all.length)];
  const mixed = (all) =>
    all
      .map((what) => [chance(1e6), what])
      .sort((a, b) => a[0] - b[0])
      .map(([, what]) => what);
  const circuit = (n) => {
    const inner = Array.from({ length: 2 + chance(n >> 1) }, (_, k) => `net${k + 1}`);
    const all = [...inner, ...inner, ...PORTS, "vdd!", "gnd!"];
    const device = (k) => {
      const isP = chance(2) > 0;
      const rail = isP ? "vdd!" : "gnd!";
      return [
        `mm${k}`,
        one([...inner, "outp", "outn"]),
        one(all),
        chance(3) ? one([...inner, rail]) : rail,
        rail,
        `${isP ? "pch" : "nch"} l=30e-9 w=${1 + chance(3)}e-6 m=1`,
      ];
    };
    return {
      inner,
      rows: Array.from({ length: n }, (_, k) =>
        chance(10) < 7 ? device(k) : [`c${k}`, one(all), one(inner), `${1 + chance(2)}e-15`],
      ),
    };
  };
  const pinsOf = ([name]) => (/^m/.test(name) ? 4 : 2);
  const HOW = {
    "names of their own": (nets) => nets.map((_, k) => `fresh${k}`),
    "a net has the name that another one had": (nets) => nets.map((_, k) => nets[k + 1] || "fresh"),
    "names go round": (nets) => nets.map((_, k) => nets[k + 1] || nets[0]),
  };
  const renamed = ({ inner, rows }, how) => {
    const nets = mixed(inner).slice(0, chance(2) ? inner.length : 1 + chance(3));
    const names = new Map(HOW[how](nets).map((to, k) => [nets[k], to]));
    return rows.map((row) =>
      row.map((word, k) => (k && k <= pinsOf(row) && names.get(word)) || word),
    );
  };
  const turned = (row) => {
    const other = pinsOf(row) - 1 || 1;
    const end = pinsOf(row) === 4 ? other : 2;
    return chance(3) ? row : row.map((word, k) => (k === 1 ? row[end] : k === end ? row[1] : word));
  };
  const [was, now] = [{}, {}];
  for (let k = 0; k < 240; k++) {
    const how = Object.keys(HOW)[k % 3];
    const isTurned = k % 4 === 3;
    const own = circuit(isTurned ? 60 + chance(60) : 4 + chance(40));
    const rows = renamed(own, how);
    // (in a cell of a few devices with drain and source exchanged as well there can be more than
    // one answer)
    const name = `cell${k}`;
    was[name] = own.rows.map((row) => row.join(" "));
    now[name] = (isTurned ? rows.map(turned) : k % 4 === 1 ? mixed(rows) : rows).map((row) =>
      row.join(" "),
    );
  }
  const { cells, same, error } = await changesOf(t, was, now);
  assert.equal(error, undefined);
  assert.deepEqual(
    cells.map(
      ({ cell, rows }) =>
        `${cell}, ${Object.keys(HOW)[Number(cell.slice(4)) % 3]}: ${rows.map(({ is, element }) => `${is} ${element}`)}`,
    ),
    [],
  );
  assert.ok(same >= 240, `${same}`);
});

it("a pin on another net, when nets have other names as well", async (t) => {
  const now = [
    "mm0 tail inp gnd! gnd! nch l=30e-9 w=1e-6 m=1",
    "mm1 outn inn tail gnd! nch l=30e-9 w=1e-6 m=1",
    "mm2 outp clk net1 gnd! nch l=30e-9 w=2e-6 m=1",
    "mm3 net1 inp gnd! gnd! nch l=30e-9 w=5e-6 m=1",
    "c0 tail gnd! 1e-15",
  ];
  const was = [
    "mm0 net1 inp gnd! gnd! nch l=30e-9 w=1e-6 m=1",
    "mm1 outn inn net1 gnd! nch l=30e-9 w=1e-6 m=1",
    "mm2 outp clk net1 gnd! nch l=30e-9 w=2e-6 m=1",
    "c0 net1 gnd! 1e-15",
    "c1 net4 gnd! 1e-15",
  ];
  const {
    cells: [{ rows, nets }],
  } = await changesOf(t, { amp: was }, { amp: now });
  const mm2 = rows.find(({ element }) => element === "mm2");
  assert.deepEqual(rows.map(({ is, element }) => `${is} ${element}`).sort(), [
    "changed mm2",
    "gone c1",
    "new mm3",
  ]);
  assert.deepEqual(
    [mm2.pins, nets],
    [
      [["s", "net1", "net1", "tail"]],
      [
        ["", "", "net1"],
        ["", "net1", "tail"],
        ["", "net4", ""],
      ],
    ],
  ); // (both are net1, and it is not the same net)
  assert.deepEqual(Words.changes(mm2), [["Source", "net1 (now tail)", "net1"]]);
});

it("a device that has other values keeps its name, also when a new one is like it was", async (t) => {
  const mos = (name, w, more = "nch") => `${name} outp clk tail gnd! ${more} l=30e-9 w=${w}e-6 m=1`;
  const rest = [
    "mm0 tail inp gnd! gnd! nch l=30e-9 w=9e-6 m=1",
    "mm1 outn inn tail gnd! nch l=30e-9 w=9e-6 m=1",
  ];
  const said = async (was, now) =>
    (await changesOf(t, { amp: [...rest, ...was] }, { amp: [...rest, ...now] })).cells
      .flatMap(({ rows }) =>
        rows.map(({ is, element, was: old }) => [is, old, element].filter(Boolean).join(" ")),
      )
      .sort();
  assert.deepEqual(await said([mos("mm20", 2)], [mos("mm20", 3), mos("mm21", 2)]), [
    "changed mm20",
    "new mm21",
  ]);
  assert.deepEqual(await said([mos("mm20", 2), mos("mm21", 4)], [mos("mm20", 4)]), [
    "changed mm20",
    "gone mm21",
  ]);
  assert.deepEqual(await said([mos("mm20", 2)], [mos("mm20", 2, "pch"), mos("mm21", 2)]), [
    "changed mm20",
    "new mm21",
  ]);
  // without one of its old name it has got another one
  assert.deepEqual(await said([mos("mm20", 2)], [mos("mm22", 3), mos("mm21", 2)]), [
    "new mm22",
    "renamed mm20 mm21",
  ]);
  // the netlister has given new numbers to all: then it is not the names that tell which one it is
  const chain = (numbers) =>
    numbers.map(
      (k, n) =>
        `mm${3 + k} ${n ? `n${n}` : "outp"} clk n${n + 1} gnd! nch l=30e-9 w=${n + 1}e-6 m=1`,
    );
  assert.deepEqual(
    await said(chain([0, 1, 2, 3, 4, 5]), chain([1, 2, 3, 4, 5, 6]).slice(0, 6)),
    [0, 1, 2, 3, 4, 5].map((k) => `renamed mm${3 + k} mm${4 + k}`),
  );
});

it("a cell gets other pins: the same is told of them in the cell and where it is used", async (t) => {
  const text = ([ports, nets]) =>
    `* a version\n.subckt amp ${ports}\nr1 b c 1k\n.ends\nx1 ${nets} amp\n${[1, 2, 3, 4, 5].map((k) => `r${k} n${k} 0 ${k}k\n`).join("")}.end\n`;
  for (const [was, now, ports, pins] of [
    // as many as before: one that has another name now is still the same pin, when it stands in its
    // place
    [["a b c", "n1 n2 n3"], ["q b c", "n4 n2 n3"], [[], [], [["", "a", "q"]]], [["q", "n1", "n4"]]],
    [
      ["a b c", "n1 n2 n3"],
      ["b c q", "n2 n3 n4"],
      [["q"], ["a"], undefined],
      [
        ["q", "", "n4"],
        ["a", "n1", ""],
      ],
    ],
    // more or less of them: then no place tells anything
    [
      ["a b c", "n1 n2 n3"],
      ["q b c r", "n4 n2 n3 n5"],
      [["q", "r"], ["a"], undefined],
      [
        ["q", "", "n4"],
        ["r", "", "n5"],
        ["a", "n1", ""],
      ],
    ],
    [
      ["a b c d", "n1 n2 n3 n4"],
      ["q b c", "n5 n2 n3"],
      [["q"], ["a", "d"], undefined],
      [
        ["q", "", "n5"],
        ["a", "n1", ""],
        ["d", "n4", ""],
      ],
    ],
    // the line has not as many nets as the cell has pins, so nobody knows their names
    [["n2 b c", "n1 n2 n3"], ["n2 b c", "n1 n2 n3 n4"], undefined, [["n4", "", "n4"]]],
  ]) {
    const { cells } = await changesOf(t, text(was), text(now));
    const { ports: own } = cells.find(({ cell }) => cell === "amp") || {};
    const x1 = cells.flatMap(({ rows }) => rows).find(({ element }) => element === "x1");
    assert.deepEqual([own && [own.new, own.gone, own.renamed], x1.pins], [ports, pins], now.join());
  }
});

it("an element that is new or gone is told with its nets, and a block with many pins is not", async (t) => {
  const pins = (n) => Array.from({ length: n }, (_, k) => `p${k}`).join(" ");
  const cells = `.subckt small ${pins(8)}\nr1 p0 p1 1k\n.ends\n.subckt large ${pins(9)}\nr1 p0 p1 1k\n.ends\n`;
  const text = (lines) =>
    `* a version\n${cells}.model nch nmos\nv1 a 0 1\nr1 a b 1k\nxs ${pins(8)} small\nxl ${pins(9)} large\n${lines.join("\n")}\n.end\n`;
  const {
    cells: [{ rows }],
  } = await changesOf(
    t,
    text(["cold out 0 1p", "m1 a b 0 0 nch w=1u l=1u"]),
    text(["rnew b out 5k", `xs2 ${pins(8)} small`, `xl2 ${pins(9)} large`]),
  );
  const on = Object.fromEntries(
    rows.map((row) => [`${row.is} ${row.element}`, row.on && row.on.map((both) => both.join("="))]),
  );
  assert.deepEqual(on, {
    "gone cold": ["1=out", "2=0"],
    "gone m1": ["d=a", "g=b", "s=0", "b=0"],
    "new rnew": ["1=b", "2=out"],
    "new xs2": pins(8)
      .split(" ")
      .map((pin) => `${pin}=${pin}`),
    "new xl2": undefined,
  });
});

it("the netlist as its files were before is kept, and answers questions, until another one takes its place", async (t) => {
  const old = ".subckt amp in out\nm1 out in 0 0 nch w=1u l=1u\n.ends\n";
  const now = old.replace("w=1u", "w=2u");
  const deck = "* a deck\n.include 'amp.inc'\n.model nch nmos\nx1 a b amp\nr1 a b 1k\n.end\n";
  const ask = await asker(t, {
    "deck.sp": deck,
    "amp.inc": now,
    "amp.was": old,
    "deck.was": deck.replace("r1 a b 1k", "r1 a b 2k"),
    "other.sp": deck.replace("x1", "xother"),
  });
  const width = async (...of) =>
    (await ask(...of, "children", "x1")).elements.map(({ params, given }) =>
      Words.number({ ...params, ...given }.w),
    );
  const isOpen = () => ask("was", "children", "").then(({ error }) => !error);
  assert.equal(await isOpen(), false);
  const one = await ask("before", ask.file("amp.inc"), ask.file("amp.was"));
  assert.deepEqual(
    one.cells.map(({ cell, rows }) => [cell, rows.map((row) => Words.changes(row))]),
    [["amp", [[["Width", "1 µm", "2 µm"]]]]],
  );
  assert.deepEqual([await width("was"), await width()], [[1e-6], [2e-6]]);
  const both = await ask(
    "before",
    ask.file("deck.sp"),
    ask.file("deck.was"),
    ask.file("amp.inc"),
    ask.file("amp.was"),
  );
  assert.deepEqual(both.cells.map(({ cell }) => cell).sort(), ["", "amp"]);
  assert.equal((await ask("compare", ask.file("other.sp"))).cells.length, 1);
  assert.deepEqual(
    (await ask("was", "children", "")).elements.map(({ name }) => name),
    ["xother", "r1"],
  );
  // (then it needs no memory)
  assert.deepEqual([await ask("compare"), await isOpen()], [{}, false]);
});

it("how much is different inside of a cell, also far below and in a cell with other parameters, each change once", async (t) => {
  const text = ({
    inv = "w=1u",
    buf = "1k",
    top = "1p",
    layout = "ad=1p",
    names = "x2",
    extra = "",
  }) => `* a version\n.model nch nmos\n.subckt inv a y\nm1 y a 0 0 nch ${inv} l=0.1u\nm2 y a 0 0 nch w=1u l=0.1u ${layout}\n.ends
.subckt buf a y w=1u${extra}\nx1 a n inv\n${names} n y inv\nr1 y 0 ${buf}\n.ends\n.subckt pair a y\nx1 a n buf w=2u\nx2 n y buf w=3u\nx3 a y inv\n.ends\n.subckt idle a y\nr1 a y 1k\n.ends\nx1 in out pair\nx2 in out idle\nc1 out 0 ${top}\n.end\n`;
  const answer = await changesOf(
    t,
    text({}),
    text({ inv: "w=2u", buf: "2k", top: "3p", layout: "ad=2p", names: "xlast" }),
  );
  const real = Object.fromEntries(answer.cells.map((one) => [one.cell, [one.real, one.count]]));
  assert.deepEqual(answer.inside, { pair: 2, buf: 2, inv: 1 });
  // (not another name, nor other values of the layout)
  assert.deepEqual(real, { "": [1, 1], buf: [1, 2], inv: [1, 2] });
  // the cell itself: one change, whatever is different in it
  const {
    inside,
    cells: [{ real: itself, count }],
  } = await changesOf(t, text({}), text({ extra: " l=2u k=3" }));
  assert.deepEqual([inside, itself, count], [{ pair: 1, buf: 1 }, 1, 0]);
  assert.deepEqual((await changesOf(t, text({}), text({ names: "xlast" }))).inside, {});
});

// The PDK can be another one in the other version, with thousands of parameters that are different.
// But the library that the person writes belongs to the netlist
it("what is in a .lib section counts only if the person writes that file", async (t) => {
  const own = (gain, vth) =>
    `.lib slow\n.param gain=${gain}\n.model nch nmos vth0=${vth}\n.lib 'own.lib' more\n.endl\n.lib more\n.param load=1p\n.endl\n.lib fast\n.param gain=7\n.endl\n`;
  const top = "* top\n.include 'parts.inc'\n.lib 'own.lib' slow\nR1 a 0 gain\nV1 a 0 1\n.end\n";
  const ask = await asker(t, {
    "top.sp": top,
    "parts.inc": ".param more=1\n",
    "own.lib": own(1, 0.5),
    "was.lib": own(3, 0.45).replace("1p", "2p").replace("=7", "=9"),
    "was.sp": top.replace("slow", "fast"),
    "was.inc": ".param more=2\n",
  });
  const { file } = ask;
  const what = ({ params, lines }) => [params, lines];
  assert.deepEqual(what(await ask("since", file("own.lib"), file("was.lib"))), [
    [
      ["gain", "3", "1"],
      ["load", "2p", "1p"],
      ["model nch vth0", "0.45", "0.5"],
    ],
    [],
  ]);
  assert.deepEqual(what(await ask("propose", file("own.lib"), file("was.lib"))), [
    [
      ["gain", "1", "3"],
      ["load", "1p", "2p"],
      ["model nch vth0", "0.5", "0.45"],
    ],
    [],
  ]);
  // the other files are as they are: so nothing is told of the library but that the netlist takes
  // another section
  assert.deepEqual(what(await ask("since", file("parts.inc"), file("was.inc"))), [
    [["more", "2", "1"]],
    [],
  ]);
  assert.deepEqual(what(await ask("since", file("top.sp"), file("was.sp"))), [
    [],
    [[".lib own.lib fast", ".lib own.lib slow"]],
  ]);
  assert.deepEqual(what(await ask("compare", file("was.sp"))), [
    [],
    [[".lib own.lib fast", ".lib own.lib slow"]],
  ]);
});
