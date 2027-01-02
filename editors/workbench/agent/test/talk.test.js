// CIRCUIT_AGENT, AGENTTUI: the two programs that harness/ is built to
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");
const { terminal } = require("../talk");
const { answerAt, eachLine, parse, send, ownName, clean } = require("../lines");

const tools = { agent: process.env.CIRCUIT_AGENT, page: process.env.AGENTTUI };
const skip = !(tools.agent && tools.page) && "CIRCUIT_AGENT and AGENTTUI are not set";
const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-"));
test.after(() => fs.rmSync(folder, { recursive: true }));

function open(t, more = {}, tell = {}) {
  const seen = { text: "", events: [], asks: [], answers: [], busy: [], said: [], over: undefined };
  const one = terminal({
    tools,
    socket: path.join(folder, `${Math.random()}.sock`),
    command: [process.execPath, path.join(__dirname, "agent.js")],
    cwd: folder,
    size: [90, 30],
    agentEnv: process.env,
    env: {
      ...process.env,
      TERM: "xterm-256color",
      TERM_PROGRAM: "vscode",
      XDG_CONFIG_HOME: folder,
    },
    names: {
      fullOf: (name) => path.resolve(folder, name),
      shortOf: (file) => path.relative(folder, file),
      reasonOf: () => undefined,
    },
    ...more,
    tell: {
      out: (text) => (seen.text += text),
      event: (m) => seen.events.push(m.type),
      asks: (m) => seen.asks.push(m.call_id),
      answered: (key, op) => seen.answers.push([key, op && op.decision]),
      busy: (is) => void seen.busy.push(is),
      said: (text) => seen.said.push(text),
      waits: () => {},
      over: (why) => (seen.over = why),
      ...tell,
    },
  });
  t.after(() => one.dispose());
  return { one, seen };
}
async function until(is, what) {
  for (let k = 0; k < 400; k++) {
    if (is()) return;
    await new Promise((done) => setTimeout(done, 25));
  }
  assert.fail(`it does not come: ${what}`);
}
const plain = (text) =>
  text.replace(/\x1b\[[0-9;?<>=]*[ -/]*[@-~]|\x1b\][^\x07\x1b]*(\x07|\x1b\\)|\x1b[=>78M]/g, "");

test("typing and messages of the plugin", { skip }, async (t) => {
  const { one, seen } = open(t);
  await until(() => plain(seen.text).includes("Test Agent"), "the page");
  // (while it is typed the page draws it in pieces, so only the message is looked for)
  one.type("hello there\r");
  await until(() => plain(seen.text).includes("I got: hello there"), "the answer");
  assert.ok(plain(seen.text).includes("› hello there"), "the page shows what was typed");
  assert.equal(one.session, "s1");
  one.say("/explain X1.M3", "Explain it: X1.M3");
  assert.deepEqual(one.waiting, []);
  await until(
    () => plain(seen.text).includes("I got: Explain it: X1.M3"),
    "the answer to a message of the plugin",
  );
  assert.ok(plain(seen.text).includes("/explain X1.M3"), "the page shows the message");
  assert.ok(!plain(seen.text).includes("› Explain it"), "and not once more what the agent got");
  // two at once: the second waits
  one.say("wait");
  one.say("after it");
  assert.equal(one.waiting.length, 1);
  await until(() => one.isBusy, "a turn");
  await new Promise((done) => setTimeout(done, 200));
  assert.ok(!plain(seen.text).includes("after it"));
  one.type("\x1b"); // the page sends the interrupt
  await until(() => plain(seen.text).includes("I got: after it"), "the second message");
  one.resize(60, 20);
  one.type("/quit\r");
  await until(() => seen.over !== undefined, "the end");
  assert.equal(seen.over, "");
});

test("a question about a change", { skip }, async (t) => {
  const { one, seen } = open(t);
  one.say("change"); // (before the page is there)
  await until(() => plain(seen.text).includes("new text"), "the difference");
  assert.deepEqual([seen.asks, seen.answers], [["c1"], []]);
  one.type("y");
  await until(() => plain(seen.text).includes("You said approved"), "the answer");
  assert.deepEqual(seen.answers, [["c1", "approved"]]);
  one.say("change");
  await until(() => seen.asks.length === 2, "the question again");
  one.stop();
  await until(() => seen.answers.length === 2, "the question is over");
  assert.deepEqual(seen.answers[1], ["c1", undefined]);
  assert.deepEqual(seen.busy, [true, false, true, false]);
});

test(
  "an answer that comes from elsewhere before the terminal shows the question",
  { skip },
  async (t) => {
    const slow = path.join(folder, "slow"); // (what agenttui hears of the agent is late)
    fs.writeFileSync(
      slow,
      `#!/bin/sh\n[ "$1" = relay ] || exec "${tools.agent}" "$@"\n"${tools.agent}" "$@" | while IFS= read -r line; do sleep 0.1; printf '%s\\n' "$line"; done\n`,
      { mode: 0o755 },
    );
    const { one, seen } = open(t, { tools: { ...tools, agent: slow } });
    one.say("change");
    await until(() => seen.asks.length === 1, "the question");
    assert.ok(!plain(seen.text).includes("new text"));
    assert.equal(await one.decide("c1", true), true);
    await until(() => plain(seen.text).includes("You said approved"), "the answer");
    assert.deepEqual(seen.answers, [["c1", "approved"]]);
  },
);

test(
  "the edits of any agent are one line each, and at the end all of them are shown",
  { skip },
  async (t) => {
    const over = { words: ["ldo: M1 W 1 → 4 µm"], texts: {}, files: [] };
    const { one, seen } = open(
      t,
      {},
      {
        busy: (is) => (is ? undefined : new Promise((done) => setTimeout(() => done(over), 100))),
      },
    );
    const text = () => plain(seen.text);
    const edit = (id, from, to, end = { success: true }) => [
      [
        "patch_apply_begin",
        {
          call_id: id,
          changes: {
            "ldo.sp": {
              type: "update",
              unified_diff: `@@ -7 +7 @@\n-m1 w=${from}u\n+m1 w=${to}u\n`,
            },
          },
        },
      ],
      ["patch_apply_end", { call_id: id, ...end }],
    ];
    one.say(
      "edit",
      `tell ${JSON.stringify([...edit("1", 1, 2), ...edit("2", 2, 3, { success: false, stderr: "the disk is full" }), ...edit("3", 2, 4), ["agent_message", { message: "It is wider." }]])}`,
    );
    one.say("hello");
    // (that waits for the end of this turn)
    await until(() => text().includes("I got: hello"), "the next answer");
    const shown = [
      "• Edited ldo.sp (+1 -1)",
      "✘ Failed to apply patch",
      "ldo.sp: the disk is full",
      "• Edited ldo.sp (+1 -1)",
      "It is wider.",
      "• Edited ldo.sp (+1 -1)",
      "7 -m1 w=1u",
      "7 +m1 w=4u",
      "• In the circuit: ldo: M1 W 1 → 4 µm",
      "› hello",
    ];
    const places = [];
    for (const one of shown) {
      places.push(text().indexOf(one, places.length ? places.at(-1) + 1 : 0));
    }
    assert.ok(
      places.every((at, k) => at > (places[k - 1] ?? -1)),
      `${places}\n${text().slice(-3000)}`,
    );
    assert.ok(!/w=[23]u/.test(text()));
    assert.deepEqual([seen.said.length, seen.said[1]], [2, "hello"]);
  },
);

test("a question with a list of answers", { skip }, async (t) => {
  const { one, seen } = open(t);
  one.say("choose");
  await until(() => plain(seen.text).includes("Which corner?"), "the list");
  assert.deepEqual([seen.asks.length, seen.answers], [1, []]);
  one.type("2");
  await until(() => plain(seen.text).includes("You took 1"), "the answer");
  assert.equal(seen.answers.length, 1);
});

test("a conversation that is opened while its turn runs", { skip }, async (t) => {
  const { one, seen } = open(t);
  one.say("/short", "attach");
  await until(() => plain(seen.text).includes("› attach"), "the message, as the agent tells it");
  await until(() => !one.isBusy, "the end of the turn");
});

test("helpers of the agent, and conversations behind this one", { skip }, async (t) => {
  const { one, seen } = open(t);
  one.say("helpers");
  await until(() => seen.asks.length, "the question of a helper");
  await new Promise((done) => setTimeout(done, 300));
  // (another one is done)
  assert.deepEqual([one.isBusy, seen.busy, seen.asks, seen.answers], [true, [true], ["h1"], []]);
  one.type("y");
  await until(() => plain(seen.text).includes("The helper has heard approved"), "the answer");
  assert.deepEqual([one.isBusy, seen.answers], [true, [["h1", "approved"]]]);
  await until(
    () => seen.busy.length > 1 && seen.events.at(-1) === "task_started",
    "the end of the turn",
  );
  assert.deepEqual([one.isBusy, seen.busy], [false, [true, false]]);
});

test("an agent that ends or is not there", { skip }, async (t) => {
  const { one, seen } = open(t);
  one.say("end");
  await until(() => seen.over !== undefined, "the end");
  assert.match(plain(seen.text), /The agent has ended: code 3/);
  const other = open(t, { command: ["/nowhere/agent"] });
  await until(() => other.seen.over !== undefined, "the end");
  assert.match(plain(other.seen.text), /there is no program \/nowhere\/agent/);
  const none = open(t, { tools: { ...tools, page: "/nowhere/page" } });
  await until(() => none.seen.over !== undefined, "the end");
  assert.match(none.seen.over, /nowhere\/page/);
  const lost = open(t, { tools: { agent: "/nowhere/tool", page: tools.page } });
  await until(() => lost.seen.over !== undefined, "the end");
  assert.match(lost.seen.over, /ENOENT/);
});

test("questions at a socket", async () => {
  const file = path.join(folder, "s.sock");
  const end = await answerAt(file, async ({ ask, n }) => {
    if (ask === "half") return n / 2;
    throw new Error(`what is ${ask}?`);
  });
  assert.equal(fs.statSync(file).mode & 0o777, 0o600);
  const link = net.connect(file);
  const got = [];
  eachLine(link, (line) => got.push(parse(line)));
  send(link, { id: 1, ask: "half", n: 8 });
  send(link, { id: 2, ask: "it" });
  link.write("no JSON\n");
  await until(() => got.length === 3, "the answers");
  assert.deepEqual(got, [
    { id: 1, answer: 4 },
    { id: 2, error: "what is it?" },
    { error: "what is undefined?" },
  ]);
  end.dispose();
  assert.ok(!fs.existsSync(file));
});

test("what a window that is gone has left", () => {
  const gone = ownName(999999999);
  // (nobody has this number)
  const elsewhere = gone.replace(/^./, (first) => (first === "0" ? "1" : "0"));
  const names = [gone, ownName(), elsewhere, "999999999", "note"].map(
    (name) => `${name}.tools.sock`,
  );
  for (const name of names) fs.writeFileSync(path.join(folder, name), "");
  clean(folder);
  assert.deepEqual(
    names.filter((name) => !fs.existsSync(path.join(folder, name))),
    [`${gone}.tools.sock`],
  );
});
