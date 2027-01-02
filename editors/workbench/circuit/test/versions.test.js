// The history of the netlists, which Git keeps (../versions.js). CIRCUIT_GIT: the program git;
// without it, the one of this computer.
//   node --test
const test = require("node:test");
const assert = require("node:assert/strict");
const { execFileSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Versions } = require("../versions");

const TOOL = process.env.CIRCUIT_GIT || "git";
const HAND = { by: "hand", title: "Changed by hand" };
const isThere = (() => {
  try {
    execFileSync(TOOL, ["--version"]);
    return true;
  } catch {
    return false;
  }
})();
const it = (name, act) => test(name, { skip: !isThere && "there is no git" }, act);

// A folder `work` with netlists, and one beside it with their history. `age`: how old the files
// seem to be, in seconds
function desk(t) {
  const top = fs.mkdtempSync(path.join(os.tmpdir(), "circuit-versions-"));
  const at = (name) => path.join(top, "work", name);
  const versions = new Versions(TOOL, path.join(top, "history"));
  t.after(() => fs.rmSync(top, { recursive: true, force: true }));
  let age = 1000;
  return {
    top,
    at,
    versions,
    of: (name) => versions.of(at(name)),
    another: () => new Versions(TOOL, path.join(top, "history")),
    put(name, text) {
      fs.mkdirSync(path.dirname(at(name)), { recursive: true });
      fs.writeFileSync(at(name), text);
      fs.utimesSync(at(name), new Date(), new Date(Date.now() - 1000 * --age));
      return at(name);
    },
    git: (place, ...args) =>
      execFileSync(TOOL, [`--git-dir=${place}`, ...args], {
        encoding: "utf8",
        env: {
          PATH: process.env.PATH,
          HOME: top,
          LC_ALL: "C",
          ...(path.isAbsolute(TOOL) && { GIT_EXEC_PATH: path.dirname(TOOL) }),
        },
      }),
  };
}
const add = async (repository, files, who = HAND) => repository.add(files, () => who);

it("each change is a version, and Git itself can read it", async (t) => {
  const { put, of, git } = desk(t);
  const deck = put("ldo.sp", "* an LDO\nm1 out in vdd vdd pch w=1u\n");
  const all = await of("ldo.sp");
  const asked = [];
  const first = await all.add([deck], (what) => {
    asked.push(what);
    return {
      by: "first",
      title: "As it was when it was opened here first",
      time: Date.parse("2026-03-04T10:00:00Z"),
    };
  });
  assert.deepEqual(
    [first.isNew, first.before, asked],
    [true, undefined, [{ changed: [deck], added: [deck], isFirst: true, before: undefined }]],
  );
  assert.equal(
    (await all.add([deck], () => assert.fail("nothing is different"))).version.id,
    first.version.id,
  );
  put("ldo.sp", "* an LDO\nm1 out in vdd vdd pch w=2u\n");
  const why = "More current\n\nThe load step\x07 took too long:\n  it was 3 us";
  const { version, before, isNew } = await all.add([deck], (what) => {
    assert.deepEqual([what.added, what.isFirst, what.before.id], [[], false, first.version.id]);
    return {
      by: "agent",
      name: "The agent",
      title: "More\x1f\0 current\x7f",
      text: why.split("\n\n")[1],
      asked: "Make it\nfaster\x1f",
      turn: "t-7",
      time: Date.parse("2026-03-04T11:00:00Z"),
    };
  });
  assert.deepEqual(
    [isNew, before.id, version],
    [
      true,
      first.version.id,
      {
        id: version.id,
        time: Date.parse("2026-03-04T11:00:00Z"),
        by: "agent",
        title: "More current",
        text: "The load step took too long:\n  it was 3 us",
        asked: "Make it faster",
        turn: "t-7",
        words: undefined,
        name: undefined,
      },
    ],
  );
  await all.note(version.id, ["MPASS: W 1 µm → 2 µm", "and 3 more"], { cells: [{ cell: "ldo" }] });
  assert.deepEqual(
    [(await all.list([deck])).map(({ id, words }) => [id, words]), [...(await all.allChanges())]],
    [
      [
        [version.id, ["MPASS: W 1 µm → 2 µm", "and 3 more"]],
        [before.id, undefined],
      ],
      [[version.id, { cells: [{ cell: "ldo" }] }]],
    ],
  );
  await all.note(before.id, ["the first one"], { cells: [], new: ["é"] });
  assert.deepEqual(
    [...(await all.allChanges())].sort(),
    [
      [version.id, { cells: [{ cell: "ldo" }] }],
      [before.id, { cells: [], new: ["é"] }],
    ].sort(),
  );
  assert.match(
    git(all.place, "log", "-1"),
    /^commit \w{40}\nAuthor: The agent <agent@workbench>\n[^]*\n {4}More current\n {4}\n {4}The load step took too long:\n {6}it was 3 us\n {4}\n {4}Asked: Make it faster\n {4}Turn: t-7\n\nNotes:\n {4}MPASS: W 1 µm → 2 µm\n {4}and 3 more\n$/,
  );
  assert.match(
    git(all.place, "log", "-p", "-1", "--format="),
    /\n-m1 out in vdd vdd pch w=1u\n\+m1 out in vdd vdd pch w=2u\n$/,
  );
  assert.deepEqual(
    [
      String(await all.text(before.id, deck)),
      git(all.place, "fsck", "--strict", "--no-dangling", "--no-progress"),
    ],
    ["* an LDO\nm1 out in vdd vdd pch w=1u\n", ""],
  );
  assert.match(
    fs.readFileSync(path.join(all.place, "description"), "utf8"),
    /^The netlists in \/.*\/work, /,
  );
});

it("the files of a netlist, wherever they are, and another netlist beside it", async (t) => {
  const { put, of, at, git } = desk(t);
  const files = [put("tb.sp", "1"), put("parts/a b.inc", "1"), put("../models/é.sp", "1")];
  const all = await of("tb.sp");
  const other = put("other.sp", "1");
  const first = (await add(all, files)).version;
  assert.deepEqual(
    git(all.place, "-c", "core.quotePath=false", "ls-tree", "-r", "--name-only", "main")
      .trim()
      .split("\n"),
    [`other-folders${path.join(path.dirname(at("")), "models/é.sp")}`, "parts/a b.inc", "tb.sp"],
  );
  await add(await of("other.sp"), [other]);
  const second = (
    await add(all, [files[0], put(files[1].slice(at("").length), "2"), put("../models/é.sp", "2")])
  ).version;
  assert.deepEqual(
    (await all.list(files)).map(({ id }) => id),
    [second.id, first.id],
  ); // (not that of the other one)
  assert.equal((await all.list([other])).length, 1);
  assert.deepEqual(await all.differences(first.id, files), [files[2], files[1]]);
  await all.withTexts(first.id, files, async (texts) =>
    assert.deepEqual(
      texts.map(([file, own]) => [file, fs.readFileSync(own, "utf8")]),
      [
        [files[2], "1"],
        [files[1], "1"],
      ],
    ),
  );
  assert.deepEqual(await all.withTexts(second.id, files, async (texts) => texts), [
    [files[0], files[0]],
  ]);
  // one is gone, a folder has the name of another one, and the person goes on with less of them
  fs.rmSync(files[1]);
  fs.rmdirSync(path.dirname(files[1]));
  const third = (await add(all, [files[0], files[1], put("parts", "3")])).version;
  assert.deepEqual(
    [...(await all.treeOf(third.id)).keys()].sort(),
    ["other.sp", `other-folders${files[2]}`, "parts", "tb.sp"].sort(),
  );
  // (it can have had them then)
  assert.deepEqual(await all.differences(first.id, [files[0], at("parts")]), [files[2], files[1]]);
});

it("a file that the netlist does not have any more: another program can change it, and the version still has what it was", async (t) => {
  const { put, of, git } = desk(t);
  const deck = put("tb.sp", "1");
  const amp = put("amp.inc", "1");
  const large = put("large.inc", "1".repeat(3e6));
  const all = await of("tb.sp");
  const { id } = (await add(all, [deck, amp, large])).version;
  put("tb.sp", "2");
  await add(all, [deck]);
  assert.deepEqual(await all.differences(id, [deck]), [deck]);
  put("amp.inc", "3");
  assert.deepEqual(await all.differences(id, [deck]), [amp, deck]);
  await all.withTexts(id, [deck], async (texts) =>
    assert.deepEqual(
      texts.map(([file, own]) => [file, fs.readFileSync(own, "utf8")]),
      [
        [amp, "1"],
        [deck, "1"],
      ],
    ),
  );
  assert.equal(git(all.place, "fsck", "--no-progress"), ""); // (what it is now is not kept by that)
  // several versions have changed these files
  assert.deepEqual(
    [await all.changedIn([id]), await all.changedIn((await all.list([deck])).map((one) => one.id))],
    [
      [amp, large, deck],
      [deck, amp, large],
    ],
  );
});

it("a text is kept as it is, whatever the person has set for Git", async (t) => {
  const { top, put, of } = desk(t);
  const bytes = Buffer.from([42, 32, 181, 13, 10, 46, 101, 110, 100, 13, 10, 0, 255, 10]);
  const deck = put("a.sp", bytes);
  fs.mkdirSync(path.join(top, "history"));
  for (const name of [".gitconfig", "git/config"]) {
    fs.mkdirSync(path.dirname(path.join(top, name)), { recursive: true });
    fs.writeFileSync(
      path.join(top, name),
      "[core]\n\tautocrlf = input\n\thooksPath = /nowhere\n[log]\n\tshowSignature = true\n[user]\n\tuseConfigOnly = true\n",
    );
  }
  put(".gitattributes", "* text=auto eol=lf ident\n");
  const { HOME, XDG_CONFIG_HOME } = process.env;
  Object.assign(process.env, {
    HOME: top,
    XDG_CONFIG_HOME: top,
    GIT_DIR: "/nowhere",
    GIT_AUTHOR_NAME: "somebody",
  });
  try {
    const all = await of("a.sp");
    const { version } = await add(all, [deck]);
    assert.deepEqual(await all.text(version.id, deck), bytes);
  } finally {
    for (const [name, value] of Object.entries({
      HOME,
      XDG_CONFIG_HOME,
      GIT_DIR: undefined,
      GIT_AUTHOR_NAME: undefined,
    })) {
      if (value === undefined) delete process.env[name];
      else process.env[name] = value;
    }
  }
});

it("the person gives versions a name", async (t) => {
  const { put, of, git } = desk(t);
  const deck = put("a.sp", "1");
  const all = await of("a.sp");
  const { id: one } = (await add(all, [deck])).version;
  const { id: two } = (await add(all, [put("a.sp", "2")])).version;
  const names = async () => (await all.list([deck])).map(({ name }) => name);
  assert.equal(await all.name(one, "  Before the\nnoise fix: v1.0? "), true);
  assert.deepEqual(
    [await names(), git(all.place, "tag")],
    [[undefined, "Before the noise fix: v1.0?"], "Before-the-noise-fix-v1.0\n"],
  );
  assert.deepEqual(
    [await all.name(two, "Before the noise fix: v1.0?"), await names()],
    [false, [undefined, "Before the noise fix: v1.0?"]],
  );
  assert.equal(await all.name(two, "流片前"), true);
  assert.equal(await all.name(one, "the first one"), true);
  assert.deepEqual(
    [await names(), git(all.place, "tag", "--list").trim().split("\n").length],
    [["流片前", "the first one"], 2],
  );
  assert.equal(await all.name(one, "the first one"), true);
  await all.name(two, "");
  assert.deepEqual(await names(), [undefined, "the first one"]);
  git(all.place, "tag", "by-git", two); // (somebody who works with Git)
  assert.deepEqual(await names(), ["by-git", "the first one"]);
});

it("two windows at work on one folder: no version is lost, and none is there twice", async (t) => {
  const { put, at, versions, another } = desk(t);
  const windows = [versions, another(), another()];
  const names = ["a.sp", "b.sp", "c.sp"];
  for (const name of names) put(name, "0");
  const all = await Promise.all(windows.map((one) => one.of(at("a.sp"))));
  // (all of them want to make the repository, and see the same)
  await Promise.all(all.map((one) => add(one, [at("a.sp")])));
  assert.equal((await all[0].list([at("a.sp")])).length, 1);
  for (let k = 1; k <= 4; k++) {
    await Promise.all(all.map((one, n) => add(one, [put(names[n], String(k))])));
  }
  assert.deepEqual(
    await Promise.all(names.map(async (name) => (await all[0].list([at(name)])).length)),
    [5, 4, 4],
  );
  assert.deepEqual(
    fs.readdirSync(all[0].place).filter((name) => /^index|lock$/.test(name)),
    [],
  );
});

it("what a program has left that was killed does not stop it", async (t) => {
  const { put, of } = desk(t);
  const deck = put("a.sp", "1");
  const all = await of("a.sp");
  const lock = path.join(all.place, "refs/heads/main.lock");
  await add(all, [deck]);
  fs.writeFileSync(lock, "");
  setTimeout(() => fs.rmSync(lock), 300); // (another window that is at work)
  assert.equal((await add(all, [put("a.sp", "2")])).isNew, true);
  fs.writeFileSync(lock, "");
  fs.utimesSync(lock, new Date(), new Date(Date.now() - 120000));
  assert.equal((await add(all, [put("a.sp", "3")])).isNew, true);
  assert.equal((await all.list([deck])).length, 3);
});

it("a file that is being written is no version yet", async (t) => {
  const { put, of } = desk(t);
  const deck = put("a.sp", "1");
  const all = await of("a.sp");
  const { git } = all;
  await add(all, [deck]);
  put("a.sp", "2");
  all.git = async (...given) => {
    const did = await git.apply(all, given);
    if (given[0][0] === "hash-object") fs.appendFileSync(deck, "3");
    return did;
  };
  await assert.rejects(add(all, [deck]), (e) => e.isBusy && e.message === "a.sp is being written");
  all.git = git;
  const { version } = await add(all, [deck]);
  assert.deepEqual(
    [String(await all.text(version.id, deck)), (await all.list([deck])).length],
    ["23", 2],
  );
  fs.writeFileSync(deck, "24"); // (in the same moment, and as long as before)
  assert.equal((await add(all, [deck])).isNew, true);
});

it("many versions of a large netlist take little room, and all are there", async (t) => {
  const { put, of, git } = desk(t);
  const lines = Array.from(
    { length: 60000 },
    (_, k) =>
      `mm${k} net${(k * 7919) % 60000} net${(k * 104729) % 60000} vdd! vdd! pch l=30e-9 w=${1 + (k % 9)}e-6 m=1`,
  );
  const text = (k) =>
    // 3.6 MB
    lines.map((line, n) => (n === k * 1000 ? line.replace("m=1", `m=${k + 2}`) : line)).join("\n");
  const deck = put("large.sp", text(0));
  const all = await of("large.sp");
  const ids = [];
  for (let k = 0; k < 12; k++) ids.push((await add(all, [put("large.sp", text(k))])).version.id);
  await all.git(["gc", "--quiet"]);
  const { "size-pack": size, count } = Object.fromEntries(
    git(all.place, "count-objects", "-v")
      .trim()
      .split("\n")
      .map((line) => line.split(": ")),
  );
  assert.ok(Number(count) === 0 && Number(size) < 1500, `${size} kB`);
  assert.deepEqual(
    [
      String(await all.text(ids[0], deck)) === text(0),
      String(await all.text(ids[6], deck)) === text(6),
    ],
    [true, true],
  );
});

it("the sum of several versions that belong together stands with the last of them, and its own words stay", async (t) => {
  const { put, of, git } = desk(t);
  const all = await of("a.sp");
  const version = async (text, title) => {
    const deck = put("a.sp", text);
    return [deck, (await add(all, [deck], { by: "agent", title })).version.id];
  };
  const [[deck], [, second], [, third]] = [
    await version("1\n", "one"),
    await version("2\n", "two"),
    await version("3\n", "three"),
  ];
  await all.together(third, 2, ["R1 1 → 3 kΩ", "new C1"]);
  await all.note(third, ["R1 2 → 3 kΩ"], {});
  await all.note(second, ["R1 1 → 2 kΩ"], {});
  assert.deepEqual(
    (await all.list([deck])).map(({ title, words, together }) => [title, words, together]),
    [
      ["three", ["R1 2 → 3 kΩ"], ["R1 1 → 3 kΩ", "new C1"]],
      ["two", ["R1 1 → 2 kΩ"], undefined],
      ["one", undefined, undefined],
    ],
  );
  assert.match(
    git(all.place, "log", "-1", "--notes=commits", "--notes=together"),
    /R1 2 → 3 kΩ\n[^]*Together with the version before it:\n\s+R1 1 → 3 kΩ\n\s+new C1/,
  );
});

test("without the program git", async (t) => {
  const { at } = desk(t);
  const all = await new Versions("/nowhere/git", at("history")).of(at("a.sp"));
  fs.mkdirSync(at(""), { recursive: true });
  fs.writeFileSync(at("a.sp"), "1");
  await assert.rejects(add(all, [at("a.sp")]), { message: "the program git is not there" });
});
