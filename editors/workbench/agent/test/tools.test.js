// node --test editors/workbench/agent/test/*.test.js CIRCUIT_ENGINE: the program that engine/ is
// built to
//
// What the window adds to the tools of the library: what the person sees and has selected, and the
// history of the netlist. What a tool of the library answers is tested there
// (tests/agent_*_test.cc)
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { toolsOf } = require("../tools");
const { circuitOf, tool, tools } = require("./circuit");

const EXAMPLE = path.join(__dirname, "../../circuit/example/ldo.sp");
const VIRTUOSO = path.join(__dirname, "virtuoso.sp");
const skip = !tool && "CIRCUIT_ENGINE is not set";
// Files in a folder of their own, `{ name: text }`; the path of the first one
function written(t, files) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-"));
  const names = Object.keys(files);
  t.after(() => fs.rmSync(folder, { recursive: true }));
  for (const name of names) fs.writeFileSync(path.join(folder, name), files[name]);
  return path.join(folder, names[0]);
}
// A copy of this netlist with other texts in it
const changed = (t, deck, ...changes) =>
  written(t, {
    "new.sp": changes.reduce(
      (text, [from, to]) => {
        assert.ok(text.includes(from), from);
        return text.replace(from, to);
      },
      fs.readFileSync(deck, "utf8"),
    ),
  });
async function open(t, deck, listing) {
  const circuit = await circuitOf(deck, listing);
  t.after(() => circuit.dispose());
  const tools = toolsOf(circuit, () => path.dirname(deck));
  const { tools: list } = await tools.list();
  // (the harness refuses a call with an argument that the tool does not have)
  const call = (name, given = {}) => {
    const { schema } = list.find((one) => one.name === `circuit_${name}`) || {};
    if (schema) {
      assert.deepEqual(
        Object.keys(given).filter((key) => !schema.properties[key]),
        [],
      );
    }
    return tools.call(`circuit_${name}`, given);
  };
  const say = async (name, given) => {
    const { text, isError } = await call(name, given);
    assert.ok(!isError, text);
    return text;
  };
  const refuse = async (name, given) => {
    const { text, isError } = await call(name, given);
    assert.ok(isError, text);
    return text;
  };
  return { circuit, tools, say, refuse };
}

// The harness asks the person before a file is read or written, and only for these arguments
// (harness/workbench.go). In "Only look" it takes the tools that write nothing
test(
  "each tool says which of its arguments are files, and whether it writes one",
  { skip },
  async () => {
    const { about, tools: list } = await toolsOf(
      { state: () => undefined, tools },
      () => "/",
    ).list();
    const read = (...files) => ({ files, writes: [], readOnly: true });
    assert.deepEqual(
      Object.fromEntries(
        list.map(({ name, files, writes, readOnly }) => [
          name.replace("circuit_", ""),
          { files, writes, readOnly },
        ]),
      ),
      {
        ...Object.fromEntries(
          ["overview", "level", "net", "trace", "find", "devices", "values", "checks", "text"].map(
            (name) => [name, read("netlist")],
          ),
        ),
        compare: read("file", "netlist"),
        save_cell: { files: ["netlist"], writes: ["file"], readOnly: false },
        show: read(),
        history: read(),
        open: read("file"),
      },
    );
    for (const { name, schema, files, writes } of list) {
      for (const [key, { description }] of Object.entries(schema.properties)) {
        assert.equal(
          /^(file|netlist)$/.test(key),
          [...files, ...writes].includes(key),
          `${name}: ${key} (${description})`,
        );
      }
    }
    // what the window adds to the tools of the library
    const { circuit_level: level, circuit_compare: compare } = Object.fromEntries(
      list.map((one) => [one.name, one]),
    );
    assert.deepEqual(
      [Object.keys(level.schema.properties), level.schema.required],
      [["path", "only", "first", "netlist", "selected"], []],
    );
    assert.deepEqual(
      [
        Object.keys(compare.schema.properties),
        compare.schema.required,
        /With `version` it is an earlier state/.test(compare.description),
      ],
      [["file", "cell", "first", "netlist", "version"], [], true],
    );
    // (an agent that reads only the beginning of it knows what the tools are for, and how things
    // are named)
    assert.match(
      about,
      /^The person designs circuits\. [^]*The tools circuit_… know a netlist[^]*A path names an instance[^]*They can select several/,
    );
    assert.ok(
      about.indexOf("They can select several") < 2000,
      String(about.indexOf("They can select several")),
    );
  },
);

test(
  "a question about the netlist goes to the library, with the level that is open and the folder that the agent works in",
  { skip },
  async (t) => {
    const { say, refuse, circuit } = await open(t, EXAMPLE);
    assert.match(
      await say("overview"),
      /^Netlist: [^\n]*ldo\.sp\n50 transistors, 8 cells\. [^]*\nChecks: 0 errors, 2 warnings, 0 notes$/,
    );
    assert.match(await say("text"), /^ldo\.sp:1 to /); // (the top level is open)
    await circuit.show("XLDO.XAMP");
    for (const given of [{}, { path: "error_amp" }]) {
      assert.match(await say("text", given), /^ldo\.sp:\d+ to \d+\n *\d+\t\.subckt error_amp/);
    }
    // (a net is looked for there, and told with its whole name)
    assert.match(await say("net", { net: "out" }), /^XLDO\.gate/);
    assert.match(await refuse("net", { net: "nix" }), /^Nothing in the netlist is called nix\./);
    assert.match(await refuse("nix"), /no tool/);
    const closed = await toolsOf({ state: () => undefined, tools }, () => "/").call(
      "circuit_overview",
    );
    assert.deepEqual(
      [
        closed.isError,
        /^No netlist is open in the workbench\. Open one with circuit_open/.test(closed.text),
      ],
      [true, true],
    );
  },
);

test("another netlist, by its file: the person goes on with the open one", { skip }, async (t) => {
  const { say, refuse, circuit } = await open(t, EXAMPLE);
  const netlist = "../../agent/test/virtuoso.sp";
  const asked = [];
  await circuit.show("XLDO.XAMP");
  await circuit.compare(EXAMPLE);
  assert.match(
    await say("net", { net: "/I0/net3", netlist }),
    /^xi0\.net3, all that is on it in all levels:\n/,
  );
  // (and not the level that is open in the window)
  assert.match(await say("level", { netlist }), /^The top level of [^\n]*virtuoso\.sp/);
  assert.ok(!(await say("overview", { netlist })).includes("It is compared with"));
  assert.match(await say("compare", { file: netlist, netlist }), /\nThe circuit is the same\./);
  assert.equal(circuit.state().changes.name, "ldo.sp"); // (what the person compares stays)
  assert.match(await refuse("net", { net: "a", netlist: "none.sp" }), /none\.sp/);
  assert.match(
    await refuse("level", { selected: true, netlist }),
    /leave out netlist, or selected/,
  );
  assert.match(
    await refuse("compare", { version: "tape-out", netlist }),
    /The versions in circuit_history are those of the open one/,
  );
  assert.match(
    await say("compare", { file: netlist, netlist, version: "" }),
    /\nThe circuit is the same\./,
  ); // (what a model leaves out so)
  // the open one by its file is the open one
  for (const own of [EXAMPLE, "ldo.sp", "", " ", null]) {
    assert.match(await say("text", { netlist: own }), /\.subckt error_amp/);
  }
  const closed = toolsOf(
    {
      state: () => undefined,
      tools,
      askOther: async (...question) => {
        asked.push(question);
        return { text: "said" };
      },
    },
    () => "/there",
  );
  assert.deepEqual(
    [await closed.call("circuit_net", { net: "a", netlist: "tb.sp" }), asked],
    [{ text: "said" }, [["tool", "circuit_net", '{"net":"a","netlist":"tb.sp"}', "/there", ""]]],
  ); // (also when none is open)
});

test("a device, a block, a net or a cell, shown to the person", { skip }, async (t) => {
  const { say, refuse, circuit } = await open(t, EXAMPLE);
  assert.equal(
    await say("show", { names: ["XLDO.XAMP.MN0"] }),
    "The person now sees MN0 in the schematic of XLDO.XAMP.",
  );
  await say("show", { names: ["XLDO.XAMP"], inside: true });
  await say("show", { names: ["tail"] }); // in the level that is open now
  await say("show", { names: ["XDIV.XM.MNK"] });
  assert.equal(
    await say("show", { names: ["error_amp"] }),
    "The person now sees the schematic of XLDO.XAMP (cell error_amp).",
  );
  assert.deepEqual(circuit.shown, [
    ["XLDO.XAMP", { part: "MN0" }],
    ["XLDO.XAMP", undefined],
    ["XLDO.XAMP", { net: "tail" }],
    ["XDIV.XM", { part: "MNK" }],
    ["XLDO.XAMP", undefined],
  ]);
  assert.match(await refuse("show", { names: ["mp"] }), /Similar names: XOSC\.XI2\.MP/);
});

test(
  "a part of the circuit: several devices and nets, which the person has selected, or which the agent shows",
  { skip },
  async (t) => {
    const { say, refuse, circuit, tools } = await open(t, EXAMPLE, EXAMPLE.replace(/sp$/, "lis"));
    await circuit.show("XLDO.XAMP");
    assert.match(await refuse("level", { selected: true }), /^The person has selected nothing/);
    circuit.select({ parts: ["MN1", "MN2", "MN0"], nets: ["pd_n"] });
    const told = await tools.context();
    assert.match(
      told,
      /\nSelected: 3 elements and 1 net of this level:\n60 MN0 d=tail [^\n]*\n61 MN1 [^\n]*\n62 MN2 [^\n]*\nNets only between them: tail\nNets to the rest of the circuit: /,
    );
    for (const part of [
      "mirror (MP3, MP4, MPD2)",
      "out (a port of the cell, MP4, MPD)",
      "inp (a port of the cell)",
      "\nSupplies: vss\n",
      "\nThe nets that are selected: pd_n (MPD2)\n",
      "\nTo match: Differential pair MN1, MN2 (the same size)\n",
    ]) {
      assert.ok(told.includes(part), part);
    }
    assert.ok(!told.includes("MP3 :"), "a mirror that is not in this part");
    const level = await say("level", { selected: true });
    assert.match(
      level,
      /^In XLDO\.XAMP \(cell error_amp, ldo\.sp:59\) the person has selected 3 elements and 1 net\.\nThese elements, with their lines, and behind \| the operating point of ldo\.lis:\n60 MN0 /,
    );
    for (const part of [
      "Nets only between them: tail",
      "Voltages: ",
      "tail=144.3u",
      "warning: MN0, the tail current of the differential pair MN1, MN2, is not in saturation",
    ]) {
      assert.ok(level.includes(part), part);
    }
    assert.ok(
      !/MPD2 is open/.test(level.replace(/pd_n \(MPD2\)/, "")),
      "a check of a device that is not in this part",
    );
    // nets alone
    circuit.select({ nets: ["tail", "vbn"] });
    assert.match(
      await tools.context(),
      /\nSelected: 2 nets of this level:\nThe nets that are selected: tail \(MN0, MN1, MN2\); vbn \(a port of the cell, MN0\)\n/,
    );

    // what the agent shows
    assert.equal(
      await say("show", { names: ["XLDO.XAMP.MP3", "MP4", "XLDO.XAMP.mirror"], alone: true }),
      "The person now sees only MP3, MP4 and the net mirror in the schematic of XLDO.XAMP.",
    );
    assert.equal(
      await say("show", { names: ["COUT"] }),
      "The person now sees COUT in the schematic of the top level.",
    );
    assert.equal(
      await say("show", { names: ["XLDO", "COUT"] }),
      "The person now sees XLDO and COUT in the schematic of the top level.",
    );
    assert.deepEqual(circuit.shown.slice(1), [
      ["XLDO.XAMP", { parts: ["MP3", "MP4"], nets: ["mirror"] }, "alone"],
      ["", { part: "COUT" }],
      ["", { parts: ["XLDO", "COUT"], nets: [] }],
    ]);
    assert.match(
      await refuse("show", { names: ["XLDO.XAMP.MN1", "XLDO.R1"] }),
      /^MN1 in the schematic of XLDO\.XAMP, but R1 in the schematic of XLDO: the person sees one level at a time/,
    );
    assert.match(
      await refuse("show", { names: ["XLDO.R1", "error_amp"] }),
      /^The schematic of XLDO\.XAMP \(cell error_amp\) is a level of its own/,
    );

    // of a large part the messages have only the beginning
    const many = await open(
      t,
      written(t, {
        "many.sp": `* many\n${Array.from({ length: 300 }, (_, k) => `R${k} n${k} n${k + 1} ${k + 1}`).join("\n")}\n.end\n`,
      }),
    );
    many.circuit.select({ parts: Array.from({ length: 250 }, (_, k) => `R${k}`) });
    assert.match(
      await many.tools.context(),
      /\nSelected: 250 elements of this level\. circuit_level with selected: true has all of them, and their nets\. The first 40:\n2 R0 n0 n1 r=1\n[^]*\n41 R39 [^\n]*$/,
    );
    assert.match(
      await many.say("level", { selected: true, first: 201 }),
      /These elements, 201 to 250 of 250, with their lines:\n202 R200 [^]*\nNets only between them: n\{0\.\.249\}\nNets to the rest of the circuit: n250 \(R250\)\n/,
    );
  },
);

test("names as the schematic in Virtuoso has them, and those in a text", { skip }, async (t) => {
  const { say, circuit, tools } = await open(t, VIRTUOSO);
  await say("show", { names: ["/I0/M7"] });
  await say("show", { names: ["M7"] }); // xi0 is open now
  await say("show", { names: ["q<1>"] });
  assert.deepEqual(circuit.shown, [
    ["xi0", { part: "mm7" }],
    ["xi0", { part: "mm7" }],
    ["", { net: "q<1>" }],
  ]);
  // from the top, wherever the person is; and a name alone is looked for there, too
  await circuit.show("xi1<1>");
  assert.deepEqual(
    [await tools.places.known("/I0/M1"), await tools.places.known("I0")].map(({ at, what }) => [
      at,
      what,
    ]),
    [
      ["xi0", { part: "mm1" }],
      ["", { part: "xi0" }],
    ],
  );
  // a word that is only perhaps a name: an element, or a cell
  for (const [word, isOne] of [
    ["xi0", true],
    ["INV", true],
    ["r999999", false],
    ["net1", false],
  ]) {
    assert.equal(Boolean(await tools.places.known(word, ["", "xi0"], true)), isOne, word);
  }
});

test("the history of the netlist, as the circuit plugin tells it", { skip }, async (t) => {
  const { say, refuse, circuit, tools } = await open(t, EXAMPLE);
  const ids = ["aaaa1111", "aaaa2222", "bbbb3333", "cccc4444"].map((id) => id.padEnd(40, "0"));
  const time = new Date(2020, 2, 3, 14, 5).getTime();
  const asked = [];
  const all = [
    {
      id: ids[0],
      time,
      by: "back",
      title: "Took back: M1 is wider",
      words: ["inv: M1 W 2 → 1 µm"],
    },
    {
      id: ids[1],
      time,
      by: "agent",
      title: "M1 is wider",
      text: "It was\ntoo weak.",
      turn: "t1",
      asked: "Make it\nfaster",
      words: Array.from({ length: 9 }, (_, k) => `c${k}: M1 W 1 → 2 µm`),
    },
    { id: ids[2], time, by: "virtuoso", title: "New netlist from Virtuoso", name: "Tape-out" },
    { id: ids[3], time, by: "first", title: "First version here" },
  ];
  assert.match(await say("history"), /^No version of this netlist is kept/);
  assert.match(await refuse("compare"), /circuit_history has them/);
  circuit.history = {
    list: async (most) => all.slice(0, most),
    ofElement: async (cell, element) => ({
      found:
        cell === "ldo" && element === "R1"
          ? [
              { version: all[0], row: { element: "R1", is: "renamed", was: "R9" } },
              { version: all[1], row: { element: "R1", is: "new", about: "a b 1k" } },
            ]
          : [],
      unknown: element === "CFF" ? 2 : 0,
    }),
    textsOf: async (was, id) => {
      asked.push([was, id]);
      return {
        [EXAMPLE]: { type: "update" },
        [EXAMPLE.replace("ldo", "new")]: { type: "add", content: "* a\n* b" },
        [EXAMPLE.replace("ldo", "old")]: { type: "delete" },
      };
    },
    askSince: async (...question) => {
      asked.push(question);
      return { text: "the text is not there", isError: true };
    },
  };
  assert.equal(
    await say("history"),
    `The versions of ldo.sp, the newest first, each with what it has changed in the circuit:
aaaa1111 3 Mar 2020 at 14:05, the person: Took back: M1 is wider\n  inv: M1 W 2 → 1 µm
aaaa2222 3 Mar 2020 at 14:05, the agent: M1 is wider\n  for “Make it faster”\n  It was too weak.\n  ${[0, 1, 2, 3, 4].map((k) => `c${k}: M1 W 1 → 2 µm`).join("\n  ")}\n  … and 4 more
bbbb3333 3 Mar 2020 at 14:05 “Tape-out”, New netlist from Virtuoso\n  (nobody has compared it with the one before)
cccc4444 3 Mar 2020 at 14:05, First version here`,
  );
  assert.match(await refuse("history", { first: 9 }), /^There are only 4 versions/);
  const one = await say("history", { version: "AAAA2" });
  assert.ok(
    one.includes("c8: M1 W 1 → 2 µm") &&
      one.endsWith(
        "\nldo.sp is different in very many lines\n\nnew.sp is new in it, with 2 lines\n\nold.sp is gone",
      ),
    one,
  );
  assert.match(await say("history", { version: "“tape-out”" }), /^bbbb3333 /);
  assert.match(await say("history", { version: "cccc4444" }), /It is the first one/);
  assert.deepEqual(asked, [
    [ids[2], ids[1]],
    [ids[3], ids[2]],
  ]); // (each from the one before)
  for (const version of ["aaaa", "a", "none"]) {
    assert.match(
      await refuse("history", { version }),
      version === "aaaa"
        ? /^Several versions begin with aaaa/
        : /^No version of this netlist begins with/,
    );
  }
  assert.equal(
    await say("history", { name: "XLDO.R1" }),
    "What has happened to R1 in the cell ldo, the newest first:\naaaa1111 3 Mar 2020 at 14:05, the person: Took back: M1 is wider: R9 is R1 now\naaaa2222 3 Mar 2020 at 14:05, the agent: M1 is wider: it is new, a b 1k",
  );
  assert.match(
    await say("history", { name: "XLDO.R2" }),
    /^Nothing has happened to R2 in the cell ldo/,
  );
  assert.match(
    await say("history", { name: "XLDO.CFF" }),
    /^Nothing is known to have happened to CFF in the cell ldo\. Not known for 2 versions: /,
  );
  for (const [name, why] of [
    ["XLDO.gate", /is a net: name a device/],
    ["error_amp", /is a cell or a level/],
    ["nix", /Nothing in the netlist/],
  ]) {
    assert.match(await refuse("history", { name }), why);
  }
  asked.length = 0;
  assert.match(
    await refuse("compare", { version: "tape-out", cell: "ldo", first: 61 }),
    /^the text is not there/,
  );
  assert.deepEqual(asked, [
    [ids[2], "told", "“Tape-out” (bbbb3333)", path.dirname(EXAMPLE), "ldo", 61],
  ]);
  assert.match(await refuse("compare", { version: "tape-out", file: EXAMPLE }), /not both/);
  // with each message comes what others have changed since the agent has
  assert.match(
    await tools.context(),
    /\nChanged since the agent has changed it last:\n- aaaa1111 3 Mar 2020 at 14:05, the person: Took back: M1 is wider; inv: M1 W 2 → 1 µm$/,
  );
  all.unshift(
    ...Array.from({ length: 7 }, (_, k) => ({
      ...all[0],
      id: `dddd${k}`,
      title: "Changed by hand",
      by: "hand",
      words: undefined,
    })),
  );
  const told = await tools.context();
  assert.ok(
    told.includes(
      "\nChanged since the agent has changed it last (8 versions, circuit_history has them):\n- dddd0 ",
    ) && told.split("\n- ").length === 6,
    told,
  );
  circuit.history.list = async () => {
    throw new Error("the disk is gone");
  };
  assert.ok(!(await tools.context()).includes("Changed since"));
});

// The engine reads a question from each line, with tabs between its parts, and one of its questions
// writes a file. So what a model names must never begin a line of its own: the tools that only look
// ask the person nothing
test("a name with a line break in it is no question of its own", { skip }, async (t) => {
  const deck = changed(t, EXAMPLE, ["w=50u", "w=60u"]);
  const file = path.join(path.dirname(deck), "cell.sp");
  const { tools, say, circuit } = await open(t, deck);
  await circuit.compare(EXAMPLE);
  circuit.history.askSince = async (id, ...question) => circuit.ask(...question);
  circuit.history.list = async () => [
    { id: "aaaa1111", time: 0, by: "first", title: "First version here" },
  ];
  for (const end of ["\n", "\r\n", "\t\n"]) {
    const name = `XLDO${end}write\t${file}\tXLDO${end}`;
    for (const [tool, given] of [
      ["compare", { cell: name }],
      ["compare", { version: "aaaa", cell: name }],
      ["compare", { file: EXAMPLE, cell: name }],
      ["show", { names: [name] }],
      ["history", { name }],
      ["history", { version: name }],
      ["level", { path: name, only: [name] }],
      ["net", { net: name }],
      ["trace", { net: name, to: name }],
      ["find", { text: name }],
      ["devices", { where: name }],
      ["values", { path: name }],
      ["checks", { path: name }],
      ["text", { path: name }],
    ]) {
      const { text } = await tools.call(`circuit_${tool}`, given);
      assert.ok(text && !fs.existsSync(file), `${tool}: ${text}`);
      // (and each answer is that of its own question)
      assert.match(await say("net", { net: "XLDO.gate" }), /^XLDO\.gate, /);
    }
  }
});

test("another version, and what a change does to the checks", { skip }, async (t) => {
  const deck = changed(t, EXAMPLE, ["MPD2 mirror pd_n", "MPD2 mirror pdb"], ["w=50u", "w=60u"]);
  const { say, refuse, circuit } = await open(t, deck);
  assert.match(await refuse("compare"), /Give the file/);
  const text = await say("compare", { file: EXAMPLE });
  const different =
    "Cell ldo (XLDO): 1 difference\n  changed MPASS (line 73): w 50u → 60u\nCell error_amp (XLDO.XAMP): 1 difference\n  changed MPD2 (line 67): g pd_n → pdb\nGone from the checks: 1\n- warning: The gate of MPD2 is open. ";
  assert.ok(
    text.startsWith(`new.sp, compared with the older ${EXAMPLE} (was → now):\n${different}`),
    text,
  );
  assert.match(await refuse("compare", { file: "none.sp" }), /none\.sp/);
  // what the person has in front now: the file, which the agent has shown them
  assert.ok(
    (await say("compare")).startsWith(`new.sp, compared with ldo.sp (was → now):\n${different}`),
  );
  assert.match(
    await say("compare", { cell: "ldo" }),
    /^new\.sp, compared with ldo\.sp \(was → now\):\nCell ldo \(XLDO\): 1 difference\n {2}changed MPASS [^\n]*$/,
  );
  assert.match(await say("overview"), /\nIt is compared with ldo\.sp \(circuit_compare\)$/);
  // what a change did to the checks (answers.js)
  const was = await open(t, EXAMPLE);
  const checks = (circuit) => circuit.ask("checks", "", "all");
  const news = async (before) => (await circuit.ask("news", "", JSON.stringify(before))).text;
  assert.match(
    await news(await checks(was.circuit)),
    /^Gone from the checks: 1\n- warning: The gate of MPD2 is open/,
  );
  assert.equal(await news(await checks(circuit)), "The checks find nothing new.");
  // (of very many, too. The window shows only the first ones of them)
  const many = (from) =>
    written(t, {
      "many.sp": `* many\nv1 a 0 1\n${Array.from({ length: 1500 }, (_, k) => `r${k} a ${k < from ? 0 : `n${k}x`} 1k`).join("\n")}\n.end\n`,
    });
  const [old, now] = [await open(t, many(0)), await open(t, many(3))];
  const all = await checks(old.circuit);
  assert.deepEqual([all.rows.length, (await old.circuit.ask("checks")).rows.length], [1500, 1000]);
  assert.match(
    (await now.circuit.ask("news", "", JSON.stringify(all))).text,
    /^Gone from the checks: 3\n- note: One end of r0 is open\. [^\n]*\n- note: One end of r1 [^\n]*\n- note: One end of r2 [^\n]*$/,
  );
});
