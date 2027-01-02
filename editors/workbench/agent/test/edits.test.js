// What the terminal shows of the changes that an agent makes (edits.js), without a terminal: the
// lines of an agent go in, and those for agenttui come out
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { editsOf } = require("../edits");
const { parse } = require("../lines");

const update = (from, to, line = 1) => ({
  type: "update",
  unified_diff: `@@ -${line},1 +${line},1 @@\n-${from}\n+${to}\n`,
});
const later = (ms, what) => new Promise((done) => setTimeout(() => done(what), ms));

// An agent in the folder /w. `says` gives a line of it, and `tells` has what has come out since it
// was asked last: the text of each line that only informs, the files of an edit, or else the kind
// of message
function agentOf(reasons = {}) {
  const out = [];
  const edits = editsOf({
    pass: (line) => out.push(line),
    names: {
      fullOf: (name) => path.resolve("/w", name),
      shortOf: (file) => path.relative("/w", file),
      reasonOf: (file) => reasons[file],
    },
  });
  const says = (type, more = {}, { told, helper } = {}) => {
    const m = { type, ...more };
    const line = JSON.stringify({ id: "1", ...(helper && { thread_id: helper }), msg: m });
    edits.line(line, m, helper, told);
    return line;
  };
  let number = 0;
  return {
    edits,
    says,
    lines: () => out.splice(0),
    tells: () =>
      out
        .splice(0)
        .map((line) => parse(line).msg)
        .filter(
          ({ type, success }) =>
            type !== "stream_error" && !(type === "patch_apply_end" && success),
        )
        .map(({ type, message, changes, stderr }) =>
          type === "background_event"
            ? message
            : changes && type !== "apply_patch_approval_request"
              ? changes
              : stderr
                ? `✘ ${stderr}`
                : type,
        ),
    change(changes, { end = { success: true }, ...of } = {}) {
      says("patch_apply_begin", { call_id: `p${++number}`, changes }, of);
      if (end) says("patch_apply_end", { call_id: `p${number}`, ...end }, of);
    },
  };
}

test("each edit is one line, and the end has all of them as one", () => {
  const { says, change, tells, lines } = agentOf({ "/w/ldo.sp": "A wider device" });
  const same = [says("task_started"), says("agent_message", { message: "I begin." })];
  assert.deepEqual(lines(), same); // (what is about something else goes on as it is)
  change({ "ldo.sp": update("w=1u", "w=2u", 3) });
  change({
    "/w/ldo.sp": update("w=2u", "w=4u", 3),
    "tb.sp": { type: "add", content: "* tb\n.end\n" },
  });
  change(Object.fromEntries(["a", "b", "c", "d"].map((name) => [name, update("1", "2")])));
  assert.deepEqual(tells(), [
    "Edited ldo.sp (+1 -1): A wider device",
    "Edited ldo.sp (+1 -1), Added tb.sp (+2 -0): A wider device",
    "Edited 4 files",
  ]);
  says("task_complete");
  assert.deepEqual(tells(), [
    {
      "/w/ldo.sp": update("w=1u", "w=4u", 3),
      "/w/tb.sp": { type: "add", content: "* tb\n.end\n" },
      ...Object.fromEntries(["a", "b", "c", "d"].map((name) => [`/w/${name}`, update("1", "2")])),
    },
    "task_complete",
  ]);
  // the next turn begins anew. Outside of a turn nobody would show a sum: there each edit is as
  // agenttui shows it
  for (const type of ["task_started", "task_complete"]) says(type);
  change({ "ldo.sp": update("w=4u", "w=5u") });
  assert.deepEqual(tells(), [
    "task_started",
    "task_complete",
    { "ldo.sp": update("w=4u", "w=5u") },
  ]);
});

test("the line for an edit brings back that the agent is at work", () => {
  const { says, change, lines } = agentOf();
  says("task_started");
  lines();
  change({ "ldo.sp": update("1", "2") });
  assert.deepEqual(
    lines().map((line) => parse(line)),
    [
      { id: "", msg: { type: "background_event", message: "Edited ldo.sp (+1 -1)" } },
      { id: "", msg: { type: "stream_error", message: "" } },
    ],
  );
});

test("the circuit plugin knows more: the words, and what a command has changed", async () => {
  const { edits, says, change, tells } = agentOf();
  const diff = update("w=1u", "w=3u", 3);
  const end = (told) => {
    says("task_complete", {}, { told: later(5, told) });
    return edits.settled();
  };
  says("task_started");
  change({ "ldo.sp": update("w=1u", "w=2u", 3), "notes.txt": update("a", "b") });
  await end({ words: ["ldo: M1 W 1 → 3 µm"], texts: { "/w/ldo.sp": diff }, files: ["/w/ldo.sp"] });
  assert.deepEqual(tells().slice(2), [
    { "/w/ldo.sp": diff, "/w/notes.txt": update("a", "b") },
    "In the circuit: ldo: M1 W 1 → 3 µm",
    "task_complete",
  ]);
  says("task_started");
  says("exec_command_begin", { call_id: "c1", command: ["sed"] });
  await end({
    words: ["ldo: M1 W 1 → 3 µm", "ldo: R1 is new"],
    texts: { "/w/ldo.sp": diff },
    files: ["/w/ldo.sp"],
  });
  assert.deepEqual(tells().slice(2), [
    { "/w/ldo.sp": diff },
    "In the circuit:\nldo: M1 W 1 → 3 µm\nldo: R1 is new",
    "task_complete",
  ]);
  // the edits take each other back; only a comment is different; nobody can read it
  for (const [told, ...want] of [
    [{ texts: {}, files: ["/w/ldo.sp"] }, "The files are as they were before the question."],
    [
      { words: [], texts: { "/w/ldo.sp": diff }, files: ["/w/ldo.sp"] },
      { "/w/ldo.sp": diff },
      "The circuit is the same: only the text of the netlist is different.",
    ],
    [
      { fault: "line 3 has no end", texts: { "/w/ldo.sp": diff }, files: ["/w/ldo.sp"] },
      { "/w/ldo.sp": diff },
      "warning",
    ],
  ]) {
    says("task_started");
    change({ "ldo.sp": update("w=1u", "w=2u") });
    await end(told);
    assert.deepEqual(tells().slice(2), [...want, "task_complete"]);
  }
});

test("a file with another name is the same one", (t) => {
  const folder = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), "edits-")));
  const at = (name) => path.join(folder, name);
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(at("ldo.sp"), "* ldo\n");
  fs.symlinkSync(at("ldo.sp"), at("link.sp"));
  const out = [];
  const edits = editsOf({
    pass: (line) => out.push(parse(line).msg),
    names: {
      fullOf: (name) => at(name),
      shortOf: (file) => path.relative(folder, file),
      reasonOf: () => undefined,
    },
  });
  const say = (m, told) => edits.line(JSON.stringify({ msg: m }), m, "", told);
  say({ type: "task_started" });
  say({ type: "patch_apply_begin", call_id: "1", changes: { "link.sp": update("1", "2") } });
  say({ type: "patch_apply_end", call_id: "1", success: true });
  say(
    { type: "task_complete" },
    later(5, {
      words: ["R1 R 1 → 2 Ω"],
      texts: { [at("ldo.sp")]: update("1", "2") },
      files: [at("ldo.sp")],
    }),
  );
  return edits.settled().then(() =>
    assert.deepEqual(
      out
        .filter(({ type }) => type === "patch_apply_begin")
        .map(({ changes }) => Object.keys(changes)),
      [[at("ldo.sp")]],
    ),
  );
});

test("renamed, deleted and made again", () => {
  const { says, change, tells } = agentOf();
  const add = (content) => ({ type: "add", content });
  const gone = (content) => ({ type: "delete", content });
  for (const [changes, ...want] of [
    [
      [{ "a.sp": { ...update("1", "2"), move_path: "b.sp" } }, { "b.sp": update("2", "3") }],
      { "/w/a.sp": { ...update("1", "3"), move_path: "/w/b.sp" } },
    ],
    [
      [
        { "a.sp": add("* a\n") },
        { "a.sp": { type: "update", unified_diff: "", move_path: "b.sp" } },
      ],
      { "/w/b.sp": add("* a\n") },
    ],
    [
      [{ "a.sp": add("* a\n") }, { "a.sp": gone("* a\n") }],
      "The files are as they were before the question.",
    ],
    [[{ "a.sp": gone("* a\n") }], { "/w/a.sp": gone("* a\n") }],
  ]) {
    says("task_started");
    for (const one of changes) change(one);
    tells();
    says("task_complete");
    assert.deepEqual(tells(), [...want, "task_complete"]);
  }
});

test("an edit that fails, one that has no end, and a turn that is stopped", () => {
  const { says, change, tells } = agentOf();
  says("task_started");
  change(
    { "ldo.sp": update("1", "2"), "tb.sp": update("1", "2") },
    { end: { success: false, stderr: "the disk is full" } },
  );
  assert.deepEqual(tells(), ["task_started", "✘ ldo.sp, tb.sp: the disk is full"]);
  says("task_complete");
  assert.deepEqual(tells(), ["task_complete"]);
  // not every agent says when an edit is done. But one that was stopped was not made
  for (const [end, ...want] of [
    ["task_complete", { "/w/ldo.sp": update("1", "3") }],
    ["turn_aborted", { "/w/ldo.sp": update("1", "2") }],
  ]) {
    says("task_started");
    change({ "ldo.sp": update("1", "2") });
    change({ "ldo.sp": update("2", "3") }, { end: null });
    tells();
    says(end);
    assert.deepEqual(tells(), [...want, end]);
  }
});

test("everything stays in its order while a line waits, and it does not wait for long", async (t) => {
  const { edits, says, change, tells } = agentOf();
  says("task_started");
  change({ "ldo.sp": update("1", "2") });
  tells();
  says(
    "task_complete",
    {},
    {
      told: later(20, {
        words: ["R1 R 1 → 2 Ω"],
        texts: { "/w/ldo.sp": update("1", "2") },
        files: ["/w/ldo.sp"],
      }),
    },
  );
  says("session_title");
  says("task_started");
  change({ "ldo.sp": update("2", "3") });
  // (then the edits alone have to do)
  says("task_complete", {}, { told: Promise.reject(new Error("the window is closing")) });
  says("agent_message");
  assert.deepEqual(tells(), []);
  await edits.settled();
  assert.deepEqual(tells(), [
    { "/w/ldo.sp": update("1", "2") },
    "In the circuit: R1 R 1 → 2 Ω",
    "task_complete",
    "session_title",
    "task_started",
    "Edited ldo.sp (+1 -1)",
    { "/w/ldo.sp": update("2", "3") },
    "task_complete",
    "agent_message",
  ]);
  // an answer of the circuit plugin that does not come. (Here a second has ten milliseconds)
  const wait = global.setTimeout;
  const began = Date.now();
  t.after(() => (global.setTimeout = wait));
  global.setTimeout = (act, ms) => wait(act, ms / 100);
  says("task_started");
  change({ "ldo.sp": update("1", "2") });
  tells();
  says("task_complete", {}, { told: new Promise(() => {}) });
  await edits.settled();
  assert.ok(Date.now() - began >= 75 && Date.now() - began < 1000, String(Date.now() - began));
  assert.deepEqual(tells(), [{ "/w/ldo.sp": update("1", "2") }, "task_complete"]);
  // and after a turn that has only answered nobody waits for one
  says("task_started");
  says("task_complete", {}, { told: new Promise(() => {}) });
  assert.deepEqual(tells(), ["task_started", "task_complete"]);
});

test("the question about a change says what it does in the circuit, if that is known soon", async () => {
  const { edits, says, lines } = agentOf();
  const ask = (told, more) =>
    says(
      "apply_patch_approval_request",
      { call_id: "q", changes: { "ldo.sp": update("1", "2") }, ...more },
      { told },
    );
  const reasons = async () => {
    await edits.settled();
    return lines().map((line) => parse(line).msg.reason);
  };
  ask(later(5, ["R1 R 1 → 2 Ω", "R2 is gone"]), { reason: "Less noise" });
  assert.deepEqual(await reasons(), ["Less noise\nIn the circuit: R1 R 1 → 2 Ω\nR2 is gone"]);
  ask(later(5, ["R1 R 1 → 2 Ω"]));
  assert.deepEqual(await reasons(), ["(none was given)\nIn the circuit: R1 R 1 → 2 Ω"]);
  for (const told of [
    () => later(5, []),
    () => later(5),
    () => Promise.reject(new Error("no netlist")),
    () => undefined,
  ]) {
    const line = ask(told(), { reason: "Less noise" });
    await edits.settled();
    assert.deepEqual(lines(), [line]);
  }
});

test("of a long difference the first part is shown, and what is left out is said", () => {
  const { edits, says, change, lines } = agentOf();
  const hunks = (n) =>
    Array.from(
      { length: n },
      (_, k) => `@@ -${10 * k + 1},1 +${10 * k + 1},1 @@\n-r${k} 1k\n+r${k} 2k\n`,
    ).join("");
  says("task_started");
  change({
    "a.sp": { type: "update", unified_diff: hunks(60) },
    "b.sp": { type: "update", unified_diff: hunks(3) },
    "c.sp": { type: "add", content: "* c\n".repeat(4) },
  });
  lines();
  says("task_complete");
  const all = lines().map((line) => parse(line).msg);
  const { changes } = all.find(({ type }) => type === "patch_apply_begin");
  const shown = Object.values(changes).map(
    (one) => (one.unified_diff || one.content).split("\n").length,
  );
  assert.deepEqual(Object.keys(changes), ["/w/a.sp"]);
  assert.ok(shown[0] > 90 && shown[0] <= 121, String(shown));
  assert.match(
    all.at(-2).message,
    /^Not shown here: \d+ more lines of a\.sp, b\.sp \(\+3 -3\), c\.sp \(\+4 -0\)\.$/,
  );
  // one that is very long comes without its text
  says("task_started");
  says("exec_command_begin", { call_id: "c", command: ["make"] });
  says(
    "task_complete",
    {},
    { told: later(1, { texts: { "/w/big.sp": { type: "update" } }, files: ["/w/big.sp"] }) },
  );
  return edits.settled().then(() =>
    assert.deepEqual(
      lines()
        .map((line) => parse(line).msg)
        .slice(-2)
        .map(({ message }) => message),
      [
        "Not shown here: big.sp (many lines). “Text” above the drawing shows all of the netlist.",
        undefined,
      ],
    ),
  );
});

test("a conversation that is opened again shows its turns in the same way", () => {
  const { says, lines } = agentOf();
  const edit = (call_id, changes, success = true) => [
    { type: "patch_apply_begin", call_id, changes },
    { type: "patch_apply_end", call_id, success },
  ];
  const user = (message) => ({ type: "user_message", message });
  const plain = says("session_configured", {
    initial_messages: [user("hello"), { type: "agent_message", message: "Hi." }],
  });
  assert.deepEqual(lines(), [plain]);
  says("session_configured", {
    session_id: "s",
    initial_messages: [
      user("one"),
      ...edit("1", { "a.sp": update("1", "2") }),
      ...edit("2", { "a.sp": update("2", "3") }),
      { type: "agent_message", message: "Done." },
      user("two"),
      ...edit("3", { "b.sp": update("1", "2") }),
      { type: "turn_aborted" },
      user("three"),
    ],
  });
  const [
    {
      id,
      msg: { session_id, initial_messages: all },
    },
  ] = lines().map((line) => parse(line));
  assert.deepEqual(
    [id, session_id, all.map(({ type, message, changes }) => message || changes || type)],
    [
      "1",
      "s",
      [
        "one",
        "Edited a.sp (+1 -1)",
        "Edited a.sp (+1 -1)",
        "Done.",
        { "/w/a.sp": update("1", "3") },
        "patch_apply_end",
        "two",
        "Edited b.sp (+1 -1)",
        { "/w/b.sp": update("1", "2") },
        "patch_apply_end",
        "turn_aborted",
        "three",
      ],
    ],
  );
});

test("what a helper changes belongs to the turn, and is told where the helper is shown", () => {
  const { says, change, lines, tells } = agentOf();
  const of = { helper: "t1" };
  says("task_started");
  says("task_started", {}, of);
  lines();
  change({ "ldo.sp": update("1", "2") }, of);
  assert.deepEqual(
    lines()
      .map((line) => parse(line))
      .map(({ thread_id, msg: { type } }) => [thread_id, type]),
    [
      ["t1", "background_event"],
      ["t1", "stream_error"],
    ],
  );
  says("task_complete", {}, of);
  assert.deepEqual(tells(), ["task_complete"]);
  says("task_complete");
  assert.deepEqual(tells(), [{ "/w/ldo.sp": update("1", "2") }, "task_complete"]);
});
