// The skill with which the agent proves in a simulator what it says of a circuit
// (../skills/verify-with-simulator): its files, and its decks with the cells of the example. With
// `hspice` in the PATH the decks run as well, and have to show what they claim.
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const { execFileSync, spawnSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { toolsOf } = require("../tools");
const { circuitOf, tool, tools } = require("./circuit");

const SKILL = path.join(__dirname, "../skills/verify-with-simulator");
const read = (name) => fs.readFileSync(path.join(SKILL, name), "utf8");
const EXAMPLE = path.join(__dirname, "../../circuit/example/ldo.sp");
const VIRTUOSO = path.join(__dirname, "virtuoso.sp");
const IO = path.join(__dirname, "levelshifter.sp");
// Each deck: where its cell stands in which netlist, and what a simulation shows then, from … to
const DECKS = {
  gate: {
    of: "XOSC.XEN",
    says: {
      y_00: [1.19, 1.21],
      y_10: [1.19, 1.21],
      y_01: [1.19, 1.21],
      y_11: [-0.01, 0.01],
      i_00: [-1e-6, 1e-6],
      i_11: [-1e-6, 1e-6],
      t_fall: [1e-13, 1e-9],
    },
  },
  levelshifter: {
    from: IO,
    of: "xi2",
    says: {
      low_right: [-0.01, 0.01],
      high_right: [1.79, 1.81],
      low_wrong: [-0.01, 0.01],
      high_wrong: [1.79, 1.81],
      i_low: [-1e-7, 1e-7],
      i_high: [-1e-7, 1e-7],
      t_rise: [1e-12, 1e-9],
      t_fall: [1e-12, 1e-9],
    },
  },
  flipflop: { of: "XDIV", says: { ratio: [1.99, 2.01], vhigh: [1.15, 1.35], vlow: [-0.15, 0.05] } },
  amplifier: {
    of: "XLDO.XAMP",
    says: {
      gain_db: [40, 46],
      f_unity: [1e8, 4e8],
      margin: [45, 100],
      from_v: [0.2, 0.6],
      to_v: [1.3, 1.7],
    },
  },
  regulator: {
    of: "XLDO",
    says: { v_no_load: [1.19, 1.21], v_load: [1.19, 1.21], slope: [1.95, 2.05] },
  },
  oscillator: { of: "XOSC", says: { freq: [1e9, 1e12], swing_off: [-0.001, 0.001] } },
  bias: { of: "XLDO.XBIAS", says: { i_ramp: [2e-5, 4e-5], i_dead: [-1e-8, 1e-8] } },
  comparator: {
    from: VIRTUOSO,
    of: "xi0",
    says: {
      d1: [0.8, 1],
      d2: [-1, -0.8],
      d3: [0.8, 1],
      d4: [-1, -0.8],
      reset_p: [0.85, 0.95],
      reset_n: [0.85, 0.95],
    },
  },
  whole: { says: { vcore_end: [1.19, 1.21] } },
};
// The example has mistakes on purpose, and the models and sizes of the other netlist are only for
// looking at
const REPAIRED = [
  [/^MPD2/m, "*MPD2"],
  [/^MPB y b vdd vss/m, "MPB y b vdd vdd"],
  [/ m=2$/gm, " m=1"],
  [
    /^\.MODEL (\S+) ([NP])MOS LEVEL=54/gm,
    (_, name, type) =>
      `.model ${name} ${type}mos level=1 vto=${type === "P" ? -0.3 : 0.3} kp=${type === "P" ? "100u" : "300u"} lambda=0.1 tox=2n`,
  ],
];

// Puts a deck and its netlist, repaired, into this folder
async function prepare(name, folder) {
  const deck = path.join(folder, `${name}.sp`);
  const text = read(`decks/${name}.sp`);
  const file = path.join(folder, text.match(/^\.include '(.*)'$/m)[1]);
  const { of, from = EXAMPLE } = DECKS[name];
  fs.writeFileSync(deck, text);
  if (of) {
    const circuit = await circuitOf(from);
    const { text: said, isError } = await toolsOf(circuit, () => folder).call("circuit_save_cell", {
      cells: [of],
      file,
    });
    circuit.dispose();
    assert.ok(!isError, said);
  } else {
    fs.copyFileSync(from, file);
  }
  fs.writeFileSync(
    file,
    REPAIRED.reduce((now, [was, is]) => now.replace(was, is), fs.readFileSync(file, "utf8")),
  );
  return deck;
}
function folderOf(t) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "verify-"));
  t.after(() => fs.rmSync(folder, { recursive: true }));
  return folder;
}

test("the skill has a head as other agents read it, too, and every file that it speaks of", () => {
  const texts = ["SKILL.md", "testbenches.md", "simulators.md"].map(read);
  const [, head] = texts[0].match(/^---\n(.*?)\n---\n/s);
  const value = (key) => head.match(new RegExp(`^${key}: (.*)$`, "m"))[1];
  assert.equal(value("name"), path.basename(SKILL));
  assert.ok(value("description").length <= 1024);
  const decks = fs.readdirSync(path.join(SKILL, "decks")).sort();
  assert.deepEqual(
    decks,
    Object.keys(DECKS)
      .map((name) => `${name}.sp`)
      .sort(),
  );
  for (const name of [...decks.map((one) => `decks/${one}`), "testbenches.md", "simulators.md"]) {
    assert.ok(
      texts.some((text) => text.includes(`\`${name}\``)),
      `nothing leads to ${name}`,
    );
  }
});

test(
  "what the model is told to use is there: the tools, the skill and its decks",
  { skip: !tool },
  async () => {
    const {
      about,
      prompts,
      tools: list,
    } = await toolsOf({ state: () => undefined, tools }, () => "/").list();
    const PROMPTS = path.join(__dirname, "../harness/prompts");
    const skills = fs.readdirSync(path.dirname(SKILL));
    const told = {
      "about.js": [about, ...prompts.map(({ text }) => text)].join("\n"),
      ...Object.fromEntries(
        fs
          .readdirSync(PROMPTS)
          .map((name) => [name, fs.readFileSync(path.join(PROMPTS, name), "utf8")]),
      ),
    };
    for (const name of ["SKILL.md", "testbenches.md", "simulators.md"]) told[name] = read(name);
    for (const [name, text] of Object.entries(told)) {
      for (const [one] of text.matchAll(/\bcircuit_\w+/g)) {
        assert.ok(
          list.some((tool) => tool.name === one),
          `${name}: ${one}`,
        );
      }
      for (const [one] of text.matchAll(/\bdecks\/\w+\.sp\b/g)) {
        assert.ok(fs.existsSync(path.join(SKILL, one)), `${name}: ${one}`);
      }
      for (const [, one] of text.matchAll(/\bskill ([a-z]+(?:-[a-z]+)+)/g)) {
        assert.ok(skills.includes(one), `${name}: ${one}`);
      }
    }
    assert.ok(
      /\bskill verify-with-simulator\b/.test(told["about.js"]) &&
        /\bcircuit_save_cell\b/.test(told["SKILL.md"]),
    ); // (or this looks for nothing)
  },
);

test(
  "each deck reads without a mistake, with the cell that circuit_save_cell writes",
  { skip: !tool },
  async (t) => {
    const folder = folderOf(t);
    for (const name of Object.keys(DECKS)) {
      const circuit = await circuitOf(await prepare(name, folder));
      const { rows, errors, warnings } = await circuit.ask("checks");
      const { elements } = await circuit.ask("children", "");
      circuit.dispose();
      assert.deepEqual(
        [errors, warnings, elements.filter((e) => e.missing).length],
        [0, 0, 0],
        `${name}: ${JSON.stringify(rows)}`,
      );
    }
  },
);

const hasHspice = spawnSync("hspice", ["-v"], { stdio: "ignore" }).error === undefined;
const UNITS = {
  a: 1e-18,
  f: 1e-15,
  p: 1e-12,
  n: 1e-9,
  u: 1e-6,
  m: 1e-3,
  k: 1e3,
  x: 1e6,
  g: 1e9,
  t: 1e12,
};
test("each deck shows in HSPICE what it claims", { skip: !tool || !hasHspice }, async (t) => {
  const folder = folderOf(t);
  for (const [name, { says }] of Object.entries(DECKS)) {
    await prepare(name, folder);
    try {
      execFileSync("hspice", ["-i", `${name}.sp`, "-o", name], { cwd: folder, stdio: "ignore" });
    } catch {
      /* its listing says why */
    }
    const listing = fs.readFileSync(path.join(folder, `${name}.lis`), "latin1");
    assert.match(listing, /job concluded/, `${name}: ${listing.match(/\*\*error\*\*.*/g)}`);
    for (const [measure, [from, to]] of Object.entries(says)) {
      const [, text, unit] = listing.match(
        new RegExp(`^\\s*${measure}\\s*=\\s*([-+.\\de]+|failed)([a-z]?)`, "m"),
      ) || ["", "not there"];
      const value = text * (UNITS[unit] ?? 1);
      assert.ok(value >= from && value <= to, `${name}: ${measure} is ${text}${unit ?? ""}`);
    }
  }
});
