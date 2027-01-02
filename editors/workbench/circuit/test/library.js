// The schematics that agent/test/virtuoso.sp was written from, for the stand-in. Places are in
// units of the database: 10 of them are a step of the grid.
const { sym } = require("./skill");

// How symbols are drawn: with lines, with texts for the name and the values of a device, and with
// one at each pin for its net or its voltage
const line = (...points) => ["device", "line", points];
const name = (at, how) => ["annotate", "label", "cdsName()", at, { purpose: "drawing7", ...how }];
const values = (at, n, step = 12) =>
  Array.from({ length: n }, (_, k) => [
    "annotate",
    "label",
    `cdsParam(${k + 1})`,
    [at[0], at[1] - k * step],
  ]);
const term = (pin, at, how) => [
  "annotate",
  "label",
  `cdsTerm("${pin}")`,
  at,
  { purpose: "drawing8", ...how },
];
const across = (...shapes) => ({
  body: [
    [-20, -60],
    [20, 0],
  ],
  pins: { PLUS: [0, 0], MINUS: [0, -60] },
  texts: [
    [
      [24, -50],
      [90, -10],
    ],
  ],
  shapes: [
    ...shapes,
    name([26, -20]),
    ...values([26, -34], 2),
    term("PLUS", [4, -6]),
    term("MINUS", [4, -60]),
  ],
});
const zigzag = across(
  line(
    [0, 0],
    [0, -12],
    [8, -15],
    [-8, -21],
    [8, -27],
    [-8, -33],
    [8, -39],
    [-8, -45],
    [0, -48],
    [0, -60],
  ),
);
const plates = across(
  line([0, 0], [0, -26]),
  line([-14, -26], [14, -26]),
  [
    "device",
    "arc",
    [
      [-20, -72],
      [20, -32],
    ],
    0.7,
    2.44,
  ],
  line([0, -32], [0, -60]),
);
const coil = across(
  line([0, 0], [0, -10]),
  ...[-20, -30, -40, -50].map((y) => [
    "device",
    "arc",
    [
      [-5, y],
      [5, y + 10],
    ],
    -Math.PI / 2,
    Math.PI / 2,
  ]),
  line([0, -50], [0, -60]),
);
const round = across(
  line([0, 0], [0, -14]),
  [
    "device",
    "ellipse",
    [
      [-16, -46],
      [16, -14],
    ],
  ],
  line([0, -46], [0, -60]),
  line([-4, -22], [4, -22]),
  line([0, -18], [0, -26]),
  line([-4, -38], [4, -38]),
);
const mos = (up, down, isP = up === "S") => ({
  body: [
    [0, -40],
    [40, 40],
  ],
  pins: { [up]: [40, 40], G: [0, 0], [down]: [40, -40], B: [40, 0] },
  texts: [
    [
      [44, -30],
      [110, 30],
    ],
  ],
  shapes: [
    line([0, 0], [isP ? 8 : 14, 0]),
    ...(isP
      ? [
          [
            "device",
            "ellipse",
            [
              [8, -3],
              [14, 3],
            ],
          ],
        ]
      : []),
    line([14, -16], [14, 16]),
    line([20, -20], [20, 20]),
    line([20, 16], [40, 16], [40, 40]),
    line([20, -16], [40, -16], [40, -40]),
    line([20, 0], [40, 0]),
    [
      "device",
      "polygon",
      isP
        ? [
            [22, 16],
            [30, 20],
            [30, 12],
          ]
        : [
            [38, -16],
            [30, -12],
            [30, -20],
          ],
    ],
    name([46, 14]),
    ...values([46, 0], 3),
    term(up, [36, 30], { justify: "lowerRight" }),
    term("G", [-2, 3], { justify: "lowerRight" }),
    term(down, [36, -38], { justify: "lowerRight" }),
    term("B", [44, 1]),
  ],
});
// The form of a transistor: `w` is the width of all fingers, and `fw` follows from it, as in many
// kits
const nmos = (model, more = {}) => ({
  form: [
    { name: "model", value: model, locked: true },
    { name: "l", value: "30n", callback: "techLength()" },
    { name: "w", value: "200n", callback: "techWidth()" },
    { name: "fw", value: "200n", callback: "techFinger()" },
    { name: "fingers", value: "1", callback: "techWidth()" },
    { name: "m", value: "1" },
    { name: "ad", value: "0", locked: true },
    { name: "hidden", value: null, type: "boolean" },
  ],
  rules: { hspiceD: { propMapping: { nf: "fingers" }, termOrder: ["D", "G", "S", "B"] } },
  labels: "-model w l",
  ...more,
});
const passive = (name, value, symbol) => ({
  symbol,
  form: [
    { name, value, units: "u" },
    { name: "m", value: "1" },
    { name: "model", value: "" },
  ],
  rules: { hspiceD: { termOrder: ["PLUS", "MINUS"] } },
  labels: name,
});
const source = (...names) => ({
  symbol: round,
  form: names.map((name) => ({ name, value: "" })),
  rules: { hspiceD: { termOrder: ["PLUS", "MINUS"] } },
  labels: names[0],
});

const kit = () => ({
  tech: {
    nch: { symbol: mos("D", "S"), ...nmos("nch") },
    pch: { symbol: mos("S", "D"), ...nmos("pch") },
    pch_lvt: { symbol: mos("S", "D"), ...nmos("pch_lvt") },
  },
  analogLib: {
    cap: passive("c", "1p", plates),
    res: passive("r", "1K", zigzag),
    ind: passive("l", "1n", coil),
    vdc: source("vdc", "acm", "acp"),
    idc: source("idc", "acm", "acp"),
    vpulse: source("vdc", "acm", "acp", "v1", "v2", "per", "td", "tr", "tf", "pw"),
    vsin: source("vdc", "acm", "acp", "sinedc", "va", "freq", "td", "theta", "sinephase"),
    vpwl: source("vdc", "tvpairs", ...[1, 2, 3, 4].flatMap((k) => [`t${k}`, `v${k}`])),
    gnd: {
      symbol: {
        body: [
          [-10, -20],
          [10, 0],
        ],
        pins: { "gnd!": [0, 0] },
        shapes: [
          line([0, 0], [0, -10]),
          [
            "device",
            "polygon",
            [
              [-10, -10],
              [10, -10],
              [0, -20],
            ],
          ],
        ],
      },
    },
    vdd: {
      symbol: {
        body: [
          [-10, 0],
          [10, 20],
        ],
        pins: { "vdd!": [0, 0] },
        shapes: [
          line([0, 0], [0, 12]),
          line([-10, 12], [10, 12]),
          ["annotate", "label", "vdd!", [0, 15], { justify: "lowerCenter" }],
        ],
      },
    },
  },
});

const inv = {
  parts: {
    M1: ["tech", "pch", [160, 200], "R0", { w: "600n", fw: "600n" }],
    M0: ["tech", "nch", [160, 80], "R0", { w: "300n", fw: "300n" }],
    VDD: ["analogLib", "vdd", [200, 280]],
    GND: ["analogLib", "gnd", [200, 0]],
  },
  ports: { A: ["input", [80, 140]], Y: ["output", [320, 140]] },
  wires: [
    [
      [80, 140],
      [120, 140],
    ],
    [
      [160, 200],
      [120, 200],
      [120, 80],
      [160, 80],
    ],
    [
      [200, 160],
      [200, 120],
    ],
    [
      [200, 140],
      [320, 140],
    ],
    [
      [200, 240],
      [200, 280],
    ],
    [
      [200, 40],
      [200, 0],
    ],
    [
      [200, 200],
      [240, 200],
      [240, 260],
      [200, 260],
    ],
    [
      [200, 80],
      [240, 80],
      [240, 20],
      [200, 20],
    ],
  ],
  dots: [
    [120, 140],
    [200, 140],
    [200, 260],
    [200, 20],
  ],
  notes: [
    ["pin", "textDisplay", "A", [64, 140], { justify: "centerRight" }],
    ["pin", "textDisplay", "Y", [336, 140], { justify: "centerLeft" }],
    [
      "text",
      "label",
      "The output stage.\nBoth are of minimum length",
      [80, 340],
      { height: 0.125 },
    ],
    [
      "text",
      "line",
      [
        [80, 330],
        [320, 330],
      ],
    ],
    ["text", "textDisplay", "hidden", [0, 0], { isVisible: null }],
  ],
};

const strongarm = {
  parts: {
    M7: ["tech", "nch", [380, 0], "R0", { w: "4u", fw: "4u", m: "2" }],
    M1: ["tech", "nch", [160, 160], "R0", { w: "6u", fw: "6u", l: "60n", m: "2" }],
    M0: ["tech", "nch", [680, 160], "MY", { w: "6u", fw: "6u", l: "60n" }],
    M3: ["tech", "nch", [160, 280], "R0", { w: "2u", fw: "2u" }],
    M2: ["tech", "nch", [680, 280], "MY", { w: "2u", fw: "2u" }],
    M5: ["tech", "pch", [160, 440], "R0", { w: "2u", fw: "2u" }],
    M4: ["tech", "pch", [680, 440], "MY", { w: "2u", fw: "2u" }],
    M9: ["tech", "pch", [320, 440], "R0", { w: "1u", fw: "1u" }],
    M8: ["tech", "pch", [520, 440], "MY", { w: "1u", fw: "1u" }],
    VDD: ["analogLib", "vdd", [420, 520]],
    GND: ["analogLib", "gnd", [420, -80]],
  },
  ports: {
    CLK: ["input", [-80, 0]],
    INP: ["input", [80, 160]],
    INN: ["input", [760, 160]],
    OUTN: ["output", [20, 360]],
    OUTP: ["output", [820, 360]],
  },
  wires: [
    [
      [200, 120],
      [200, 80],
      [640, 80],
      [640, 120],
    ],
    [
      [420, 40],
      [420, 80],
    ], // net1
    [
      [200, 200],
      [200, 240],
    ],
    [
      [640, 200],
      [640, 240],
    ], // net3, net4
    [
      [200, 320],
      [200, 400],
    ],
    [
      [360, 400],
      [360, 360],
      [200, 360],
    ],
    [
      [200, 360],
      [20, 360],
    ], // OUTN
    [
      [640, 320],
      [640, 400],
    ],
    [
      [480, 400],
      [480, 360],
      [640, 360],
    ],
    [
      [640, 360],
      [820, 360],
    ], // OUTP
    [
      [160, 280],
      [120, 280],
      [120, 440],
      [160, 440],
    ],
    [
      [680, 280],
      [720, 280],
      [720, 440],
      [680, 440],
    ], // the gates, by name: 10, 11
    [
      [320, 440],
      [290, 440],
    ],
    [
      [520, 440],
      [550, 440],
    ],
    [
      [380, 0],
      [340, 0],
    ],
    [
      [-80, 0],
      [-40, 0],
    ], // CLK: 12, 13, 14
    [
      [80, 160],
      [160, 160],
    ],
    [
      [680, 160],
      [760, 160],
    ], // INP, INN
    [
      [200, 480],
      [200, 520],
    ],
    [
      [360, 480],
      [360, 520],
    ],
    [
      [480, 480],
      [480, 520],
    ],
    [
      [640, 480],
      [640, 520],
    ],
    [
      [200, 520],
      [640, 520],
    ], // vdd!
    [
      [200, 440],
      [230, 440],
    ],
    [
      [360, 440],
      [390, 440],
    ],
    [
      [480, 440],
      [450, 440],
    ],
    [
      [640, 440],
      [610, 440],
    ], // the wells: 23 to 26
    [
      [420, -40],
      [420, -80],
    ],
    [
      [420, 0],
      [450, 0],
      [450, -60],
      [420, -60],
    ], // gnd!
    [
      [200, 160],
      [230, 160],
    ],
    [
      [640, 160],
      [610, 160],
    ],
    [
      [200, 280],
      [230, 280],
    ],
    [
      [640, 280],
      [610, 280],
    ], // 29 to 32
  ],
  nets: { net1: 0, net3: 2, net4: 3 },
  labels: [
    ["OUTP", [116, 360], 10, { orient: "R90" }],
    ["OUTN", [716, 360], 11, { orient: "R90" }],
    ["CLK", [290, 447], 12],
    ["CLK", [524, 447], 13],
    ["CLK", [344, 7], 14],
    ...[23, 24, 25, 26].map((k) => ["vdd!", [[204, 364, 454, 614][k - 23], 447], k]),
    ...[29, 30, 31, 32].map((k) => ["gnd!", [[204, 614, 204, 614][k - 29], k < 31 ? 167 : 287], k]),
  ],
  dots: [
    [420, 80],
    [200, 360],
    [640, 360],
    [360, 520],
    [480, 520],
    [420, -60],
  ],
};

const stub = (name, [x, y], [dx, dy]) => ({
  wire: [
    [x, y],
    [x + dx, y + dy],
  ],
  label: [name, [x + Math.min(dx, 0) + 4, y + 7]],
});
const stubs = [
  stub("CLK", [0, 40], [-60, 0]),
  stub("VIN", [0, 0], [-60, 0]),
  stub("VIP", [0, -40], [-60, 0]),
  stub("net10", [120, 20], [60, 0]),
  stub("net11", [120, -20], [60, 0]),
  stub("net10,net11", [320, 0], [-60, 0]),
  stub("q<0:1>", [400, 0], [60, 0]),
  stub("q<0>", [560, 0], [0, 40]),
  stub("q<1>", [720, 0], [0, 40]),
  stub("CLK", [400, -200], [0, 40]),
  stub("VIP", [560, -200], [0, 40]),
  stub("VIN", [560, -260], [0, -40]),
  stub("VIN", [720, -200], [0, 40]),
];
const tb_comp = {
  parts: {
    I0: ["comp_lib", "strongarm", [0, 0]],
    "I1<0:1>": ["comp_lib", "inv", [320, 0]],
    C0: ["analogLib", "cap", [560, 0], "R0", { c: "5f" }],
    C1: ["analogLib", "cap", [720, 0], "R0", { c: "5f" }],
    V3: ["analogLib", "vdc", [0, -200], "R0", { vdc: "900m" }],
    V2: ["analogLib", "vdc", [200, -200], "R0", { vdc: "0" }],
    V1: [
      "analogLib",
      "vpulse",
      [400, -200],
      "R0",
      { v1: "0", v2: "900m", td: "1n", tr: "20p", tf: "20p", pw: "480p", per: "1n" },
    ],
    V0: ["analogLib", "vdc", [560, -200], "R0", { vdc: "1m" }],
    V4: ["analogLib", "vdc", [720, -200], "R0", { vdc: "500m" }],
    VDD: ["analogLib", "vdd", [0, -180]],
    ...Object.fromEntries(
      [
        [560, -100],
        [720, -100],
        [0, -300],
        [200, -300],
        [200, -160],
        [400, -300],
        [720, -300],
      ].map((at, k) => [`GND${k}`, ["analogLib", "gnd", at]]),
    ),
  },
  wires: [
    ...stubs.map(({ wire }) => wire),
    [
      [560, -60],
      [560, -100],
    ],
    [
      [720, -60],
      [720, -100],
    ],
    [
      [0, -200],
      [0, -180],
    ],
    [
      [0, -260],
      [0, -300],
    ],
    [
      [200, -260],
      [200, -300],
    ],
    [
      [200, -200],
      [200, -160],
    ],
    [
      [400, -260],
      [400, -300],
    ],
    [
      [720, -260],
      [720, -300],
    ],
  ],
  labels: stubs.map(({ label }, k) => [...label, k]),
};

// Where the first model of a library is: the netlist says it in its comments
const samples = () => ({
  comp_lib: {
    inv: {
      schematic: inv,
      symbol: {
        body: [
          [0, -30],
          [80, 30],
        ],
        pins: { A: [0, 0], Y: [80, 0] },
        shapes: [
          line([0, 0], [16, 0]),
          [
            "device",
            "polygon",
            [
              [16, -24],
              [16, 24],
              [56, 0],
            ],
          ],
          [
            "device",
            "ellipse",
            [
              [56, -4],
              [64, 4],
            ],
          ],
          line([64, 0], [80, 0]),
          ["annotate", "label", "[@instanceName]", [40, 26], { justify: "lowerCenter" }],
          ["annotate", "label", "[@partName]", [40, -28], { justify: "upperCenter" }],
        ],
      },
    },
    strongarm: {
      schematic: strongarm,
      symbol: {
        body: [
          [0, -60],
          [120, 60],
        ],
        pins: { CLK: [0, 40], INN: [0, 0], INP: [0, -40], OUTN: [120, 20], OUTP: [120, -20] },
        shapes: [
          [
            "device",
            "rect",
            [
              [0, -60],
              [120, 60],
            ],
          ],
          ["annotate", "label", "[@instanceName]", [60, 64], { justify: "lowerCenter" }],
          ["device", "label", "[@cellName]", [60, 0], { justify: "centerCenter" }],
          ...Object.entries({ CLK: [6, 40], INN: [6, 0], INP: [6, -40] }).map(([pin, at]) => [
            "pin",
            "label",
            pin,
            at,
            { purpose: "label", justify: "centerLeft" },
          ]),
          ...Object.entries({ OUTN: [114, 20], OUTP: [114, -20] }).map(([pin, at]) => [
            "pin",
            "label",
            pin,
            at,
            { purpose: "label", justify: "centerRight" },
          ]),
        ],
      },
    },
    tb_comp: { schematic: tb_comp },
  },
  ...kit(),
});

// A cell that is there four times, two levels down: tb_chain has two of chain, and each of them two
// of inv
const nested = () => {
  const all = samples();
  const symbol = {
    body: [
      [0, -30],
      [80, 30],
    ],
    pins: { A: [0, 0], Y: [80, 0] },
  };
  const two = (cell, a, b) => ({
    [a]: ["comp_lib", cell, [0, 0]],
    [b]: ["comp_lib", cell, [240, 0]],
  });
  const ends = [stub("in", [0, 0], [-60, 0]), stub("out", [320, 0], [60, 0])];
  Object.assign(all.comp_lib, {
    chain: {
      symbol,
      schematic: {
        parts: two("inv", "I2", "I3"),
        ports: { A: ["input", [-80, 0]], Y: ["output", [400, 0]] },
        wires: [
          [
            [-80, 0],
            [0, 0],
          ],
          [
            [80, 0],
            [240, 0],
          ],
          [
            [320, 0],
            [400, 0],
          ],
        ],
        labels: [["mid", [100, 7], 1]],
      },
    },
    tb_chain: {
      schematic: {
        parts: two("chain", "I0", "I1"),
        wires: [
          ...ends.map(({ wire }) => wire),
          [
            [80, 0],
            [240, 0],
          ],
        ],
        labels: [...ends.map(({ label }, k) => [...label, k]), ["between", [100, 7], 2]],
      },
    },
  });
  return all;
};

// The samples with a parameter in a cell: the NMOS of inv is as wide as `wn` says, and those who
// use inv say how much that is
const sized = () => {
  const all = samples();
  const {
    inv: { schematic, symbol },
    tb_comp: {
      schematic: { parts, ...rest },
    },
  } = all.comp_lib;
  const [M0, I1] = [schematic.parts.M0, parts["I1<0:1>"]];
  all.comp_lib.inv = {
    symbol,
    form: [{ name: "wn", value: "300n" }],
    schematic: {
      ...schematic,
      parts: { ...schematic.parts, M0: [...M0.slice(0, 4), { w: 'pPar("wn")', fw: 'pPar("wn")' }] },
    },
  };
  all.comp_lib.tb_comp = {
    schematic: { ...rest, parts: { ...parts, "I1<0:1>": [...I1, "R0", { wn: "1u" }] } },
  };
  return all;
};

// What the forms of this kit do when a value changes. They find the form in `cdfgData`, as those of
// a real kit do
const calls = (v) => {
  const form = () => {
    if (!v.values.has("cdfgData")) throw new Error("a callback runs without cdfgData");
    return Object.fromEntries(v.values.get("cdfgData").all.map((one) => [one.name, one]));
  };
  const number = (text) => {
    const [, value, unit] = /^([\d.e+-]+)([munpfa]?)$/.exec(text) || [];
    return (
      value &&
      Number(value) * { m: 1e-3, u: 1e-6, n: 1e-9, p: 1e-12, f: 1e-15, a: 1e-18, "": 1 }[unit]
    );
  }; // (undefined: a formula)
  const text = (value) =>
    value >= 1e-6
      ? `${Number((value * 1e6).toPrecision(6))}u`
      : `${Number((value * 1e9).toPrecision(6))}n`;
  const area = (all) => {
    const w = number(all.w.now);
    if (w) all.ad.now = String(Number((w * 100e-9).toPrecision(4)));
  };
  const part = (all) => {
    const w = number(all.w.now);
    const n = Number(all.fingers.now);
    return w ? text(w / n) : n > 1 ? `(${all.w.now})/${n}` : all.w.now;
  };
  Object.assign(v.functions, {
    techWidth: [
      [],
      () => {
        const all = form();
        all.fw.now = part(all);
        area(all);
        return true;
      },
    ],
    techFinger: [
      [],
      () => {
        const all = form();
        all.w.now = text(number(all.fw.now) * Number(all.fingers.now));
        area(all);
        return true;
      },
    ],
    techLength: [
      [],
      () => {
        const all = form();
        if (number(all.l.now) < 30e-9 * (1 - 1e-9)) all.l.now = "30n";
        return true;
      },
    ], // (nothing shorter can be made)
  });
  return v;
};

module.exports = { samples, nested, sized, kit, calls, sym };
