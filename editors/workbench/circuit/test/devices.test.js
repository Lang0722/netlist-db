// What the engine takes for a device of a PDK, and how it calls its pins (src/view/devices.cc,
// src/view/kinds.cc). It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const assert = require("node:assert/strict");
const Words = require("../media/words");
const { it, asker } = require("./asker");

// Asks about a netlist, and about what is different from the ones before it
async function versions(t, ...texts) {
  const ask = await asker(
    t,
    Object.fromEntries(
      texts.map((text, k) => [`version${k}.sp`, `* a netlist\n${text}.model nch nmos\n.end\n`]),
    ),
  );
  return {
    ask,
    since: (k = 0) => ask("since", ask.file("version0.sp"), ask.file(`version${k + 1}.sp`)),
  };
}
const names = ({ pins }) => pins.map(([name]) => name).join(" ");
// The devices of the first level: `{ x1: "nmos" }`; "block" for a block
const kindsOf = ({ elements }) =>
  Object.fromEntries(
    elements.map((one) => [
      one.name,
      one.device ||
        (one.kind === "mosfet"
          ? `${one.polarity}mos`
          : one.kind === "instance"
            ? "block"
            : one.kind),
    ]),
  );

// Text that a foundry has encrypted. Read as a netlist it would end cells, open formulas and define
// things
const SECRET = ".prot freelib\n{x'(9=.subckt \n+ ')}\nM1 ;{ '=(\n.ends\nx7\"#[ w='\n.unprot\n";
const SIZE = "w=1u l=30n nf=2 m=1";
const BODY = (name, more = "") => `m0 d g s b ${name}_core w=w l=l nf=nf m=m\n${more}`;
const cell = (name, inside, ports = "d g s b") =>
  `.subckt ${name} ${ports} ${SIZE}\n${inside}.ends ${name}\n`;
const WAYS = {
  "the file of the foundry is not there": () => "",
  "protected, but not encrypted": (name, type) =>
    `.protect\n${cell(name, BODY(name, `.model ${name}_core ${type}mos level=54\n`))}.unprotect\n`,
  "the model is encrypted": (name) => cell(name, BODY(name)) + SECRET,
  "the inside of the cell is encrypted": (name) => cell(name, SECRET),
  "all of the cell is encrypted": () => SECRET,
  "ports with numbers": (name) => cell(name, `m0 1 2 3 4 ${name}_core w=w l=l\n`, "1 2 3 4"),
  "with its parasitics": (name) =>
    cell(
      name,
      `m0 d1 g1 s1 b ${name}_core w=w l=l\nrd d d1 1\nrg g g1 5\nrs s s1 1\ndb b d1 ndio area=1p\ncgd g1 d1 1f\n`,
    ),
  "a cell in the cell": (name) =>
    `.subckt ${name}_in d g s b ${SIZE}\nm0 d g s b ${name}_core w=w l=l\n.ends\n${cell(name, `x0 d g1 s b ${name}_in w=w l=l\nxr g g1 rgate\n`)}`,
};

for (const [way, text] of Object.entries(WAYS)) {
  it(`a transistor of a PDK is drawn as one: ${way}`, async (t) => {
    const { ask } = await versions(
      t,
      `${text("nlvt_ckt", "n")}${text("plvt_ckt", "p")}.subckt inv in out vdd vss\nxmn out in vss vss nlvt_ckt w=2u l=60n nf=4 m=1\nxmp out in vdd vdd plvt_ckt w=4u l=60n nf=4 m=1\n.ends\nx1 a z vdd 0 inv\nv1 vdd 0 1\n`,
    );
    const { elements } = await ask("children", "x1");
    const cells = await ask("cells");
    assert.deepEqual(
      elements.map((one) => [
        one.device,
        names(one),
        Number(Words.number({ ...one.params, ...one.given }.w)).toPrecision(3),
      ]),
      [
        ["nmos", "d g s b", "0.00000200"],
        ["pmos", "d g s b", "0.00000400"],
      ].map((one) => (way === "ports with numbers" ? [one[0], "1 2 3 4", one[2]] : one)),
    );
    assert.deepEqual(
      cells.filter((one) => !one.device).map((one) => one.cell),
      ["inv"],
    ); // (the others are not in the list of blocks)
  });
}

it("which names are those of transistors: of cells that the netlist does not have", async (t) => {
  const kinds = {
    nmos: [
      "nch_mac",
      "nch_lvt_mac",
      "n33_ckt",
      "n12ll_ckt",
      "nsvt",
      "n_18_mm",
      "nmos_rf",
      "nhvt18",
      "sky130_fd_pr__nfet_01v8",
      "lvtnfet",
      "dnfet",
      "mn",
      "n",
    ],
    pmos: [
      "pch_mac",
      "p33_ckt",
      "plvt_ckt",
      "P_18_G2",
      "pulvtll",
      "pmosfet_5v",
      "sky130_fd_pr__pfet_g5v0",
      "io_p",
      "pvtp_ckt",
    ],
    other: [
      "ncap_25",
      "nmoscap_18",
      "nmosvar",
      "nwell_res",
      "npolyf_u",
      "ppolyf_u_1k",
      "pdiffr",
      "ndio_mac",
      "ptap",
      "njfet",
      "npn13g2",
      "pnp_5",
      "nand2",
      "por",
      "bandgap",
    ],
  };
  const all = Object.entries(kinds).flatMap(([kind, list]) => list.map((name) => [kind, name]));
  const { ask } = await versions(
    t,
    all.map(([, name], k) => `x${k} d${k} g${k} s${k} 0 ${name} w=1u l=60n\n`).join(""),
  );
  const found = kindsOf(await ask("children", ""));
  assert.deepEqual(
    all.map(([, name], k) => [/mos$/.test(found[`x${k}`]) ? found[`x${k}`] : "other", name]),
    all,
  );
});

it("the name alone does not make a transistor: without a size, with other pins, or with something else inside", async (t) => {
  const { ask } = await versions(
    t,
    `.subckt nsw in en out vss\nm1 in en out vss nch w=1u l=1u\n.ends
.subckt nmos_amp out in vss sub\nm1 out in vss sub nch w=1u l=1u\nr1 vdd out 10k\n.ends
.subckt nstack d g s b w=1u l=1u\nm1 d g x b nch w=w l=l\nm2 x g s b nch w=w l=l\n.ends
.subckt nfilter a b c d w=1u l=1u\nr1 a b 1k\nc1 b c 1p\nr2 c d 1k\n.ends
.subckt nbias a b c d w=1u l=1u\nx1 a b c d pll\n.ends
.subckt nlvt_other b d g s w=1u l=1u\n.ends
xa a b c 0 nsw\nxb a b c 0 nmos_amp\nxc a b c 0 nstack\nxd a b c 0 nfilter\nxe a b c 0 nbias\nxf a b c 0 nlvt_other\nxg a b c 0 nctl\nxh a b c d e f 0 nmos_7 w=1u l=1u\nvdd vdd 0 1\n`,
  );
  assert.deepEqual(kindsOf(await ask("children", "")), {
    xa: "block",
    xb: "block",
    xc: "block",
    xd: "block",
    xe: "block",
    xf: "block",
    xg: "block",
    xh: "block",
    vdd: "vsource",
  });
});

it("an NMOS or a PMOS: the card of the model tells it, else the name, else the supplies that the bulks are on", async (t) => {
  const { ask } = await versions(
    t,
    `.model nice pmos\n.model lvt.1 pmos\n.model lvt.2 pmos
m1 a b vdd vdd nice w=1u l=1u\nm2 a b vdd vdd lvt w=1u l=1u\nm3 a b vdd vdd hvtpfet w=1u l=1u\nm4 a b 0 0 plvt w=1u l=1u\nm5 a b vdd vdd io18 w=1u l=1u\nm6 a b 0 0 io12 w=1u l=1u
.subckt thick d g s b w=1u l=1u\n${SECRET}.ends
.subckt core d g s b w=1u l=1u\nm0 d g s b inner w=w l=l\n.model inner pmos\n.ends
.subckt n_in_name d g s b w=1u l=1u\nx0 d g s b core w=w l=l\n.ends
x1 a b vdd vdd thick w=1u l=1u\nx2 a b vdd vdd n_in_name w=1u l=1u\nvdd vdd 0 1\n`,
  );
  assert.deepEqual(kindsOf(await ask("children", "")), {
    m1: "pmos",
    m2: "pmos",
    m3: "pmos",
    m4: "pmos",
    m5: "pmos",
    m6: "nmos",
    x1: "pmos",
    x2: "pmos",
    vdd: "vsource",
  });
});

it("the wells around an RF transistor are pins after the bulk: they do not make it a block", async (t) => {
  const { ask } = await versions(
    t,
    "xm1 d g s 0 vdd 0 nmos_rf_6t wr=2u lr=60n nr=16\nvdd vdd 0 1\nvg g 0 1\nvd d 0 1\nvs s 0 0\n",
  );
  const { elements } = await ask("children", "");
  const { rows } = await ask("checks");
  const xm1 = elements.find((one) => one.name === "xm1");
  assert.deepEqual([xm1.device, names(xm1)], ["nmos", "d g s b n5 n6"]);
  assert.deepEqual(
    rows.filter((one) => one.element === "xm1"),
    [],
  );
});

// A PDK can have hundreds of such parts, and what is missing can be in one of them
it("the checks say once for each file that a part of it is encrypted, and that something missing can be in it", async (t) => {
  const { ask } = await versions(t, `${SECRET.repeat(3)}x1 a b nowhere\nv1 a 0 1\nr1 b 0 1\n`);
  const { rows, errors } = await ask("checks");
  assert.deepEqual(
    rows.map((one) => [one.level, one.title]),
    [
      ["warning", "The cell nowhere is missing"],
      ["note", "The file version0.sp has encrypted text"],
    ],
  );
  assert.match(rows[0].more, /or only in its encrypted text/);
  assert.equal(errors, 0);
});

it("an X line whose cell is not in the netlist: the pins of a transistor have their names, those of a block have numbers", async (t) => {
  const { ask, since } = await versions(
    t,
    "x1 a b c 0 nch_mac l=30n w=1u\nx2 a b c npn_5\nx3 a b ndio_mac\nx4 a b c 0 amp\n",
    "x1 a b 0 0 nch_mac l=30n w=1u\nx2 a b 0 npn_5\nx3 a 0 ndio_mac\nx4 a b 0 0 amp\n",
  );
  const { elements } = await ask("children", "");
  const { ends } = await ask("net", "", "c", 9);
  const {
    cells: [{ rows }],
  } = await since();
  assert.deepEqual(
    elements.map((one) => [one.name, one.device, names(one)]),
    [
      ["x1", "nmos", "d g s b"],
      ["x2", "npn", "c b e"],
      ["x3", "diode", "p n"],
      ["x4", undefined, "n1 n2 n3 n4"],
    ],
  );
  // the same names everywhere: on a net, and in what is different
  assert.deepEqual(
    Object.values(ends)
      .flat()
      .map(({ name, pin }) => `${name} ${pin}`)
      .sort(),
    ["x1 s", "x2 e", "x4 n3"],
  );
  assert.deepEqual(
    rows.flatMap(({ element, pins }) => pins.map(([pin]) => `${element} ${pin}`)).sort(),
    ["x1 s", "x2 e", "x3 n", "x4 n3"],
  );
});

it("a transistor whose cell joins its source and its bulk is one all the same", async (t) => {
  const { ask } = await versions(
    t,
    ".subckt nch_unit d g s b\nm0 d g s b nch w=1u l=1u\n.connect s b\n.ends\nx1 a b c c nch_unit\n",
  );
  const {
    elements: [x1],
  } = await ask("children", "");
  assert.deepEqual([x1.device, names(x1)], ["nmos", "d g s b"]);
});

// The cells of a kit and those that a designer has made around one transistor. (Virtuoso can write
// the pins in the order of the alphabet)
it("a cell with one transistor is a device when its pins are in the order of an M line, and a block when they are not", async (t) => {
  const text = (ports, nets) =>
    `.subckt nch_unit ${ports} w=1u l=1u\nm0 ${/drain/.test(ports) ? ports : "d g s b"} nch w=w l=l\n.ends\n.subckt amp in out\nx1 ${nets} nch_unit\nr1 vdd out 1k\n.ends\nx0 a z amp\nv1 vdd 0 1\nv2 a 0 1\n`;
  for (const [ports, nets, other, device] of [
    ["d g s b", "out in 0 0", "0 in out 0", "nmos"],
    ["drain gate source bulk", "out in 0 0", "0 in out 0", "nmos"],
    ["b d g s", "0 out in 0", "0 0 in out"],
    ["g d s b", "in out 0 0", "in 0 out 0"],
    ["s g d b", "0 in out 0", "out in 0 0"],
  ]) {
    const { ask, since } = await versions(
      t,
      text(ports, nets),
      text(ports, other),
      text(ports, nets.replace("in", "~").replace("out", "in").replace("~", "out")),
    );
    const {
      elements: [x1],
    } = await ask("children", "x0");
    assert.deepEqual([x1.device, names(x1)], [device, ports]);
    // whatever it is: the gate only listens, and the drain drives
    const pins = async (net) => {
      const { counts } = await ask("net", "x0", net, 9);
      return [counts.drives, counts.gates];
    };
    const { ports: ways } = await ask("children", "x0");
    assert.deepEqual(
      [await pins("in"), await pins("out"), ways.map(([name, , way]) => `${name} ${way}`)],
      [
        [1, 1],
        [1, 0],
        ["in in", "out inout"],
      ],
      ports,
    );
    // a transistor with drain and source the other way round is the same one, a block is not; and a
    // gate is no drain
    const [turned, wrong] = [await since(0), await since(1)].map(({ cells }) =>
      cells
        .flatMap(({ rows }) => rows)
        .flatMap(({ element, pins }) => pins.map(([pin]) => `${element} ${pin[0]}`))
        .sort(),
    );
    assert.deepEqual([turned, wrong], [device ? [] : ["x1 d", "x1 s"], ["x1 d", "x1 g"]], ports);
  }
});

it("of each cell that is in an included file is told in which one", async (t) => {
  const ask = await asker(t, {
    "deck.sp":
      "* a deck\n.include 'amp.inc'\n.subckt own a b\nx1 a b amp\n.ends\nx1 a b own\nr1 a 0 1\n.end\n",
    "amp.inc": ".subckt amp in out\nr1 in out 1k\n.ends\n",
  });
  assert.deepEqual(
    (await ask("cells")).map(({ cell, file }) => [cell, file]),
    [
      ["own", undefined],
      ["amp", ask.file("amp.inc")],
    ],
  );
});
