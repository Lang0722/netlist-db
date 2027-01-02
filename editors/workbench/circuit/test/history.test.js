// What has happened to a netlist, in a window without a screen (window.js), with the real engine
// and the real Git: who has changed it, what is different since then, and the way back.
// CIRCUIT_GIT: the program git; without it, the one of this computer.
const test = require("node:test");
const assert = require("node:assert/strict");
const { execFileSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { windowOf, until, remove } = require("./window");

const ENGINE = process.env.CIRCUIT_ENGINE;
const GIT = process.env.CIRCUIT_GIT || "git";
const LDO = fs.readFileSync(path.join(__dirname, "../example/ldo.sp"), "utf8");
const isThere = (() => {
  try {
    execFileSync(GIT, ["--version"]);
    return true;
  } catch {
    return false;
  }
})();
const it = (name, act) => test(name, { skip: !isThere && "there is no git" }, act);
const changed = (text, ...all) =>
  all.reduce((one, [from, to]) => {
    assert.ok(one.includes(from), `not in the text: ${from}`);
    return one.replace(from, to);
  }, text);
const WIDER = ["pch w=50u l=0.2u m=16", "pch w=60u l=0.2u m=20"];
const LOWER = ["R2 vfb vss 120k", "R2 vfb vss 100k"];
const MORE = ["CFF vout vfb 2p\n", "CFF vout vfb 3p\nRZ vout nz 1k\nCZ nz gate 1p\n"];
const NO_TEXT = "\x00\x01\x02\x03".repeat(100);
const DRIVEN = ["MPD2 mirror pd_n", "MPD2 mirror pdb"];

// A program that is Git, and does this before and after it
const gitWith = (before, after = "") =>
  `#!/bin/sh\n${before}\nGIT_EXEC_PATH="${path.isAbsolute(GIT) ? path.dirname(GIT) : ""}" "${GIT}" "$@"\nis=$?\n${after}\nexit $is\n`;

// A folder with these files: `{ name: text }`. `window()`: one that opens the first of them; all of
// them have the same history. `state`: what the plugin has kept in another one
function desk(t, files = { "ldo.sp": LDO }) {
  const top = fs.mkdtempSync(path.join(os.tmpdir(), "history-"));
  const at = (name) => path.join(top, "work", name);
  const [deck] = Object.keys(files);
  t.after(() => remove(top));
  const put = (name, text) => {
    fs.mkdirSync(path.dirname(at(name)), { recursive: true });
    fs.writeFileSync(at(name), text);
  };
  const textOf = (name = deck) => fs.readFileSync(at(name), "utf8");
  const write = (name, ...changes) => put(name, changed(textOf(name), ...changes));
  for (const [name, text] of Object.entries(files)) put(name, text);
  async function window({ first = deck, settings, state } = {}) {
    const w = windowOf(t, {
      state,
      settings: {
        "circuit.engine": ENGINE,
        "circuit.git": GIT,
        "circuit.historyFolder": path.join(top, "history"),
        ...settings,
      },
    });
    await w.start("circuit");
    await w.circuit.open(at(first));
    const page = w.pages["circuit.schematic"];
    const { history } = w.circuit;
    const versions = () => page.last("history").versions;
    const tell = (step, more) => page.tells("history", { do: step, ...more });
    const own = {
      w,
      page,
      history,
      versions,
      tell,
      // The program ends, and begins again
      next: (more) => {
        const state = { circuit: w.circuitContext.globalState.values };
        w.close();
        return window({ state, ...more });
      },
      // The list, when it has so many versions, and words for the newest one
      has: (count) =>
        until(
          () => versions().length === count && (count === 1 || versions()[0].words) && versions(),
          `${count} versions with words`,
        ),
      // The person writes something else in the editor, and saves it
      async edit(name, ...changes) {
        await (await own.type(name, ...changes)).save();
        await w.circuit.read();
      },
      async type(name, ...changes) {
        const document = await w.workspace.openTextDocument(at(name));
        return Object.assign(document, {
          text: changed(document.isDirty ? document.getText() : textOf(name), ...changes),
          isDirty: true,
        });
      },
      // The agent writes it
      async agent(name, who, ...changes) {
        await history.begin(at(name), { by: "agent", ...who });
        write(name, ...changes);
        await history.end(at(name));
        await w.circuit.read();
      },
      // The level that the page has, when it is like that
      shown: (is) =>
        until(() => {
          const level = page.last("level");
          return is(level) && level;
        }, "the level"),
      since: () => {
        const { since } = w.circuit.state();
        return since && [since.title, since.steps.map(({ title }) => title)];
      },
      marks: ({ changes } = w.circuit.state()) =>
        changes &&
        changes.cells.flatMap(({ cell, rows }) =>
          rows.map(({ element, is }) => `${cell} ${element} ${is}`),
        ),
    };
    await until(() => page.last("history") && versions().length, "the first version");
    return own;
  }
  return { top, at, put, write, textOf, window };
}
const short = (all) =>
  all.map(({ by, title, text, words }) => [by, title, text, words && words[0]]);
// Many versions that the agent has made for one question: Git writes all of them in one go.
// `texts`: what the netlist was after each of them
function addMany(place, turn, texts) {
  const data = (text) => `data ${Buffer.byteLength(text)}\n${text}\n`;
  const time = `${Math.floor(Date.now() / 1000)} +0000`;
  const env = {
    PATH: process.env.PATH,
    HOME: path.dirname(place),
    ...(path.isAbsolute(GIT) && { GIT_EXEC_PATH: path.dirname(GIT) }),
  };
  const all = texts.map(
    (text, k) =>
      `commit refs/heads/main\nauthor The agent <agent@workbench> ${time}\ncommitter Circuit Workbench <workbench> ${time}\n${data(`Step ${k}\n\nAsked: Question ${turn}\nTurn: ${turn}`)}${k ? "" : "from refs/heads/main^0\n"}M 100644 inline ldo.sp\n${data(text)}`,
  );
  execFileSync(GIT, [`--git-dir=${place}`, "fast-import", "--quiet"], {
    input: all.join("\n"),
    env,
  });
}

// ------------------------------------------------------------------------ what is recorded

it("whoever changes the netlist: each change is a version, with who it was, why, and what is different", async (t) => {
  const { write, put, textOf, window } = desk(t);
  const { w, edit, agent, has, history } = await window();
  assert.deepEqual(short(await has(1)), [["first", "First version here", "", undefined]]);
  await edit("ldo.sp", LOWER);
  await has(2);
  await agent(
    "ldo.sp",
    {
      title: "A wider pass device",
      text: "The dropout was 180 mV.",
      turn: "a-1",
      asked: "Lower the dropout",
    },
    WIDER,
  );
  await has(3);
  write("ldo.sp", ["CLOAD clk_div 0 50f", "CLOAD clk_div 0 80f"]); // (nobody has told of it)
  await w.circuit.read();
  await has(4);
  const end = history.command({ text: "sed -i s/120k/90k/ ldo.sp", turn: "a-2", asked: "Try 90k" });
  write("ldo.sp", ["R1 vout vfb 120k", "R1 vout vfb 90k"]);
  end();
  await w.circuit.read();
  await has(5);
  put("ldo.sp", `** Generated on: Mar  3 13:20:00 2026\n${textOf("ldo.sp")}`);
  await w.circuit.read(); // (it says from now on when Virtuoso has made it, but it did not before)
  await has(6);
  write("ldo.sp", ["Mar  3 13:20:00", "Mar  3 14:05:00"], DRIVEN);
  await w.circuit.read();
  const all = await has(7);
  assert.deepEqual(short(all), [
    ["virtuoso", "New netlist from Virtuoso", "", "error_amp: MPD2 Gate pd_n → pdb"],
    ["virtuoso", "New netlist from Virtuoso", "", "The circuit is the same"],
    ["agent", "With a command", "sed -i s/120k/90k/ ldo.sp", "ldo: R1 R 120 → 90 kΩ"],
    ["program", "Changed by another program", "", "the top level: CLOAD C 50 → 80 fF"],
    [
      "agent",
      "A wider pass device",
      "The dropout was 180 mV.",
      "ldo: MPASS W 50 → 60 µm, M 16 → 20",
    ],
    ["hand", "Changed by hand", "", "ldo: R2 R 120 → 100 kΩ"],
    ["first", "First version here", "", undefined],
  ]);
  assert.deepEqual(
    [all[4].asked, all[4].turn, all[2].turn, w.boxes],
    ["Lower the dropout", "a-1", "a-2", []],
  );
  // Git itself can read it
  const { place } = w.pages["circuit.schematic"].last("history");
  const log = execFileSync(GIT, [`--git-dir=${place}`, "log", "--format=%an <%ae>"], {
    encoding: "utf8",
    env: { ...process.env, ...(path.isAbsolute(GIT) && { GIT_EXEC_PATH: path.dirname(GIT) }) },
  })
    .trim()
    .split("\n");
  assert.deepEqual(
    [log.length, log[2], log[5]],
    [7, "The agent <agent@workbench>", `${os.userInfo().username} <hand@workbench>`],
  );
});

it("commands that follow each other at once are versions of their own, each with its reason, and another program is not the agent", async (t) => {
  const { at, put, write, window } = desk(t, { "ldo.sp": LDO, "notes.txt": "-" });
  const { w, history, has, versions } = await window();
  const wait = (ms) => new Promise((done) => setTimeout(done, ms));
  const run = (title, ...changes) => {
    const end = history.command({
      title,
      text: `$ ${title}`,
      turn: "1",
      asked: "Lower the dropout",
    });
    write("ldo.sp", ...changes);
    return end;
  };
  // nobody asks for the netlist to be read: at the end of a command that has changed it, it is
  run("A wider pass device", WIDER)();
  await has(2);
  run("A lower R2", LOWER)();
  await has(3);
  history.command({ title: "Nothing in the netlist", text: "$ touch notes.txt", turn: "1" })();
  await wait(200);
  assert.deepEqual(short(versions()).slice(0, 2), [
    ["agent", "A lower R2", "$ A lower R2", "ldo: R2 R 120 → 100 kΩ"],
    ["agent", "A wider pass device", "$ A wider pass device", "ldo: MPASS W 50 → 60 µm, M 16 → 20"],
  ]);
  // an edit that was told is over when it is over: what another program writes right after it is
  // from that
  const edit = history.command({ turn: "1" });
  await history.begin(at("ldo.sp"), { by: "agent", title: "And a zero", turn: "1" });
  write("ldo.sp", MORE);
  await history.end(at("ldo.sp"));
  edit(true);
  await has(4);
  await wait(1600); // (and not so short after the last command)
  write("ldo.sp", DRIVEN);
  await w.circuit.read();
  await has(5);
  assert.deepEqual(
    versions()
      .slice(0, 2)
      .map(({ by, title }) => [by, title]),
    [
      ["program", "Changed by another program"],
      ["agent", "And a zero"],
    ],
  );
  // one that goes on for long, and is not told what it does
  const long = history.command({ text: "$ optimize.py", turn: "2" });
  await wait(50);
  write("ldo.sp", ["CLOAD clk_div 0 50f", "CLOAD clk_div 0 80f"]);
  await w.circuit.read();
  const [{ by, title, text, turn }] = await has(6);
  long();
  assert.deepEqual(
    [by, title, text, turn, w.boxes],
    ["agent", "With a command", "$ optimize.py", "2", []],
  );
  put("notes.txt", "+");
});

it("what was changed while the netlist was not open is a version when it is opened, and a line tells of it", async (t) => {
  const { write, window } = desk(t);
  await window().then(({ w }) => w.close());
  const again = await window();
  assert.deepEqual([again.versions().length, again.since()], [1, undefined]); // (it is as it was)
  again.w.close();
  write("ldo.sp", WIDER);
  const { has, since, page, tell, marks, w } = await window();
  assert.deepEqual(short(await has(2))[0], [
    "program",
    "Changed by another program",
    "It was not open here at that time.",
    "ldo: MPASS W 50 → 60 µm, M 16 → 20",
  ]);
  const told = page.last("changes");
  assert.deepEqual(
    [since(), told.since.isNotice, told.changes],
    [["First version here", ["Changed by another program"]], true, undefined],
  ); // (nothing is marked until somebody asks for it)
  tell("compare", { id: told.since.id });
  await until(marks, "what is different");
  assert.deepEqual(
    [marks(), since()[0], page.last("changes").since.isAsked, page.last("changes").isNew],
    [["ldo MPASS changed"], "First version here", undefined, true],
  ); // (it is the change, and no other comparison)
  // somebody who has never seen this netlist here: an old change is not told of
  w.close();
  const last = await window({ settings: {} });
  assert.equal(last.since(), undefined);
});

it("what the person has not agreed with is there again in the next session, and only that", async (t) => {
  const { at, write, window } = desk(t, { "ldo.sp": LDO, "other.sp": LDO });
  const first = await window();
  await first.agent("ldo.sp", { title: "A wider pass device", turn: "1" }, WIDER);
  const second = await first.next();
  await until(second.marks, "what was not seen yet");
  assert.deepEqual(
    [second.since(), second.marks(), second.versions().length],
    [["First version here", ["A wider pass device"]], ["ldo MPASS changed"], 2],
  );
  // it goes on from there
  await second.agent("ldo.sp", { title: "And a zero", turn: "1" }, MORE);
  assert.deepEqual(
    [second.since()[1], second.marks().length],
    [["And a zero", "A wider pass device"], 4],
  );
  second.page.tells("agree");
  await until(() => !second.since(), "the end of it");
  const third = await second.next();
  assert.deepEqual(
    [third.since(), third.marks(), third.versions().length],
    [undefined, undefined, 3],
  );
  // and nothing older is told with the next change
  write("ldo.sp", LOWER);
  await third.w.circuit.read();
  assert.deepEqual(
    [third.since(), third.marks()],
    [["And a zero", ["Changed by another program"]], ["ldo R2 changed"]],
  );
  // the same of one that the agent has changed while it was not open
  await third.history.begin(at("other.sp"), { by: "agent", title: "The other one", turn: "2" });
  write("other.sp", DRIVEN);
  await third.history.end(at("other.sp"));
  const last = await third.next({ first: "other.sp" });
  await until(last.marks, "what is different in the other one");
  assert.deepEqual(
    [last.since()[1], last.marks()],
    [["The other one"], ["error_amp MPD2 changed"]],
  );
});

it("a program deletes the netlist before it writes it anew, and what it includes first: that is one change", async (t) => {
  const TOP = "* tb\n.include 'amp.inc'\nV1 in 0 1\nX1 in out amp\n.end\n";
  const AMP = ".subckt amp a b\nR1 a b 1k\nC1 b 0 1p\n.ends\n";
  const { watchFile, unwatchFile } = fs;
  const seen = new Map();
  t.after(() => Object.assign(fs, { watchFile, unwatchFile }));
  Object.assign(fs, {
    watchFile: (file, _, act) => seen.set(file, act),
    unwatchFile: (file) => seen.delete(file),
  }); // (Node looks at them every 2.5 s)
  const { at, put: write, window } = desk(t, { "tb.sp": TOP, "amp.inc": AMP });
  const { w, page, has, versions, since, marks, history } = await window();
  const looked = (name) =>
    seen.get(at(name))(fs.existsSync(at(name)) ? fs.statSync(at(name)) : { mtimeMs: 0 });
  const clear = () =>
    ["tb.sp", "amp.inc"].forEach((name) => {
      fs.rmSync(at(name));
      looked(name);
    });
  const count = page.all("level").length;
  clear();
  write("amp.inc", AMP.replace("1p", "5p"));
  // (until it is at rest: nobody can read the netlist now, and nobody tries it)
  await looked("amp.inc");
  assert.deepEqual(
    [w.boxes, versions().length, w.circuit.state().deck, page.all("level").length],
    [[], 1, at("tb.sp"), count],
  );
  write("tb.sp", TOP.replace("V1 in 0 1", "V1 in 0 2"));
  await looked("tb.sp");
  const [{ by, title, words }] = await has(2);
  assert.deepEqual(
    [by, title, words],
    [
      "program",
      "Changed by another program",
      ["the top level: V1 DC 1 → 2 V", "amp: C1 C 1 → 5 pF"],
    ],
  );
  assert.deepEqual(
    [since(), marks()],
    [
      ["First version here", ["Changed by another program"]],
      [" V1 changed", "amp C1 changed"],
    ],
  );
  // somebody wants to read it while it is away: they hear that it cannot be read, and that is no
  // version either
  clear();
  assert.match(await w.circuit.read(), /tb\.sp/);
  assert.deepEqual([w.boxes.length, versions().length], [1, 2]);
  // the agent with a command: it hears of that itself
  const over = history.turn({ turn: "1" });
  const end = history.command({ text: "$ make netlist", turn: "1" });
  await w.circuit.read();
  write("amp.inc", AMP);
  write("tb.sp", TOP);
  end();
  await w.circuit.read();
  assert.deepEqual(
    [(await over()).words, w.boxes.length, (await has(3))[0].by, since()],
    [
      ["the top level: V1 DC 2 → 1 V", "amp: C1 C 5 → 1 pF"],
      1,
      "agent",
      ["Changed by another program", ["With a command"]],
    ],
  );
});

it("of very many files those near the netlist are looked at", async (t) => {
  const models = Array.from({ length: 250 }, (_, k) => `../cad/m${k}.inc`);
  const { watchFile } = fs;
  const seen = new Set();
  t.after(() => Object.assign(fs, { watchFile }));
  Object.assign(fs, { watchFile: (file) => seen.add(file) });
  const { at, window } = desk(t, {
    "tb.sp": `* tb\n${models.map((one) => `.include '${one}'\n`).join("")}.include 'parts/amp.inc'\nX1 in 0 amp\n.end\n`,
    "parts/amp.inc": ".subckt amp a b\nR1 a b 1k\n.ends\n",
    ...Object.fromEntries(models.map((one, k) => [one, `.param p${k}=1\n`])),
  });
  await window();
  assert.deepEqual(
    [seen.has(at("tb.sp")), seen.has(at("parts/amp.inc")), seen.size < 250],
    [true, true, true],
  );
});

it("a netlist that nobody can read is a version as well, and the next one tells what is different from the last good one", async (t) => {
  const { put, textOf, window } = desk(t);
  const { w, has, versions, agent } = await window();
  const good = textOf();
  put("ldo.sp", NO_TEXT);
  assert.match(await w.circuit.read(), /it is not a text/);
  await until(() => versions().length === 2 && versions()[0].words, "the one that is broken");
  assert.deepEqual(
    [versions()[0].isBroken, versions()[0].words],
    [true, ["The netlist cannot be read: it is not a text"]],
  );
  put("ldo.sp", changed(good, WIDER));
  await w.circuit.read();
  assert.deepEqual((await has(3))[0].words, ["ldo: MPASS W 50 → 60 µm, M 16 → 20"]);
  // the agent corrects what it has broken: that is compared with the good one, too
  await agent("ldo.sp", { title: "More", turn: "1" }, LOWER);
  assert.deepEqual((await has(4))[0].words, ["ldo: R2 R 120 → 100 kΩ"]);
});

it("one that is written again in the moment when nobody could read it: what was wrong is not said of the new text", async (t) => {
  const { top, at, put, textOf, window } = desk(t);
  const [git, next] = ["git", "next.sp"].map((name) => path.join(top, name));
  // (another program writes it just before Git gets the text)
  put("../git", gitWith(`case "$*" in *"hash-object -w"*) mv "${next}" "${at("ldo.sp")}";; esac`));
  fs.chmodSync(git, 0o755);
  const good = textOf();
  const { w, has } = await window({ settings: { "circuit.git": git } });
  put("../next.sp", changed(good, WIDER));
  put("ldo.sp", NO_TEXT);
  assert.equal(await w.circuit.read(), "it is not a text");
  assert.equal(await w.circuit.read(), undefined);
  assert.deepEqual((await has(2))[0].words, ["ldo: MPASS W 50 → 60 µm, M 16 → 20"]);
});

it("the window is closed while it finds out whether the netlist has changed: no program is left", async (t) => {
  const { at, put, textOf, window } = desk(t);
  put("../engine", `#!/bin/sh\necho $$ >> "${at("../begun")}"\nexec "${ENGINE}" "$@"\n`);
  fs.chmodSync(at("../engine"), 0o755);
  const { w } = await window({ settings: { "circuit.engine": at("../engine") } });
  put("ldo.sp", changed(textOf(), WIDER));
  w.circuit.history.command({ title: "make" })(true);
  w.close();
  await new Promise((done) => setTimeout(done, 300)); // (time enough to begin another one)
  const begun = fs.readFileSync(at("../begun"), "utf8").trim().split("\n").map(Number);
  const runs = begun.filter((one) => {
    try {
      return process.kill(one, 0);
    } catch {
      return false;
    }
  });
  assert.deepEqual([begun.length, runs], [1, []]);
});

it("all files of the netlist that a designer changes, and no models", async (t) => {
  const [start, ...rest] = LDO.split(
    "* ---------------------------------------------------------------- analog\n",
  );
  const cells = rest
    .join("")
    .slice(
      0,
      rest
        .join("")
        .indexOf(
          "* ---------------------------------------------------------------- the test bench",
        ),
    );
  const bench = rest
    .join("")
    .slice(cells.length)
    .replace(/^\.model.*\n/gm, "");
  const { at, window, write } = desk(t, {
    "tb.sp": `${start}.include 'parts/analog.inc'\n.include '../pdk/models.inc'\n${bench}`,
    "parts/analog.inc": cells,
    "../pdk/models.inc": `${LDO.match(/^\.model.*$/gm).join("\n")}\n${"* process\n".repeat(300000)}`,
  });
  const { edit, has, w } = await window();
  await edit("parts/analog.inc", WIDER);
  assert.deepEqual((await has(2))[0].words, ["ldo: MPASS W 50 → 60 µm, M 16 → 20"]);
  write("../pdk/models.inc", ["vto=0.4", "vto=0.45"]);
  await w.circuit.read();
  const { place } = w.pages["circuit.schematic"].last("history");
  const files = execFileSync(GIT, [`--git-dir=${place}`, "ls-tree", "-r", "--name-only", "main"], {
    encoding: "utf8",
    env: { ...process.env, ...(path.isAbsolute(GIT) && { GIT_EXEC_PATH: path.dirname(GIT) }) },
  });
  assert.equal(files, "parts/analog.inc\ntb.sp\n");
  assert.equal(w.pages["circuit.schematic"].last("history").versions.length, 2);
  assert.ok(
    !fs.readdirSync(at(".")).some((name) => name.startsWith(".")),
    "nothing is written beside the netlist",
  );
});

it("the person has edits that are not saved when the agent writes into the same text", async (t) => {
  const { at, window } = desk(t);
  const { w, history, type, has } = await window();
  const document = await type("ldo.sp", LOWER);
  await history.begin(at("ldo.sp"), { by: "agent", title: "A wider pass device", turn: "1" });
  document.text = changed(document.getText(), WIDER); // (in the editor)
  await history.end(at("ldo.sp"), { isLate: true });
  await w.circuit.read();
  assert.equal((await has(1)).length, 1);
  await document.save();
  const [one] = await has(2);
  assert.deepEqual(
    [one.by, one.title, one.text, one.words],
    [
      "agent",
      "A wider pass device",
      "It was saved by hand, with other changes.",
      ["ldo: R2 R 120 → 100 kΩ", "ldo: MPASS W 50 → 60 µm, M 16 → 20"],
    ],
  );
  document.text = changed(document.getText(), DRIVEN);
  await document.save();
  assert.equal((await has(3))[0].by, "hand"); // (that one is over)
});

it("the agent writes a netlist that is not open, and a new one", async (t) => {
  const { at, put, window } = desk(t, { "ldo.sp": LDO, "other.sp": LDO });
  const { w, history, has } = await window();
  for (const name of ["other.sp", "new.sp"]) {
    await history.begin(at(name), { by: "agent", title: `Written: ${name}`, turn: "1" });
    put(name, changed(LDO, WIDER));
    await history.end(at(name));
  }
  await history.begin(at("notes.txt"), { by: "agent", title: "Notes" });
  put("notes.txt", "a text");
  await history.end(at("notes.txt"));
  assert.equal((await has(1)).length, 1); // (none of them is of this netlist)
  await w.circuit.open(at("other.sp"));
  await until(
    () => w.pages["circuit.schematic"].last("history").versions.length === 2,
    "both versions of the other one",
  );
  assert.deepEqual(
    w.pages["circuit.schematic"].last("history").versions.map(({ title }) => title),
    ["Written: other.sp", "First version here"],
  );
  await w.circuit.open(at("new.sp"));
  await until(
    () => w.pages["circuit.schematic"].last("history").versions[0].title === "Written: new.sp",
    "that of the new one",
  );
});

it("without Git, and when nobody wants a history", async (t) => {
  const { top, window, write } = desk(t);
  const w = windowOf(t, {
    settings: {
      "circuit.engine": ENGINE,
      "circuit.git": "/none/git",
      "circuit.historyFolder": path.join(top, "history"),
    },
  });
  await w.start("circuit");
  await w.circuit.open(path.join(top, "work/ldo.sp"));
  const page = w.pages["circuit.schematic"];
  const told = await until(
    () => page.all("history").find(({ fault }) => fault),
    "why there is none",
  );
  assert.deepEqual([told.fault, told.versions, w.boxes], ["the program git is not there", [], []]);
  write("ldo.sp", WIDER);
  assert.equal(await w.circuit.read(), undefined);
  assert.equal(w.circuit.state().level.elements.length > 5, true);
  // it is switched off, and on again
  const other = await window({ settings: { "circuit.history": true } });
  other.w.set({ "circuit.history": false });
  await until(() => other.page.last("history").isOff, "the end of it");
  write("ldo.sp", LOWER);
  await other.w.circuit.read();
  other.w.set({ "circuit.history": true });
  assert.equal((await other.has(2))[0].by, "program");
});

// ------------------------------------------------------------------------ what is shown of it

it("somebody deletes or damages the history: the netlist is drawn all the same, and a new one begins when it can", async (t) => {
  const { top, write, window } = desk(t);
  const { w, page, agent, versions, has, shown } = await window();
  const folder = path.join(top, "history");
  const [name] = fs.readdirSync(folder).filter((name) => name.endsWith(".git"));
  const ohms = (level) =>
    (level.level.elements.find(({ name }) => name === "R2") || { params: {} }).params.r;
  await agent("ldo.sp", { title: "A wider pass device" }, WIDER);
  await has(2);
  page.tells("go", { path: "XLDO" });
  await shown((level) => ohms(level) === 120000);
  fs.writeFileSync(path.join(folder, name, "HEAD"), "nothing that Git knows");
  write("ldo.sp", LOWER);
  await w.circuit.read();
  await shown((level) => ohms(level) === 100000);
  await until(() => page.last("history").fault, "the reason");
  assert.match(page.last("history").fault, /not a git repository/);
  assert.deepEqual(
    w.boxes.map(({ text }) =>
      /^The history of ldo\.sp is not kept: not a git repository/.test(text),
    ),
    [true],
  ); // (that is said once)
  assert.deepEqual(await w.circuit.history.turn({ turn: "t" })(), { texts: {}, files: [] });
  fs.rmSync(path.join(folder, name), { recursive: true });
  write("ldo.sp", DRIVEN);
  await w.circuit.read();
  assert.deepEqual(
    [(await has(1)).map(({ by, title }) => [by, title]), page.last("history").fault],
    [[["first", "First version here"]], undefined],
  );
  write("ldo.sp", MORE);
  await w.circuit.read();
  assert.match((await has(2))[0].words[0], /^ldo: CFF C 2 → 3 pF/);
  assert.equal(versions().length, 2);
  // it goes while the agent is at work: then nobody can say what is different, and the line above
  // the drawing does not stay
  const over = w.circuit.history.turn({ turn: "u" });
  await agent("ldo.sp", { title: "The load", turn: "u" }, [
    "CLOAD clk_div 0 50f",
    "CLOAD clk_div 0 80f",
  ]);
  assert.equal(w.circuit.state().since.isWork, true);
  fs.rmSync(path.join(folder, name), { recursive: true });
  assert.deepEqual(
    [await over(), w.circuit.state().since, page.last("changes").since],
    [{ texts: {}, files: [] }, undefined, undefined],
  );
});

it("what the agent has changed is marked, all of one answer together, until the person has seen it", async (t) => {
  const { window } = desk(t);
  const { w, page, agent, edit, since, marks, tell } = await window();
  await agent("ldo.sp", { title: "A wider pass device", turn: "1" }, WIDER);
  assert.deepEqual(
    [since(), marks()],
    [["First version here", ["A wider pass device"]], ["ldo MPASS changed"]],
  );
  const { level, changes, since: told } = page.last("level");
  assert.deepEqual(
    [level.path, changes.name, told.steps[0].by, told.isNotice, w.contexts["circuit.isCompared"]],
    [
      "",
      `the version of ${new Date(told.time).toTimeString().slice(0, 5)}`,
      "agent",
      undefined,
      true,
    ],
  ); // (it comes with the level)
  await agent("ldo.sp", { title: "And a zero", turn: "1" }, MORE);
  assert.deepEqual(
    [since(), marks()],
    [
      ["First version here", ["And a zero", "A wider pass device"]],
      ["ldo RZ new", "ldo CFF changed", "ldo CZ new", "ldo MPASS changed"],
    ],
  );
  await edit("ldo.sp", LOWER); // what the person changes then is marked with it
  assert.deepEqual(
    [since()[1], marks().length],
    [["Changed by hand", "And a zero", "A wider pass device"], 5],
  );
  // the next answer begins anew
  await agent("ldo.sp", { title: "The gate of MPD2", turn: "2" }, DRIVEN);
  assert.deepEqual(
    [since(), marks()],
    [["Changed by hand", ["The gate of MPD2"]], ["error_amp MPD2 changed"]],
  );
  // it was seen: and what comes in the same answer after that is marked alone
  page.tells("agree");
  await until(() => !since(), "the end of it");
  assert.deepEqual(
    [page.last("changes").changes, page.last("changes").since, w.contexts["circuit.isCompared"]],
    [undefined, undefined, false],
  );
  await agent("ldo.sp", { title: "The load", turn: "2" }, [
    "CLOAD clk_div 0 50f",
    "CLOAD clk_div 0 80f",
  ]);
  assert.deepEqual([since(), marks()], [["The gate of MPD2", ["The load"]], [" CLOAD changed"]]);
  // what is as it was before marks nothing any more
  await agent("ldo.sp", { title: "The load as it was", turn: "2" }, [
    "CLOAD clk_div 0 80f",
    "CLOAD clk_div 0 50f",
  ]);
  assert.deepEqual([since(), marks()], [undefined, undefined]);
  // by hand alone: nothing. With an earlier version that was asked for it stays, and goes along
  await edit("ldo.sp", ["R1 vout vfb 120k", "R1 vout vfb 90k"]);
  assert.equal(since(), undefined);
  tell("compare", { id: page.last("history").versions.at(-1).id });
  await until(since, "the first version");
  assert.deepEqual([marks().length, page.last("changes").since.isAsked], [7, true]);
  await agent("ldo.sp", { title: "Back", turn: "3" }, ["R1 vout vfb 90k", "R1 vout vfb 120k"]);
  assert.deepEqual(
    [marks().length, since()[0], page.last("level").since.isAsked],
    [6, "First version here", true],
  );
  // without it, there is still what the agent has changed meanwhile
  await w.run("circuit.noCompare");
  assert.deepEqual([since(), marks()], [["Changed by hand", ["Back"]], ["ldo R1 changed"]]);
  await w.run("circuit.noCompare");
  assert.equal(since(), undefined);
});

it("what the agent changes for one question is shown in one go, when it is done", async (t) => {
  const { at, window } = desk(t);
  const { w, page, history, agent, edit, since, marks } = await window();
  await agent("ldo.sp", { title: "The load", turn: "1" }, [
    "CLOAD clk_div 0 50f",
    "CLOAD clk_div 0 80f",
  ]);
  const over = history.turn({ turn: "2" });
  const state = () => {
    const { since: now, changes } = w.circuit.state();
    return [now && now.isWork, changes && marks()];
  };
  // (it has changed nothing yet)
  assert.deepEqual([since()[1], state()], [["The load"], [undefined, [" CLOAD changed"]]]);
  await agent("ldo.sp", { title: "A wider pass device", turn: "2" }, WIDER);
  assert.deepEqual(
    [since(), state()],
    [
      ["The load", ["A wider pass device"]],
      [true, undefined],
    ],
  );
  const { since: told, changes } = page.last("level");
  assert.deepEqual([told.isWork, told.steps.length, changes], [true, 1, null]);
  await agent("ldo.sp", { title: "And a zero", turn: "2" }, MORE);
  // (so there is nothing to tell of it)
  await agent("ldo.sp", { title: "No zero", turn: "2" }, [...MORE].reverse());
  await edit("ldo.sp", LOWER); // (the person is at work as well)
  assert.deepEqual(
    [since()[1], state()],
    [
      ["Changed by hand", "No zero", "And a zero", "A wider pass device"],
      [true, undefined],
    ],
  );
  const count = page.all("changes").length;
  const { words, texts, files } = await over();
  assert.deepEqual(
    [since()[0], since()[1].length, state()],
    ["The load", 4, [undefined, ["ldo R2 changed", "ldo MPASS changed"]]],
  );
  assert.deepEqual(
    [
      page.all("changes").length - count,
      page.last("changes").isNew,
      page.last("changes").since.isWork,
    ],
    [1, true, undefined],
  );
  // the terminal has the same: in words, and as lines of the file
  assert.deepEqual(words, ["ldo: R2 R 120 → 100 kΩ", "ldo: MPASS W 50 → 60 µm, M 16 → 20"]);
  const [[file, { type, unified_diff: lines }], ...more] = Object.entries(texts);
  assert.deepEqual([file, type, more, files], [at("ldo.sp"), "update", [], [at("ldo.sp")]]);
  assert.match(lines, /^@@ /);
  assert.deepEqual(
    lines
      .split("\n")
      .filter((one) => /^[-+]/.test(one))
      .map((one) => one.slice(0, 16)),
    ["-MPASS vout gate", "+MPASS vout gate", "-R2 vfb vss 120k", "+R2 vfb vss 100k"],
  );
  // for a question it has changed nothing: what it had changed before stays
  assert.deepEqual(await history.turn({ turn: "3" })(), { texts: {}, files: [] });
  assert.deepEqual([since()[1].length, state()[0]], [4, undefined]);
  page.tells("agree");
  await until(() => !since(), "the end of it");
});

it("the agent shows a comparison with another file on its way: in the end what it has changed is shown all the same", async (t) => {
  const { at, window } = desk(t, { "ldo.sp": LDO, "old.sp": changed(LDO, LOWER) });
  const { w, page, history, agent, edit, has, tell, shown, since, marks } = await window();
  const all = () => marks().map((one) => one.split(" ")[1]);
  await edit("ldo.sp", DRIVEN);
  let over = history.turn({ turn: "1" });
  await w.circuit.compare(at("old.sp"));
  assert.deepEqual([all(), since()], [["R2", "MPD2"], undefined]);
  await agent("ldo.sp", { title: "A wider pass device", turn: "1" }, WIDER);
  // (the person looks at it until then)
  assert.deepEqual([all(), since()], [["R2", "MPASS", "MPD2"], undefined]);
  assert.deepEqual((await over()).words, ["ldo: MPASS W 50 → 60 µm, M 16 → 20"]);
  assert.deepEqual([all(), since()], [["MPASS"], ["Changed by hand", ["A wider pass device"]]]);
  // the same while an earlier version is in front
  over = history.turn({ turn: "2" });
  tell("show", { id: (await has(3)).at(-1).id });
  await shown(({ draft }) => draft && draft.past);
  await w.circuit.compare(at("old.sp"));
  await agent("ldo.sp", { title: "And a zero", turn: "2" }, MORE);
  await over();
  assert.deepEqual([all(), since()[1]], [["RZ", "CFF", "CZ"], ["And a zero"]]);
  // a comparison that the person has asked for stays, and the terminal has the words all the same
  over = history.turn({ turn: "3" });
  await w.run("circuit.compareWith", w.vscode.Uri.file(at("old.sp")));
  await agent("ldo.sp", { title: "The load", turn: "3" }, [
    "CLOAD clk_div 0 50f",
    "CLOAD clk_div 0 80f",
  ]);
  assert.deepEqual(
    [(await over()).words, all().length, since(), page.last("changes").changes.name],
    [["the top level: CLOAD C 50 → 80 fF"], 7, undefined, "old.sp"],
  );
});

it("the history has the sum of what one answer has changed, and shows all of it in one go as well", async (t) => {
  const { window } = desk(t);
  const { w, page, history, agent, edit, has, marks, shown, tell } = await window();
  const tabs = () =>
    w.groups
      .flatMap((group) => group.tabs)
      .map(({ input }) => [input.original, input.modified])
      .filter(([one]) => one);
  const turn = async (id, ...all) => {
    const over = history.turn({ turn: id });
    for (const [title, ...changes] of all) {
      await agent("ldo.sp", { title, turn: id, asked: `Question ${id}` }, ...changes);
    }
    return over();
  };
  await turn(
    "1",
    ["A wider pass device", WIDER],
    ["Still wider", ["pch w=60u l=0.2u m=20", "pch w=80u l=0.2u m=20"]],
    ["And a zero", MORE],
  );
  await has(4);
  const [zero, , , first] = await until(
    () => page.last("history").versions[0].together && page.last("history").versions,
    "the sum of it",
  );
  assert.deepEqual(
    [
      zero.together,
      zero.words.length,
      page.last("history").versions.map(({ together }) => Boolean(together)),
    ],
    [
      [
        "ldo: CFF C 2 → 3 pF",
        "ldo: MPASS W 50 → 80 µm, M 16 → 20",
        "ldo: new RZ (1 kΩ) and CZ (1 pF)",
      ],
      2,
      [true, false, false, false],
    ],
  );
  // a later answer that is a single change needs none; nor is there one of what the person has
  // changed in between
  await turn("2", ["The load", ["CLOAD clk_div 0 50f", "CLOAD clk_div 0 80f"]]);
  const over = history.turn({ turn: "3" });
  await agent("ldo.sp", { title: "The gate of MPD2", turn: "3" }, DRIVEN);
  await edit("ldo.sp", LOWER);
  await agent("ldo.sp", { title: "The bulk of MPB", turn: "3" }, [
    "MPB y b vdd vss",
    "MPB y b vdd vdd",
  ]);
  assert.equal((await over()).words.length, 3);
  await has(8);
  assert.deepEqual(
    page.last("history").versions.map(({ together }) => Boolean(together)),
    [false, false, false, false, true, false, false, false],
  );
  // the whole answer, as the netlist was after it, with all that was different then from before the
  // question
  tell("show", { id: zero.id, was: first.id });
  const then = await shown(({ draft }) => draft && draft.past);
  const { past } = then.draft;
  assert.deepEqual(
    [past.id, past.was, past.steps.map(({ title }) => title), marks(then)],
    [
      zero.id,
      first.id,
      ["And a zero", "Still wider", "A wider pass device"],
      ["ldo RZ new", "ldo CFF changed", "ldo CZ new", "ldo MPASS changed"],
    ],
  );
  assert.match(then.changes.name, /^\d\d:\d\d$/);
  tell("text", { id: zero.id, was: first.id });
  await until(() => tabs().length, "both texts");
  assert.deepEqual(
    tabs()
      .at(-1)
      .map(({ query }) => query.split(" ")[0]),
    [first.id, zero.id],
  );
});

it("an agent that works for hours: hundreds of changes for one question are one difference, and one entry in the history", async (t) => {
  const { textOf, window } = desk(t);
  const { w, page, history, agent, marks, tell, shown, versions } = await window();
  const { place } = page.last("history");
  const { id: first } = versions()[0];
  const widths = (count) =>
    Array.from({ length: count }, (_, k) =>
      k === count - 1
        ? textOf()
        : changed(textOf(), [
            /MPASS vout gate vin vin pch w=\S+/.exec(textOf())[0],
            `MPASS vout gate vin vin pch w=${100 + k}u`,
          ]),
    );
  const question = async (turn, count, ...changes) => {
    const over = history.turn({ turn });
    const who = (title) => ({ title, turn, asked: `Question ${turn}` });
    await agent("ldo.sp", who("The first step"), changes[0]);
    addMany(place, turn, widths(count));
    await agent("ldo.sp", who("The last step"), changes[1]);
    const { since, changes: seen } = w.circuit.state();
    assert.deepEqual([since.isWork, since.steps.length, seen], [true, count + 2, undefined]);
    return over();
  };
  assert.deepEqual((await question("1", 700, WIDER, LOWER)).words, [
    "ldo: R2 R 120 → 100 kΩ",
    "ldo: MPASS W 50 → 60 µm, M 16 → 20",
  ]);
  const { since, changes } = w.circuit.state();
  assert.deepEqual(
    [since.id, since.steps.length, since.isWork, marks({ changes })],
    [first, 702, undefined, ["ldo R2 changed", "ldo MPASS changed"]],
  );
  const one = await until(
    () => page.last("history").versions[0].together && page.last("history"),
    "the sum of all",
  );
  assert.deepEqual(
    [
      one.versions.length,
      one.isMore,
      one.before,
      one.versions.slice(0, 702).every(({ turn }) => turn === "1"),
    ],
    [703, false, undefined, true],
  );
  // the next question: the list has all of its versions, and ends before the entry that would make
  // it too long
  page.tells("agree");
  assert.equal((await question("2", 1000, DRIVEN, MORE)).words.length, 3);
  const two = await until(
    () => page.last("history").versions.length === 1002 && page.last("history"),
    "the list",
  );
  assert.deepEqual(
    [two.isMore, two.before, two.versions.every(({ turn }) => turn === "2")],
    [true, one.versions[0].id, true],
  );
  tell("more");
  await until(() => versions().length === 1705 && !page.last("history").isMore, "all of them");
  // all that the first answer has changed, as the netlist was after it
  tell("show", { id: one.versions[0].id, was: first });
  const then = await shown(({ draft }) => draft && draft.past);
  assert.deepEqual(
    [then.draft.past.steps.length, marks(then)],
    [702, ["ldo R2 changed", "ldo MPASS changed"]],
  );
});

it("a netlist that takes long to be read is compared when the agent is done, or when somebody wants to see it", async (t) => {
  const { at, put, write, window } = desk(t);
  const slow = at("../slow");
  put("../slow", `#!/bin/sh\nsleep 1.6\nexec "${ENGINE}" "$@"\n`);
  fs.chmodSync(slow, 0o755);
  const { w, page, history, agent, since, marks, tell, versions } = await window({
    settings: { "circuit.engine": slow },
  });
  write("ldo.sp", LOWER);
  await w.circuit.read();
  await until(() => versions().length === 2, "the version of another program");
  assert.deepEqual(
    [since()[1], page.last("changes").since.isNotice, marks(), versions()[0].words],
    [["Changed by another program"], true, undefined, undefined],
  );
  const over = history.turn({ turn: "1" });
  await agent("ldo.sp", { title: "A wider pass device", turn: "1" }, WIDER);
  const { words } = await over();
  assert.deepEqual(
    [words, since()[1], marks(), page.last("changes").since.isNotice],
    [
      ["ldo: MPASS W 50 → 60 µm, M 16 → 20"],
      ["A wider pass device"],
      ["ldo MPASS changed"],
      undefined,
    ],
  );
  tell("compare", { id: versions().at(-1).id });
  await until(() => marks().length === 2, "all that is different from the first version");
  assert.equal(page.last("changes").since.isAsked, true);
  // without that there is what the agent has changed. When the person takes all of it back, there
  // is nothing to tell any more
  await w.run("circuit.noCompare");
  const [, before] = versions();
  await until(() => since()[1].length === 1, "what the agent has changed");
  tell("back", { id: before.id });
  await until(() => versions().length === 4, "the way back");
  assert.deepEqual(
    [since(), marks(), page.last("changes").since],
    [undefined, undefined, undefined],
  );
});

it("the agent writes with commands, breaks the netlist on its way, and changes other files", async (t) => {
  const { at, put, textOf, write, window } = desk(t, { "ldo.sp": LDO, "other.sp": LDO });
  const { w, page, history, since, marks } = await window();
  const good = textOf();
  const over = history.turn({ turn: "1" });
  const command = async (act) => {
    const end = history.command({ text: "python3 change.py", turn: "1" });
    act();
    end();
    await w.circuit.read();
  };
  await command(() => {
    put("load.inc", "CLOAD clk_div 0 80f\n");
    write("ldo.sp", ["CLOAD clk_div 0 50f", ".include 'load.inc'"]);
  });
  assert.deepEqual([since()[1], w.circuit.state().since.isWork], [["With a command"], true]);
  await command(() => put("ldo.sp", NO_TEXT));
  assert.deepEqual(w.boxes, []); // (it hears of that itself)
  const text = changed(good, WIDER, ["CLOAD clk_div 0 50f", ".include 'load.inc'"]);
  const { place } = page.last("history");
  await command(() => put("ldo.sp", text));
  await history.begin(at("other.sp"), { by: "agent", title: "The other one", turn: "1" });
  write("other.sp", LOWER);
  await history.end(at("other.sp"));
  const { words, texts } = await over();
  assert.deepEqual(
    [
      [...words].sort(),
      Object.entries(texts).map(([file, { type, content }]) => [
        path.basename(file),
        type,
        content,
      ]),
    ],
    [
      [
        "ldo: MPASS W 50 → 60 µm, M 16 → 20",
        "new: .include load.inc",
        "the top level: CLOAD C 50 → 80 fF",
      ],
      [
        ["ldo.sp", "update", undefined],
        ["load.inc", "add", "CLOAD clk_div 0 80f\n"],
      ],
    ],
  );
  assert.ok(place && marks().length === 2);
  // the other one tells of it when it is opened, and both of them until the person has seen it
  for (const [name, what] of [
    ["other.sp", ["ldo R2 changed"]],
    ["ldo.sp", [" CLOAD changed", "ldo MPASS changed"]],
    ["other.sp", ["ldo R2 changed"]],
  ]) {
    await w.circuit.open(at(name));
    await until(() => marks(), `what is different in ${name}`);
    assert.deepEqual([[...marks()].sort(), w.circuit.state().since.isNotice], [what, undefined]);
  }
  page.tells("agree");
  await until(() => !since(), "the end of it");
  await w.circuit.open(at("ldo.sp"));
  await until(marks, "what is different in ldo.sp");
  await w.circuit.open(at("other.sp"));
  await until(() => page.last("history").versions.length === 2, "its history");
  assert.equal(since(), undefined);
  // what nobody can read at the end is told
  const last = history.turn({ turn: "2" });
  await history.begin(at("other.sp"), { by: "agent", title: "Spoiled", turn: "2" });
  put("other.sp", NO_TEXT);
  await history.end(at("other.sp"));
  assert.deepEqual(Object.entries(await last()).slice(0, 1), [["fault", "it is not a text"]]);
  assert.deepEqual(
    [since(), page.last("changes").since.fault, page.last("changes").changes],
    [["The other one", ["Spoiled"]], "it is not a text", undefined],
  );
});

it("the end of an answer tells what nobody can read, also while that is still being read, and so does the history of a netlist that was only just opened", async (t) => {
  const { top, at, put, window } = desk(t, { "ldo.sp": LDO, "other.sp": LDO });
  const [engine, git, asked] = ["engine", "git", "asked"].map((name) => path.join(top, name));
  put("../engine", `#!/bin/sh\nsleep 0.1\nexec "${ENGINE}" "$@"\n`);
  put("../git", gitWith(`echo "$@" >> "${asked}"`, "sleep 0.05"));
  for (const one of [engine, git]) fs.chmodSync(one, 0o755);
  const { w, page, history, versions } = await window({
    settings: { "circuit.engine": engine, "circuit.git": git },
  });
  const over = history.turn({ turn: "1" });
  const end = history.command({ text: "python3 change.py", turn: "1" });
  put("ldo.sp", NO_TEXT);
  end();
  await new Promise((done) => setTimeout(done, 50)); // (now it is being read)
  const { fault, texts } = await over();
  assert.deepEqual([fault, Object.keys(texts)], ["it is not a text", [at("ldo.sp")]]);
  fs.writeFileSync(asked, "");
  await w.circuit.open(at("other.sp"));
  await until(
    () => /write-tree/.test(fs.readFileSync(asked, "utf8")),
    "the first version of the other one",
  ); // (it has the text now, and is not done yet)
  put("other.sp", NO_TEXT);
  assert.equal(await w.circuit.read(), "it is not a text");
  assert.deepEqual(
    [page.last("history").file, versions().map(({ isBroken }) => isBroken)],
    [at("other.sp"), [true, false]],
  );
});

it("what another program changes in a row is shown in one go, too", async (t) => {
  const { at, write, window } = desk(t);
  const ago = (hours) => {
    const time = new Date(Date.now() - hours * 3600000);
    fs.utimesSync(at("ldo.sp"), time, time);
  };
  ago(5);
  const { w, edit, since, marks } = await window();
  write("ldo.sp", WIDER);
  ago(2);
  await w.circuit.read();
  assert.deepEqual(marks(), ["ldo MPASS changed"]);
  write("ldo.sp", ["CLOAD clk_div 0 50f", "CLOAD clk_div 0 80f"]);
  await w.circuit.read();
  // (two hours later: that is another matter)
  assert.deepEqual([since()[1].length, marks()], [1, [" CLOAD changed"]]);
  write("ldo.sp", MORE);
  await w.circuit.read();
  assert.deepEqual([since()[1].length, marks().length], [2, 4]);
  await edit("ldo.sp", LOWER);
  assert.deepEqual([since()[1].length, marks().length], [3, 5]);
});

it("what comes from Virtuoso or from another program is marked, and the comparison with a file goes before it", async (t) => {
  const { write, put, textOf, window, at } = desk(t, {
    "ldo.sp": `** Generated on: Mar  3 13:20:00 2026\n${LDO}`,
    "old.sp": LDO,
  });
  const { w, since, marks, page } = await window();
  write("ldo.sp", WIDER);
  await w.circuit.read();
  assert.deepEqual(
    [since(), marks()],
    [["First version here", ["Changed by another program"]], ["ldo MPASS changed"]],
  );
  put("ldo.sp", changed(textOf(), ["13:20:00", "13:40:00"], LOWER));
  await w.circuit.read();
  assert.deepEqual(
    [since(), marks()],
    [["Changed by another program", ["New netlist from Virtuoso"]], ["ldo R2 changed"]],
  );
  await w.run("circuit.compareWith", w.vscode.Uri.file(at("old.sp")));
  assert.deepEqual(
    [since(), marks(), page.last("changes").since],
    [undefined, ["ldo R2 changed", "ldo MPASS changed"], undefined],
  );
  write("ldo.sp", DRIVEN);
  await w.circuit.read();
  assert.deepEqual([since(), marks().length], [undefined, 3]);
});

it("the file that the netlist is compared with is deleted: from then on its own changes are told again", async (t) => {
  const { at, put, window } = desk(t, { "ldo.sp": LDO, "old.sp": changed(LDO, LOWER) });
  const { w, agent, since, marks } = await window();
  await agent("ldo.sp", { title: "And a zero", turn: "1" }, MORE);
  await w.run("circuit.compareWith", w.vscode.Uri.file(at("old.sp")));
  assert.deepEqual([since(), marks().length], [undefined, 4]);
  fs.rmSync(at("old.sp"));
  await agent("ldo.sp", { title: "A wider pass device", turn: "1" }, WIDER);
  assert.deepEqual(
    [since(), marks().length, w.boxes.map(({ text }) => text)],
    [
      ["First version here", ["A wider pass device", "And a zero"]],
      4,
      ["old.sp is not there any more, so ldo.sp is not compared with it."],
    ],
  );
  // that is over, also when there is another one with this name
  put("old.sp", LDO);
  await agent("ldo.sp", { title: "The gate of MPD2", turn: "1" }, DRIVEN);
  assert.deepEqual([since()[1].length, marks().length, w.boxes.length], [3, 5, 1]);
});

it("an earlier version is drawn as it was, with what was different from the one before", async (t) => {
  const { window } = desk(t);
  const { w, page, agent, edit, has, tell, marks, shown } = await window();
  await agent(
    "ldo.sp",
    { title: "A wider pass device", text: "The dropout.", turn: "1", asked: "Lower it" },
    WIDER,
  );
  await edit("ldo.sp", LOWER);
  await agent("ldo.sp", { title: "And a zero", turn: "2" }, MORE);
  const [newest, , wider, first] = await has(4);
  page.tells("go", { path: "XOSC" });
  await shown(({ level }) => level.path === "XOSC");
  tell("show", { id: wider.id });
  const then = await shown(({ draft }) => draft && draft.past);
  const { past } = then.draft;
  const [step, ...others] = past.steps;
  const paramsOf = ({ level }, name) =>
    (level.elements.find((one) => one.name === name) || {}).params;
  assert.deepEqual([others, past.time === step.time], [[], true]);
  assert.deepEqual(
    [then.level.path, step.title, step.text, step.asked, step.by, marks(then), then.since],
    [
      "XLDO",
      "A wider pass device",
      "The dropout.",
      "Lower it",
      "agent",
      ["ldo MPASS changed"],
      null,
    ],
  );
  assert.deepEqual(
    [paramsOf(then, "MPASS").w, paramsOf(then, "R2").r, paramsOf(then, "RZ")],
    [6e-5, 120000, undefined],
  );
  // questions are about that one, and `was` about the one before. All others get the netlist as it
  // is
  page.tells("ask", { id: "q1", question: ["was", "element", "XLDO", "MPASS"] });
  assert.equal((await page.gets("answer", ({ id }) => id === "q1")).answer.element.params.w, 5e-5);
  assert.equal((await w.circuit.ask("element", "XLDO", "R2")).element.params.r, 100000);
  // the lists show it, too; and the netlist is read again meanwhile: it stays
  assert.deepEqual(
    (await w.views["circuit.cells"].rows.getChildren())
      .filter((row) => /different/.test(w.views["circuit.cells"].rows.getTreeItem(row).description))
      .map(({ cell }) => cell),
    ["ldo"],
  );
  await edit("ldo.sp", DRIVEN);
  assert.equal(page.last("level").draft.past.id, wider.id);
  // the first one has none before it
  tell("show", { id: first.id });
  const start = await shown(({ draft }) => draft && draft.past && draft.past.id === first.id);
  assert.deepEqual([start.changes, paramsOf(start, "MPASS").w], [null, 5e-5]);
  tell("close");
  const now = await shown(({ draft }) => !draft);
  assert.deepEqual(
    [now.level.path, paramsOf(now, "MPASS").w, paramsOf(now, "RZ").r],
    ["XLDO", 6e-5, 1000],
  );
  // the newest one is the netlist itself
  tell("show", { id: (await has(5))[0].id });
  await until(() => (w.circuit.state().since || {}).isAsked, "what is different in it");
  assert.deepEqual(
    [marks(), page.last("level").draft, newest.title],
    [["error_amp MPD2 changed"], undefined, "And a zero"],
  );
});

it("what the agent proposes comes back after an earlier version, unless it is decided meanwhile", async (t) => {
  const { at, textOf, window } = desk(t);
  const { w, page, edit, has, tell, shown: level } = await window();
  await edit("ldo.sp", LOWER);
  const [, first] = await has(2);
  const by = (id) => ({
    id,
    reason: "More current",
    texts: () => ({ [at("ldo.sp")]: changed(textOf(), WIDER) }),
    decide() {},
    showText() {},
    hideText() {},
  });
  const shown = () => {
    const { draft } = page.last("level");
    return draft && (draft.past ? draft.past.steps[0].title : draft.id);
  };
  const comes = (what) => level(() => shown() === what);
  await w.circuit.propose(by("p1"));
  assert.equal(page.last("level").draft.reason, "More current");
  tell("show", { id: first.id });
  await comes("First version here");
  tell("close");
  await comes("p1");
  tell("show", { id: first.id });
  await comes("First version here");
  await w.circuit.endProposal("p1");
  tell("close");
  await comes(undefined);
  // and a proposal takes the place of an earlier version
  tell("show", { id: first.id });
  await comes("First version here");
  await w.circuit.propose(by("p2"));
  assert.equal(shown(), "p2");
  await w.circuit.endProposal("p2");
  assert.equal(shown(), undefined);
});

it("the text of a version, beside that of the one before, and beside the one that it has now", async (t) => {
  const { at, window } = desk(t, {
    "tb.sp": "* tb\n.include 'amp.inc'\nV1 in 0 1\nX1 in out amp\n.end\n",
    "amp.inc": ".subckt amp a b\nR1 a b 1k\nC1 b 0 1p\n.ends\n",
  });
  const { w, has, edit, tell, shown } = await window();
  await edit("amp.inc", ["1k", "2k"]);
  await edit("tb.sp", ["V1 in 0 1", "V1 in 0 2"]);
  const [, second, first] = await has(3);
  const tabs = () =>
    w.groups
      .flatMap((group) => group.tabs)
      .map(({ input }) => [input.original, input.modified || input.uri].filter(Boolean));
  const texts = async () =>
    Promise.all(
      tabs()
        .filter(([one, other]) => other || (one && one.scheme === "circuit-version"))
        .at(-1)
        .map(async (uri) => [
          path.basename(uri.path),
          (await w.workspace.openTextDocument(uri)).getText().match(/R1.*|V1.*/)[0],
        ]),
    );
  tell("text", { id: second.id });
  await until(() => tabs().some(([, other]) => other), "both texts");
  assert.deepEqual(await texts(), [
    ["amp.inc", "R1 a b 1k"],
    ["amp.inc", "R1 a b 2k"],
  ]);
  tell("text", { id: first.id, isNow: true });
  await until(async () => (await texts())[0][1] === "V1 in 0 1", "the netlist as it is now");
  assert.deepEqual(
    [await texts(), tabs().at(-1)[1].scheme],
    [
      [
        ["tb.sp", "V1 in 0 1"],
        ["tb.sp", "V1 in 0 2"],
      ],
      "file",
    ],
  );
  tell("text", { id: first.id }); // (there is none before it)
  await until(async () => (await texts()).length === 1, "the first one alone");
  assert.deepEqual(await texts(), [["tb.sp", "V1 in 0 1"]]);
  // the text of what is drawn: that of the version, where it is another one
  tell("show", { id: second.id });
  await shown(({ draft }) => draft && draft.past);
  w.pages["circuit.schematic"].tells("text", { what: { part: "X1" } });
  await until(
    async () => (await texts())[0][0] === "tb.sp" && tabs().at(-1).length === 1,
    "the text with X1",
  );
  assert.equal(at("tb.sp"), tabs().at(-1)[0].path);
  tell("close");
  await until(
    () =>
      !tabs()
        .flat()
        .some((uri) => uri && uri.scheme === "circuit-version"),
    "the end of the texts",
  );
});

it("a version that nobody can read is shown as its text", async (t) => {
  const { put, textOf, write, window } = desk(t);
  const { w, page, has, versions, tell } = await window();
  const good = textOf();
  const tabs = () => w.groups.flatMap((group) => group.tabs).map(({ input }) => input);
  put("ldo.sp", `* cut off\n${NO_TEXT}`);
  await w.circuit.read();
  await until(() => versions().length === 2 && versions()[0].words, "the one that is broken");
  put("ldo.sp", good);
  write("ldo.sp", WIDER);
  await w.circuit.read();
  const [, broken, first] = await has(3);
  assert.equal(broken.isBroken, true);
  tell("show", { id: broken.id });
  await until(() => tabs().some(({ original }) => original), "both texts");
  const { original, modified } = tabs().find(({ original: one }) => one);
  const lineOf = async (uri) => (await w.workspace.openTextDocument(uri)).getText().split("\n")[0];
  assert.deepEqual(
    [
      await lineOf(original),
      await lineOf(modified),
      original.query.split(" ")[0],
      page.last("level").draft,
    ],
    [good.split("\n")[0], "* cut off", first.id, undefined],
  );
});

it("a click on the only version says that there is nothing before it", async (t) => {
  const { window } = desk(t);
  const { page, has, tell } = await window();
  const [first] = await has(1);
  const said = () => page.all("say").map(({ text }) => text);
  tell("show", { id: first.id });
  await until(() => said().length, "the answer");
  assert.deepEqual(
    [said(), page.last("level").draft],
    [
      ["The netlist is like that now, and there is no earlier version to compare it with"],
      undefined,
    ],
  );
});

it("a version gets a name, and one element tells what has happened to it", async (t) => {
  const { window } = desk(t);
  const { w, page, edit, has, tell, versions } = await window();
  w.answers.push([/^A Name for the Version of/, " before the new bias "]);
  await w.run("circuit.nameVersion");
  assert.equal(versions()[0].name, "before the new bias");
  await edit("ldo.sp", WIDER);
  await edit("ldo.sp", ["MPASS vout", "MP0 vout"]);
  await edit("ldo.sp", LOWER);
  await edit("ldo.sp", ["w=60u", "w=70u"]);
  const all = await has(5);
  w.answers.push([/^A Name/, "before the new bias"]);
  tell("name", { id: all[0].id });
  await until(
    () => w.boxes.some(({ text }) => /^Another version is called/.test(text)),
    "that it is taken",
  );
  w.answers.push([/^A Name/, ""]);
  tell("name", { id: all[4].id });
  await until(() => !versions()[4].name, "the end of the name");
  page.tells("ask", { id: "h", question: ["history", "ldo", "mp0"] });
  const {
    answer: { found, unknown },
  } = await page.gets("answer", ({ id }) => id === "h");
  assert.equal(unknown, 0);
  assert.deepEqual(
    found.map(({ version, row: { is, element, was, values } }) => [
      version.id,
      is,
      element,
      was,
      values,
    ]),
    [
      [all[0].id, "changed", "MP0", undefined, [["w", "60u", "70u"]]],
      [all[2].id, "renamed", "MP0", "MPASS", undefined],
      [
        all[3].id,
        "changed",
        "MPASS",
        undefined,
        [
          ["w", "50u", "60u"],
          ["m", "16", "20"],
        ],
      ],
    ],
  );
});

it("what has happened to an element: also when very many were changed with it, when its cell is new, and when nobody knows it", async (t) => {
  const bank = (w, count = 300) =>
    `* bank\n.subckt bank a b\n${Array.from({ length: count }, (_, k) => `M${k} a b n${k} b nch w=${w}u l=1u`).join("\n")}\n.ends\nX1 1 0 bank\n`;
  const CELL = ".subckt amp a b\nR1 a b 1k\nC1 b 0 1p\n.ends\nX2 1 0 amp\n";
  const { at, put, window } = desk(t, { "bank.sp": `${bank(1)}.end\n` });
  const { w, has, history, next } = await window();
  const titles = ({ found, unknown }) => [
    found.map(({ version, row }) => `${version.title}: ${row.is} ${row.values || row.about}`),
    unknown,
  ];
  await history.begin(at("bank.sp"), { by: "agent", title: "Wider", turn: "1" });
  put("bank.sp", `${bank(2)}.end\n`);
  await history.end(at("bank.sp"));
  await w.circuit.read();
  await has(2);
  put("bank.sp", `${bank(2)}${CELL}.end\n`);
  await w.circuit.read();
  await has(3);
  put("bank.sp", `${bank(2)}${CELL.replace("1k", "2k")}.end\n`);
  await w.circuit.read();
  await has(4);
  assert.deepEqual(
    await Promise.all(
      [
        ["bank", "M0"],
        ["bank", "M299"],
        ["amp", "R1"],
        ["AMP", "c1"],
        ["", "X2"],
        ["", "X1"],
      ].map(async (one) => titles(await history.ofElement(...one))),
    ),
    [
      [["Wider: changed w,1u,2u"], 0],
      [["Wider: changed w,1u,2u"], 0],
      [
        [
          "Changed by another program: changed r,1k,2k",
          "Changed by another program: new with its cell",
        ],
        0,
      ],
      [["Changed by another program: new with its cell"], 0],
      [["Changed by another program: new amp"], 0],
      [[], 0],
    ],
  );
  // a netlist that takes long to be read: its versions are not compared, and that is said. One that
  // somebody wants to see is known from then on
  const slow = at("../slow");
  put("../slow", `#!/bin/sh\nsleep 1.6\nexec "${ENGINE}" "$@"\n`);
  fs.chmodSync(slow, 0o755);
  put("bank.sp", `${bank(2)}${CELL.replace("1k", "3k")}.end\n`);
  const large = await next({ settings: { "circuit.engine": slow } });
  const past = async () => titles(await large.history.ofElement("amp", "R1"));
  await until(() => large.versions().length === 5, "the version that is not compared");
  const [newest, before] = large.versions();
  assert.deepEqual(
    [newest.words, await past()],
    [
      undefined,
      [
        [
          "Changed by another program: changed r,1k,2k",
          "Changed by another program: new with its cell",
        ],
        1,
      ],
    ],
  );
  large.tell("compare", { id: before.id });
  await large.has(5);
  assert.deepEqual(
    [large.versions()[0].words, await past()],
    [
      ["amp: R1 R 2 → 3 kΩ"],
      [
        [
          "Changed by another program: changed r,2k,3k",
          "Changed by another program: changed r,1k,2k",
          "Changed by another program: new with its cell",
        ],
        0,
      ],
    ],
  );
});

it("hundreds of versions that came at once: each entry of the list says what was different, and the page is not told of every one", async (t) => {
  const { textOf, window } = desk(t);
  const { page, history, edit, versions, tell } = await window();
  const { place } = page.last("history");
  const steps = (k) =>
    Array.from({ length: 6 }, (_, n) => changed(LDO, ["w=50u", `w=${51 + 6 * k + n}u`]));
  for (let k = 0; k < 20; k++) addMany(place, `t${k}`, steps(k));
  const count = () => page.all("history").length;
  const before = count();
  const from = Date.now();
  await edit("ldo.sp", LOWER);
  tell("look", { is: true });
  await until(
    () => versions().length === 122 && versions().every(({ words }, k) => words || k === 121),
    "words for all of them",
    30000,
  );
  // (two a second while versions are compared, and a few for what the user does)
  const most = 5 + (Date.now() - from) / 500;
  assert.ok(
    count() - before <= most,
    `${count() - before} lists, of ${Math.floor(most)} at the most`,
  );
  assert.equal(textOf().includes("w=50u"), true);
  // and so says the history of one device
  const { found, unknown } = await history.ofElement("ldo", "MPASS");
  assert.deepEqual([found.length, unknown], [121, 0]);
});

it("a netlist with a large library: each save, and each version that is shown, is read by one of two programs", async (t) => {
  const { at, put, window } = desk(t, {
    "ldo.sp": LDO.replace(/^(\.model.*\n)/m, ".include 'models.inc'\n$1"),
    "models.inc": Array.from({ length: 2000 }, (_, k) => `.model n${k} nmos vth0=0.4\n`).join(""),
  });
  const begun = () => fs.readFileSync(at("../begun"), "utf8").split("\n").length - 1;
  put("../engine", `#!/bin/sh\necho begun >> "${at("../begun")}"\nexec "${ENGINE}" "$@"\n`);
  fs.chmodSync(at("../engine"), 0o755);
  const { edit, has, tell, shown, marks, versions } = await window({
    settings: { "circuit.engine": at("../engine") },
  });
  for (const [k, one] of [WIDER, LOWER, DRIVEN].entries()) {
    await edit("ldo.sp", one);
    await has(k + 2); // (the words come last: then the program has nothing more to do)
  }
  tell("show", { id: versions()[1].id });
  const then = await shown(({ draft }) => draft && draft.past);
  assert.deepEqual(marks(then), ["ldo R2 changed"]);
  assert.equal(begun(), 2);
});

it("quick clicks on several versions of a netlist that takes long to be read: only the last one is read to its end", async (t) => {
  const { at, put, window } = desk(t);
  const slow = at("../slow");
  const read = () =>
    fs.existsSync(at("../read"))
      ? fs.readFileSync(at("../read"), "utf8").split("\n").length - 1
      : 0;
  put("../slow", `#!/bin/sh\nsleep 0.5\necho read >> "${at("../read")}"\nexec "${ENGINE}" "$@"\n`);
  fs.chmodSync(slow, 0o755);
  const { w, edit, has, tell, shown } = await window({ settings: { "circuit.engine": slow } });
  for (const one of [WIDER, LOWER, DRIVEN]) await edit("ldo.sp", one);
  const all = await has(4);
  const before = read();
  for (const { id } of [all[3], all[2], all[1], all[3], all[2], all[2]]) {
    tell("show", { id });
    await new Promise((done) => setTimeout(done, 60));
  }
  const { draft } = await shown(({ draft: one }) => one && one.past);
  assert.deepEqual([draft.past.id, read() - before, w.boxes], [all[2].id, 1, []]);
});

// ------------------------------------------------------------------ the list on the left

// The page on the left: `front()`, what it knows of the version that is in front. Something can
// happen in the same moment, and then it is told again, but not the changes: those it has already
async function besides({ w }) {
  await w.run("circuit.history");
  const side = w.pages["circuit.history"];
  side.tells("ready");
  return {
    side,
    front: (is) =>
      until(() => {
        const all = side.all("front");
        if (!all.length) return undefined;
        const { changes } = all.findLast(({ isSame }) => !isSame);
        const one = { ...all.at(-1), changes };
        return is(one) && one;
      }, "the version in front"),
  };
}
const rowsOf = ({ changes }) =>
  changes &&
  changes.cells.flatMap(({ cell, rows }) =>
    rows.map(({ element, is }) => `${cell} ${element} ${is}`),
  );

it("the history takes the place of the blocks on the left: it has the versions, and what the one in front has changed", async (t) => {
  const own = await desk(t).window();
  const { w, page, agent, edit, has, shown } = own;
  await agent("ldo.sp", { title: "A wider pass device", turn: "1", asked: "Less dropout" }, WIDER);
  await agent("ldo.sp", { title: "A zero", turn: "1", asked: "Less dropout" }, MORE);
  await edit("ldo.sp", LOWER);
  const { side, front } = await besides(own);
  assert.deepEqual(
    [Object.values(w.views).some(({ visible }) => visible), side.view.visible],
    [false, true],
  );
  const all = await has(4);
  await until(
    () => side.last("history").versions.every(({ touched }, k) => touched || k === 3),
    "where each one has changed something",
  );
  assert.deepEqual(
    side
      .last("history")
      .versions.map(
        ({ touched }) => touched && touched.map((one) => ({ ...one, rows: [...one.rows].sort() })),
      ),
    [
      [{ cell: "ldo", rows: [["R2", "changed"]], count: 1 }],
      [
        {
          cell: "ldo",
          rows: [
            ["CFF", "changed"],
            ["CZ", "new"],
            ["RZ", "new"],
          ],
          count: 3,
        },
      ],
      [{ cell: "ldo", rows: [["MPASS", "changed"]], count: 1 }],
      undefined,
    ],
  );
  const none = await front(({ isOpen }) => isOpen);
  assert.deepEqual([none.front, none.changes, none.cell], [undefined, undefined, ""]);
  // all that was done for the question
  side.tells("history", { do: "show", id: all[1].id, was: all[3].id });
  const both = await front((one) => one.front && one.changes);
  assert.deepEqual(
    [both.front, rowsOf(both).sort()],
    [
      { id: all[1].id, was: all[3].id },
      ["ldo CFF changed", "ldo CZ new", "ldo MPASS changed", "ldo RZ new"],
    ],
  );
  // what has changed since then, and back to its own changes
  side.tells("history", { do: "compare", id: all[1].id, was: all[3].id });
  const against = await front((one) => one.front && one.front.isAgainst && one.changes);
  assert.deepEqual(
    [against.front, rowsOf(against)],
    [{ id: all[1].id, was: all[3].id, isAgainst: true }, ["ldo R2 changed"]],
  );
  side.tells("history", { do: "show", id: all[1].id, was: all[3].id });
  await front((one) => one.front && !one.front.isAgainst && rowsOf(one)?.length === 4);
  // the newest one is the netlist itself, with what it has changed
  side.tells("history", { do: "show", id: all[0].id });
  const newest = await front((one) => one.front && one.front.id === all[0].id && one.changes);
  assert.deepEqual(
    [newest.front, rowsOf(newest), w.circuit.state().draft],
    [{ id: all[0].id, was: undefined }, ["ldo R2 changed"], undefined],
  );
  // a click on a row is a place in the drawing
  side.tells("place", { cell: "ldo", element: "R2", is: "changed" });
  assert.deepEqual([page.last("place").cell, page.last("place").element], ["ldo", "R2"]);
  // and away with it, also when an older one is in front that was compared with now before
  side.tells("history", { do: "compare", id: all[1].id });
  await front((one) => one.front && one.front.isAgainst);
  side.tells("history", { do: "show", id: all[1].id });
  await front((one) => one.front && one.front.id === all[1].id && !one.front.isAgainst);
  page.tells("history", { do: "close" });
  await front((one) => !one.front);
  assert.deepEqual(
    [(w.circuit.state().since || {}).isAsked, (await shown(({ draft }) => !draft)).draft],
    [undefined, undefined],
  ); // (what nobody has said OK to yet is marked again)
});

it("a version of a large netlist that is clicked on is in front in the list, also while a line above the drawing says that it was changed", async (t) => {
  const { at, put, write, window } = desk(t);
  const slow = at("../slow");
  put("../slow", `#!/bin/sh\nsleep 1.6\nexec "${ENGINE}" "$@"\n`);
  fs.chmodSync(slow, 0o755);
  const own = await window({ settings: { "circuit.engine": slow } });
  const { w, page, versions, tell } = own;
  const { side, front } = await besides(own);
  const isNotice = () => (w.circuit.state().since || {}).isNotice;
  write("ldo.sp", LOWER);
  await w.circuit.read();
  await until(() => versions().length === 2 && isNotice(), "the line");
  const [newest, first] = versions();
  side.tells("history", { do: "show", id: newest.id });
  assert.deepEqual((await front((one) => one.front && one.changes)).front, {
    id: newest.id,
    was: undefined,
  });
  // what is different is told once, and not at each step in the drawing
  page.tells("picked", { at: "", parts: ["R2"] });
  await front(({ parts }) => parts.includes("R2"));
  assert.deepEqual([side.last("front").isSame, side.last("front").changes], [true, undefined]);
  // its new name is there at once
  tell("close");
  await front((one) => !one.front);
  side.tells("history", { do: "show", id: first.id });
  await front((one) => one.front && !one.front.isAgainst);
  page.tells("history", { do: "compare", id: first.id });
  await front((one) => one.front && one.front.isAgainst);
  w.answers.push([/^A Name/, "before layout"]);
  side.tells("history", { do: "name", id: first.id });
  await until(
    () => (page.last("changes").since || {}).name === "before layout",
    "the name above the drawing",
  );
  // what was asked for last counts: the older one is not drawn any more when it has been read
  side.tells("history", { do: "show", id: first.id });
  await new Promise((done) => setTimeout(done, 300));
  side.tells("history", { do: "compare", id: first.id });
  await front((one) => one.front && one.front.isAgainst);
  await new Promise((done) => setTimeout(done, 2200));
  assert.deepEqual(
    [w.circuit.state().draft, side.last("front").front.isAgainst],
    [undefined, true],
  );
});

it("the history is there again in the next session, if it was there in the last one", async (t) => {
  const own = await desk(t).window();
  const { w } = own;
  const kept = () => w.circuitContext.workspaceState.values.isInFront;
  await besides(own);
  await until(() => kept() === "history", "the history is kept");
  await w.run("workbench.view.extension.circuit");
  await until(() => kept() === true, "the blocks are kept");
  assert.equal(w.pages["circuit.history"].view.visible, false);
  await w.run("circuit.history");
  await until(() => kept() === "history", "the history again");
  w.hideView("circuit.history");
  await until(() => kept() === false, "nothing is there");
});

// ------------------------------------------------------------------------ the way back

it("back to an earlier version: that is a version as well, so there is a way back from it", async (t) => {
  const { at, textOf, window } = desk(t);
  const { w, page, agent, has, tell, since, type } = await window();
  fs.chmodSync(at("ldo.sp"), 0o640);
  await agent("ldo.sp", { title: "A wider pass device", turn: "1" }, WIDER);
  const wider = textOf();
  const [, first] = await has(2);
  tell("back", { id: first.id });
  await has(3);
  await until(
    () => w.boxes.some(({ text }) => /^ldo\.sp is again as it was at/.test(text)),
    "the message",
  );
  assert.deepEqual(
    [
      textOf() === LDO,
      since(),
      page.last("level").level.elements.length > 0,
      fs.statSync(at("ldo.sp")).mode & 0o777,
      fs.readdirSync(path.dirname(at("ldo.sp"))),
    ],
    [true, undefined, true, 0o640, ["ldo.sp"]],
  );
  const [back] = await has(3);
  assert.deepEqual(
    [back.by, back.title, back.words],
    [
      "back",
      `Back to the version of ${new Date(first.time).toTimeString().slice(0, 5)}`,
      ["ldo: MPASS W 60 → 50 µm, M 20 → 16"],
    ],
  );
  // "Undo" in the message, with edits that are not saved: they are a version of their own first
  await type("ldo.sp", LOWER);
  w.answers.push(
    [/has edits that are not saved$/, "Save and Go Back"],
    [/^ldo\.sp is again as it was/, "Undo"],
  );
  const before = w.boxes.length;
  tell("back", { id: (await has(3))[1].id });
  await until(() => w.boxes.length >= before + 3, "the second way back");
  const all = await has(6);
  assert.deepEqual(
    [
      short(all)
        .slice(0, 3)
        .map(([by, , , words]) => [by, words]),
      textOf().includes("R2 vfb vss 100k"),
      textOf().includes("w=50u l=0.2u m=16"),
    ],
    [
      [
        ["back", "ldo: R2 R 120 → 100 kΩ"],
        ["back", "ldo: R2 R 100 → 120 kΩ"],
        ["hand", "ldo: R2 R 120 → 100 kΩ"],
      ],
      true,
      true,
    ],
  );
  assert.ok(wider !== textOf());
  // the person does not want that, and a file that they may not write
  await type("ldo.sp", DRIVEN);
  tell("back", { id: first.id });
  await until(
    () => w.boxes.filter(({ text }) => /has edits that are not saved$/.test(text)).length === 2,
    "the question",
  );
  await new Promise((done) => setTimeout(done, 50));
  assert.equal(page.last("history").versions.length, 6);
  w.documents.find(({ isDirty }) => isDirty).isDirty = false;
  fs.chmodSync(at("ldo.sp"), 0o440);
  tell("back", { id: first.id });
  await until(
    () => w.boxes.some(({ text }) => text === "Nothing was changed: you may not write ldo.sp."),
    "why not",
  );
  tell("back", { id: page.last("history").versions[0].id });
  await until(
    () => w.boxes.some(({ text }) => /^ldo\.sp is as it was /.test(text)),
    "that it is so already",
  );
  assert.equal(page.last("history").versions.length, 6);
});

it("back to a version with a file that is gone, and the other netlists of the folder stay as they are", async (t) => {
  const AMP = ".subckt amp a b\nR1 a b 1k\nC1 b 0 1p\n.ends\n";
  const TOP = "* tb\n.include 'parts/amp.inc'\nV1 in 0 1\nX1 in out amp\n.end\n";
  const { at, put, textOf, window } = desk(t, {
    "tb.sp": TOP,
    "parts/amp.inc": AMP,
    "other.sp": TOP.replace("V1 in 0 1", "V1 in 0 3"),
  });
  const { w, page, has, tell, shown } = await window();
  await w.circuit.open(at("other.sp"));
  // (the file with the amplifier is in both)
  await until(() => page.last("history").versions.length === 2, "the other netlist");
  await w.circuit.open(at("tb.sp"));
  put("other.sp", TOP.replace("V1 in 0 1", "V1 in 0 7"));
  put("tb.sp", TOP.replace(".include 'parts/amp.inc'\n", AMP));
  fs.rmSync(at("parts"), { recursive: true });
  await w.circuit.read();
  const all = await has(2);
  tell("show", { id: all[1].id });
  const then = await shown(({ draft }) => draft && draft.past);
  assert.deepEqual(
    [then.level.elements.map(({ name, cell }) => [name, cell]), then.changes],
    [
      [
        ["X1", "amp"],
        ["V1", undefined],
      ],
      null,
    ],
  );
  tell("back", { id: all[1].id });
  await until(
    () => w.boxes.some(({ text }) => /^tb\.sp is again as it was/.test(text)),
    "the way back",
  );
  assert.deepEqual(
    [
      textOf("tb.sp"),
      textOf("parts/amp.inc"),
      textOf("other.sp").includes("V1 in 0 7"),
      page.last("level").draft,
    ],
    [TOP, AMP, true, undefined],
  );
  assert.deepEqual(
    (
      await until(
        () => page.last("history").versions[0].by === "back" && page.last("history").versions,
        "its version",
      )
    ).map(({ by }) => by),
    ["back", "program", "first"],
  );
});

it("back to a version with a file that another program has changed since the netlist does not have it: what it had comes back, too", async (t) => {
  const AMP = ".subckt amp a b\nR1 a b 1k\nC1 b 0 1p\n.ends\n";
  const TOP = "* tb\n.include 'parts/amp.inc'\nV1 in 0 1\nX1 in out amp\n.end\n";
  const FLAT = TOP.replace(".include 'parts/amp.inc'\n", AMP);
  const { put, textOf, window } = desk(t, { "tb.sp": TOP, "parts/amp.inc": AMP });
  const { w, page, has, tell, shown, versions } = await window();
  put("tb.sp", FLAT);
  await w.circuit.read();
  const [, first] = await has(2);
  const other = AMP.replace("1k", "7k");
  put("parts/amp.inc", other); // (nobody looks after it any more)
  tell("show", { id: first.id });
  await shown(({ draft }) => draft && draft.past);
  page.tells("go", { path: "X1" });
  const then = await shown(({ level }) => level.path === "X1");
  assert.equal(then.level.elements.find(({ name }) => name === "R1").params.r, 1000);
  // there, and back again: the first way back has kept what it had
  w.answers.push([/^tb\.sp is again as it was/, "Undo"]);
  tell("back", { id: first.id });
  await until(
    () => w.boxes.filter(({ text }) => /^tb\.sp is again as it was/.test(text)).length === 2,
    "both ways",
  );
  assert.deepEqual([textOf("tb.sp"), textOf("parts/amp.inc")], [FLAT, other]);
  const [undone, back] = await until(() => versions().length === 4 && versions(), "both versions");
  const textIn = (id) =>
    execFileSync(
      GIT,
      [`--git-dir=${page.last("history").place}`, "cat-file", "blob", `${id}:parts/amp.inc`],
      { encoding: "utf8" },
    );
  assert.deepEqual(
    [[undone, back].map(({ by }) => by), textIn(back.id), textIn(undone.id)],
    [["back", "back"], AMP, other],
  );
});

it("one change is taken back, and all others stay", async (t) => {
  const { textOf, window } = desk(t);
  const { w, page, agent, has, tell, marks } = await window();
  const said = () => page.all("say").at(-1).text;
  const undo = async (cell, element, is) => {
    const count = page.last("history").versions.length;
    tell("undo", { cell, element, is });
    await has(count + 1);
    await until(
      () => !w.circuit.state().changes || !marks().includes(`${cell} ${element} ${is}`),
      "that it is as it was",
    );
    return said();
  };
  const all = [
    WIDER,
    MORE,
    DRIVEN,
    LOWER,
    ["R1 vout vfb 120k\n", ""],
    ["MP3 mirror mirror vdd vdd pch w=6u l=0.5u", "MPX mirror mirror vdd vdd pch w=6u l=0.5u"],
    ["VREF vref 0 'vref'", "VREF vref 0 0.7"],
  ];
  await agent("ldo.sp", { title: "Several things", turn: "1" }, ...all);
  assert.deepEqual(marks(), [
    " VREF changed",
    "ldo R2 changed",
    "ldo RZ new",
    "ldo CFF changed",
    "ldo CZ new",
    "ldo MPASS changed",
    "ldo R1 gone",
    "error_amp MPX renamed",
    "error_amp MPD2 changed",
  ]);
  assert.equal(
    await undo("ldo", "MPASS", "changed"),
    "Taken back: ldo: MPASS W 50 → 60 µm, M 16 → 20",
  );
  assert.ok(textOf().includes("MPASS vout gate vin vin pch w=50u l=0.2u m=16\n"));
  assert.equal(
    await undo("error_amp", "MPD2", "changed"),
    "Taken back: error_amp: MPD2 Gate pd_n → pdb",
  );
  assert.equal(await undo("ldo", "R1", "gone"), "Taken back: ldo: R1 (120 kΩ) is gone");
  assert.equal(await undo("error_amp", "MPX", "renamed"), "Taken back: error_amp: MP3 is MPX now");
  assert.equal(
    await undo("", "VREF", "changed"),
    "Taken back: the top level: VREF DC vref → 700 mV",
  );
  await undo("ldo", "CFF", "changed");
  await undo("ldo", "R2", "changed");
  await undo("ldo", "RZ", "new");
  await undo("ldo", "CZ", "new");
  assert.deepEqual(
    [w.circuit.state().since, w.circuit.state().changes, w.boxes],
    [undefined, undefined, []],
  );
  // (the one that was gone is at the end of its cell)
  assert.deepEqual([...textOf().split("\n")].sort(), [...LDO.split("\n")].sort());
  const [{ by, title, words }] = page.last("history").versions;
  assert.deepEqual(
    [by, title, words],
    ["back", "Took back: ldo: new CZ (1 pF)", ["ldo: CZ (1 pF) is gone"]],
  );
});

it("one change is taken back in the file where it is, and a library of the designer is a part of the netlist", async (t) => {
  const AMP = ".subckt amp a b vdd\nR1 a b 1k\nM1 b a 0 0 nch w=1u\n+ l=0.1u m=2\n.ends\n";
  const TOP =
    "* tb\n.include 'parts/amp.inc'\n.lib 'own.lib' fast\nV1 in 0 1\nX1 in out vdd amp\nV2 vdd 0 1\n.end\n";
  const LIB =
    ".lib slow\n.param gain=1\n.model nch nmos vth0=0.5\n.endl\n.lib fast\n.param gain=2\n.model nch nmos vth0=0.4\n.endl\n";
  const { textOf, write, window } = desk(t, { "tb.sp": TOP, "parts/amp.inc": AMP, "own.lib": LIB });
  const { w, page, agent, has, tell, marks } = await window();
  await agent(
    "parts/amp.inc",
    { title: "Wider", turn: "1" },
    ["w=1u\n+ l=0.1u m=2", "w=3u\n+ l=0.1u m=4"],
    ["1k", "2k"],
  );
  assert.deepEqual(
    [marks(), (await has(2))[0].words],
    [
      ["amp R1 changed", "amp M1 changed"],
      ["amp: R1 R 1 → 2 kΩ", "amp: M1 W 1 → 3 µm, M 2 → 4"],
    ],
  );
  tell("undo", { cell: "amp", element: "M1", is: "changed" });
  await has(3);
  assert.deepEqual(
    [textOf("parts/amp.inc"), textOf("tb.sp"), page.last("history").versions[0].title],
    [AMP.replace("1k", "2k"), TOP, "Took back: amp: M1 W 1 → 3 µm, M 2 → 4"],
  );
  // another section of the library, and another value in it
  write("tb.sp", ["'own.lib' fast", "'own.lib' slow"]);
  await w.circuit.read();
  assert.ok(
    (await has(4))[0].words.join().includes("slow"),
    JSON.stringify(page.last("history").versions[0].words),
  );
  write("own.lib", ["gain=1", "gain=3"]);
  await w.circuit.read();
  assert.deepEqual((await has(5))[0].words, ["parameter gain 1 → 3"]);
  write("own.lib", ["vth0=0.5", "vth0=0.45"]);
  await w.circuit.read();
  assert.deepEqual((await has(6))[0].words, ["model nch vth0 0.5 → 0.45"]);
  assert.deepEqual(w.boxes, []);
});

it("a change that cannot be taken back alone, and one that is in a parameter", async (t) => {
  const { textOf, window } = desk(t, {
    "a.sp":
      "* a\n.param wp=2u\n.subckt buf a y vdd\nM1 n1 a 0 0 nch w=1u l=0.1u\nM2 y n1 0 0 nch w=wp l=0.1u\nR1 vdd n1 1k\nR2 vdd y 1k\n.ends\nX1 in out vdd buf\nV1 vdd 0 1\nV2 in 0 1\n.model nch nmos\n.end\n",
  });
  const { w, agent, marks, tell } = await window();
  await agent(
    "a.sp",
    { title: "Names", turn: "1" },
    ["n1 a 0 0 nch w=1u", "mid a 0 0 nch w=3u"],
    ["y n1 0 0", "y mid 0 0"],
    ["vdd n1 1k", "vdd mid 1k"],
    [".param wp=2u", ".param wp=4u"],
  );
  const before = textOf();
  const rows = marks();
  // the net has another name now: the statement gets that one
  assert.deepEqual(
    rows.filter((one) => /^buf M1/.test(one)),
    ["buf M1 changed"],
  );
  tell("undo", { cell: "buf", element: "M1", is: "changed" });
  await until(() => textOf() !== before, "the change");
  assert.ok(textOf().includes("M1 mid a 0 0 nch w=1u l=0.1u\n"), textOf());
  if (marks().includes("buf M2 changed")) {
    tell("undo", { cell: "buf", element: "M2", is: "changed" });
    await until(
      () =>
        w.boxes.some(({ text }) =>
          /^The line of M2 is as it was: its values come from a parameter/.test(text),
        ),
      "why not",
    );
  }
});
