// What the view says of devices, nets and values: in the words of a circuit designer, not of a
// netlist.
const Words = (() => {
  const KINDS = {
    nmos: "NMOS transistor",
    pmos: "PMOS transistor",
    mosfet: "MOS transistor",
    npn: "NPN transistor",
    pnp: "PNP transistor",
    bjt: "bipolar transistor",
    jfet: "JFET",
    resistor: "resistor",
    capacitor: "capacitor",
    inductor: "inductor",
    diode: "diode",
    vsource: "voltage source",
    isource: "current source",
    port: "signal port",
    e: "voltage-controlled voltage source",
    g: "voltage-controlled current source",
    f: "current-controlled current source",
    h: "current-controlled voltage source",
    k: "coupled inductors",
    t: "transmission line",
    w: "transmission line",
    u: "transmission line",
    b: "buffer (IBIS)",
    s: "S-parameter element",
    instance: "block",
    block: "block",
    cell: "cell",
    net: "net",
    other: "element",
  };
  // In a list beside the name, where there is no room for more
  const TAGS = {
    mosfet: "MOS",
    resistor: "RES",
    capacitor: "CAP",
    inductor: "IND",
    diode: "DIO",
    vsource: "VSRC",
    isource: "ISRC",
    e: "VCVS",
    g: "VCCS",
    f: "CCCS",
    h: "CCVS",
    t: "LINE",
    w: "LINE",
    u: "LINE",
    b: "IBIS",
    instance: "",
    block: "",
    other: "",
  };
  const isMos = (kind) => kind === "nmos" || kind === "pmos" || kind === "mosfet";
  // (of an X line without its cell the pins have only numbers)
  const MOS_PINS = {
    d: "Drain",
    g: "Gate",
    s: "Source",
    b: "Bulk",
    1: "Drain",
    2: "Gate",
    3: "Source",
    4: "Bulk",
  };
  const BIPOLAR_PINS = {
    c: "Collector",
    b: "Base",
    e: "Emitter",
    s: "Substrate",
    1: "Collector",
    2: "Base",
    3: "Emitter",
    4: "Substrate",
  };
  const ENDS = { 1: "Plus", 2: "Minus", n1: "Plus", n2: "Minus" };
  const CONTROLLED = { ...ENDS, n3: "Input plus", n4: "Input minus" };
  const PINS = {
    nmos: MOS_PINS,
    pmos: MOS_PINS,
    mosfet: MOS_PINS,
    jfet: MOS_PINS,
    npn: BIPOLAR_PINS,
    pnp: BIPOLAR_PINS,
    bjt: BIPOLAR_PINS,
    diode: { p: "Anode", n: "Cathode", 1: "Anode", 2: "Cathode" },
    vsource: ENDS,
    isource: ENDS,
    port: ENDS,
    e: CONTROLLED,
    g: CONTROLLED,
    f: ENDS,
    h: ENDS,
    t: { n1: "In", n2: "In reference", n3: "Out", n4: "Out reference" },
  };
  function pin(kind, name) {
    const words = PINS[kind] || {};
    const key = String(name).toLowerCase();
    const number = (/^n?(\d+)$/.exec(key) || [])[1];
    return words[key] || words[number] || (number && kind !== "block" ? `Pin ${number}` : name);
  }

  // ------------------------------------------------------------------ values
  const POWERS = {
    "-6": "a",
    "-5": "f",
    "-4": "p",
    "-3": "n",
    "-2": "µ",
    "-1": "m",
    0: "",
    1: "k",
    2: "M",
    3: "G",
    4: "T",
  };
  const digits = (x, n = 4) => String(+x.toPrecision(n));
  function amount(x, unit = "") {
    if (typeof x !== "number") return String(x); // (a formula, as it is written)
    if (unit === "°") return `${digits(x)}°`;
    if (x === 0 || !Number.isFinite(x)) return `${x}${unit && " " + unit}`;
    const power = Math.floor(Math.log10(Math.abs(x)) / 3 + 1e-9);
    const word = POWERS[power];
    return word === undefined
      ? `${x.toExponential(3)} ${unit}`.trim()
      : `${digits(x / 1000 ** power)} ${word}${unit}`.trim();
  }
  const area = (x) => (typeof x === "number" ? `${digits(x * 1e12)} µm²` : String(x));

  // `400n`, as it stands in the netlist, as a number; undefined for a formula
  const UNITS = {
    "": 1,
    a: 1e-18,
    f: 1e-15,
    p: 1e-12,
    n: 1e-9,
    u: 1e-6,
    m: 1e-3,
    k: 1e3,
    x: 1e6,
    meg: 1e6,
    g: 1e9,
    t: 1e12,
  };
  function number(text) {
    if (typeof text === "number") return text;
    const m = /^([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)(meg|[afpnumkxgt]?)[a-z]*$/i.exec(
      String(text).trim(),
    );
    return m ? +m[1] * UNITS[m[2].toLowerCase()] : undefined;
  }

  // The parameters that a designer looks for, by the kind of the device: [name, words, how to write
  // it]. All others come after them, with the names that the netlist has.
  const length = (x) => amount(x, "m");
  const SIZE = [
    ["w", "Width", length],
    ["l", "Length", length],
    ["wr", "Width", length],
    ["lr", "Length", length],
    ["wf", "Width of a finger", length],
    ["lf", "Length", length],
  ];
  const TIMES = [
    ["nf", "Fingers", digits],
    ["nr", "Fingers", digits],
    ["ng", "Fingers", digits],
    ["fingers", "Fingers", digits],
    ["m", "In parallel (m)", digits],
    ["multi", "In parallel", digits],
    ["mult", "In parallel", digits],
  ];
  const MOS = [SIZE[0], ["nfin", "Fins", digits], ...SIZE.slice(1), ...TIMES];
  const LAYOUT = [
    ["ad", "Drain area", area],
    ["as", "Source area", area],
    ["pd", "Drain perimeter", length],
    ["ps", "Source perimeter", length],
    ["nrd", "Drain squares", digits],
    ["nrs", "Source squares", digits],
    ["sa", "Gate to active edge (a)", length],
    ["sb", "Gate to active edge (b)", length],
    ["sd", "Between fingers", length],
  ];
  // All that follows from the layout of a transistor (as in src/view/changes.cc): Virtuoso writes
  // it on each line of a PDK
  const OF_LAYOUT = new Set(
    "ad as pd ps nrd nrs sa sb sd sc sca scb scc sapb sbpb rdc rsc geo lpe dfm_flag sw spa spb spba sap spmt spomt spbmt sodx sodxa sodxb sody sodya sodyb sodym enx eny rex rey".split(
      " ",
    ),
  );
  const isLayout = (name) => OF_LAYOUT.has(name.toLowerCase().replace(/\d+$/, ""));
  const VOLTS = ["V", "Voltage"];
  const AMPERES = ["A", "Current"];
  const source = ([unit, words]) => [
    ["dc", `DC ${words.toLowerCase()}`, (x) => amount(x, unit)],
    ["ac", "AC", (x) => amount(x, unit)],
    ["acphase", "AC phase", (x) => amount(x, "°")],
  ];
  const controlled = (gain, unit) => [
    ["gain", gain, (x) => (unit ? amount(x, unit) : digits(x))],
    ["vol", "Formula", String],
    ["cur", "Formula", String],
  ];
  const OHM = (x) => amount(x, "Ω");
  const SECOND = (x) => amount(x, "s");
  const PARAMS = {
    resistor: [["r", "Resistance", OHM], ...SIZE, ...TIMES],
    capacitor: [["c", "Capacitance", (x) => amount(x, "F")], ...SIZE, ...TIMES],
    inductor: [["l", "Inductance", (x) => amount(x, "H")], ...TIMES],
    vsource: source(VOLTS),
    isource: [...source(AMPERES), ...TIMES],
    port: [["port", "Number", digits], ["z0", "Impedance", OHM], ...source(VOLTS)],
    e: controlled("Gain", ""),
    g: controlled("Transconductance", "S"),
    f: controlled("Current gain", ""),
    h: controlled("Transresistance", "Ω"),
    k: [["coupling", "Coupling", digits]],
    t: [
      ["z0", "Impedance", OHM],
      ["td", "Delay", SECOND],
    ],
    diode: [["area", "Area", digits], ["pj", "Perimeter", digits], ...SIZE, ...TIMES],
    npn: [["area", "Area", digits], ...TIMES],
  };
  PARAMS.pnp = PARAMS.bjt = PARAMS.npn;

  // What a source does over time: its arguments in the order of the netlist, `~` for the unit of
  // the source, and the parameters that belong to it
  const EDGES = [
    ["Delay", "s"],
    ["Rise time", "s"],
    ["Fall time", "s"],
  ];
  const PULSE = ["Pulse", [["From", "~"], ["To", "~"], ...EDGES, ["Width", "s"], ["Period", "s"]]];
  const SINE = [
    ["Offset", "~"],
    ["Amplitude", "~"],
    ["Frequency", "Hz"],
    ["Delay", "s"],
    ["Damping", ""],
    ["Phase", "°"],
  ];
  const WAVES = {
    pulse: PULSE,
    pu: PULSE,
    sin: ["Sine", SINE],
    cos: ["Cosine", SINE],
    pat: [
      "Bit pattern",
      [["High", "~"], ["Low", "~"], ...EDGES, ["Time of a bit", "s"], ["Bits", ""]],
      [
        ["r", "Repeats", digits],
        ["rb", "Repeats from bit", digits],
      ],
    ],
    lfsr: [
      "Random bits (LFSR)",
      [["Low", "~"], ["High", "~"], ...EDGES, ["Bits per second", ""], ["Seed", ""]],
    ],
    exp: [
      "Exponential",
      [
        ["From", "~"],
        ["To", "~"],
        ["Rise delay", "s"],
        ["Rise time constant", "s"],
        ["Fall delay", "s"],
        ["Fall time constant", "s"],
      ],
    ],
    sffm: [
      "Frequency modulation",
      [
        ["Offset", "~"],
        ["Amplitude", "~"],
        ["Carrier frequency", "Hz"],
        ["Modulation index", ""],
        ["Signal frequency", "Hz"],
      ],
    ],
    am: [
      "Amplitude modulation",
      [
        ["Amplitude", "~"],
        ["Offset", ""],
        ["Modulation frequency", "Hz"],
        ["Carrier frequency", "Hz"],
        ["Delay", "s"],
      ],
    ],
    pwl: [
      "Points (PWL)",
      undefined,
      [
        ["r", "Repeats from", SECOND],
        ["td", "Delay", SECOND],
      ],
    ],
  };
  WAVES.pwlz = WAVES.pl = WAVES.pwl;
  const unitOf = (kind) => (kind === "isource" ? AMPERES : VOLTS)[0];
  // What is different at one place among the arguments of a waveform, as `changes` tells it: ["Rise
  // time", "10 ps", "20 ps"]
  function waveChange(kind, wave, k, was, now) {
    const isPoint = /^pwlz?$/.test(wave);
    const [what, sign] = isPoint
      ? [k % 2 ? `Value ${(k + 1) / 2}` : `Time ${k / 2 + 1}`, k % 2 ? "~" : "s"]
      : ((WAVES[wave] || [])[1] || [])[k] || [`Value ${k + 1}`, ""];
    return [
      what,
      ...[was, now].map((text) =>
        text === "" ? "" : amount(number(text) ?? text, sign.replace("~", unitOf(kind))),
      ),
    ];
  }
  function waveRows(kind, { wave, values: numbers, numbers: count }) {
    const name = wave.toLowerCase();
    const [words, places] = WAVES[name] || [name, []];
    const unit = unitOf(kind);
    const rows = [["Waveform", words, wave]];
    if (places) {
      return [
        ...rows,
        ...places
          .slice(0, numbers.length)
          .map(([what, sign], k) => [what, amount(numbers[k], sign.replace("~", unit)), wave]),
      ];
    }
    for (let k = 0; k + 1 < numbers.length; k += 2) {
      const [time, value] =
        name === "pl" ? [numbers[k + 1], numbers[k]] : [numbers[k], numbers[k + 1]];
      rows.push([
        `at ${amount(time, "s")}`,
        typeof value === "string" ? "not connected" : amount(value, unit),
        wave,
      ]);
    }
    return count > numbers.length ? [...rows, ["…", `${whole(count >> 1)} points`, wave]] : rows;
  }

  // One line about an element, for a list: `600 mV, sin 1 MHz`, `2 µm / 500 nm × 4`, `gain 1000`.
  // `isWhole`: with the values that a list has no room for
  function brief(kind, element, isWhole) {
    const asWritten = (rows) => rows.map(([, text, name]) => `${name}=${text}`);
    if (!/^([vi]source|port)$/.test(kind)) {
      const { main, more } = values(kind, element);
      const isMany = ([, , name]) => /^m(ulti?)?$/i.test(name);
      const hasFins = main.some(([words]) => words === "Fins");
      const many = main.filter((one) => isMany(one) && one[1] !== "1");
      if (!PARAMS[kind] && !isMos(kind)) {
        return asWritten(isWhole ? main : main.slice(0, 3)).join(" ");
      } // (nobody knows what they mean)
      const size = main
        .filter((one) => !isMany(one) && !(hasFins && one[0] === "Width"))
        .slice(0, 2);
      const inWords = ([words, text]) =>
        !/^[\d.]+$/.test(text)
          ? text
          : words === "Fins"
            ? some(+text, "fin")
            : `${words.toLowerCase()} ${text}`;
      const others = isWhole
        ? [
            ...main
              .filter((one) => !isMany(one) && !size.includes(one))
              .map(([words, text]) => `${words.toLowerCase()} ${text}`),
            ...asWritten(more),
          ]
        : [];
      return [
        [size.map(inWords).join(" / "), ...many.map(([, text]) => `× ${text}`)].join(" ").trim(),
        ...others,
      ]
        .filter(Boolean)
        .join(", ");
    }
    const { params = {}, wave, values: numbers = [], range } = element;
    const unit = unitOf(kind);
    const name = (wave || "").toLowerCase();
    const { z0, dc, ac, ...others } = params;
    const time =
      WAVES[name] && WAVES[name][1] === SINE
        ? numbers[2] && amount(numbers[2], "Hz")
        : range
          ? range.map((x) => amount(x, unit)).join(" … ")
          : "";
    return [
      z0 && OHM(z0),
      dc !== undefined && amount(dc, unit),
      name && `${name} ${time || ""}`.trim(),
      ac && `AC ${amount(ac, unit)}`,
      ...(isWhole ? Object.entries(others).map(([name, value]) => `${name}=${value}`) : []),
    ]
      .filter(Boolean)
      .join(", ");
  }
  // The same of an element that only one version of the netlist has: `nch 10 µm / 200 nm × 2`. The
  // engine tells it as the netlist has it (`about`, src/view/changes.h): `nch w=10u l=0.2u m=2`
  function about({ kind, about: text }) {
    const given = {};
    const of = text.replace(
      /(?:^| )([a-z_]\w*)=(?!=)(.*?)(?= [a-z_]\w*=(?!=)|$)/gi,
      (all, name, value) => {
        given[name] = kind === "block" ? value : (number(value) ?? value);
        return "";
      },
    );
    const { waveform, controls, inductors, ...params } = given;
    return [
      of,
      [inductors, brief(kind, { params }, true), waveform, controls && `controlled by ${controls}`]
        .filter(Boolean)
        .join(", "),
    ]
      .filter(Boolean)
      .join(" ");
  }

  const FORMS = { poly: "polynomial", pwl: "table of points", laplace: "Laplace transform" };
  // The values of an element by their names. On an X line `w='2*wn'` is written: it is the number
  // that the engine has calculated
  const valuesOf = ({ params, given, calculated }) => ({ ...params, ...given, ...calculated });
  // The same in words: `{main: [[words, text, name, formula]], more: [...]}`, with the formula
  // where one is written
  function values(kind, element) {
    const { given = {}, calculated = {} } = element;
    const left = new Map(
      Object.entries(valuesOf(element)).map(([name, value]) => [name.toLowerCase(), [name, value]]),
    );
    const formula = (name) => (name in calculated ? [given[name]] : []);
    const take = (list) =>
      list.flatMap(([name, words, write]) => {
        const one = left.get(name);
        if (!one) return [];
        left.delete(name);
        const x = number(one[1]);
        return [[words, x === undefined ? String(one[1]) : write(x), one[0], ...formula(one[0])]];
      });
    const main = take(isMos(kind) ? MOS : PARAMS[kind] || []);
    const layout = isMos(kind) ? take(LAYOUT) : [];
    if (element.wave) {
      main.push(
        ...waveRows(kind, element),
        ...take((WAVES[element.wave.toLowerCase()] || [])[2] || []),
      );
    }
    const more = [
      ...left.values(),
      ...(element.bin ? [["Bin of the model", element.bin]] : []),
    ].map(([name, value]) => [
      name,
      typeof value === "number" ? amount(value) : value,
      name,
      ...formula(name),
    ]);
    if (element.form && element.form !== "behavioral") {
      main.push(["Form", FORMS[element.form] || element.form, element.form]);
    }
    if ((element.controls || []).length) {
      main.push(
        kind === "k"
          ? ["Inductors", element.controls.join(", "), "controls"]
          : ["Controlled by", element.controls.map((name) => `I(${name})`).join(", "), "controls"],
      );
    }
    return PARAMS[kind] || isMos(kind)
      ? { main, more: [...layout, ...more] }
      : { main: [...main, ...more], more: [] };
  }

  // The parameters of a level: `[[name, text, isDefault, number]]`, `number` where the text is a
  // formula. (A name is the same in small and in capital letters)
  function parameters({ defaults = {}, passed = {}, calculated = {} }) {
    const by = (all) =>
      new Map(Object.entries(all).map(([name, value]) => [name.toLowerCase(), [name, value]]));
    const own = by(defaults);
    const given = by(passed);
    const numbers = by(calculated);
    return [...new Map([...own, ...given]).entries()].map(([key, [name, text]]) => [
      name,
      text,
      !given.has(key),
      (numbers.get(key) || [])[1],
    ]);
  }

  // A value that is different in two versions: `["w", "20u", "30u"]` is ["Width", "20 µm", "30 µm"]
  function difference(kind, [name, was, now]) {
    const [a, b] = [was, now].map((text) => {
      const { main, more } =
        text === "" ? { main: [] } : values(kind, { params: { [name]: text } });
      return main[0] || (more && more[0]) || [name, ""];
    });
    return [(now === "" ? a : b)[0], a[1], b[1]];
  }

  // All that is different in an element, as the engine has compared it (src/view/changes.h):
  // `[[words, was, now]]`; an empty text where one version does not have it. (A net can have
  // another name now, and its old one can be that of another net)
  function changes(one) {
    const isPart = one.kind !== "block";
    return [
      ...(one.was && one.was.toLowerCase() !== one.element.toLowerCase()
        ? [["Name", one.was, one.element]]
        : []),
      ...(one.of ? [[isPart ? "Model" : "Cell", ...one.of]] : []),
      ...(one.values || []).map((value) => difference(one.kind, value)),
      ...(one.pins || []).map(([name, was, now, isNow]) => [
        isPart ? pin(one.kind, name) : `Pin ${name}:`,
        isNow ? `${was} (now ${isNow})` : was,
        now,
      ]),
    ];
  }

  // It has only another name, or other values of the layout: that is no other circuit
  const isSmall = (one) =>
    one.is === "renamed" || Boolean(one.layout && !one.of && !one.values && !one.pins);

  // The same as short as a designer writes it, beside a symbol or in one line: ["W", "50", "60
  // µm"], ["Gate", "pd_n", "pdb"]
  const LETTERS = (name, words) =>
    /^m(ulti?)?$/.test(name)
      ? "M"
      : name === "nfin" || name.length < 3
        ? name.toUpperCase()
        : words;
  const COUNTED = /^(-?[\d.]+(?:e[-+]?\d+)?) (\S+)$/i;
  function steps(one) {
    const known = new Map(
      [...(isMos(one.kind) ? MOS : PARAMS[one.kind] || [])]
        .reverse()
        .map(([name, words]) => [words, LETTERS(name, words)]),
    ); // (the first name that has these words)
    return changes(one)
      .filter(([what]) => what !== "Name")
      .map(([what, was, now]) => {
        const [[, x, unit] = [], [, , other] = []] = [was, now].map(
          (text) => COUNTED.exec(text) || [],
        );
        return [known.get(what) || what, unit && unit === other ? x : was, now]; // (the unit once)
      });
  }
  const stepWords = ([what, was, now]) =>
    was && now ? `${what} ${was} → ${now}` : `${what} ${now || was} ${now ? "is new" : "is gone"}`;
  // The same of a parameter of the whole netlist, or of one in a model card, and of a command
  const paramWords = (row) => `${/^model /i.test(row[0]) ? "" : "parameter "}${stepWords(row)}`;
  const lineWords = ([was, now]) =>
    was && now ? `${was} → ${now}` : now ? `new: ${now}` : `gone: ${was}`;

  // What is different in another version of the netlist, a line for each place: for the list of
  // versions, for Git, and where the agent asks. Devices that are new or gone are told together.
  // `most`: so many lines
  const NAMED = 8; // of them by their names
  function summary({ cells = [], new: added = [], gone = [], params = [], lines = [] }, most = 20) {
    const all = [];
    const few = (list) => names(list, NAMED);
    const nameOf = ({ cell }) => cell || "the top level";
    for (const change of cells) {
      const { rows, count, ports, defaults = [] } = change;
      const say = (text) => all.push(`${nameOf(change)}: ${text}`);
      const of = (is) => rows.filter((one) => one.is === is);
      const elements = (list) =>
        few(
          list.map((one) =>
            list.length <= 3 && one.about ? `${one.element} (${about(one)})` : one.element,
          ),
        );
      if (ports) {
        if (ports.new.length) say(`new ${ports.new.length > 1 ? "pins" : "pin"} ${few(ports.new)}`);
        if (ports.gone.length) {
          say(
            `${ports.gone.length > 1 ? "pins" : "pin"} ${few(ports.gone)} ${ports.gone.length > 1 ? "are" : "is"} gone`,
          );
        }
        for (const [, was, now] of ports.renamed || []) say(`pin ${was} is ${now} now`);
        if (ports.order) say("its pins are in another order");
      }
      for (const row of defaults) say(stepWords(row));
      const changed = of("changed").map((one) => [one.element, steps(one)]);
      const layout = changed.filter(([, own]) => !own.length).length;
      const renamed = of("renamed");
      for (const [name, own] of changed) {
        if (own.length) say(`${name} ${own.map(stepWords).join(", ")}`);
      }
      if (of("new").length) say(`new ${elements(of("new"))}`);
      if (of("gone").length) {
        say(`${elements(of("gone"))} ${of("gone").length > 1 ? "are" : "is"} gone`);
      }
      if (layout) say(`other values of the layout in ${some(layout, "device")}`);
      if (renamed.length) {
        say(
          renamed.length > 3
            ? `${some(renamed.length, "element")} with other names`
            : renamed.map(({ was, element }) => `${was} is ${element} now`).join(", "),
        );
      }
      if (count > rows.length) say(`${whole(count - rows.length)} more`);
    }
    if (added.length) {
      all.push(`new ${added.length > 1 ? "cells" : "cell"} ${few(added.map(nameOf))}`);
    }
    if (gone.length) {
      all.push(
        `${gone.length > 1 ? "cells" : "cell"} ${few(gone.map(nameOf))} ${gone.length > 1 ? "are" : "is"} gone`,
      );
    }
    all.push(...params.map(paramWords), ...lines.map(lineWords));
    return !all.length
      ? ["The circuit is the same"]
      : all.length > most
        ? [...all.slice(0, most - 1), `… and ${whole(all.length - most + 1)} more`]
        : all;
  }

  // Transistors that have to match (src/view/match.h): `{ title, tag, names, ratio, branches:
  // [[names, ratio, isWrong]] }`. The widths are compared with the first one, which is the
  // reference of a mirror
  function match({ kind, branches }) {
    const isMirror = kind === "mirror";
    const few = branches.slice(0, 8);
    const end = branches.length > few.length ? " …" : "";
    const ratioOf = ({ ratio }) => (ratio === undefined ? "?" : digits(ratio, 3));
    const isOther = (one) =>
      one.isOtherLength ||
      one.model !== undefined ||
      (!isMirror && one.ratio !== undefined && Math.abs(one.ratio - 1) > 1e-4);
    return {
      title: isMirror ? "Current mirror" : "Differential pair",
      tag: isMirror ? "MIRROR" : "PAIR",
      names: few.map(({ names }) => names[0]).join(isMirror ? " : " : ", ") + end,
      ratio: branches.some(isOther)
        ? "do not match"
        : isMirror
          ? few.map(ratioOf).join(" : ") + end
          : branches[1].ratio === undefined
            ? "sizes not known"
            : "the same size",
      branches: branches.map((one, k) => [
        one.names,
        k === 0 ? (isMirror ? "REF" : "") : `${ratioOf(one)} ×`,
        isOther(one),
      ]),
    };
  }

  // ------------------------------------------------------------- the operating point
  const REGIONS = [
    [/^sat/, "Saturation"],
    [/^lin/, "Linear (triode)"],
    [/^cut/, "Off"],
    [/^sub/, "Subthreshold"],
    [/^f(wd|orward)/, "Forward active"],
    [/^rev/, "Reverse active"],
  ];
  // (`n`: how many digits)
  const volts = (x, n = 4) => amount(Math.abs(x) < 1e-6 ? 0 : +x.toPrecision(n), "V");
  const amperes = (x, n = 4) => amount(Math.abs(x) < 1e-15 ? 0 : +x.toPrecision(n), "A");
  const farads = (x) => amount(x, "F");
  const siemens = (x) => amount(x, "S");
  // What HSPICE prints of a device: [name, words, how to write it, what it is]
  const VGS = ["vgs", "Vgs", volts, "Gate to source"];
  const VDS = ["vds", "Vds", volts, "Drain to source"];
  const GM = ["gm", "gm", siemens, "Transconductance"];
  const GDS = ["gds", "gds", siemens, "Output conductance"];
  const OF_MOS = [
    ["id", "Id", amperes, "Current into the drain"],
    VGS,
    VDS,
    ["vbs", "Vbs", volts, "Bulk to source"],
    ["vth", "Vth", volts, "Threshold voltage"],
    ["vdsat", "Vdsat", volts, "Saturation starts at this Vds"],
  ];
  const POINT = {
    nmos: OF_MOS,
    pmos: OF_MOS,
    mosfet: OF_MOS,
    jfet: [OF_MOS[0], VGS, VDS, GM, GDS],
    bjt: [
      ["ic", "Ic", amperes, "Current into the collector"],
      ["ib", "Ib", amperes, "Current into the base"],
      ["vbe", "Vbe", volts, "Base to emitter"],
      ["vce", "Vce", volts, "Collector to emitter"],
      ["betad", "Beta", digits, "Ic / Ib"],
      GM,
    ],
    diode: [
      ["id", "Current", amperes, "From the anode to the cathode"],
      ["vd", "Voltage", volts, "Anode to cathode"],
      ["req", "Resistance", OHM, "For small signals"],
      ["cap", "Capacitance", farads, ""],
    ],
  };
  POINT.npn = POINT.pnp = POINT.bjt;
  const OTHERS = [
    [/^i/, amperes],
    [/^v/, volts],
    [/^g(m|ds)/, siemens],
    [/^c/, farads],
    [/^r/, OHM],
    [/^ft$/, (x) => amount(x, "Hz")],
  ]; // by the names of all others
  // `{main: [[words, text, what it is]], more: [...]}` of an element with an operating point
  // (`op`). `pins`: its nets; `bulk`: the current through its bulk, if that conducts
  function point(kind, { op, pins = [], polarity }, bulk) {
    const left = new Map(Object.entries(op));
    const main = [];
    const add = (words, text, title) => text !== undefined && main.push([words, text, title]);
    const isMos = POINT[kind] === OF_MOS;
    const id = op.id ?? op.ic;
    const { vgs, vds, vth, vdsat, gm, gds, region = "", v, i } = op;
    if (region) {
      add(
        "Region",
        (REGIONS.find(([test]) => test.test(region)) || ["", start(region)])[1],
        "As the simulator has it",
      );
    }
    left.delete("region");
    for (const [name, words, write, title] of POINT[kind] || []) {
      if (left.delete(name) && (name !== "vbs" || op.vbs)) add(words, write(op[name]), title);
    }
    if (isMos) {
      if (bulk) {
        main.splice(region ? 2 : 1, 0, [
          "Bulk current",
          amperes(bulk),
          "The diode between the bulk and the source or the drain conducts",
        ]);
      }
      if (vgs !== undefined && vth !== undefined) {
        add(
          "Overdrive",
          volts((polarity === "p" || kind === "pmos" ? -1 : 1) * (vgs - vth)),
          "Vgs − Vth",
        );
      }
      if (vds !== undefined && vdsat !== undefined && !/^cut/.test(region)) {
        add(
          "Margin",
          volts(Math.abs(vds) - Math.abs(vdsat)),
          "Vds − Vdsat: below zero it is not in saturation",
        );
      }
      for (const [name, words, write, title] of [GM, GDS]) {
        if (left.delete(name)) add(words, write(op[name]), title);
      }
      left.delete("vod"); // (the overdrive)
    }
    if (gm > 0 && Math.abs(id) > 1e-12) {
      add(
        op.id === undefined ? "gm / Ic" : "gm / Id",
        `${digits(gm / Math.abs(id), 3)} /V`,
        "How much gm there is for the current",
      );
    }
    if (gm > 0 && gds > 0) {
      add(
        "gm / gds",
        gm < gds / 1000 ? "0" : digits(gm / gds, 3),
        "The gain that it has by itself",
      );
    }
    if (!POINT[kind] && i !== undefined) {
      // it has two ends
      const [from, to] = (i < 0 ? [pins[1], pins[0]] : pins).map((pin) => (pin || [])[1]);
      const isSource = /^([efgh]|[vi]source|port)$/.test(kind);
      add(
        "Current",
        amperes(Math.abs(i)) + (i && to !== undefined ? `, ${from} → ${to}` : ""),
        "Through it",
      );
      if (v !== undefined) add("Voltage", volts(v), "From its first pin to the second one");
      if (v !== undefined && v * i) {
        add(
          isSource && v * i < 0 ? "Delivers" : "Power",
          amount(Math.abs(v * i), "W"),
          isSource && v * i < 0 ? "Power" : "It becomes heat",
        );
      }
      ["i", "v", "power", "l"].forEach((name) => left.delete(name));
    }
    return {
      main,
      more: [...left].map(([name, x]) => [
        name,
        (OTHERS.find(([test]) => test.test(name)) || ["", digits])[1](x),
        name,
      ]),
    };
  }

  // The operating points of a listing in a few words each: `125 °C`, `vdd = 1.6, 25 °C`, `at 10 ns,
  // 25 °C`
  function points(all) {
    const isMany = (key) => new Set(all.map((one) => one[key])).size > 1;
    const seen = new Map();
    return all.map((one) => {
      const text =
        [
          isMany("run") && (isMany("title") && one.title ? one.title : `run ${one.run}`),
          one.sweep,
          one.time !== undefined && `at ${amount(one.time, "s")}`,
          one.temperature !== undefined && amount(one.temperature, "°C"),
        ]
          .filter(Boolean)
          .join(", ") || "the only one";
      seen.set(text, (seen.get(text) || 0) + 1);
      return seen.get(text) > 1 ? `${text} (${seen.get(text)})` : text;
    });
  }

  // ------------------------------------------------------------- what is simulated
  const ANALYSES = {
    tran: "Transient",
    ac: "AC",
    dc: "DC sweep",
    op: "Operating point",
    noise: "Noise",
    tf: "Transfer function",
    pz: "Poles and zeros",
    sens: "Sensitivity",
    four: "Fourier",
    fft: "FFT",
    lin: "S-parameters",
    hb: "Harmonic balance",
    hbac: "Harmonic balance, AC",
    hbnoise: "Harmonic balance, noise",
    sn: "Periodic steady state",
    snac: "Periodic AC",
    snnoise: "Periodic noise",
    ptdnoise: "Noise over time",
    lstb: "Loop stability",
    stateye: "Eye diagram",
    mc: "Monte Carlo",
  };
  const POINTS = { dec: "points per decade", oct: "points per octave", lin: "points" };
  // A command of the netlist in words, `[what it is, how]`: `.tran 10n 200u` is ["Transient", "to
  // 200 µs, step 10 ns"]. What is not known stays as it is written
  function analysis(text) {
    const [, name, all] = /^\s*\.(\w+)\s*(.*)$/.exec(
      text.replace(/\s\$.*$/, "").replace(/\s*=\s*/g, "="),
    ) || ["", "", text];
    const [own, ...swept] = all.split(/\bsweep\b/i);
    const kind = name.toLowerCase();
    const words = own.trim().split(/\s+/).filter(Boolean);
    const plain = words.filter((word) => !word.includes("="));
    const write = (word, unit) => (number(word) === undefined ? word : amount(number(word), unit));
    const [a, b, c, d] = plain;
    const by = POINTS[(a || "").toLowerCase()];
    let how = own.trim();
    if (kind === "tran" && b) {
      how = `to ${write(plain[2 * Math.floor(plain.length / 2) - 1], "s")}, step ${write(a, "s")}`;
    } else if (kind === "ac" && by && d) how = `${write(c, "Hz")} to ${write(d, "Hz")}, ${b} ${by}`;
    else if (kind === "dc" && d && number(b) !== undefined) {
      how = `${a} from ${b} to ${c}, step ${d}${plain.length > 4 ? `, ${plain.slice(4).join(" ")}` : ""}`;
    } else if (kind === "noise" && b) how = `of ${a}, input ${b}`;
    const runs = /\bmonte=(\w+)/i.exec(all);
    return [
      ANALYSES[kind] || `.${name}`,
      [
        how,
        runs && kind !== "mc"
          ? `Monte Carlo with ${runs[1]} runs`
          : swept.length > 0 && `for ${swept.join(" ").trim()}`,
      ]
        .filter(Boolean)
        .join(", "),
    ];
  }
  // `.meas tran delay trig …`: [its name, what is measured]
  const measure = (text) =>
    (
      /^\s*\.\w+\s+(?:(?:tran|ac|dc|noise|hb\w*|sn\w*|fft|four|lstb|ptdnoise)\s+)?(\S+)\s*(.*)$/i.exec(
        text,
      ) || ["", text, ""]
    ).slice(1);
  // `.lib '/pdk/models.lib' tt`: "tt of models.lib"
  const corner = ({ section, library }) => `${section} of ${library.split("/").pop()}`;

  // ------------------------------------------------------------------ counts
  const whole = (n) => n.toLocaleString("en-US");
  const some = (n, one, many = one + "s") => `${whole(n)} ${n === 1 ? one : many}`;
  // "a", "a and b", "a, b and c"; and when there are more than `most`, "a and 4 others"
  const names = (all, most = 2) => {
    const told =
      all.length > most
        ? [...all.slice(0, most - 1), `${whole(all.length - most + 1)} others`]
        : all;
    return told.length > 1
      ? `${told.slice(0, -1).join(", ")} and ${told[told.length - 1]}`
      : told.join("");
  };
  // of a cell
  const used = (n) => (n === 0 ? "not used" : n === 1 ? "used once" : `used ${whole(n)} times`);
  const short = (n) =>
    n >= 1e9
      ? digits(n / 1e9, 3) + " G"
      : n >= 1e6
        ? digits(n / 1e6, 3) + " M"
        : n >= 1e4
          ? digits(n / 1e3, 3) + " k"
          : whole(n);
  const start = (text) => text[0].toUpperCase() + text.slice(1);
  const when = (time) =>
    // `time` in milliseconds
    new Date(time).toLocaleString([], { dateStyle: "medium", timeStyle: "short" });
  // The same in short: `13:05`, `yesterday at 13:05`, `3 Mar at 13:05`; and the day alone
  const clock = (time) => {
    const at = new Date(time);
    return [at.getHours(), at.getMinutes()].map((n) => String(n).padStart(2, "0")).join(":");
  };
  function day(time, now = Date.now()) {
    const [at, today] = [time, now].map((one) => new Date(one));
    const days = Math.round(
      (new Date(today.getFullYear(), today.getMonth(), today.getDate()) -
        new Date(at.getFullYear(), at.getMonth(), at.getDate())) /
        864e5,
    );
    return days === 0
      ? "today"
      : days === 1
        ? "yesterday"
        : at.toLocaleDateString("en-GB", {
            day: "numeric",
            month: "short",
            ...(at.getFullYear() !== today.getFullYear() && { year: "numeric" }),
          });
  }
  const moment = (time, now) =>
    day(time, now) === "today" ? clock(time) : `${day(time, now)} at ${clock(time)}`;

  const kind = (name) => KINDS[name] || KINDS.other;
  const tag = (name) => TAGS[name] ?? name.toUpperCase();
  // What a list of kinds has: "2 NMOS transistors, 1 resistor"
  function kinds(all) {
    const counts = new Map();
    for (const name of all) counts.set(kind(name), (counts.get(kind(name)) || 0) + 1);
    return [...counts]
      .map(([words, n]) => some(n, words, /[s)]$/.test(words) ? words : undefined))
      .join(", ");
  }
  return {
    kind,
    kinds,
    tag,
    pin,
    amount,
    number,
    valuesOf,
    values,
    parameters,
    isLayout,
    brief,
    about,
    changes,
    isSmall,
    steps,
    stepWords,
    paramWords,
    lineWords,
    summary,
    waveChange,
    match,
    point,
    points,
    volts,
    amperes,
    analysis,
    measure,
    corner,
    whole,
    some,
    names,
    used,
    short,
    start,
    when,
    clock,
    day,
    moment,
  };
})();
if (typeof module !== "undefined") module.exports = Words;
